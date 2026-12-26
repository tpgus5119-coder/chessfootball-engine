#!/usr/bin/env python3
"""감독 모드 알파제로 망 학습기 — ResNet · 상대 좌표 수 번호 · 위아래 거울 증강 · 정책 놀람 무게 · EMA.

  python3 tools/az/train.py <출력 망> <기보 파일들...> [--init 시작 망] [--epochs 2] [--tables tables.bin]
  python3 tools/az/train.py <출력 망> --grow <옛 망>   # 망 수술: 앞 형식 CFZD → CFZF (새 무게 0 = 두는 수 그대로 · .raw 도) — 처음부터 다시 배우지 않게

칸 수·거울 표·판 입력 표는 엔진에서 받는다: `gen3 --tables tables.bin` (loopf.py 가 빌드 뒤 작업 폴더에 써 둔다) — 두 벌이면 언젠가 어긋난다.
기보 = gen3 az::Rec (국면마다 2112바이트 — 12×8·6대6 · 합법 수 칸 포함 · 입력 칸 수는 gen3 --tables 끝 값으로 안다 · card_az.h). 망 파일 = card_az.h Net::load_mem (머리표 10칸 · MAGIC = 망 형식 판, 지금 "CFZD" — 표 파일 끝 값 · 입력·수 칸 수가 다른 망은 머리표에서 거절).
손실 = 정책 교차엔트로피(개선 정책 π') + 가치 MSE(z) + 0.5 × 보조 MSE + 0.5 × 점수 MSE(최종 골 차/2) — 줄마다 무게(KataGo 정책 놀람: 풀탐색 줄 0.5 + 0.5·KL/평균KL, 빠른 탐색 줄 1).
증강 = 위아래 거울(y → H − 1 − y)을 배치마다 절반 줄에 — 입력·정책 목표 둘 다 같은 표로 (거울이 규칙상 정확하지 않은 줄은 빼고 — game 맨 위 비트).
EMA = 발행 망(출력)은 무게 지수 이동 평균 · 이어 배울 원래 무게는 <출력>.raw (다음 --init 곁에 있으면 그것부터).
검증은 **판 단위**로 떼고, EMA 망이 나빠지면 멈추고 가장 좋던 것을 남긴다.
"""
import argparse
import copy
import os
import struct

import numpy as np
import torch
import torch.nn as tnn
import torch.nn.functional as F

DENSE, PI_K = 26, 32              # card_az.h DENSE · PI_K
W = H = NT = MAXA = 0             # 판 크기 · 기록 입력 칸 수(MAX_ACTIVE) — Tables 가 gen3 --tables 끝 값으로 채운다
RES_HEAD = 4                      # card_az.h RES_HEAD
MAGIC = 0                         # 망 형식 판 (card_az.h MAGIC — "CFZD") — Tables 가 gen3 --tables 끝 값으로 채운다
SCORE_W = 0.5                     # 점수 손실 무게 (보조와 같음 — 몸통 표현을 돕는 용도, 탐색엔 안 씀)
STYLE_N, STYLE_W = 6, 0.1         # 개성 값 (card_az.h STYLE_N) · 손실 무게 — 작게: 몸통이 승패 배우기를 밀리지 않게
REC = None                        # 기록 한 줄 꼴 (card_az.h Rec) — Tables 가 채운다
INEXACT = 0x80000000


class Tables:
    def __init__(self, path):
        b = open(path, "rb").read()
        self.sparse, self.na, self.planes, self.globs = struct.unpack("<4i", b[:16])
        o = 16
        def take(n, dt):
            nonlocal o
            a = np.frombuffer(b, dt, n, o)
            o += 2 * n
            return a.astype(np.int64)
        S = self.sparse
        self.inp, self.act = take(S, "<u2"), take(self.na, "<u2")
        self.plane, self.tile, self.glob = take(S, "<i2"), take(S, "<i2"), take(S, "<i2")
        self.rows = take(4 * self.na, "<i2").reshape(-1, 4)   # 수 칸마다 {점수 줄, 종류, 선 칸, 도착 칸} (card_az.h ActRow)
        self.nrow, self.kinds = int(self.rows[:, 0].max()) + 1, int(self.rows[:, 1].max()) + 1
        global W, H, NT, MAXA, REC, MAGIC
        assert len(b) == o + 20, "표 파일 꼴이 다르다 (gen3 --tables 를 지금 엔진으로 다시)"
        W, H, MAXA, legk, MAGIC = struct.unpack("<5i", b[o:o + 20])   # 판 크기 · 기록 입력 칸 수 · 기록 합법 수 칸 수 · 망 형식 판
        NT = W * H
        REC = np.dtype([("idx", "<u2", MAXA), ("dense", "<f4", DENSE), ("pi_idx", "<u2", PI_K), ("pi_p", "<f4", PI_K), ("legal", "<u2", legk),
                        ("z", "<f4"), ("q", "<f4"), ("aux", "<f4"), ("w", "<f4"), ("g", "<u4"), ("sd", "<f4"), ("style", "<u4")])


T = None   # main 이 채운다


class Res(tnn.Module):
    """KataGo 꼴 작은 ResNet (card_az.cpp 망 셈과 같다) → 가치·보조·정책·점수 머리"""

    def __init__(self, blocks, ch, h2):
        super().__init__()
        self.blocks, self.ch, self.h2 = blocks, ch, h2
        P, G = T.planes, T.globs
        pos = np.full(T.sparse + 1, P * NT, np.int64)    # 판 입력 자리 (칸 없는 입력·빈 칸 = 버림 칸)
        gpos = np.full(T.sparse + 1, G, np.int64)
        m = T.plane >= 0
        pos[:T.sparse][m] = T.plane[m] * NT + T.tile[m]
        g = T.glob >= 0
        gpos[:T.sparse][g] = T.glob[g]
        self.register_buffer("pos", torch.from_numpy(pos), persistent=False)
        self.register_buffer("gpos", torch.from_numpy(gpos), persistent=False)
        self.stem = tnn.Conv2d(P, ch, 3, padding=1, bias=False)
        self.glob = tnn.Linear(G + DENSE, ch)
        self.c1 = tnn.ModuleList(tnn.Conv2d(ch, ch, 3, padding=1) for _ in range(blocks))
        self.q = tnn.ModuleList(tnn.Linear(ch, ch, bias=False) for _ in range(blocks))
        self.c2 = tnn.ModuleList(tnn.Conv2d(ch, ch, 3, padding=1) for _ in range(blocks))
        self.head = tnn.Conv2d(ch, RES_HEAD, 1)
        self.fc = tnn.Linear(2 * ch + RES_HEAD * NT, h2)
        self.v = tnn.Linear(h2, 1)
        self.a = tnn.Linear(h2, 1)
        # 정책 = 줄 무게 · (몸통, 선 칸 특징) + 선 칸 특징 × 도착 칸 특징 + 도착 칸 특징 (card_az.cpp Scorer) — 누가 두는지를 「그 선수가 선 칸」으로 안다
        self.p = tnn.Linear(h2 + ch, T.nrow)
        self.pm = tnn.Parameter(torch.zeros(T.kinds, ch, ch))
        self.pd = tnn.Parameter(torch.zeros(T.kinds, ch))
        rows = torch.from_numpy(np.maximum(T.rows, 0))
        self.register_buffer("rows", rows, persistent=False)
        self.register_buffer("kind_ok", torch.from_numpy((T.rows[:, 1] >= 0).astype(np.float32)), persistent=False)
        self.s = tnn.Linear(h2, 1)   # 점수 머리 (최종 골 차)
        self.y = tnn.Linear(h2, STYLE_N)   # 개성 값 머리 (logit)
        with torch.no_grad():   # 잔차 둘째 합성곱 0 → 처음엔 줄기 그대로 (정규화 없이 깊이에 안정 — Fixup)
            self.p.weight.mul_(0.1)
            for c in self.c2:
                c.weight.zero_()
                c.bias.zero_()
            for q in self.q:
                q.weight.mul_(0.1)

    def forward(self, idx, dense, *acts):
        """acts = 수 칸 묶음들 [줄, n] → 묶음마다 점수 (합법 수만 셈)"""
        B = idx.shape[0]
        P, G = T.planes, T.globs
        one = torch.ones(idx.shape, device=idx.device)
        X = torch.zeros(B, P * NT + 1, device=idx.device).scatter_add_(1, self.pos[idx], one)[:, :P * NT].view(B, P, H, W)
        Gv = torch.zeros(B, G + 1, device=idx.device).scatter_add_(1, self.gpos[idx], one)[:, :G]
        x = self.stem(X) + self.glob(torch.cat([Gv, dense], 1))[:, :, None, None]
        for c1, q, c2 in zip(self.c1, self.q, self.c2):
            t = F.relu(c1(F.relu(x)))
            t = t + q(t.mean((2, 3)))[:, :, None, None]
            x = x + c2(t)
        u = F.relu(x)
        f = torch.cat([u.mean((2, 3)), u.amax((2, 3)), F.relu(self.head(u)).flatten(1)], 1)
        b = torch.clamp(self.fc(f), 0.0, 1.0)
        # 골대 두 칸 = 한 자리 (평균)
        uf = u.flatten(2).transpose(1, 2)                          # [B, 칸, C]
        g = [(H // 2 - 1) * W, (H // 2 - 1) * W + W - 1]
        uf = uf.index_copy(1, torch.tensor(g, device=idx.device), 0.5 * (uf[:, g] + uf[:, [k + W for k in g]]))
        C, K = self.ch, T.kinds
        wb, ws = self.p.weight[:, :self.h2], self.p.weight[:, self.h2:]
        base = b @ wb.t() + self.p.bias                            # [B, 줄]
        # (B, 칸 × 종류, C): 선 칸 특징에 종류마다의 짝 무게를 곱한 것
        q = (torch.einsum("btc,kcd->btkd", uf, self.pm) + self.pd).reshape(B, NT * K, C)
        out = []
        for a in acts:
            row, kind, src, dst = self.rows[a].unbind(-1)
            ex = lambda t: t[:, :, None].expand(-1, -1, C)
            e = (torch.gather(uf, 1, ex(src)) * ws[row]).sum(-1) + (torch.gather(q, 1, ex(src * K + kind)) * torch.gather(uf, 1, ex(dst))).sum(-1)
            out.append(torch.gather(base, 1, row) + e * self.kind_ok[a])
        return torch.tanh(self.v(b)).squeeze(-1), torch.tanh(self.a(b)).squeeze(-1), out, torch.tanh(self.s(b)).squeeze(-1), self.y(b)


def load_data(paths, limit=0, seed=1):
    # 창이 커져도 limit 보다 많으면 **파일마다 같은 비율로 고르게 뽑아** 그만큼만 읽는다 (memmap)
    bad = [p for p in paths if os.path.getsize(p) % REC.itemsize]   # 기록 꼴이 다른 기보 (옛 형식) = 섞지 않는다
    assert not bad, f"기록 크기 {REC.itemsize} 로 안 나뉘는 기보 {len(bad)}개 (옛 형식?) — 예: {bad[0]}"
    maps = [np.memmap(p, dtype=REC, mode="r") for p in paths if os.path.getsize(p) >= REC.itemsize]
    total = sum(len(m) for m in maps)
    if limit and total > limit:
        rng = np.random.default_rng(seed)
        frac = limit / total
        parts = []
        for m in maps:
            k = int(round(len(m) * frac))
            if k:
                parts.append(np.array(m[np.sort(rng.choice(len(m), size=min(k, len(m)), replace=False))]))
        d = np.concatenate(parts) if parts else np.zeros(0, REC)
    else:
        d = np.concatenate([np.array(m) for m in maps]) if maps else np.zeros(0, REC)
    raw = d["idx"]
    used = int((raw != 0xFFFF).sum(1).max()) if len(raw) else 1   # 입력 칸은 앞에서부터 채운다 — 늘 비는 뒤 열은 버린다
    idx = raw[:, :max(1, used)].copy()
    idx[idx == 0xFFFF] = T.sparse
    idx = idx.astype(np.int16)   # 칸 번호 < 32768 — int16 으로 담아 두고 배치에서 long 으로 (메모리 1/4)
    pidx = d["pi_idx"].copy()
    pmask = pidx != 0xFFFF
    pidx[~pmask] = 0
    pidx = pidx.astype(np.int16)
    # 표본 무게 (KataGo 정책 놀람): 풀탐색 줄 = 0.5 + 0.5·KL/평균KL (0.25~4 로 자름) · 빠른 탐색 줄(w < 0) = 1
    w = d["w"].astype(np.float32)
    full = w >= 0
    mk = float(w[full].mean()) if full.any() else 1.0
    wt = np.ones(len(w), np.float32)
    wt[full] = np.clip(0.5 + 0.5 * w[full] / max(mk, 1e-6), 0.25, 4.0)
    g = d["g"].astype(np.int64)
    return (torch.from_numpy(idx), torch.from_numpy(d["dense"].copy()), torch.from_numpy(pidx),
            torch.from_numpy(d["pi_p"].copy()), torch.from_numpy(pmask), torch.from_numpy(d["z"].copy()),
            torch.from_numpy(d["aux"].copy()), torch.from_numpy(d["sd"].copy()), torch.from_numpy(wt), torch.from_numpy((g & INEXACT) == 0),
            torch.from_numpy(g & ~INEXACT), mk, torch.from_numpy(d["legal"].astype(np.int16)), torch.from_numpy(d["style"].astype(np.int64)))   # int16 로 담아 두고(메모리) 배치에서 & 0xFFFF


def f32(t):
    return t.detach().cpu().float().contiguous().numpy().tobytes()


def export(net, path):
    with open(path + ".tmp", "wb") as f:
        f.write(struct.pack("<10i", MAGIC, 1, T.sparse, DENSE, 0, net.h2, T.na, 1, net.blocks, net.ch))   # card_az.cpp load_mem 머리표
        f.write(f32(net.stem.weight.permute(1, 2, 3, 0)))            # [P][ky][kx][C]
        f.write(f32(net.glob.weight.t()))                            # [G + DENSE][C]
        f.write(f32(net.glob.bias))
        for c1, q, c2 in zip(net.c1, net.q, net.c2):
            f.write(f32(c1.weight.permute(2, 3, 1, 0)))              # [ky][kx][ci][co]
            f.write(f32(c1.bias))
            f.write(f32(q.weight.t()))
            f.write(f32(c2.weight.permute(2, 3, 1, 0)))
            f.write(f32(c2.bias))
        f.write(f32(net.head.weight.view(RES_HEAD, net.ch).t()))     # [C][4]
        f.write(f32(net.head.bias))
        f.write(f32(net.fc.weight.t()))                              # [F][h2]
        f.write(f32(net.fc.bias))
        for m in (net.v, net.a):
            f.write(f32(m.weight[0]))
            f.write(f32(m.bias))
        f.write(f32(net.p.weight.t()))   # (h2 + C) × 줄
        f.write(f32(net.p.bias))
        f.write(f32(net.pm))             # [종류][선 칸 C][도착 칸 C]
        f.write(f32(net.pd))
        f.write(f32(net.s.weight[0]))    # 점수 머리 — 파일 끝 (엔진은 안 읽는다)
        f.write(f32(net.s.bias))
        f.write(f32(net.y.weight))       # 개성 값 머리 [STYLE_N][h2]
        f.write(f32(net.y.bias))
    os.replace(path + ".tmp", path)


PREV_MAGIC, MID_MAGIC = 0x445A4643, 0x465A4643   # CFZD · CFZF — 새 판·새 낱칸·새 줄을 0 으로 늘리면 두는 수가 그대로 (모두 맨 뒤에 붙였다)
PREV_PLANES, PREV_GLOBS, PREV_ROWS, PREV_NA, PREV_SPARSE = 138, 50, 1940, 56195, 13298
MID_PLANES, MID_GLOBS, MID_SPARSE = 180, 56, 17336   # CFZF = CFZG 에서 행동 수 판 네 장만 없음
G_MAGIC, G_GLOBS, G_SPARSE = 0x475A4643, 66, 17730   # CFZG = 지금 형식(CFZH)에서 안 놓인 선수 성장 낱칸 364 만 없음 (12-26)


def grow_job13(sd):   # 열셋째 직업 = 열두 직업의 평균으로 시작 (제자리 · card_az.cpp load_mem 과 같게) — 없는 판에서는 두는 수 그대로
    w, n = sd["stem.weight"], 47
    for rel in range(2):   # 직업 판 = 맨 앞 rel × 13 장 · 열셋째 판 = 맨 뒤 두 장
        w[:, MID_PLANES - 2 + rel] = w[:, rel * 13:rel * 13 + 12].mean(1)
    p0 = PREV_ROWS - 13 * n
    for k in ("p.weight", "p.bias"):
        t = sd[k]
        t[PREV_ROWS:PREV_ROWS + n] = t[p0:p0 + 12 * n].view(12, n, *t.shape[1:]).mean(0)


def load_bin(net, path, grow=False):
    """망 파일 → net (export 의 거꾸로). 꼴이 안 맞으면 False · grow = 앞 형식 CFZD 도 받는다 (새 무게 0)"""
    with open(path, "rb") as f:
        head = struct.unpack("<10i", f.read(40))
        old, mid, gf = head[0] == PREV_MAGIC, head[0] == MID_MAGIC, head[0] == G_MAGIC
        if (old or mid or gf) and not grow or head[0] != (PREV_MAGIC if old else MID_MAGIC if mid else G_MAGIC if gf else MAGIC) or head[6] != (PREV_NA if old else T.na) or (head[5],) + head[8:] != (net.h2, net.blocks, net.ch) or head[2] != (PREV_SPARSE if old else MID_SPARSE if mid else G_SPARSE if gf else T.sparse):
            return False
        NP, NG, NR = (PREV_PLANES, PREV_GLOBS, PREV_ROWS) if old else (MID_PLANES, MID_GLOBS, T.nrow) if mid else (T.planes, G_GLOBS, T.nrow) if gf else (T.planes, T.globs, T.nrow)
        rd = lambda n: torch.from_numpy(np.frombuffer(f.read(4 * n), "<f4").copy())
        C, h2 = net.ch, net.h2
        with torch.no_grad():
            net.stem.weight.zero_()[:, :NP] = rd(NP * 9 * C).view(NP, 3, 3, C).permute(3, 0, 1, 2)
            w = rd((NG + DENSE) * C).view(-1, C).t()
            net.glob.weight.zero_()[:, :NG] = w[:, :NG]
            net.glob.weight[:, T.globs:] = w[:, NG:]
            net.glob.bias[:] = rd(C)
            for c1, q, c2 in zip(net.c1, net.q, net.c2):
                c1.weight[:] = rd(9 * C * C).view(3, 3, C, C).permute(3, 2, 0, 1)
                c1.bias[:] = rd(C)
                q.weight[:] = rd(C * C).view(C, C).t()
                c2.weight[:] = rd(9 * C * C).view(3, 3, C, C).permute(3, 2, 0, 1)
                c2.bias[:] = rd(C)
            net.head.weight[:] = rd(C * RES_HEAD).view(C, RES_HEAD).t().reshape(RES_HEAD, C, 1, 1)
            net.head.bias[:] = rd(RES_HEAD)
            net.fc.weight[:] = rd((2 * C + RES_HEAD * NT) * h2).view(-1, h2).t()
            net.fc.bias[:] = rd(h2)
            for m in (net.v, net.a):
                m.weight[0] = rd(h2)
                m.bias[:] = rd(1)
            net.p.weight.zero_()[:NR] = rd((h2 + C) * NR).view(h2 + C, NR).t()
            net.p.bias.zero_()[:NR] = rd(NR)
            net.pm[:] = rd(T.kinds * C * C).view(T.kinds, C, C)
            net.pd[:] = rd(T.kinds * C).view(T.kinds, C)
            net.s.weight[0] = rd(h2)
            net.s.bias[:] = rd(1)
            net.y.weight[:] = 0.0 if old else rd(STYLE_N * h2).view(STYLE_N, h2)
            net.y.bias[:] = 0.0 if old else rd(STYLE_N)
            if old:
                grow_job13(net.state_dict())
    return True


def grow_sd(sd, old):   # 옛 .raw (CFZD) → 새 망 무게 (제자리)
    if old["stem.weight"].shape[1] == T.planes and old["glob.weight"].shape[1] == G_GLOBS + DENSE:   # CFZG: 새 낱칸(안 놓인 선수 성장)만 0
        for k, v in old.items():
            if k == "glob.weight":
                sd[k].zero_()[:, :G_GLOBS] = v[:, :G_GLOBS]
                sd[k][:, T.globs:] = v[:, G_GLOBS:]
            else:
                sd[k][:] = v
        return
    if old["stem.weight"].shape[1] == MID_PLANES:   # CFZF: 새 판 네 장만 0 · 나머지 그대로
        for k, v in old.items():
            if k == "stem.weight":
                sd[k].zero_()[:, :MID_PLANES] = v
            elif k == "glob.weight":   # 낱칸 | 숫자 입력 — 새 콤보 낱칸 0
                sd[k].zero_()[:, :MID_GLOBS] = v[:, :MID_GLOBS]
                sd[k][:, T.globs:] = v[:, MID_GLOBS:]
            else:
                sd[k][:] = v
        return
    for k, v in old.items():
        t = sd[k]
        if k == "stem.weight":
            t.zero_()[:, :PREV_PLANES] = v
        elif k == "glob.weight":   # 낱칸 | 숫자 입력
            t.zero_()[:, :PREV_GLOBS] = v[:, :PREV_GLOBS]
            t[:, T.globs:] = v[:, PREV_GLOBS:]
        elif k in ("p.weight", "p.bias"):
            t.zero_()[:PREV_ROWS] = v
        else:
            t[:] = v
    sd["y.weight"].zero_()
    sd["y.bias"].zero_()
    grow_job13(sd)


def losses(net, idx, dense, pidx, pp, pmask, z, aux, sd, wt, legal, sty):
    lm = legal >= T.na
    n = max(1, int((~lm).sum(1).max()))                              # 이 배치에서 가장 긴 줄까지만
    lm, legal = lm[:, :n], legal[:, :n]
    v, a, (ll, lp), sc, y = net(idx, dense, legal.masked_fill(lm, 0), pidx)
    # 합법 수 전체로 나눈 확률 (KataGo metrics_pytorch.py 처럼 · 12-15 그전엔 저장 32수 안에서만) · 저장 안 된 합법 수들은 한 칸(확률 합)으로 묶어 목표의 남은 몫을 준다
    Z = torch.logsumexp(ll.masked_fill(lm, -1e9), 1, keepdim=True)
    logp = (lp - Z).masked_fill(~pmask, -1e9)
    rest = (1.0 - logp.exp().sum(1)).clamp(min=1e-6).log()
    prest = (1.0 - (pp * pmask).sum(1)).clamp(min=0.0)
    has = pmask.any(1).float()                                       # 정책 목표가 없는 줄(빠른 탐색 수)은 가치만 배운다
    pl = (-((pp * logp.masked_fill(~pmask, 0.0)).sum(1) + prest * rest) * wt * has).sum() / (wt * has).sum().clamp(min=1e-6)
    ws = wt.sum().clamp(min=1e-6)
    vl = (wt * (v - z) ** 2).sum() / ws
    al = (wt * (a - aux) ** 2).sum() / ws
    sl = (wt * (sc - sd) ** 2).sum() / ws
    ok = wt * (sty < (1 << 31)).float()                              # 라벨 없는 줄(옮긴 기보)은 뺀다
    yt = ((sty[:, None] >> torch.arange(STYLE_N, device=sty.device)) & 1).float()
    yl = (F.binary_cross_entropy_with_logits(y, yt, reduction="none").mean(1) * ok).sum() / ok.sum().clamp(min=1e-6)
    return pl, vl, al, sl, yl


def main():
    global T
    ap = argparse.ArgumentParser()
    ap.add_argument("out")
    ap.add_argument("data", nargs="*")
    ap.add_argument("--init")
    ap.add_argument("--grow", help="망 수술만: 옛 형식 망 → 출력 (기보 없이)")
    ap.add_argument("--tables", default=os.environ.get("CF_TABLES", "tables.bin"))
    ap.add_argument("--epochs", type=int, default=2)
    ap.add_argument("--wd", type=float, default=1e-4)
    ap.add_argument("--lr", type=float, default=1e-3)
    ap.add_argument("--batch", type=int, default=2048)
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("--blocks", type=int, default=3)
    ap.add_argument("--ch", type=int, default=24)
    ap.add_argument("--h2", type=int, default=128)
    ap.add_argument("--ema", type=float, default=0.998, help="발행 망 = 무게 지수 이동 평균 (걸음마다)")
    ap.add_argument("--mirror", type=float, default=0.5, help="배치마다 위아래 거울로 바꾸는 줄 몫")
    ap.add_argument("--sample", type=int, default=3_000_000, help="한 번 학습에 쓸 최대 국면 수")
    a = ap.parse_args()
    T = Tables(a.tables)
    if a.grow:   # 망 수술 — 함수는 그대로(새 판 무게 0), 형식만 새것 · 이어 배울 .raw 도 같은 꼴로
        net = Res(a.blocks, a.ch, a.h2)
        assert load_bin(net, a.grow, grow=True), "옛 망 꼴이 다르다 (CFZD · 블록·채널·h2 가 같아야)"
        export(net, a.out)
        if os.path.exists(a.grow + ".raw"):
            sd, o = net.state_dict(), torch.load(a.grow + ".raw", map_location="cpu")
            with torch.no_grad():
                grow_sd(sd, o)
            torch.save(net.state_dict(), a.out + ".raw.tmp")
            os.replace(a.out + ".raw.tmp", a.out + ".raw")
        print(f"수술: {a.grow} → {a.out} (판 {T.planes} · 입력 {T.sparse})")
        return
    assert a.data, "기보 파일이 없다"
    torch.manual_seed(a.seed)
    torch.set_num_threads(8)
    dev = torch.device("mps") if torch.backends.mps.is_available() else torch.device("cpu")
    idx, dense, pidx, pp, pmask, z, aux, sd, wt, exact, gid, mk, legal, sty = load_data(a.data, int(a.sample * 1.15), a.seed)   # 검증 몫 8%를 더 읽는다
    n = len(z)
    net = Res(a.blocks, a.ch, a.h2)
    ema = copy.deepcopy(net)
    if a.init:
        assert load_bin(ema, a.init), "시작 망 꼴이 다르다"
        raw = a.init + ".raw"   # 이어 배울 원래 무게 (EMA 아닌 것) — 없으면 발행 망에서
        net.load_state_dict(torch.load(raw, map_location="cpu") if os.path.exists(raw) else ema.state_dict())
    net.to(dev)
    ema.to(dev)
    for p in ema.parameters():
        p.requires_grad_(False)
    inp, act = torch.from_numpy(np.append(T.inp, T.sparse)).to(dev), torch.from_numpy(T.act).to(dev)
    g = torch.Generator().manual_seed(a.seed)
    vmask = (gid * 2654435761 & 0xFFFFFFFF) % 100 < 8   # 검증 판 8 % = 판 번호로 정해져 어느 바퀴에서도 배우지 않는다 (12-16 — 바퀴마다 새로 뽑으면 앞 바퀴에서 배운 판으로 검증해 과적합이 안 보였다)
    vg = torch.unique(gid[vmask])
    vi, ti = torch.nonzero(vmask).squeeze(1), torch.nonzero(~vmask).squeeze(1)
    if len(ti) > a.sample:
        ti = ti[torch.randperm(len(ti), generator=g)[:a.sample]]
    if len(vi) > a.sample // 10:
        vi = vi[torch.randperm(len(vi), generator=g)[:a.sample // 10]]
    opt = torch.optim.AdamW(net.parameters(), lr=a.lr, weight_decay=a.wd)

    def batch(ix, aug):
        bi, bp, bl = idx[ix].to(dev).long(), pidx[ix].to(dev).long() & 0xFFFF, legal[ix].to(dev).long() & 0xFFFF
        if aug:   # 위아래 거울 — 정확한 줄 가운데 몫만큼 (입력·정책 목표 같은 표)
            m = (exact[ix].to(dev) & (torch.rand(len(ix), device=dev) < a.mirror))
            bi = torch.where(m[:, None], inp[bi], bi)
            bp = torch.where(m[:, None], act[bp], bp)
            bl = torch.where(m[:, None] & (bl < T.na), act[bl.clamp(max=T.na - 1)], bl)
        return (bi, dense[ix].to(dev), bp, pp[ix].to(dev), pmask[ix].to(dev), z[ix].to(dev), aux[ix].to(dev), sd[ix].to(dev), wt[ix].to(dev), bl, sty[ix].to(dev))

    def val(m):
        m.eval()
        tot = [0.0] * 5
        with torch.no_grad():
            for k in range(0, len(vi), 16384):
                b = vi[k:k + 16384]
                for i, x in enumerate(losses(m, *batch(b, False))):
                    tot[i] += x.item() * len(b)
        return [t / max(1, len(vi)) for t in tot]

    key = lambda t: t[0] + t[1] + 0.5 * t[2] + SCORE_W * t[3]   # 개성 값은 고르기에 안 넣는다
    best = val(ema)
    v0 = best
    best_ema = copy.deepcopy(ema.state_dict())
    best_raw = copy.deepcopy(net.state_dict())
    half = max(1, len(ti) // 2)
    for step in range(a.epochs * 2):
        net.train()
        if step % 2 == 0:
            sh = ti[torch.randperm(len(ti))]
        part = sh[(step % 2) * half:(step % 2 + 1) * half]
        for k in range(0, len(part), a.batch):
            b = part[k:k + a.batch]
            opt.zero_grad()
            pl, vl, al, sl, yl = losses(net, *batch(b, True))
            (pl + vl + 0.5 * al + SCORE_W * sl + STYLE_W * yl).backward()
            opt.step()
            with torch.no_grad():
                for pe, pn in zip(ema.parameters(), net.parameters()):
                    pe.mul_(a.ema).add_(pn.detach(), alpha=1.0 - a.ema)
        ve, vr = val(ema), val(net)
        print(f"  {(step + 1) / 2:.1f}에폭: 검증(EMA) 정책 {ve[0]:.3f} 가치 {ve[1]:.3f} 보조 {ve[2]:.3f} 점수 {ve[3]:.3f} 개성 {ve[4]:.3f} · 원래 {vr[0]:.3f}/{vr[1]:.3f} "
              f"(시작 {v0[0]:.3f}/{v0[1]:.3f}) · {n}국면 · 검증 {len(vg)}판 · 평균 놀람 {mk:.3f}", flush=True)
        if a.epochs == 1 or key(ve) < key(best):   # 이어 배우기(1에폭) = 늘 끝 무게 (알파제로식 — 학습량은 loopf --reuse 가 정한다)
            best = ve
            best_ema = copy.deepcopy(ema.state_dict())
            best_raw = copy.deepcopy(net.state_dict())
        elif step >= 1:
            break
    ema.load_state_dict(best_ema)
    net.load_state_dict(best_raw)
    torch.save({k: v.cpu() for k, v in net.state_dict().items()}, a.out + ".raw.tmp")
    os.replace(a.out + ".raw.tmp", a.out + ".raw")
    export(ema.cpu(), a.out)


if __name__ == "__main__":
    main()
