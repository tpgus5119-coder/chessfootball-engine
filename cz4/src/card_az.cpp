// 알파제로 (card_az.h) — 탐색·망 읽기·전방 계산
#ifdef CF_ACCEL
#include <Accelerate/Accelerate.h>
#endif
#include "card_az.h"
#include "card_tactic.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace cf {
namespace card {
namespace az {

static inline int flip_tile(V2 t, int team) { return t.y * W + (team == AWAY ? W - 1 - t.x : t.x); }

// 칸 입력 번호 = 뒤집은 판 칸 (판 전체 NT칸) · 배치 수 칸 번호 = 자기 진영 NPL자리 (골대 두 칸 = 한 자리 · −1 = 그 칸 없음)
static const struct Tiles {
	int8_t place[NT];
	Tiles() {
		int np = 0;
		for (int t = 0; t < NT; t++) {
			const V2 v{ t % W, t / W };
			place[t] = int8_t(v.x >= W / 2 ? -1 : is_goal(v) && v != goal_tile(HOME, 0) ? place[idx(goal_tile(HOME, 0))] : np++);
		}
	}
} g_tiles;
static inline int ftile(V2 t, int team) { return in_bounds(t) ? flip_tile(t, team) : -1; }

static inline void add(NetInput &in, int base, int f) {
	if (f >= 0 && in.n < MAX_ACTIVE)
		in.idx[in.n++] = uint16_t(base + f);
}

// 선수 칸 입력: 골대 안 선수는 골대 두 칸 모두 (대표 칸 한쪽만 켜면 위아래 거울이 어긋난다)
static inline void addp(NetInput &in, int base, const Player &q, int team) {
	if (is_goal(q.pos)) {
		const int g = q.pos.x == 0 ? HOME : AWAY;
		for (int k = 0; k < GOAL_N; k++)
			add(in, base, ftile(goal_tile(g, k), team));
	} else {
		add(in, base, ftile(q.pos, team));
	}
}

// 힌트 평면: 팀마다 그 팀 차례의 열거 결과 — 두는 팀 = 지금 수(acts) · 다른 팀 = 차례만 넘겨 본 수.
// 골대 칸 목적지(골대로 들어감 · 슛)는 골대 두 칸 모두에 (위아래 거울 그대로)
static void add_hints(const State &s, int team, NetInput &in, const std::vector<Action> *acts) {
	if (s.phase != PLAY || s.turn_team < 0)
		return;
	std::vector<Action> v;
	for (int t = 0; t < 2; t++) {
		const std::vector<Action> *a = nullptr;
		if (t == s.turn_team && acts && !acts->empty()) {
			a = acts;
		} else {
			State o = s;
			if (t != s.turn_team)
				o.turn_team = t, o.used = 0;
			enumerate_actions(o, v);
			a = &v;
		}
		const int rel = t == team ? 0 : 1;
		bool on[3][NT] = {};
		auto put = [&](int k, V2 d) {
			const int base = (k == 0 ? OFF_HREACH : k == 1 ? OFF_HPASS : OFF_HSHOT) + rel * NF;
			for (int g = 0; g < 2; g++)
				if (is_goal_of(g, d)) {
					for (int j = 0; j < GOAL_N; j++) {
						const int f = ftile(goal_tile(g, j), team);
						if (!on[k][f])
							on[k][f] = true, add(in, base, f);
					}
					return;
				}
			const int f = ftile(d, team);
			if (f >= 0 && !on[k][f])
				on[k][f] = true, add(in, base, f);
		};
		for (const Action &x : *a) {
			if (x.t == A_MOVE || x.t == A_DRIBBLE)
				put(0, x.dest);
			else if (x.t == A_PASS)
				put(1, x.dest);
			else if (x.t == A_SHOT)
				put(2, goal_tile(opponent(t), 0));
		}
	}
}

void net_input(const State &s, int team, NetInput &in, const std::vector<Action> *acts) {
	in.n = 0;
	const int opp = opponent(team);
	bool drafted[2][NET_SLOTS] = {};
	for (const Player &q : s.players) {
		int slot = pool_slot(q.position);
		if (slot >= 0)
			drafted[q.team == team ? 0 : 1][slot] = true;
		if (q.position < 0)
			continue;
		const int sl = net_slot(slot);
		const int rel = q.team == team ? 0 : 1;
		if (!q.placed()) {
			add(in, sl < NPOS ? OFF_UNPLACED + rel * NPOS : OFF_GLOB2 + rel, sl < NPOS ? sl : 0);
			if (sl < NPOS) {   // 성장 (CFZH) — 놓인 선수 칸(OFF_PSTAT · OFF_PLV · OFF_STEAL)과 같은 뜻
				const int b = OFF_UPL + (rel * NPOS + sl) * UPL_F;
				for (int k = 0; k < NET_ST; k++)
					for (int t = 0; t < std::min(PST_N, q.bonus[k] - (k == ST_DEF ? q.dmg : 0)); t++)
						add(in, b, k * PST_N + t);
				if (q.bonus[ST_HOLD] >= 1)   // 홀드 +1 (무브 +3 자리)
					add(in, b, HOLD_K * PST_N + HOLD_EYE);
				if (spec_lv(q) >= 2)
					add(in, b, NET_ST * PST_N);
				if (spec_lv(q) >= 3)
					add(in, b, NET_ST * PST_N + 1);
			}
			continue;
		}
		addp(in, sl < NPOS ? OFF_PIECE + (rel * NPOS + sl) * NF : OFF_JOB13 + rel * NF, q, team);
		if (zone_on(s, q))
			addp(in, OFF_STANCE + (rel * 4 + std::max(0, std::min(3, def_now(q) - 1))) * NF, q, team);   // 존 힘(디펜스) 0~1·2·3·4+
		if (zone_on(s, q))
			for (int t = 0; t < std::min(MORE_N, def_now(q) - 4); t++)   // 5·6·7 이상
				addp(in, OFF_STANCE5 + (rel * MORE_N + t) * NF, q, team);
		for (int t = 0; t < std::min(MORE_N, stam(q) - 3); t++)   // 남은 체력 4·5·6 이상
			addp(in, OFF_STAM4 + (rel * MORE_N + t) * NF, q, team);
		if (s.phase == PLAY) {   // 골 뒤 돌아갈 자리
			Player h = q;
			h.pos = s.half_pos[q.uid];
			if (in_bounds(h.pos))
				addp(in, OFF_HALF + (rel * NET_SLOTS + sl) * NF, h, team);
		}
		if (s.ball_owner == q.uid)
			addp(in, OFF_BALL + rel * NF, q, team);
		if (marked(s, q))
			addp(in, OFF_MARKED + rel * NF, q, team);
		if (q.acted)   // 팀의 지난 차례에 행동함 = 다음 회복 없음 (2단계 엔진 곁이면 있음) (행동 수 2번 자리는 늘 0)
			addp(in, OFF_ACTED + (rel * 2) * NF, q, team);
		if ((s.used & (USED_FREE | USED_BALL)) == USED_FREE && s.ball_owner == q.uid && q.team == s.turn_team)   // 공 없는 행동을 쓰고 공 행동이 남은 공 임자 (이 선수만 둘 수 있음)
			addp(in, OFF_AUT + rel * NF, q, team);
		for (int t = 0; t < std::min(WEAR_N, q.wear / std::max(1, HOLD_WEAR)); t++)   // 홀드 닳음 눈금 (CFZI)
			addp(in, OFF_WEAR + (rel * WEAR_N + t) * NF, q, team);
		for (int k = 0; k < NET_ST; k++)   // 스탯 성장 눈금 +1·+2·+3 이상
			for (int t = 0; t < std::min(PST_N, q.bonus[k] - (k == ST_DEF ? q.dmg : 0)); t++)   // 디펜스 = 깎인 양 뺀 값
				addp(in, OFF_PSTAT + ((rel * NET_ST + k) * PST_N + t) * NF, q, team);
		if (q.bonus[ST_HOLD] >= 1)   // 홀드 +1 (무브 +3 자리)
			addp(in, OFF_PSTAT + ((rel * NET_ST + HOLD_K) * PST_N + HOLD_EYE) * NF, q, team);
		if (spec_lv(q) >= 2)   // 직업 능력 2단계
			addp(in, OFF_PLV + rel * NF, q, team);
		if (spec_lv(q) >= 3)   // 3단계
			addp(in, OFF_STEAL + rel * NF, q, team);
		if (s.pass_from == q.uid)   // 공 임자가 되돌려 줄 수 없는 선수
			addp(in, OFF_PBACK + rel * NF, q, team);
		addp(in, OFF_STAM + (rel * 4 + (stam(q) >= stam_max(q) ? 3 : std::min(2, stam(q)))) * NF, q, team);   // 남은 체력 0·1·2+·가득
		const int cut = std::min(4, q.dmg - q.bonus[ST_DEF]);   // 기본 디펜스보다 낮아진 양
		for (int t = 0; t < cut; t++)
			addp(in, OFF_DCUT + (rel * 5 + t) * NF, q, team);
		if (q.dmg > 0)
			addp(in, OFF_DCUT + (rel * 5 + 4) * NF, q, team);
		if (stam(q) >= 3 && stam(q) < stam_max(q))
			addp(in, OFF_STAM3 + rel * NF, q, team);
		if (zone_on(s, q))
			addp(in, OFF_TAI + rel * NF, q, team);
	}
	for (int r = 0; r < 2; r++) {   // 존 칸 — 팀마다 겹친 칸은 한 번
		bool on[NT] = {};
		for (const Player &q : s.players) {
			if ((q.team == team ? 0 : 1) != r)
				continue;
			V2 z[ZONE_N];
			const int nz = zone_tiles(s, q, z);
			for (int k = 0; k < nz; k++) {
				const int t = flip_tile(z[k], team);
				if (!on[t])
					on[t] = true, add(in, OFF_ZONE + r * NF, t);
			}
		}
	}
	if (s.phase == PLACEMENT && !s.redeploy)
		for (int r = 0; r < 2; r++)
			for (int k = 0; k < POOL_N; k++)
				if (!drafted[r][k])
					add(in, k < NET_JOBS ? OFF_BENCH + r * NET_JOBS : OFF_GLOB2 + 2 + r, k < NET_JOBS ? k : 0);
	if (s.phase == PLAY)
		for (int t = 0; t < 2; t++)
			if (s.tturn[t] == 0)
				add(in, OFF_GLOB2 + 4 + (t == team ? 0 : 1), 0);
	if (s.phase == PLAY && team == s.turn_team) {   // 이번 차례에 쓴 행동 (CFZJ · 두 행동 규칙)
		if (s.used & 1)
			add(in, OFF_USED, 0);
		if (s.used & 2)
			add(in, OFF_USED + 1, 0);
	}
	add_hints(s, team, in, team == s.turn_team ? acts : nullptr);
	float *d = in.dense;
	d[0] = s.phase == PLACEMENT;
	d[1] = s.phase == PLAY;
	d[2] = float(s.hold) / 5.0f;   // 홀드
	d[3] = g_team_tac[team] == 0;   // 우리 팀 전술 = 게겐프레싱 (d[20] 티키타카 · d[21] 카테나치오)
	d[4] = float(s.goals[team]) / 2.0f;
	d[5] = float(s.goals[opp]) / 2.0f;
	d[6] = 1.0f;   // 옛 남은 포인트 자리 (늘 가득 — 한 차례 행동 하나)
	d[7] = kickoff_turn(s);
	d[8] = float(s.placement_index) / float(2 * s.team_n);
	d[9] = float(assist_value(s, team)) / float(PER_TEAM);
	d[10] = s.opener == team;
	d[11] = s.role[team] == R_ATK;
	d[12] = s.phase == PLAY && s.ball_team() == team;
	d[13] = float(std::max(-3.0, std::min(3.0, heuristic(s, team))) / 3.0);
	d[14] = float(goal_hp(s, team)) / 5.0f;   // 골대 체력 (골대 칸 선수의 지금 디펜스 · 비면 0) — 우리 · 상대
	d[15] = float(goal_hp(s, opp)) / 5.0f;
	const int g0 = s.goalie(team), g1 = s.goalie(opp);
	d[16] = g0 < 0 ? 0.0f : float(s.players[g0].dmg) / 5.0f;   // 지금 골대 칸 선수의 깎인 디펜스 — 우리 · 상대
	d[17] = g1 < 0 ? 0.0f : float(s.players[g1].dmg) / 5.0f;
	d[18] = s.keeper == team;   // 골대 칸 선수가 막아 공을 쥔 팀 — 우리 · 상대
	d[19] = s.keeper == opp;
	d[20] = g_team_tac[team] == 1;
	d[21] = g_team_tac[team] == 2;
	d[22] = s.goalie(team) >= 0;   // 골대 칸에 선수가 있다 (비면 닿는 슛 = 골) — 우리 · 상대
	d[23] = s.goalie(opp) >= 0;
	d[24] = g_team_tac[opp] == 0 || g_team_tac[opp] == 2;   // 상대 전술 두 칸 (게겐 10 · 티키 01 · 카테 11)
	d[25] = g_team_tac[opp] == 1 || g_team_tac[opp] == 2;
}

// 상대 칸 번호: (dx, dy) 맨해튼 1~RREL → 0~NREL−1 (−1 = 범위 밖)
static const struct Rel {
	int16_t at[2 * RREL + 1][2 * RREL + 1];
	int8_t dx[NREL], dy[NREL];
	Rel() {
		int n = 0;
		for (int y = -RREL; y <= RREL; y++)
			for (int x = -RREL; x <= RREL; x++) {
				const bool ok = (x || y) && std::abs(x) + std::abs(y) <= RREL;
				at[y + RREL][x + RREL] = int16_t(ok ? n : -1);
				if (ok)
					dx[n] = int8_t(x), dy[n] = int8_t(y), n++;
			}
	}
	int of(int x, int y) const { return std::abs(x) + std::abs(y) > RREL || (!x && !y) ? -1 : at[y + RREL][x + RREL]; }
} g_rel;

// 칸 → 공격 +x 칸 (골대 두 칸 = 대표 칸)
static inline int canon(V2 v, int team) { return ftile(is_goal(v) ? goal_tile(v.x == 0 ? HOME : AWAY, 0) : v, team); }

int action_index(const State &s, const Action &a) {
	const int team = s.turn_team;
	if (a.t == A_PLACE) {   // uid = 드래프트 슬롯
		if (a.uid < 0 || a.uid > POOL_N || !in_bounds(a.dest))
			return -1;
		const int p = g_tiles.place[flip_tile(a.dest, team)];
		return p < 0 ? -1 : OFF_PLACE + net_slot(a.uid) * NPL + p;
	}
	if (a.uid < PER_TEAM * team || a.uid >= PER_TEAM * (team + 1))
		return -1;
	const V2 at = s.players[a.uid].pos;
	const int src = canon(at, team);
	if (src < 0)
		return -1;
	if (a.t == A_SHOT)
		return OFF_SHOT + src;
	if (a.t == A_TACKLE)   // 제자리 태클
		return a.dest == at ? OFF_STANCE_A + src : -1;
	if (a.t == A_END)   // 그만 = 공 임자의 제자리 태클 칸 · 공이 우리 것이 아니면 그 선수의 슛 칸 (둘 다 그때는 없는 수)
		return (s.ball_owner == a.uid ? OFF_STANCE_A : OFF_SHOT) + src;
	const int dst = canon(a.dest, team);
	if (dst < 0 || (a.t != A_MOVE && a.t != A_DRIBBLE && a.t != A_PASS))
		return -1;
	const int i = OFF_TILE + ((a.t == A_MOVE ? 0 : a.t == A_DRIBBLE ? 1 : 2) * NT + src) * NT + dst;
	return act_rows()[size_t(i)].row < 0 ? -1 : i;
}

const std::vector<ActRow> &act_rows() {
	static const std::vector<ActRow> t = [] {
		std::vector<ActRow> v(size_t(NA), ActRow{ -1, -1, 0, 0 });
		const int his = canon(goal_tile(AWAY, 0), HOME);
		for (int q = 0; q < 6; q++)
			for (int a = 0; a < NT; a++)
				for (int b = 0; b < NT; b++) {
					const V2 f{ a % W, a / W }, d{ b % W, b / W };
					if (a == b || canon(f, HOME) != a || canon(d, HOME) != b)
						continue;
					const int dy = is_goal(f) ? (d.y > GOAL_Y0 ? d.y - GOAL_Y0 : d.y - GOAL_Y0 - 1) : d.y - f.y;   // 골대 안 선수: 가운데 기준 (0 없음 · 거울에서 dy → −dy)
					const int r = is_goal(d) ? NREL : g_rel.of(d.x - f.x, dy);
					if (r >= 0)
						v[size_t(OFF_TILE + (q * NT + a) * NT + b)] = { int16_t(q * (NREL + 1) + r), int16_t(q), int16_t(a), int16_t(b) };
				}
		for (int a = 0; a < NT; a++) {
			for (int k = 0; k < 2; k++)
				v[size_t(OFF_SHOT + k * NT + a)] = { int16_t(ROW_SHOT + k), int16_t(6 + k), int16_t(a), int16_t(his) };
			v[size_t(OFF_STANCE_A + a)] = { int16_t(ROW_STANCE), 8, int16_t(a), int16_t(a) };
		}
		for (int p = OFF_PLACE; p < NA; p++)
			v[size_t(p)] = { int16_t(ROW_PLACE + p - OFF_PLACE), -1, 0, 0 };
		return v;
	}();
	return t;
}

// 옛 망(CFZB)의 수 번호 — 선수 번호 꼴 그대로 (고정 상대·사다리 단이 예전과 똑같이 두게)
namespace old {
constexpr int OFF_TILE = 0;
constexpr int OFF_SHOT = OFF_TILE + 3 * PER_TEAM * NREL;
constexpr int OFF_STANCE_A = OFF_SHOT + PER_TEAM;
constexpr int OFF_PLACE = OFF_STANCE_A + PER_TEAM;
constexpr int OFF_GKIN = OFF_PLACE + NPOS * NPL;
constexpr int OFF_S_TILE = OFF_GKIN + PER_TEAM;
constexpr int OFF_S_SHOT = OFF_S_TILE + 3 * PER_TEAM * NREL;
constexpr int OFF_S_GKIN = OFF_S_SHOT + PER_TEAM;
constexpr int NA = OFF_S_GKIN + PER_TEAM;   // 8561
constexpr int MAGIC = 0x425A4643, SPARSE = 13874, ACT_PLANE = (OFF_STAM - OFF_MARKED + OFF_UNPLACED) / NF;   // 빈 판 6장이 체력 칸 앞에 끼어 있었다
} // namespace old

static int action_index_old(const State &s, const Action &a) {
	const int team = s.turn_team;
	const int me = a.uid - PER_TEAM * team;   // 두는 팀 안 번호 (배치는 uid = 드래프트 슬롯)
	const bool mine = me >= 0 && me < PER_TEAM;
	switch (a.t) {
		case A_MOVE:
		case A_DRIBBLE:
		case A_PASS: {
			if (a.t == A_MOVE && is_goal_of(team, a.dest))
				return mine ? old::OFF_GKIN + me : -1;   // 자기 골대로 들어감
			if (!mine || !in_bounds(a.dest))
				return -1;
			const V2 ref = s.players[a.uid].pos;
			if (!in_bounds(ref))
				return -1;
			// 골대 안 선수: dy = 골대 가운데(GOAL_Y0 + 0.5) 기준 — 아래 칸들 1·2·… · 위 칸들 −1·−2·… (0 없음 · 위아래 거울에서 dy → −dy · 칸마다 다름)
			const int dy = is_goal(ref) ? (a.dest.y > GOAL_Y0 ? a.dest.y - GOAL_Y0 : a.dest.y - GOAL_Y0 - 1)
					: is_goal(a.dest) ? (ref.y <= GOAL_Y0 ? GOAL_Y0 : GOAL_Y0 + GOAL_N - 1) - ref.y   // 골대 = 차는 선수 쪽 골대 칸까지 (위아래 거울)
					: a.dest.y - ref.y;
			const int r = g_rel.of((a.dest.x - ref.x) * forward_dir(team), dy);
			if (r < 0)
				return -1;
			const int kind = a.t == A_MOVE ? 0 : a.t == A_DRIBBLE ? 1 : 2;
			return old::OFF_TILE + (kind * PER_TEAM + me) * NREL + r;
		}
		case A_SHOT:
			return mine ? old::OFF_SHOT + me : -1;
		case A_TACKLE:   // 제자리 태클
			return mine && a.dest == s.players[a.uid].pos ? old::OFF_STANCE_A + me : -1;
		case A_PLACE: {
			if (a.uid < 0 || a.uid > POOL_N || !in_bounds(a.dest))
				return -1;
			const int p = g_tiles.place[flip_tile(a.dest, team)];
			return p < 0 || net_slot(a.uid) >= NPOS ? -1 : old::OFF_PLACE + net_slot(a.uid) * NPL + p;
		}
		default:
			return -1;
	}
}

// ---------- 위아래 거울 표 ----------
static const Mirror g_mirror = [] {
	Mirror m;
	m.in.resize(SPARSE);
	m.act.resize(NA);
	m.plane.assign(SPARSE, -1);
	m.tile.assign(SPARSE, -1);
	m.glob.assign(SPARSE, -1);
	for (int i = 0; i < SPARSE; i++)
		m.in[i] = uint16_t(i);
	int fl[NF];   // 칸 입력 번호 f (= 뒤집은 판 칸 y·W + x) → 거울 f
	for (int t = 0; t < NT; t++)
		fl[t] = (H - 1 - t / W) * W + t % W;
	struct Blk {
		int off, n;
	};
	const Blk tile_blocks[] = { { OFF_PIECE, 2 * NPOS }, { OFF_STANCE, 8 }, { OFF_BALL, 2 }, { OFF_MARKED, 2 }, { OFF_PSTAT, 2 * NET_ST * PST_N }, { OFF_PLV, 2 }, { OFF_PBACK, 2 }, { OFF_TAI, 2 },
		{ OFF_ZONE, 2 }, { OFF_STAM, 8 }, { OFF_AUT, 2 }, { OFF_HREACH, 2 }, { OFF_HPASS, 2 }, { OFF_HSHOT, 2 }, { OFF_BLOCK, CAGE_HINT ? 10 : 0 },
		{ OFF_DCUT, 10 }, { OFF_STEAL, 2 }, { OFF_STAM3, 2 },
		{ OFF_STANCE5, 2 * MORE_N }, { OFF_STAM4, 2 * MORE_N }, { OFF_HALF, 2 * NET_SLOTS }, { OFF_JOB13, 2 }, { OFF_ACTED, 4 }, { OFF_WEAR, 2 * WEAR_N } };
	int pl = 0;
	for (const Blk &b : tile_blocks)
		for (int k = 0; k < b.n; k++, pl++)
			for (int f = 0; f < NF; f++) {
				const int i = b.off + k * NF + f;
				m.in[i] = uint16_t(b.off + k * NF + fl[f]);
				m.plane[i] = int16_t(pl);
				m.tile[i] = int16_t(f);
			}
	m.planes = pl;
	int g = 0;
	for (int i = OFF_UNPLACED; i < OFF_MARKED; i++)   // 안 놓인 선수 · 드래프트 남은 직업 = 칸 없음
		m.glob[i] = int16_t(g++);
	for (int i = OFF_GLOB2; i < MID_SPARSE; i++)
		m.glob[i] = int16_t(g++);
	for (int i = OFF_COMBO; i < G_SPARSE; i++)
		m.glob[i] = int16_t(g++);
	for (int i = OFF_UPL; i < H_SPARSE; i++)   // CFZH 안 놓인 선수 성장
		m.glob[i] = int16_t(g++);
	for (int i = OFF_USED; i < SPARSE; i++)   // CFZJ 쓴 행동 — 맨 뒤
		m.glob[i] = int16_t(g++);
	m.globs = g;
	for (int i = 0; i < SPARSE; i++)
		if (m.plane[i] < 0 && m.glob[i] < 0) {
			fprintf(stderr, "거울 표: 입력 %d 이 어느 묶음에도 없음\n", i);
			abort();
		}
	for (int a = 0; a < NA; a++)
		m.act[a] = uint16_t(a);
	auto mt = [&](int t) { return canon(V2{ t % W, H - 1 - t / W }, HOME); };   // 칸 거울 (골대 대표 칸은 그대로)
	for (int q = 0; q < 6; q++)
		for (int t = 0; t < NT; t++)
			for (int d = 0; d < NT; d++) {
				const int i = OFF_TILE + (q * NT + t) * NT + d;
				if (act_rows()[size_t(i)].row >= 0)
					m.act[size_t(i)] = uint16_t(OFF_TILE + (q * NT + mt(t)) * NT + mt(d));
			}
	for (int t = 0; t < NT; t++)
		if (mt(mt(t)) == t)
			for (const int off : { OFF_SHOT, OFF_SHOT + NT, OFF_STANCE_A })
				m.act[size_t(off + t)] = uint16_t(off + mt(t));
	int pm[NPL];
	for (int t = 0; t < NT; t++)
		if (g_tiles.place[t] >= 0)
			pm[g_tiles.place[t]] = g_tiles.place[(H - 1 - t / W) * W + t % W];
	for (int sl = 0; sl < NET_SLOTS; sl++)
		for (int p = 0; p < NPL; p++)
			m.act[OFF_PLACE + sl * NPL + p] = uint16_t(OFF_PLACE + sl * NPL + pm[p]);
	return m;
}();
const Mirror &mirror() { return g_mirror; }

bool mirror_exact(const State &s) {   // 골대 안 선수가 공을 다룸(쥠 · 킥오프 차례) = 대표 칸이 한쪽이라 거울 아님
	if (s.phase != PLAY)
		return true;
	if (s.ball_owner < 0 ? s.goalie(opponent(s.first_team)) >= 0   // 킥오프 팀 골대 칸 선수가 공을 다룰 수 있음 — 지금 차례든 힌트로 본 그 팀 차례든
						 : is_goal(s.players[s.ball_owner].pos))
		return false;
	return true;
}

struct Eval {
	float v = 0.0f;
	std::vector<float> logits;
};

bool Net::load(const char *path) {
	FILE *f = fopen(path, "rb");
	if (!f)
		return false;
	std::vector<unsigned char> buf;
	unsigned char tmp[65536];
	size_t k;
	while ((k = fread(tmp, 1, sizeof(tmp), f)) > 0)
		buf.insert(buf.end(), tmp, tmp + k);
	fclose(f);
	return load_mem(buf.data(), buf.size());
}

// 머리표 int 10칸: MAGIC · 판(1 = fp32) · SPARSE · DENSE · (안 씀) · h2 · NA · arch(1 = ResNet) · blocks · ch
bool Net::load_mem(const unsigned char *p, size_t n) {
	size_t at = 0;
	auto take = [&](void *dst, size_t bytes) {
		if (at + bytes > n)
			return false;
		std::memcpy(dst, p + at, bytes);
		at += bytes;
		return true;
	};
	auto takev = [&](std::vector<float> &v, size_t cnt) {
		v.resize(cnt);
		return take(v.data(), 4 * cnt);
	};
	ok = false;
	int head[10];
	// 옛 형식 CFZB (12-16 전 망 — 고정 상대·사다리 단·게임 card.bin)도 받는다: 빈 판 6장은 버리고 새 판 14장 무게 = 0 · 정책은 옛 수 번호 그대로 (legacy)
	if (!take(head, sizeof(head)))
		return false;
	constexpr bool OLD_FORMATS = false;   // CFZL (12×8·5대5): 옛 형식은 모두 칸 수·인원이 다르다 — 읽으면 틀린 칸에 무게가 앉는다 → 거절 (옮기기는 train.py --shrink)
	legacy = OLD_FORMATS && head[0] == old::MAGIC;
	const bool prev = OLD_FORMATS && head[0] == PREV_MAGIC;   // 앞 형식 CFZD: 새 입력·새 줄 = 무게 0 (두는 수 그대로)
	const bool mid = OLD_FORMATS && head[0] == MID_MAGIC;   // CFZF: 행동 수 판만 없음 = 무게 0
	const bool gfm = OLD_FORMATS && head[0] == G_MAGIC;   // CFZG: 안 놓인 선수 성장 칸만 없음 = 무게 0
	const bool hfm = OLD_FORMATS && head[0] == H_MAGIC;   // CFZH: 홀드 닳음 판만 없음 = 무게 0 (+ 옛 규칙 칸 고침 — 아래)
	const bool ifm = OLD_FORMATS && head[0] == I_MAGIC;   // CFZI: 쓴 행동 칸 넷만 없음 = 무게 0 (OFF_AUT 판 뜻 = 「공 없는 행동 뒤 공 행동이 남은 공 임자」 — 옛 「뺏고 한 번 더」와 같은 꼴이라 무게 그대로)
	const int na_f = legacy ? old::NA : prev ? PREV_ROWS : ROWS, na_old = OFF_PLACE + NPOS * NPL;
	if (head[0] != (legacy ? old::MAGIC : prev ? PREV_MAGIC : mid ? MID_MAGIC : gfm ? G_MAGIC : hfm ? H_MAGIC : ifm ? I_MAGIC : MAGIC) || head[2] != (legacy ? old::SPARSE : prev ? PREV_SPARSE : mid ? MID_SPARSE : gfm ? G_SPARSE : hfm ? H_SPARSE : ifm ? I_SPARSE : SPARSE) || head[1] != 1 || head[3] != DENSE || head[6] != (legacy ? old::NA : prev ? na_old : NA) ||
			head[5] <= 0 || head[5] > 1024 || head[7] != 1 || head[8] < 1 || head[8] > 16 || head[9] < 4 || head[9] > 128)
		return false;
	h2 = head[5];
	na = na_f;
	blocks = head[8];
	ch = head[9];
	const Mirror &m = mirror();
	const size_t C = size_t(ch), G0 = size_t(OFF_MARKED - OFF_UNPLACED), G = legacy || prev ? G0 : mid ? size_t(m.globs - 2 * COMBO_N - UPL_N - USED_N) : gfm ? size_t(m.globs - UPL_N - USED_N) : hfm || ifm ? size_t(m.globs - USED_N) : size_t(m.globs);
	bool good = takev(ws, (legacy ? old::SPARSE - G0 : prev ? PREV_SPARSE - G0 : (size_t(m.planes) - (mid ? 4 : 0) - (mid || gfm || hfm ? 2 * WEAR_N : 0)) * NF) / NF * 9 * C) && takev(wg, (G + DENSE) * C) && takev(bs, C);
	if (good)
		wg.insert(wg.begin() + long(G * C), (size_t(m.globs) - G) * C, 0.0f);   // 새 칸 없는 입력은 숫자 입력 앞
	if (legacy && good) {
		ws.erase(ws.begin() + size_t(old::ACT_PLANE) * 9 * C, ws.begin() + size_t(old::ACT_PLANE + PER_TEAM) * 9 * C);
		ws.resize(ws.size() - 42 * 9 * C);   // 맨 뒤 임무 판 42장은 버림 (12-27 임무 삭제)
	}
	ws.resize(size_t(m.planes) * 9 * C, 0.0f);
	if (good && (mid || gfm || hfm)) {   // 옛 규칙 형식 → 한 행동 규칙 (12-27): ① 묶임 판(OFF_AUT)은 이제 「한 번 더」 = 다른 뜻 → 0
		//   ② 막힌 면 수 판(선수마다 늘 하나 켜졌다 · 이제 늘 0)은 쓰임 비율(바퀴 180 기보 실측 0:43 · 1:29 · 2:17 · 3:7 · 4:3 %)로 평균 내 선수 판(직업·열셋째)에 더한 뒤 0 — 망이 보던 몫이 그대로 남게
		const size_t P = 9 * C;
		static const float FREQ[2][5] = { { 0.4309f, 0.2900f, 0.1715f, 0.0734f, 0.0342f }, { 0.4449f, 0.2917f, 0.1674f, 0.0671f, 0.0289f } };
		for (int rel = 0; rel < 2; rel++) {
			std::fill(ws.begin() + long(size_t(m.plane[OFF_AUT] + rel) * P), ws.begin() + long(size_t(m.plane[OFF_AUT] + rel + 1) * P), 0.0f);
			if (!CAGE_HINT)
				continue;
			std::vector<float> avg(P, 0.0f);
			for (int k = 0; k < 5; k++) {
				const size_t b = size_t(m.plane[OFF_BLOCK] + rel * 5 + k) * P;
				for (size_t i = 0; i < P; i++)
					avg[i] += FREQ[rel][k] * ws[b + i], ws[b + i] = 0.0f;
			}
			for (int j = 0; j <= NPOS; j++) {   // 직업 13 판 + 열셋째 직업 판
				const size_t b = size_t(j < NPOS ? m.plane[OFF_PIECE] + rel * NPOS + j : m.plane[OFF_JOB13] + rel) * P;
				for (size_t i = 0; i < P; i++)
					ws[b + i] += avg[i];
			}
		}
	}
	if (legacy || prev)   // 열셋째 직업 = 열두 직업의 평균으로 봄 (0 이면 없는 선수로 보인다)
		for (int rel = 0; rel < 2; rel++)
			for (size_t k = 0; k < 9 * C; k++) {
				float sum = 0.0f;
				for (int j = 0; j < NET_JOBS; j++)
					sum += ws[size_t(rel * NPOS + j) * 9 * C + k];
				ws[size_t(m.plane[OFF_JOB13] + rel) * 9 * C + k] = sum / float(NET_JOBS);
			}
	c1.resize(blocks), cb1.resize(blocks), q.resize(blocks), c2.resize(blocks), cb2.resize(blocks);
	for (int k = 0; k < blocks && good; k++)
		good = takev(c1[k], 9 * C * C) && takev(cb1[k], C) && takev(q[k], C * C) && takev(c2[k], 9 * C * C) && takev(cb2[k], C);
	good = good && takev(wh, C * RES_HEAD) && takev(bh, RES_HEAD) && takev(wf, (2 * C + RES_HEAD * NT) * size_t(h2)) && takev(bf, h2);
	good = good && takev(wv, h2) && take(&bv, 4) && at + 4 * (size_t(h2) + 1) <= n;
	at += 4 * (size_t(h2) + 1);   // 보조 머리 (학습 목표용)
	const int wn = legacy ? h2 : h2 + ch;   // 파일 = 줄마다 한 줄이 아니라 무게 종류마다 (옛·새 같음)
	good = good && takev(wp, size_t(wn) * na) && takev(bp, na);
	if (!legacy)
		good = good && takev(wm, size_t(KIND_N) * C * C) && takev(wd, size_t(KIND_N) * C);
	if (!good)
		return false;
	// 정책 머리를 **수마다 한 줄**(NA×h2)로 뒤집어 둔다 — 파일 그대로(h2×NA)면 수 하나를 셀 때 NA칸씩 건너뛰며 읽는다 (캐시 낭비)
	std::vector<float> t(wp.size());
	for (int k = 0; k < wn; k++)
		for (int a = 0; a < na; a++)
			t[size_t(a) * wn + k] = wp[size_t(k) * na + a];
	wp.swap(t);
	wy.clear(), by.clear();
	if (prev) {
		na = ROWS, wp.resize(size_t(ROWS) * wn, 0.0f), bp.resize(ROWS, 0.0f);
		for (int p = 0; p < NPL; p++)   // 열셋째 직업 배치 = 열두 직업의 평균
			for (int j = 0; j < NET_JOBS; j++) {
				const size_t to = size_t(PREV_ROWS + p), from = size_t(ROW_PLACE + j * NPL + p);
				for (int k = 0; k < wn; k++)
					wp[to * wn + k] += wp[from * wn + k] / float(NET_JOBS);
				bp[to] += bp[from] / float(NET_JOBS);
			}
	}
	else if (!legacy) {
		at += 4 * (size_t(h2) + 1);   // 점수 머리 (학습 목표용)
		if (!takev(wy, size_t(STYLE_N) * h2) || !takev(by, STYLE_N))
			return false;
	}
	ok = true;
	return true;
}

// 3×3 합성곱 (0 채움): out[t][co] = bias[co] + Σ_k Σ_ci in[t + d_k][ci] · w[k][ci][co] — 칸 · 채널 순 배열 (안쪽 고리 = 채널 연속 → NEON 벡터)
// 커널 k = ky·3 + kx · d = (kx − 1, ky − 1) = PyTorch conv2d(padding 1) 와 같은 뜻. CT = 채널 수를 틀 인자로 (고리를 펼친다) · 0 = 실행 값 Cr (최대 128)
#ifdef __AVX2__
constexpr int VB = 8;
#else
constexpr int VB = 4;
#endif
typedef float vf4 __attribute__((vector_size(16), aligned(4)));
static_assert(RES_HEAD == 4);
typedef float vf __attribute__((vector_size(VB * 4), aligned(4)));   // 벡터 한 줄 (NEON 4 · AVX2 8 칸)
template <int CT>
static void conv3_t(const float *in, const float *w, const float *bias, float *out, int Cr) {
#ifdef __clang__
#pragma clang fp contract(fast)   // 곱셈·덧셈 한 번에 (빌드 깃발 -ffp-contract=off 는 규칙 셈용 — 망만 켠다)
#endif
	const int C = CT ? CT : Cr;
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) {
			float *dst = out + size_t(y * W + x) * C;
			if constexpr (CT != 0) {   // 나가는 채널을 모두 레지스터에 두고 들어오는 채널마다 더한다
				constexpr int NV = CT / VB;
				constexpr int G = CT % 4 == 0 && NV <= 6 ? 4 : 2;   // 더하는 줄 갈래 — 곱셈·덧셈 대기 시간을 겹치게
				static_assert(CT % G == 0 && CT % VB == 0, "채널 수는 벡터·갈래로 나눠떨어져야");
				vf o[G][NV] = {};
				for (int ky = 0; ky < 3; ky++) {
					const int yy = y + ky - 1;
					if (yy < 0 || yy >= H)
						continue;
					for (int kx = 0; kx < 3; kx++) {
						const int xx = x + kx - 1;
						if (xx < 0 || xx >= W)
							continue;
						const float *iv = in + size_t(yy * W + xx) * CT;
						const float *wk = w + size_t(ky * 3 + kx) * CT * CT;
						for (int ci = 0; ci < CT; ci += G)
							for (int q = 0; q < G; q++) {
								const float v = iv[ci + q];
								const vf *row = reinterpret_cast<const vf *>(wk + size_t(ci + q) * CT);
								for (int k = 0; k < NV; k++)
									o[q][k] += v * row[k];
							}
					}
				}
				for (int k = 0; k < NV; k++) {
					vf t = *reinterpret_cast<const vf *>(bias + k * VB);
					for (int q = 0; q < G; q++)
						t += o[q][k];
					*reinterpret_cast<vf *>(dst + k * VB) = t;
				}
			} else {
				float o[128];
				for (int co = 0; co < C; co++)
					o[co] = bias[co];
				for (int ky = 0; ky < 3; ky++) {
					const int yy = y + ky - 1;
					if (yy < 0 || yy >= H)
						continue;
					for (int kx = 0; kx < 3; kx++) {
						const int xx = x + kx - 1;
						if (xx < 0 || xx >= W)
							continue;
						const float *iv = in + size_t(yy * W + xx) * C;
						const float *wk = w + size_t(ky * 3 + kx) * C * C;
						for (int ci = 0; ci < C; ci++)
							for (int co = 0; co < C; co++)
								o[co] += iv[ci] * wk[size_t(ci) * C + co];
					}
				}
				std::memcpy(dst, o, sizeof(float) * C);
			}
		}
}

template <int CT>
static void conv3(const float *in, const float *w, const float *bias, float *out, int Cr) {
	const int C = CT ? CT : Cr;
#ifdef CF_ACCEL   // 맥 학습 빌드만 (loopf.py): 애플 행렬 장치 — 곁 9칸을 한 줄로 펴서 행렬 곱 한 번 (12개 동시에 돌려도 위 커널의 절반 시간)
	static thread_local std::vector<float> col;
	if (col.size() != size_t(NT) * 9 * C)   // 판 밖 칸은 늘 0 · 판 안 칸은 매번 덮어쓴다 — 크기가 바뀔 때만 새로 0
		col.assign(size_t(NT) * 9 * C, 0.0f);
	for (int y = 0; y < H; y++)
		for (int ky = y == 0; ky < 3 - (y == H - 1); ky++)
			for (int x = 0; x < W; x++) {   // 곁 세 칸은 붙어 있다 — 한 번에 (줄 끝은 두 칸)
				const int a = x == 0, n = 3 - a - (x == W - 1);
				const float *src = in + size_t((y + ky - 1) * W + x + a - 1) * C;
				float *dst = &col[(size_t(y * W + x) * 9 + ky * 3 + a) * C];
				if (CT && n == 3)   // 크기가 정해진 복사 = 함수 부름 없이
					for (int k = 0; k < 3 * CT / 4; k++)
						reinterpret_cast<vf4 *>(dst)[k] = reinterpret_cast<const vf4 *>(src)[k];
				else
					std::memcpy(dst, src, sizeof(float) * n * C);
			}
	for (int t = 0; t < NT; t++)
		std::memcpy(out + size_t(t) * C, bias, sizeof(float) * C);
	cblas_sgemm(CblasRowMajor, CblasNoTrans, CblasNoTrans, NT, C, 9 * C, 1.0f, col.data(), 9 * C, w, C, 1.0f, out, C);
	return;
#endif
	conv3_t<CT>(in, w, bias, out, C);
}

// 두 줄 곱해 더하기 (여덟 갈래 — 컴파일러는 더하는 순서를 못 바꿔 저절로는 안 나눈다)
static float dot(const float *a, const float *b, int n) {
	float o[8] = {};
	int k = 0;
	for (; k + 8 <= n; k += 8)
		for (int j = 0; j < 8; j++)
			o[j] += a[k + j] * b[k + j];
	float r = 0.0f;
	for (; k < n; k++)
		r += a[k] * b[k];
	for (float x : o)
		r += x;
	return r;
}

template <int CT>   // CT = 채널 수 (안쪽 고리를 펼친다) · 0 = 실행 값
static void forward_t(const Net &net, const NetInput &in, std::vector<float> &b, std::vector<float> *tf) {
	const Mirror &m = mirror();
	const int C = CT ? CT : net.ch;
	static thread_local std::vector<float> x, u, t1, t2;
	x.resize(size_t(NT) * C), u.resize(size_t(NT) * C), t1.resize(size_t(NT) * C), t2.resize(size_t(NT) * C);
	// 줄기: 칸 없는 입력(+ 숫자) → 채널 덤 · 칸 입력 → 3×3 (켜진 칸 하나가 곁 9칸에 더한다)
	static thread_local std::vector<float> g, mean, gb;
	g.assign(net.bs.begin(), net.bs.end());
	for (int i = 0; i < in.n; i++) {
		const int gi = m.glob[in.idx[i]];
		if (gi >= 0) {
			const float *row = &net.wg[size_t(gi) * C];
			for (int c = 0; c < C; c++)
				g[c] += row[c];
		}
	}
	for (int k = 0; k < DENSE; k++) {
		const float v = in.dense[k];
		if (v == 0.0f)
			continue;
		const float *row = &net.wg[size_t(m.globs + k) * C];
		for (int c = 0; c < C; c++)
			g[c] += v * row[c];
	}
	for (int t = 0; t < NT; t++)
		std::memcpy(&x[size_t(t) * C], g.data(), sizeof(float) * C);
	for (int i = 0; i < in.n; i++) {
		const int pl = m.plane[in.idx[i]];
		if (pl < 0)
			continue;
		const int t0 = m.tile[in.idx[i]], x0 = t0 % W, y0 = t0 / W;
		for (int ky = 0; ky < 3; ky++)
			for (int kx = 0; kx < 3; kx++) {   // out(y, x) += w[ky][kx] · in(y + ky − 1, x + kx − 1) → 켜진 (y0, x0) 는 (y0 − ky + 1, x0 − kx + 1) 에
				const int yy = y0 - ky + 1, xx = x0 - kx + 1;
				if (yy < 0 || yy >= H || xx < 0 || xx >= W)
					continue;
				const float *row = &net.ws[(size_t(pl) * 9 + ky * 3 + kx) * C];
				float *o = &x[size_t(yy * W + xx) * C];
				for (int c = 0; c < C; c++)
					o[c] += row[c];
			}
	}
	for (int k = 0; k < net.blocks; k++) {
		for (size_t i = 0; i < x.size(); i++)
			u[i] = std::max(0.0f, x[i]);
		conv3<CT>(u.data(), net.c1[k].data(), net.cb1[k].data(), t1.data(), C);
		mean.assign(C, 0.0f);
		for (int t = 0; t < NT; t++) {
			float *a = &t1[size_t(t) * C];
			for (int c = 0; c < C; c++)
				mean[c] += a[c] = std::max(0.0f, a[c]);
		}
		gb.assign(C, 0.0f);   // 전역 평균 덤 (KataGo global pooling)
		for (int ci = 0; ci < C; ci++) {
			const float v = mean[ci] / float(NT);
			const float *row = &net.q[k][size_t(ci) * C];
			for (int co = 0; co < C; co++)
				gb[co] += v * row[co];
		}
		for (int t = 0; t < NT; t++)
			for (int c = 0; c < C; c++)
				t1[size_t(t) * C + c] += gb[c];
		conv3<CT>(t1.data(), net.c2[k].data(), net.cb2[k].data(), t2.data(), C);
		for (size_t i = 0; i < x.size(); i++)
			x[i] += t2[i];
	}
	// 머리: relu → 평균·최대 (2C) + 1×1 칸 머리 4장 (RES_HEAD·NT, 판 순서 = 채널마다 칸 NT)
	const int F = 2 * C + RES_HEAD * NT;
	static thread_local std::vector<float> f;
	f.assign(F, 0.0f);
	for (int t = 0; t < NT; t++)
		for (int c = 0; c < C; c++) {
			const float v = std::max(0.0f, x[size_t(t) * C + c]);
			f[c] += v / float(NT);
			f[C + c] = std::max(f[C + c], v);
			u[size_t(t) * C + c] = v;
		}
	constexpr int TB = NT % 8 == 0 ? 8 : NT % 4 == 0 ? 4 : 1;   // 12-27: 10×6 = 60칸은 4 (8 이면 판 밖을 읽고 다음 머리 칸을 덮었다) · 칸 여덟을 겹쳐 셈 — 한 칸씩이면 더하기가 앞 더하기를 기다린다 (칸마다 더하는 순서는 그대로라 값이 같다)
	static_assert(NT % TB == 0);
	for (int t = 0; t < NT; t += TB) {
		vf4 o[TB];
		for (int j = 0; j < TB; j++)
			o[j] = *reinterpret_cast<const vf4 *>(net.bh.data());
		for (int c = 0; c < C; c++) {
			const vf4 w = *reinterpret_cast<const vf4 *>(&net.wh[size_t(c) * RES_HEAD]);
			for (int j = 0; j < TB; j++)
				o[j] += u[size_t(t + j) * C + c] * w;
		}
		for (int j = 0; j < TB; j++)
			for (int h = 0; h < RES_HEAD; h++)
				f[2 * C + h * NT + t + j] = std::max(0.0f, o[j][h]);
	}
	if (tf) {
		*tf = u;
		for (const int x0 : { 0, W - 1 })   // 골대 두 칸 = 한 자리 (평균 — 위아래 거울 그대로)
			for (int c = 0; c < C; c++) {
				float &p = (*tf)[size_t(GOAL_Y0 * W + x0) * C + c], &q = (*tf)[size_t((GOAL_Y0 + 1) * W + x0) * C + c];
				p = q = 0.5f * (p + q);
			}
	}
	const int h2 = net.h2;
	b.assign(net.bf.begin(), net.bf.end());
	static thread_local std::vector<int> on;   // 켜진 줄만 (relu 뒤라 0 이 많다)
	on.clear();
	for (int j = 0; j < F; j++)
		if (f[j] != 0.0f)
			on.push_back(j);
	constexpr int KB = 64;   // 나가는 칸 64개씩 레지스터에 두고 모든 줄을 더한다 (더하는 순서는 그대로)
	int k0 = 0;
	for (; k0 + KB <= h2; k0 += KB) {
		vf4 o[KB / 4];
		std::memcpy(o, &b[k0], sizeof(o));
		for (const int j : on) {
			const float v = f[j];
			const vf4 *row = reinterpret_cast<const vf4 *>(&net.wf[size_t(j) * h2 + k0]);
			for (int k = 0; k < KB / 4; k++)
				o[k] += v * row[k];
		}
		std::memcpy(&b[k0], o, sizeof(o));
	}
	for (const int j : on)
		for (int k = k0; k < h2; k++)
			b[k] += f[j] * net.wf[size_t(j) * h2 + k];
	for (int k = 0; k < h2; k++)
		b[k] = std::min(std::max(b[k], 0.0f), 1.0f);
}
static void forward(const Net &net, const NetInput &in, std::vector<float> &b, std::vector<float> *tf = nullptr) {   // tf = 칸마다 끝 특징 [NT·ch] (정책 짝)
	g_work += NET_WORK;   // 한 수 한도(MoveClock)는 일 양으로 잰다 — 망 계산도 센다 (12-25: 수 놓기만 세면 망을 많이 쓰는 수가 한도의 2배까지 걸렸다)
	net.ch == 24 ? forward_t<24>(net, in, b, tf) : forward_t<0>(net, in, b, tf);   // 24 = 지금 망 (train.py --ch)
}

// 정책 점수 = 줄 무게 · (몸통 b, 선 칸 특징) + 선 칸 특징 × 도착 칸 특징 (종류마다) + 도착 칸 특징
struct Scorer {
	const Net &net;
	const std::vector<float> &b, &tf;
	std::vector<float> &a;       // [(종류·NT + 선 칸)·ch] 도착 칸에 곱할 줄 (처음 쓸 때 셈 — 자리는 다시 쓴다)
	bool have[KIND_N * NT] = {};
	static std::vector<float> &room() {
		static thread_local std::vector<float> v;
		return v;
	}
	Scorer(const Net &n, const std::vector<float> &b_, const std::vector<float> &tf_) : net(n), b(b_), tf(tf_), a(room()) { a.resize(size_t(KIND_N * NT) * n.ch); }
	float of(int i) {
		const ActRow &r = act_rows()[size_t(i)];
		const int C = net.ch, H2 = net.h2;
		if (r.row < 0)
			return 0.0f;
		const float *w = &net.wp[size_t(r.row) * (H2 + C)];
		float v = net.bp[r.row] + dot(b.data(), w, H2);
		if (r.kind < 0)
			return v;
		const float *us = &tf[size_t(r.src) * C];
		const size_t k = size_t(r.kind) * NT + r.src;
		float *q = &a[k * C];
		if (!have[k]) {
			have[k] = 1;
			std::memcpy(q, &net.wd[size_t(r.kind) * C], sizeof(float) * C);
			for (int c = 0; c < C; c++) {
				const float *m = &net.wm[(size_t(r.kind) * C + c) * C];
				for (int d = 0; d < C; d++)
					q[d] += us[c] * m[d];
			}
		}
		return v + dot(us, w + H2, C) + dot(q, &tf[size_t(r.dst) * C], C);
	}
};

static float value_of(const Net &net, const std::vector<float> &b) {
	float v = net.bv;
	for (int k = 0; k < net.h2; k++)
		v += b[k] * net.wv[k];
	return std::tanh(v);
}

float net_eval(const Net &net, const NetInput &in, const int *ai, int n, float *logits, float *style) {
	static thread_local std::vector<float> b, tf;
	forward(net, in, b, &tf);
	Scorer sc(net, b, tf);
	for (int i = 0; i < n; i++)
		logits[i] = net.legacy || ai[i] < 0 || ai[i] >= NA ? 0.0f : sc.of(ai[i]);
	if (style)
		for (int i = 0; i < STYLE_N; i++)
			style[i] = net.wy.empty() ? 0.0f : net.by[i] + dot(b.data(), &net.wy[size_t(i) * net.h2], net.h2);
	return value_of(net, b);
}

double (*g_eval)(const State &s, int team) = nullptr;
static void evaluate(const Net &net, const State &s, const std::vector<Action> &acts, Eval &out) {
	out.logits.assign(acts.size(), 0.0f);
	if (!net.loaded()) {
		out.v = g_eval ? float(g_eval(s, s.turn_team)) : float(std::tanh(heuristic(s, s.turn_team) / 2.0));
		return;
	}
	NetInput in;
	net_input(s, s.turn_team, in, &acts);
	static thread_local std::vector<float> b, tf;
	forward(net, in, b, &tf);
	out.v = value_of(net, b);
	if (net.legacy) {
		for (size_t i = 0; i < acts.size(); i++) {
			const int ai = action_index_old(s, acts[i]);
			if (ai >= 0)
				out.logits[i] = net.bp[ai] + dot(b.data(), &net.wp[size_t(ai) * net.h2], net.h2);
		}
		return;
	}
	Scorer sc(net, b, tf);
	for (size_t i = 0; i < acts.size(); i++) {
		const int ai = action_index(s, acts[i]);
		if (ai >= 0)
			out.logits[i] = sc.of(ai);
	}
}

int g_team_tac[2] = { -1, -1 };
float (*g_tac_score)(const State &s, const Action &a, const Style &st) = nullptr;
float (*g_tac_form)(const State &tmpl, int team, const V2 tiles[PER_TEAM], const Style &st) = nullptr;

// ---------- 탐색 ----------
namespace {

struct Rng {
	unsigned long long s;
	explicit Rng(unsigned long long seed) : s(seed ? seed : 0x9E3779B97F4A7C15ull) {}
	unsigned long long next() { return xs(s); }
	double unit() { return double(next() >> 11) * (1.0 / 9007199254740992.0); }
	double gumbel() { return -std::log(-std::log(std::max(unit(), 1e-12))); }
	double normal() {   // Box–Muller
		double u1 = std::max(unit(), 1e-12), u2 = unit();
		return std::sqrt(-2.0 * std::log(u1)) * std::cos(6.283185307179586 * u2);
	}
	double gamma(double alpha) {   // Marsaglia–Tsang (α<1은 α+1로 뽑아 U^(1/α) 보정)
		if (alpha < 1.0)
			return gamma(alpha + 1.0) * std::pow(std::max(unit(), 1e-12), 1.0 / alpha);
		double d = alpha - 1.0 / 3.0, c = 1.0 / std::sqrt(9.0 * d);
		for (;;) {
			double x = normal(), v = 1.0 + c * x;
			if (v <= 0.0)
				continue;
			v = v * v * v;
			double u = unit();
			if (u < 1.0 - 0.0331 * x * x * x * x || std::log(std::max(u, 1e-12)) < 0.5 * x * x + d * (1.0 - v + std::log(v)))
				return d * v;
		}
	}
};

// 제자리 softmax · mx = 최댓값 · sum = exp 합 (놀람 계산이 쓴다)
void softmax(std::vector<double> &v, double &mx, double &sum) {
	mx = -1e30, sum = 0.0;
	for (double x : v)
		mx = std::max(mx, x);
	for (double &x : v)
		sum += x = std::exp(x - mx);
	for (double &x : v)
		x /= sum;
}
void softmax(std::vector<double> &v) {
	double mx, sum;
	softmax(v, mx, sum);
}

struct Node {
	State s;
	int mover = -1;            // 이 마디에서 두는 팀 (끝난 판이면 부모의 팀)
	bool terminal = false;
	float v = 0.0f;            // 망 가치 (mover 관점) · 끝난 판이면 결과
	std::vector<Action> acts;
	std::vector<float> logits;
	std::vector<int> child;    // 마디 번호 (−1 = 아직)
	std::vector<int> n;        // 자식 방문 수
	std::vector<double> w;     // 자식 가치 합 (이 마디 mover 관점)
	int N = 0;                 // 자식 방문 합
};

struct Tree {
	const Net &net;
	const Params &p;
	std::vector<Node> nodes;
	explicit Tree(const Net &n_, const Params &p_) : net(n_), p(p_) {}

	// 합법 수가 없는 국면은 턴을 넘긴 국면으로 바꾼다 (하네스·UI가 end_turn을 부르는 것과 같다)
	int make(State s, int parent_mover) {
		Node nd;
		for (int guard = 0; guard < 8 && s.phase != GAME_OVER; guard++) {
			enumerate_actions(s, nd.acts);
			if (!nd.acts.empty())
				break;
			end_turn(s);
		}
		nd.s = s;
		if (s.phase == GAME_OVER || nd.acts.empty()) {
			nd.terminal = true;
			nd.mover = parent_mover < 0 ? s.turn_team : parent_mover;
			nd.v = s.winner == -1 ? 0.0f : (s.winner == nd.mover ? 1.0f : -1.0f);   // 비김 = 0
		} else {
			nd.mover = s.turn_team;
			Eval e;
			evaluate(net, s, nd.acts, e);
			nd.v = e.v;   // s.turn_team(= mover) 관점
			nd.logits = std::move(e.logits);
			nd.child.assign(nd.acts.size(), -1);
			nd.n.assign(nd.acts.size(), 0);
			nd.w.assign(nd.acts.size(), 0.0);
		}
		nodes.push_back(std::move(nd));
		return int(nodes.size()) - 1;
	}

	// σ(q) = (c_visit + 최대 방문 수)·c_scale·q — 앞의 배율은 마디마다 한 번만 센다 (수마다 다시 세면 k²)
	double sigma_scale(const Node &nd) const {
		int maxn = 0;
		for (int x : nd.n)
			maxn = std::max(maxn, x);
		return (p.c_visit + maxn) * p.c_scale;
	}

	// 완성된 Q (Gumbel 논문 식): 방문한 수는 평균값, 안 한 수는 v_mix
	void completed_q(const Node &nd, std::vector<double> &q) const {
		const std::vector<double> &w = nd.w;
		const double v = nd.v;
		const size_t k = nd.acts.size();
		std::vector<double> pi(nd.logits.begin(), nd.logits.end());
		softmax(pi);
		double vis_pi = 0.0, vis_piq = 0.0;
		for (size_t i = 0; i < k; i++) {
			if (nd.n[i] > 0) {
				vis_pi += pi[i];
				vis_piq += pi[i] * (w[i] / nd.n[i]);
			}
		}
		double vmix = v;
		if (nd.N > 0 && vis_pi > 0.0)
			vmix = (v + nd.N * (vis_piq / vis_pi)) / (1.0 + nd.N);
		q.resize(k);
		for (size_t i = 0; i < k; i++)
			q[i] = nd.n[i] > 0 ? w[i] / nd.n[i] : vmix;
	}

	// 개선된 정책 π' = softmax(logits + σ(완성된 Q))
	void improved_policy(const Node &nd, std::vector<double> &pi) const {
		std::vector<double> q;
		completed_q(nd, q);
		const size_t k = nd.acts.size();
		pi.resize(k);
		const double sc = sigma_scale(nd);
		for (size_t i = 0; i < k; i++)
			pi[i] = double(nd.logits[i]) + sc * q[i];
		softmax(pi);
	}

	// 뿌리 아래: 결정론 선택 argmax(π'(a) − n(a)/(1+N))
	int pick_child(const Node &nd) const {
		std::vector<double> pi;
		improved_policy(nd, pi);
		int best = 0;
		double bs = -1e30;
		for (size_t i = 0; i < nd.acts.size(); i++) {
			double sc = pi[i] - double(nd.n[i]) / (1.0 + nd.N);
			if (sc > bs) {
				bs = sc;
				best = int(i);
			}
		}
		return best;
	}

	// 뿌리의 수 a를 한 번 더 파고 내려간다. 돌려주는 값 = 뿌리 mover 관점
	double simulate(int root, int a) {
		std::vector<std::pair<int, int>> path;   // (마디, 자식 번호)
		int cur = root;
		int ai = a;
		double leaf = 0.0;
		int leaf_mover = -1;
		for (;;) {
			Node &nd = nodes[cur];
			path.push_back({ cur, ai });
			if (nd.child[ai] == -1) {
				State c = nd.s;
				apply_action(c, nd.acts[ai]);
				int ci = make(c, nd.mover);
				nodes[cur].child[ai] = ci;
				leaf = nodes[ci].v;
				leaf_mover = nodes[ci].mover;
				break;
			}
			cur = nd.child[ai];
			Node &cn = nodes[cur];
			if (cn.terminal) {
				leaf = cn.v;
				leaf_mover = cn.mover;
				break;
			}
			ai = pick_child(cn);
		}
		for (auto it = path.rbegin(); it != path.rend(); ++it) {
			Node &nd = nodes[it->first];
			const double val = nd.mover == leaf_mover ? leaf : -leaf;
			nd.n[it->second] += 1;
			nd.w[it->second] += val;
			nd.N += 1;
		}
		Node &r = nodes[root];
		return r.mover == leaf_mover ? leaf : -leaf;
	}
};

} // namespace

static thread_local bool g_clock_on = false;
static thread_local unsigned long long g_clock_end = 0;   // 이 수의 일 한도 (g_work = 수 놓기 횟수)
static thread_local std::chrono::steady_clock::time_point g_clock_t0;   // 벽시계 상한 WALL_MS (느린 컴퓨터)
static thread_local double g_clock_wall = 0.0;
bool g_wall_on = true;
MoveClock::MoveClock(double ms) {
	g_clock_on = true;
	g_clock_end = g_work + (unsigned long long)(ms * WORK_PER_MS);
	g_clock_t0 = std::chrono::steady_clock::now();
	g_clock_wall = g_wall_on ? WALL_MS * ms / MOVE_MS : 1e18;   // 한도를 줄인 수(시험 등)도 같은 비율 · 측정 도구는 끔(일 양만 = 부하와 무관)
}
MoveClock::~MoveClock() { g_clock_on = false; }
bool MoveClock::on() { return g_clock_on; }
bool MoveClock::late(double keep_ms) {
	if (!g_clock_on)
		return false;
	if (double(g_clock_end) - double(g_work) <= keep_ms * WORK_PER_MS)
		return true;
	const double wall = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - g_clock_t0).count();
	return wall + keep_ms * (g_clock_wall / MOVE_MS) >= g_clock_wall;   // 남길 몫도 벽시계 비율로
}

// 두는 팀이 이 판에서 바로 넣는 슛이 있나 
static bool shot_scores_now(const State &s) {
	const int t = s.turn_team;
	if (s.phase != PLAY || s.ball_owner < 0 || s.players[s.ball_owner].team != t)
		return false;
	std::vector<Action> v;
	enumerate_actions(s, v);
	for (const Action &a : v) {
		State u = s;
		if (a.t == A_SHOT && apply_action(u, a) && u.goals[t] > s.goals[t])
			return true;
	}
	return false;
}
bool goal_path(const State &s, const Action &a) {
	if (s.phase != PLAY || a.t == A_END)
		return false;
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	g_events = nullptr, g_path = nullptr;
	const int t = s.turn_team;
	State u = s;
	const bool ok = apply_action(u, a);
	const bool r = ok && (u.goals[t] > s.goals[t] || (u.phase == PLAY && u.turn_team == t && u.turn_count == s.turn_count && shot_scores_now(u)));
	g_events = ev, g_path = gp;
	return r;
}

// 지금 바로 골이 되는 슛 (acts 가운데 · 없으면 −1)
static int shot_goal(const State &s, const std::vector<Action> &acts) {
	for (size_t i = 0; i < acts.size(); i++)
		if (acts[i].t == A_SHOT && goal_path(s, acts[i]))
			return int(i);
	return -1;
}
// 이번 차례에 골이 나는 첫 수 — 바로 넣는 슛이 먼저, 없으면 한 수 뒤 슛
int goal_this_turn(const State &s, const std::vector<Action> &acts) {
	const int now = shot_goal(s, acts);
	if (now >= 0)
		return now;
	for (size_t i = 0; i < acts.size(); i++)
		if (goal_path(s, acts[i]))
			return int(i);
	return -1;
}
bool can_goal(const State &s) {
	std::vector<Action> v;
	enumerate_actions(s, v);
	return goal_this_turn(s, v) >= 0;
}
bool lets_goal(const State &s, const Action &a) {
	const int t = s.turn_team;
	State u = s;
	if (!apply_action(u, a) || u.phase != PLAY || u.goals[t] > s.goals[t])
		return false;
	if (u.turn_team != t)
		return can_goal(u);
	std::vector<Action> v;   // 행동이 하나 남음 — 막는 이어 두기가 하나라도 있으면 괜찮음
	enumerate_actions(u, v);
	for (const Action &b : v) {
		State w = u;
		if (!apply_action(w, b) || (w.phase == PLAY && w.turn_team == t && w.turn_count == u.turn_count))
			continue;   // 차례가 안 끝나는 수
		if (w.phase != PLAY || w.goals[t] > u.goals[t] || !can_goal(w))
			return false;
	}
	State w = u;
	end_turn(w);
	return w.phase == PLAY && can_goal(w);
}
bool must_first(const State &s, const Net *net, const Style &st, Action &a, uint32_t uid_mask) {
	if (s.phase != PLAY)
		return false;
	std::vector<Action> all, v;
	enumerate_actions(s, all);
	for (const Action &x : all)
		if (!uid_mask || (uid_mask >> x.uid & 1u))
			v.push_back(x);
	const int now = shot_goal(s, v);   // 바로 넣는 슛이 있으면 그 슛 — 공 없는 행동을 먼저 하지 않는다 (01-01 대표님)
	if (now >= 0) {
		const bool same = a.t == A_SHOT && a.uid == v[size_t(now)].uid;
		a = v[size_t(now)];
		return !same;
	}
	if (goal_path(s, a))
		return false;
	const int g = goal_this_turn(s, v);
	if (g >= 0) {
		a = v[size_t(g)];
		return true;
	}
	if (!lets_goal(s, a))
		return false;
	std::vector<std::pair<float, int>> o;   // 값 + 세기 × 전술 점수 순
	for (size_t i = 0; i < v.size(); i++) {
		State u = s;
		if (apply_action(u, v[i]))
			o.push_back({ (net ? state_value(u, s.turn_team, net) : 0.0f) + (g_tac_score && st.tac >= 0 ? float(st.weight() * g_tac_score(s, v[i], st)) : 0.0f), int(i) });
	}
	std::stable_sort(o.begin(), o.end(), [](const std::pair<float, int> &x, const std::pair<float, int> &y) { return x.first > y.first; });
	for (const auto &x : o)
		if (!lets_goal(s, v[size_t(x.second)])) {
			a = v[size_t(x.second)];
			return true;
		}
	return false;   // 다 먹히는 판 = 고른 수 그대로
}

Result search(const State &s0, const Net &net, const Params &p) {
	Result res;
	const unsigned long long w0 = g_work;
	const auto spent = [&] { return double(g_work - w0) / WORK_PER_MS; };   // 「ms」 = 일 횟수 ÷ WORK_PER_MS (벽시계 아님 — 같은 판이면 늘 같은 수)
	double step = 0.0;   // 한 번 더 보는 데 걸린 가장 긴 시간 — 남은 시간이 이보다 짧으면 시작하지 않는다
	const auto late = [&] { return (p.max_ms > 0.0 && spent() + step > p.max_ms) || MoveClock::late(AFTER_MS + step); };
	Tree tree(net, p);
	tree.nodes.reserve(size_t(p.sims) * 2 + 1032);
	const int root = tree.make(s0, -1);
	Node &r0 = tree.nodes[root];
	if (r0.s.turn_team != s0.turn_team || r0.s.turn_count != s0.turn_count || r0.s.phase != s0.phase) {
		res.root_v = r0.v;   // 지금 차례에 둘 수가 없다 — make 가 차례를 넘긴 국면의 수(상대 수)를 돌려주면 부른 쪽 판에선 거절돼 끝없이 돈다
		return res;          // found = false → 부른 쪽이 end_turn
	}
	res.acts = r0.acts;
	if (r0.terminal || r0.acts.empty()) {
		res.root_v = r0.v;
		return res;
	}
	const size_t k = r0.acts.size();
	std::vector<Event> *ev0 = g_events;
	const std::vector<V2> *gp0 = g_path;
	g_events = nullptr, g_path = nullptr;
	for (size_t i = 0; i < k; i++) {   // 두면 바로 이기는 수(2골째 · 골든골) = 셈으로 확실 — 탐색 없이 고른다 (12-27)
		if (!p.may(r0.acts[i].uid))
			continue;
		State c = s0;
		if (apply_action(c, r0.acts[i]) && c.phase == GAME_OVER && c.winner == s0.turn_team) {
			res.found = true, res.action = r0.acts[i], res.root_v = 1.0f;
			res.policy.assign(k, 0.0f), res.policy[i] = 1.0f;
			g_events = ev0, g_path = gp0;
			return res;
		}
	}
	g_events = ev0, g_path = gp0;
	const auto look = [&](int a) {
		if (p.max_ms <= 0.0) {
			tree.simulate(root, a);
			return;
		}
		const double at = spent();
		tree.simulate(root, a);
		step = std::max(step, spent() - at);
	};
	Rng rng(p.seed);
	std::vector<double> g(k, 0.0);
	if (p.gumbel)
		for (size_t i = 0; i < k; i++)
			g[i] = rng.gumbel();
	if (p.dirichlet_eps > 0.0 && k > 1) {   // 디리클레 뿌리 잡음 — 후보 고르기 점수(g)에만 섞는다 (학습 목표 π'는 r.logits 그대로)
		std::vector<double> pr(r0.logits.begin(), r0.logits.end()), dir(k);
		softmax(pr);
		double dsum = 0.0;
		for (size_t i = 0; i < k; i++)
			dsum += dir[i] = rng.gamma(p.dirichlet_alpha);
		for (size_t i = 0; i < k; i++) {
			dir[i] /= std::max(dsum, 1e-12);
			double mixed = (1.0 - p.dirichlet_eps) * pr[i] + p.dirichlet_eps * dir[i];
			g[i] += std::log(std::max(mixed, 1e-12)) - std::log(std::max(pr[i], 1e-12));
		}
	}
	// 뿌리 후보: logit + g 상위 m개 → 순차 반감
	std::vector<int> cand;
	for (size_t i = 0; i < k; i++)
		if (p.may(r0.acts[i].uid))
			cand.push_back(int(i));
	if (cand.empty()) {
		res.root_v = r0.v;
		return res;
	}
	int sims = p.sims;
	if (p.root_all) {
		if (p.max_ms > 0.0)   // 느린 컴퓨터는 다 못 본다 — 망이 좋게 본 수부터, 한도의 절반까지
			std::stable_sort(cand.begin(), cand.end(), [&](int a, int b) { return r0.logits[a] > r0.logits[b]; });
		const double s0_ms = spent();
		int looked = 0;
		for (int a : cand) {
			if (looked > 0 && p.max_ms > 0.0 && (spent() > p.max_ms * 0.5 || late()))
				break;
			look(a);
			looked++;
		}
		if (p.max_ms > 0.0)   // 남은 시간에 돌 수 있는 횟수로 예산을 줄인다 — 후보 반씩 줄이기가 끝까지 간다
			sims = std::max(1, std::min(p.sims, int((p.max_ms - spent()) / std::max(1e-3, (spent() - s0_ms) / looked))));
		Node &r = tree.nodes[root];
		std::vector<double> cq;
		tree.completed_q(r, cq);
		const double sc = tree.sigma_scale(r);
		std::vector<double> key(k);
		for (size_t i = 0; i < k; i++)
			key[i] = g[i] + r.logits[i] + sc * cq[i];
		std::sort(cand.begin(), cand.end(), [&](int a, int b) { return key[a] > key[b]; });
	} else
		std::sort(cand.begin(), cand.end(), [&](int a, int b) { return g[a] + r0.logits[a] > g[b] + r0.logits[b]; });
	int m = std::min<int>(p.top_m, int(cand.size()));
	cand.resize(m);
	std::vector<float> ts;   // 전술 대본 점수 — 높은 수 넷은 꼭 탐색한다
	const bool tac = g_tac_score && p.style.tac >= 0 && r0.mover == p.style_team;
	if (tac) {
		ts.resize(k);
		for (size_t i = 0; i < k; i++)
			ts[i] = g_tac_score(s0, r0.acts[i], p.style);
		std::vector<int> ord(k);
		for (size_t i = 0; i < k; i++)
			ord[i] = int(i);
		std::sort(ord.begin(), ord.end(), [&](int a, int b) { return ts[a] > ts[b]; });
		for (int j = 0, add = 0; j < int(k) && add < 4; j++)
			if (p.may(r0.acts[ord[j]].uid) && std::find(cand.begin(), cand.end(), ord[j]) == cand.end()) {
				cand.push_back(ord[j]);
				add++;
			}
		m = int(cand.size());
	}
	const std::vector<int> cand0 = cand;
	int nmin = 1;   // 모든 후보가 첫 돌림에서 받은 방문 수 — 전술 고르기는 이만큼 본 수면 됨 (탐색 수가 늘어도 전술 수가 후보에서 안 빠진다)
	if (m > 1) {
		int phases = 0;
		for (int x = m; x > 1; x = (x + 1) / 2)
			phases++;
		int used = 0;
		while (cand.size() > 1 && used < sims && !late()) {
			int per = std::max(1, (sims - used) / (phases * int(cand.size())));
			for (int rep = 0; rep < per && used < sims && !late(); rep++)
				for (int a : cand) {
					if (used >= sims)
						break;
					look(a);
					used++;
				}
			phases = std::max(1, phases - 1);
			Node &r = tree.nodes[root];
			if (cand.size() == cand0.size()) {
				nmin = 1 << 20;
				for (int a : cand0)
					nmin = std::min(nmin, r.n[a]);
				nmin = std::max(1, nmin);
			}
			const double sc = tree.sigma_scale(r);
			auto score = [&](int a) {
				double q = r.n[a] > 0 ? r.w[a] / r.n[a] : 0.0;
				return g[a] + r.logits[a] + sc * (q + (tac ? p.style.weight() * ts[a] : 0.0));
			};
			std::sort(cand.begin(), cand.end(), [&](int a, int b) { return score(a) > score(b); });
			if (cand.size() > 1)
				cand.resize((cand.size() + 1) / 2);
		}
		// 남은 예산은 1등을 더 다진다 (뿌리 가치 추정 정밀도)
		while (used < sims && !late()) {
			look(cand[0]);
			used++;
		}
	} else {
		for (int i = 0; i < std::max(1, sims / 4); i++)
			look(cand[0]);
	}
	Node &r = tree.nodes[root];
	res.found = true;
	res.action = r.acts[cand[0]];
	const auto may_now = [&] {   // 바로 넣는 슛 (전술과 상관없이 · 자가학습도 여기 · 01-01 대표님 「바로 슛 골하면 되잖아」)
		for (size_t i = 0; i < k; i++)
			if (r.acts[i].t == A_SHOT && p.may(r.acts[i].uid) && goal_path(s0, r.acts[i]))
				return int(i);
		return -1;
	};
	const int now = s0.phase == PLAY ? may_now() : -1;
	if (now >= 0) {
		cand[0] = now, res.action = r.acts[now];
	} else if (tac) {   // 전술: ① 이번 차례 골 ② 상대 다음 차례 골을 막는 수 가운데 ③ 값 + 세기 × 전술 점수가 가장 높은 수
		std::vector<Action> may;
		std::vector<int> ix;
		for (size_t i = 0; i < k; i++)
			if (p.may(r.acts[i].uid))
				may.push_back(r.acts[i]), ix.push_back(int(i));
		const int goal = goal_this_turn(s0, may);
		int pick = goal >= 0 ? ix[size_t(goal)] : -1;
		if (pick < 0) {
			std::vector<int> o;
			for (int a : cand0)
				if (r.n[a] >= nmin)
					o.push_back(a);
			const auto val = [&](int a) { return r.w[a] / r.n[a] + p.style.weight() * ts[a]; };
			std::stable_sort(o.begin(), o.end(), [&](int a, int b) { return val(a) > val(b); });
			for (int a : o) {
				if (!lets_goal(s0, r.acts[a])) {
					pick = a;
					break;
				}
			}
		}
		if (pick >= 0)   // 다 먹히는 판이면 탐색이 고른 수 그대로
			cand[0] = pick, res.action = r.acts[pick];
	}
	std::vector<double> pi;
	tree.improved_policy(r, pi);
	res.policy.assign(pi.begin(), pi.end());
	{   // 정책 놀람 KL(π' ‖ softmax(logit)) — KataGo 표본 무게
		std::vector<double> lp(r.logits.begin(), r.logits.end());
		double mx, sum;
		softmax(lp, mx, sum);
		double kl = 0.0;
		for (size_t i = 0; i < k; i++)
			if (pi[i] > 1e-12)
				kl += pi[i] * (std::log(pi[i]) - (double(r.logits[i]) - mx - std::log(sum)));
		res.surprise = float(std::max(0.0, kl));
	}
	std::vector<double> q;
	tree.completed_q(r, q);
	double rv = 0.0;
	for (size_t i = 0; i < k; i++)
		rv += pi[i] * q[i];
	res.root_v = float(std::max(-1.0, std::min(1.0, rv)));   // 전술 점수는 뿌리에서 수 고르기에만 쓰여 이 값에 안 들어간다
	return res;
}

// 사다리 칸 수(steps 0~GROW_STEPS)가 정해진 선수단: 직업 칸(LV_STEP[1]) 앞 = 신입생(직업 없음 — 킥·무브 +1 만) · 그 뒤 = 서로 다른 직업 (커리어와 같음)
static void lineup_of(State &s, int team, const int steps[PER_TEAM], unsigned long long &r) {
	auto next = [&]() { return xs(r); };
	int pos[PER_TEAM], bonus[PER_TEAM][GROW_W] = {};
	int used = 0;
	for (int i = 0; i < PER_TEAM; i++) {
		if (steps[i] < LV_STEP[1]) {   // 신입생 = 직업 없음 — 같은 직업 둘 금지는 안 걸림
			pos[i] = PROSPECT;
			grow_steps(PROSPECT, steps[i], bonus[i]);
			continue;
		}
		int k;
		do
			k = int(next() % POOL_N);
		while ((used >> k) & 1);
		used |= 1 << k;
		pos[i] = DRAFT_POOL[k];
		grow_steps(pos[i], steps[i], bonus[i]);
	}
	set_lineup(s, team, pos, bonus);
	// 경기 시작 체력 = 커리어에서 실제로 경기를 시작한 체력의 모자람 분포 (12-29 새 규칙 · 4대4 · 대회 첫 경기 가득 · 경기 뒤 +1 · 상대도 같음 · 벤치 가득):
	//   tools/career_mc.gd raw=1 · 엔진 2·3단계 새 규칙 48be6dd4 (END_SHORT 도 새로 잰 값으로 한 번 더 둠) · 감독·선수 모드 12시즌씩 · 501경기 · 출전 4,008명 · 기본 최대 · 기본보다 큰 최대 · 스프린터 (기본 최대가 3 일 때 잰 몫 — 기본 4 로는 아직 안 잼). 1/4 팀은 선수마다 1 ~ 최대 고르게 (사람이 AI 보다 더 쓰고 오는 판도 겪게)
	static const int SHORT[3][7] = { { 65, 18, 13, 4 }, { 63, 10, 13, 11, 3 }, { 59, 16, 23, 2 } };   // 12-30 기본 체력 4 · 41a85852 규칙 · career_mc raw=1 두 번(감독·선수 12시즌씩) 둘째 값 · 앞 값 { 70, 15, 15 } · { 77, 10, 7, 6 } · { 59, 22, 19 }   // 1b08a892 표 = { 61, 19, 20 } · { 51, 14, 15, 20 } · { 55, 19, 26 } · 옛 표(6대6 · 골대 한 명 가득) = { 85, 11, 4 } · { 84, 9, 5, 2 } · { 56, 12, 12, 14, 4, 2 }
	int sta[PER_TEAM];
	const bool wide = next() % 4 == 0;
	for (int i = 0; i < PER_TEAM; i++) {
		const Player &p = s.players[team * PER_TEAM + i];
		const int mx = stam_max(p);
		int lack = 0;
		if (wide) {
			lack = int(next() % mx);
		} else {
			const int *w = SHORT[p.position == SPRINTER ? 2 : mx <= BASE_STAM ? 0 : 1];
			for (int x = int(next() % 100); lack < 6 && x >= w[lack]; lack++)
				x -= w[lack];
		}
		sta[i] = std::max(1, mx - lack);
	}
	set_stamina(s, team, sta);
}

// 직업 단계(0 신입생 ~ 3) → 사다리 칸 수: 그 단계에 머무는 칸들 가운데 고르게 (0 = 0~2칸 · 1 = 3·4 · 2 = 5·6 · 3 = 7) [해석 — 커리어 표는 직업 단계만 잰 것]
static int steps_of(int lv, unsigned long long &r) {
	const int a = LV_STEP[lv], b = lv < 3 ? LV_STEP[lv + 1] - 1 : GROW_STEPS;
	return a + int(xs(r) % unsigned(b - a + 1));
}

static void shuffle_steps(int steps[PER_TEAM], unsigned long long &r) {
	for (int i = PER_TEAM - 1; i > 0; i--)
		std::swap(steps[i], steps[xs(r) % (i + 1)]);
}

void random_lineup(State &s, int team, unsigned long long r) {
	const int prospects = int(xs(r) % (PER_TEAM + 1)), level = int(xs(r) % 3);   // 신입생 0~전원 · 팀 성장 정도 0~2 (나머지 선수 = 1 ~ 1 + 정도 단계)
	const int ace = xs(r) % 10 < 3 && prospects < PER_TEAM ? prospects : -1;      // 몰아 키운 에이스: 30 % 팀은 한 명이 만랩
	int steps[PER_TEAM];
	for (int i = 0; i < PER_TEAM; i++)
		steps[i] = steps_of(i < prospects ? (level > 0 ? int(xs(r) % 2) : 0) : i == ace ? 3 : 1 + int(xs(r) % (level + 1)), r);
	shuffle_steps(steps, r);
	lineup_of(s, team, steps, r);
	std::copy(steps, steps + PER_TEAM, g_last_steps[team]);
}

// 성장·전직 고르기도 배움 (12-23 「전부 마스터」): 성장 단계는 그대로 두고 어떤 직업·어떤 스탯으로 키울지 후보 GROW_CAND 벌을 만들어
//   g_grow_pick(자가학습 도구가 망 가치로 고름)이 고른 것을 쓴다. 없으면(게임·시험) 지금까지와 같다
int (*g_grow_pick)(const std::vector<State> &cand, int team) = nullptr;
int g_last_steps[2][PER_TEAM] = {};
static void grow_pick_teams(State &s, unsigned long long &r) {
	if (!g_grow_pick)
		return;
	for (int t = 0; t < 2; t++) {
		std::vector<State> cand(GROW_CAND, s);
		for (int k = 1; k < GROW_CAND; k++)
			lineup_of(cand[size_t(k)], t, g_last_steps[t], r);
		const int k = g_grow_pick(cand, t);
		if (k > 0 && k < GROW_CAND)
			s = cand[size_t(k)];
	}
}

// 선수단 판의 킥오프 가치 (12-26): 안 놓인 선수는 망 입력에 「직업 칸」만 들어가 스탯·능력 단계·3단계가 안 보인다
//   → 두 팀을 전술 포메이션(g_team_tac · 게임·자가학습 킥오프와 같은 자리 배정)으로 놓은 판을 매긴다. 자리(set_slot)는 건드리지 않는다
float lineup_value(const Net &net, const State &s, int team) {
	State c = s;
	if (c.phase == PLACEMENT) {
		Form f[2];
		for (int t = 0; t < 2; t++) {
			int so[PER_TEAM];
			Slot sl[PER_TEAM];
			assign_slots(c, t, g_team_tac[t], so), formation_of(g_team_tac[t], sl);
			for (int i = 0; i < PER_TEAM; i++)
				f[t].t[i] = sl[so[i]].t;
		}
		place_forms(c, f);
	}
	NetInput in;
	net_input(c, team, in);
	return net_eval(net, in, nullptr, 0, nullptr);
}

int value_best(const Net &net, const std::vector<State> &cand, int team) {
	int best = 0;
	float bv = -9.0f;
	for (int k = 0; k < int(cand.size()); k++) {
		const float v = lineup_value(net, cand[size_t(k)], team);
		if (v > bv)
			bv = v, best = k;
	}
	return best;
}

// 자가학습 선수단 (12-28 main · 대표님 「선수구성」): 80 % = 진짜 커리어 판의 두 팀 단계 (감독·선수 모드 각 10판 360경기 — 우리 선발 넷 · 상대 = opp_meets.tsv 단계 보통)
//   20 % = 선수마다 사다리 0~7칸 똑같이 — 넓게 겪기. 직업은 lineup_of 가 8종에서 겹치지 않게 고르게. 단계 합 차 0 강제(옛 hi<3 줄)는 없음
//   표 글자 = 우리 넷 · 상대 넷 단계(정렬) · 수 = 경기 수 (scratchpad c3/w8 grow_*.log · 12-28)
static const struct { const char *st; int n; } REAL_PAIRS[] = { {"00121112", 10}, {"01121112", 10}, {"02222233", 5}, {"02222333", 9}, {"02232233", 1}, {"11121123", 10}, {"11121223", 10}, {"11121233", 7}, {"11122223", 3}, {"11221112", 20}, {"11221123", 10}, {"11221223", 9}, {"11221233", 3}, {"11222223", 5}, {"11222233", 7}, {"11222333", 2}, {"11232233", 16}, {"11232333", 10}, {"11332233", 3}, {"11332333", 9}, {"12221223", 1}, {"12221233", 10}, {"12222223", 12}, {"12222233", 20}, {"12222333", 12}, {"12232233", 6}, {"12232333", 11}, {"12332233", 6}, {"12332333", 4}, {"13332233", 1}, {"22222223", 10}, {"22222233", 13}, {"22222333", 1}, {"22232223", 2}, {"22232233", 18}, {"22332223", 8}, {"22332233", 50}, {"22332333", 2}, {"23332233", 14} };

void random_lineups(State &s, unsigned long long r) {
	int steps[2][PER_TEAM];
	if (xs(r) % 10 < 8) {
		int tot = 0;
		for (const auto &p : REAL_PAIRS)
			tot += p.n;
		int k = int(xs(r) % unsigned(tot)), i = 0;
		while (k >= REAL_PAIRS[i].n)
			k -= REAL_PAIRS[i++].n;
		const int us = int(xs(r) % 2);   // 커리어의 우리 팀이 어느 편인가
		for (int t = 0; t < 2; t++)
			for (int j = 0; j < PER_TEAM; j++)
				steps[t][j] = steps_of(REAL_PAIRS[i].st[(t == us ? 0 : 4) + (j < 4 ? j : int(xs(r) % 4))] - '0', r);   // 표 = 4대4 때 잰 넷씩 — 다섯째 = 그 팀 넷 중 하나와 같은 단계 [임시 · 5대5 커리어로 다시 잰다]
	} else
		for (int t = 0; t < 2; t++)
			for (int j = 0; j < PER_TEAM; j++)
				steps[t][j] = int(xs(r) % (GROW_STEPS + 1));   // 사다리 0~7칸 똑같이
	for (int t = 0; t < 2; t++) {
		shuffle_steps(steps[t], r);
		lineup_of(s, t, steps[t], r);
		std::copy(steps[t], steps[t] + PER_TEAM, g_last_steps[t]);
	}
	grow_pick_teams(s, r);
}

// 기본 대형 셋 (판 크기·인원에서 식으로): 골대 칸 1 (0, GOAL_Y0) · 뒤 둘 = x b · 양 옆줄에서 한 칸 안 (y 1 · H−2) · 앞 셋 = x b+1 · 가운데 두 줄 (GOAL_Y0 · GOAL_Y0+1) + y 1
//   b = 기본 W/2−3 · 압박 W/2−2 · 내려앉음 W/2−4 — 12×8·6명: 기본 [[0,3],[3,1],[3,6],[4,3],[4,4],[4,1]]
static constexpr Form career_form(int back) {   // 작은 판 비례 대형 [임시]: 골대 1 · 뒤 둘(옆) · 앞 하나(5명 = 앞 둘)
	Form f{};
	f.t[0] = { 0, GOAL_Y0 };
	f.t[1] = { back, 1 };
	f.t[2] = { back, H - 2 };
	f.t[3] = { back + 1, GOAL_Y0 };
	if (PER_TEAM > 4)
		f.t[PER_TEAM - 1] = { back + 1, GOAL_Y0 + 1 };
	return f;
}
const Form CAREER_FORMS[3] = { career_form(W / 2 - 3), career_form(W / 2 - 2), career_form(W / 2 - 4) };

static bool form_tile_ok(V2 t) { return is_own_half(HOME, t) && (!is_goal(t) || t == goal_of(HOME)); }   // 자기 진영 어디든 · 골대 = 대표 칸

// 대형 f 의 선수가 아직 안 선 자기 진영 칸마다 fn(t) — 옮겨 볼 후보 (f 는 고리 안에서 바뀌어도 된다)
template <class Fn>
static void each_free_tile(const Form &f, Fn fn) {
	for (int x = 0; x < W / 2; x++)
		for (int y = 0; y < H; y++) {
			const V2 t{ x, y };
			bool bad = !form_tile_ok(t);
			for (int j = 0; j < PER_TEAM; j++)
				bad = bad || f.t[j] == t;
			if (!bad)
				fn(t);
		}
}

Form random_form(unsigned long long &r) {
	Form f;
	for (int i = 0; i < PER_TEAM; i++)
		for (;;) {
			const V2 t{ int(xs(r) % (W / 2)), int(xs(r) % H) };
			bool dup = !form_tile_ok(t);
			for (int j = 0; j < i; j++)
				dup = dup || f.t[j] == t;
			if (!dup) {
				f.t[i] = t;
				break;
			}
		}
	return f;
}

// 대형 배치 한 수 (지금 둘 팀 · 대형 f[팀]) — place_forms 와 자가학습의 「한 팀만 대형」 판이 같이 쓴다 (12-28)
bool form_action(const State &s, const Form f[2], Action &out) {
	std::vector<Action> acts;
	const int team = s.turn_team;
	enumerate_actions(s, acts);
	if (acts.empty())
		return false;
	int slot = -1, fi = 0;
	if (s.redeploy) {   // 다음에 놓을 선수 = 아직 안 놓인 선수 가운데 uid 가 가장 작은 선수 · 대형 칸 = 순번
		for (int u = team * PER_TEAM, k = 0; u < (team + 1) * PER_TEAM; u++) {
			const Player &q = s.players[u];
			if (q.position < 0)
				continue;
			if (!q.placed()) {
				slot = q.position == PROSPECT ? SLOT_PROSPECT : pool_slot(q.position);
				fi = k;
				break;
			}
			k++;
		}
	} else {   // 드래프트 판: 놓인 선수 수가 순번
		for (int u = team * PER_TEAM; u < (team + 1) * PER_TEAM; u++)
			fi += s.players[u].placed();
	}
	V2 want = f[team].t[std::min(fi, PER_TEAM - 1)];
	if (team == AWAY)
		want.x = W - 1 - want.x;
	int pick = -1;
	for (size_t i = 0; i < acts.size(); i++)
		if (acts[i].t == A_PLACE && (slot < 0 || acts[i].uid == slot) && (pick < 0 || acts[i].dest == want)) {
			pick = int(i);
			if (acts[i].dest == want && slot >= 0)
				break;
		}
	if (slot < 0) {   // 드래프트: 그 칸에 놓는 수 가운데 무작위 대신 첫 직업 — random_prematch 가 슬롯을 섞는다
		for (size_t i = 0; i < acts.size(); i++)
			if (acts[i].dest == want) {
				pick = int(i);
				break;
			}
	}
	if (pick < 0)
		return false;
	out = acts[size_t(pick)];
	return true;
}

void place_forms(State &s, const Form f[2]) {
	Action a;
	for (int guard = 0; guard < 4 * PLAYERS && s.phase == PLACEMENT; guard++)
		if (!form_action(s, f, a) || !apply_action(s, a))
			return;
}

// 대형 한 벌의 킥오프 가치 (team 기준) — both = 동전 두 경우 평균 (게임: 배치 때 선공을 모름) · 아니면 tmpl 의 동전 그대로 (자가학습)
static float form_value(const State &tmpl, int team, const Form &fm, const Form &opp_form, bool both, const Net &net, int &evals) {
	float v = 0.0f;
	int k = 0;
	for (int first = 0; first < 2; first++) {
		if (!both && first != tmpl.first_team)
			continue;
		State s = tmpl;
		if (both) {
			s.first_team = s.opener = s.turn_team = first;
			s.role[first] = R_DEF;
			s.role[opponent(first)] = R_ATK;
		}
		Form f2[2];
		f2[team] = fm, f2[opponent(team)] = opp_form;
		place_forms(s, f2);
		if (s.phase != PLAY)
			continue;
		v += state_value(s, team, &net);
		k++, evals++;
	}
	return k ? v / float(k) : -2.0f;
}

// **배치를 망이 찾는다**: 후보 대형(forms + 무작위 sampled) × 선수 자리 바꿈 PER_TEAM! 가지(6명 720) →
// 가장 좋은 것에서 한 명씩 다른 칸으로 옮겨 보는 언덕 오르기(sweeps 바퀴 · 나아지지 않으면 멈춤). 값 = 킥오프 국면 가치 머리
Form search_form(const State &tmpl, int team, const Form &opp_form, const std::vector<Form> &forms0, int sampled, int sweeps, bool both,
		unsigned long long seed, const Net &net, float *v_out, int *evals_out, const Style *st) {
	std::vector<Form> forms = forms0;
	unsigned long long r = seed ? seed : 0x9E3779B97F4A7C15ull;
	for (int i = 0; i < sampled; i++)
		forms.push_back(random_form(r));
	if (forms.empty())
		forms.push_back(CAREER_FORMS[0]);
	Form best = forms[0];
	float bv = -3.0f;
	int evals = 0;
	for (const Form &fm : forms) {
		int ix[PER_TEAM];
		for (int i = 0; i < PER_TEAM; i++)
			ix[i] = i;
		do {
			Form c;
			for (int i = 0; i < PER_TEAM; i++)
				c.t[i] = fm.t[ix[i]];
			const float v = form_value(tmpl, team, c, opp_form, both, net, evals);
			if (v > bv)
				bv = v, best = c;
		} while (std::next_permutation(ix, ix + PER_TEAM));
	}
	for (int sw = 0; sw < sweeps; sw++) {
		bool moved = false;
		for (int i = 0; i < PER_TEAM; i++)
			each_free_tile(best, [&](V2 t) {
				Form c = best;
				c.t[i] = t;
				const float v = form_value(tmpl, team, c, opp_form, both, net, evals);
				if (v > bv)
					bv = v, best = c, moved = true;
			});
		if (!moved)
			break;
	}
	if (st && st->tac >= 0 && g_tac_form) {   // 전술 대형: 값이 최선 − eps 안에서 대형 점수가 오르는 쪽으로 한 명씩 옮기거나 둘을 맞바꾼다
		const float floor_v = bv - st->eps;
		float bf = g_tac_form(tmpl, team, best.t, *st);
		for (int sw = 0; sw < std::max(sweeps, 4); sw++) {
			bool moved = false;
			auto consider = [&](const Form &c) {
				const float fc = g_tac_form(tmpl, team, c.t, *st);
				if (fc <= bf + 1e-6f)
					return;
				const float v = form_value(tmpl, team, c, opp_form, both, net, evals);
				if (v >= floor_v)
					bf = fc, bv = v, best = c, moved = true;
			};
			for (int i = 0; i < PER_TEAM; i++) {
				each_free_tile(best, [&](V2 t) {
					Form c = best;
					c.t[i] = t;
					consider(c);
				});
				for (int j = i + 1; j < PER_TEAM; j++) {
					Form c = best;
					std::swap(c.t[i], c.t[j]);
					consider(c);
				}
			}
			if (!moved)
				break;
		}
	}
	if (v_out)
		*v_out = bv;
	if (evals_out)
		*evals_out += evals;
	return best;
}

void random_prematch(State &s, unsigned long long r, void (*one)(State &, int, unsigned long long)) {
	if (xs(r) % (one ? 4 : 100) != 0) {   // 드래프트 판(직업도 배치 때 정함) = 1 % — 게임에서 여는 길은 개발 판의 온라인 1대1 하나뿐 (12-15) · 옛 시작 판(one)은 25 % 그대로
		if (one)
			for (int t = 0; t < 2; t++)
				one(s, t, xs(r));
		else
			random_lineups(s, xs(r));
	}
	Form f[2];
	for (int t = 0; t < 2; t++)
		f[t] = xs(r) % 4 == 0 ? CAREER_FORMS[xs(r) % 3] : random_form(r);
	if (!s.redeploy) {   // 드래프트 판: 배치 수(직업·칸)를 무작위로
		std::vector<Action> acts;
		for (int guard = 0; guard < 4 * PLAYERS && s.phase == PLACEMENT; guard++) {
			enumerate_actions(s, acts);
			if (acts.empty() || !apply_action(s, acts[xs(r) % acts.size()]))
				break;
		}
		return;
	}
	place_forms(s, f);
}

// 길 고르기용 상태 가치 (card.h value_path — 길은 간 뒤의 상태로): team 에 좋을수록 큼 (−1 ~ 1). ctx = const Net *
float state_value(const State &s, int team, const void *ctx) {
	if (s.phase == GAME_OVER)
		return s.winner == -1 ? 0.0f : s.winner == team ? 1.0f : -1.0f;
	Eval e;
	evaluate(*static_cast<const Net *>(ctx), s, std::vector<Action>(), e);
	return s.turn_team == team ? e.v : -e.v;
}

} // namespace az
} // namespace card
} // namespace cf
