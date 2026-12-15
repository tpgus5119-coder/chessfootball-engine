// 킥오프 가치 검증 (12-15) — 망의 킥오프 가치 하나로 조합·배치·성장을 고를 수 있나 (OpenAI Five 부록 D.2 방식)
//   kv pair  <망> <짝 수> <짝마다 판> <탐색> <시드>   무작위 두 선수단 → 「P 예측 승 무 패」
//   kv slot  <망> …   같은 선수단끼리: A = 가치가 가장 높은 자리 배정 · B = assign_slots (JOB_FIT)
//   kv grow  <망> …   같은 직업 만랩끼리: A = ④⑤ 를 가치로 · B = 지금 규칙(GROW_FREE · 나머지 무작위)
//   kv table <망> <맥락 수> 0 0 <시드>                전술 4 × 자리 6 × 직업 12 가치 · ④⑤ 스탯 가치
//   env: KV_LV=1 만랩(직업 6개 다름 · 체력 가득) · 0 자가학습 무작위 선수단 | KV_T=-1~2 두 팀 전술 · 9 무작위
#include "../src/card_az.h"
#include "../src/card_tactic.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace cf::card;
using cf::GAME_OVER;
using cf::PER_TEAM;
using cf::POOL_N;

struct Rng {
	unsigned long long s;
	explicit Rng(unsigned long long x) : s(x ? x : 1) { for (int i = 0; i < 4; i++) az::xs(s); }
	int n(int k) { return int((az::xs(s) >> 20) % k); }
	unsigned long long next() { return az::xs(s); }
};
struct Team { int pos[PER_TEAM], fr[PER_TEAM][2]; };
static az::Net net;

static void rule_free(Team &t, Rng &r) {
	for (int i = 0; i < PER_TEAM; i++) {
		t.fr[i][0] = r.n(STAT_N);
		do t.fr[i][1] = r.n(STAT_N); while (t.fr[i][1] == t.fr[i][0]);
		if (t.pos[i] == cf::STRIKER || t.pos[i] == cf::MARKER)
			t.fr[i][0] = t.fr[i][1] = 2;
	}
}
static Team max_team(Rng &r) {
	int p[POOL_N];
	std::copy(DRAFT_POOL, DRAFT_POOL + POOL_N, p);
	for (int i = POOL_N - 1; i > 0; i--)
		std::swap(p[i], p[r.n(i + 1)]);
	Team t;
	std::copy(p, p + PER_TEAM, t.pos);
	rule_free(t, r);
	return t;
}
static void put(State &s, int side, const Team &t) {
	int b[PER_TEAM][GROW_W], st[PER_TEAM];
	for (int i = 0; i < PER_TEAM; i++)
		grow_steps(t.pos[i], 0, GROW_STEPS, t.fr[i], b[i]), st[i] = 99;
	set_lineup(s, side, t.pos, b);
	set_stamina(s, side, st);
}
static void slots_form(int tac, const int so[], az::Form &f) {
	az::Slot sl[PER_TEAM];
	az::formation_of(tac, sl);
	for (int i = 0; i < PER_TEAM; i++)
		f.t[i] = sl[so[i]].t;
}
static State kick(const State &tmpl, const az::Form f[2], int first) {
	State s = tmpl;
	s.first_team = s.opener = s.turn_team = first;
	s.role[first] = R_DEF, s.role[1 - first] = R_ATK;
	az::place_forms(s, f);
	return s;
}
static double value(const State &tmpl, const az::Form f[2], int team) {
	double v = 0;
	for (int first = 0; first < 2; first++)
		v += az::state_value(kick(tmpl, f, first), team, &net) / 2;
	return v;
}
static void best_slots(const State &tmpl, const az::Form &opp, int side, int tac, int so[], double *vb = nullptr) {
	int ix[PER_TEAM];
	for (int i = 0; i < PER_TEAM; i++)
		ix[i] = i;
	double b = -9;
	do {
		az::Form f[2];
		slots_form(tac, ix, f[side]), f[1 - side] = opp;
		const double v = value(tmpl, f, side);
		if (v > b)
			b = v, std::copy(ix, ix + PER_TEAM, so);
	} while (std::next_permutation(ix, ix + PER_TEAM));
	if (vb)
		*vb = b;
}
static int play(State s, const int so[2][PER_TEAM], const int tac[2], int sims, Rng &r) {
	az::clear_slots();
	for (int t = 0; t < 2; t++)
		for (int i = 0; i < PER_TEAM; i++)
			az::set_slot(t * PER_TEAM + i, so[t][i]);
	for (int g = 0; s.phase != GAME_OVER && g < 8000; g++) {
		az::Params p;
		p.sims = sims, p.seed = r.next(), p.root_all = true;
		if (tac[s.turn_team] >= 0)
			p.style_team = s.turn_team, p.style.tac = tac[s.turn_team];
		az::Result q = az::search(s, net, p);
		if (!q.found) {
			end_turn(s);
			continue;
		}
		apply_action(s, q.action);
	}
	return s.phase == GAME_OVER ? s.winner : -1;
}

int main(int argc, char **argv) {
	if (argc < 7 || !net.load(argv[2]))
		return fprintf(stderr, "인자·망\n"), 1;
	const char *mode = argv[1];
	const int N = atoi(argv[3]), G = atoi(argv[4]), sims = atoi(argv[5]);
	const int lv = getenv("KV_LV") ? atoi(getenv("KV_LV")) : 1, kt = getenv("KV_T") ? atoi(getenv("KV_T")) : -1;
	Rng r(strtoull(argv[6], nullptr, 10) * 1000003ull + 77);
	if (!strcmp(mode, "table")) {
		static double sv[4][PER_TEAM][16], sn[4][PER_TEAM][16], gv[16][STAT_N], gn[16];
		for (int c = 0; c < N; c++) {
			const int tac = c % 4 - 1;
			az::g_team_tac[0] = tac, az::g_team_tac[1] = r.n(4) - 1;
			State s;
			new_match(s, 0);
			Team a = max_team(r), b = max_team(r);
			put(s, 0, a), put(s, 1, b);
			int sb[PER_TEAM], ix[PER_TEAM];
			az::Form f[2];
			az::assign_slots(s, 1, az::g_team_tac[1], sb);
			slots_form(az::g_team_tac[1], sb, f[1]);
			for (int i = 0; i < PER_TEAM; i++)
				ix[i] = i;
			slots_form(tac, ix, f[0]);
			for (int k = 0; k < PER_TEAM; k++) {   // 자리 k 의 선수만 직업을 바꿔 본다 (팀에 이미 있는 직업은 건너뜀)
				double v[POOL_N], m = 0;
				int n = 0;
				for (int j = 0; j < POOL_N; j++) {
					Team t = a;
					bool dup = false;
					for (int i = 0; i < PER_TEAM; i++)
						dup |= i != k && a.pos[i] == DRAFT_POOL[j];
					v[j] = -9;
					if (dup)
						continue;
					t.pos[k] = DRAFT_POOL[j];
					State u = s;
					put(u, 0, t);
					v[j] = value(u, f, 0), m += v[j], n++;
				}
				for (int j = 0; j < POOL_N; j++)
					if (v[j] > -9)
						sv[tac + 1][k][DRAFT_POOL[j]] += v[j] - m / n, sn[tac + 1][k][DRAFT_POOL[j]]++;
			}
			int so[PER_TEAM];
			az::assign_slots(s, 0, tac, so);
			slots_form(tac, so, f[0]);
			for (int i = 0; i < PER_TEAM; i++) {
				double v[STAT_N], m = 0;
				for (int k = 0; k < STAT_N; k++) {
					Team t = a;
					t.fr[i][0] = t.fr[i][1] = k;
					State u = s;
					put(u, 0, t);
					m += v[k] = value(u, f, 0);
				}
				for (int k = 0; k < STAT_N; k++)
					gv[a.pos[i]][k] += v[k] - m / STAT_N;
				gn[a.pos[i]]++;
			}
		}
		for (int t = 0; t < 4; t++)
			for (int k = 0; k < PER_TEAM; k++)
				for (int j = 0; j < POOL_N; j++)
					printf("S %d %d %d %.4f\n", t - 1, k, DRAFT_POOL[j], sv[t][k][DRAFT_POOL[j]] / std::max(1.0, sn[t][k][DRAFT_POOL[j]]));
		for (int j = 0; j < POOL_N; j++)
			for (int k = 0; k < STAT_N; k++)
				printf("G %d %d %.4f\n", DRAFT_POOL[j], k, gv[DRAFT_POOL[j]][k] / std::max(1.0, gn[DRAFT_POOL[j]]));
		return 0;
	}
	for (int c = 0; c < N; c++) {
		const int tc = kt == 9 ? r.n(4) - 1 : kt;
		const int tac[2] = { tc, tc };
		az::g_team_tac[0] = tc, az::g_team_tac[1] = tc;
		State s;
		new_match(s, 0);
		int so[2][PER_TEAM];
		az::Form f[2];
		const bool same = strcmp(mode, "pair") != 0;
		if (lv == 1) {
			Team a = max_team(r), b = same ? a : max_team(r);
			if (!strcmp(mode, "grow")) {   // A = 선수마다 ④⑤ 10가지 가운데 가치 최고 (상대 = 지금 규칙)
				put(s, 0, a), put(s, 1, b);
				for (int t = 0; t < 2; t++)
					az::assign_slots(s, t, tc, so[t]), slots_form(tc, so[t], f[t]);
				for (int sweep = 0; sweep < 2; sweep++)
					for (int i = 0; i < PER_TEAM; i++) {
						double bv = -9;
						int b0 = 0, b1 = 0;
						for (int x = 0; x < STAT_N; x++)
							for (int y = x; y < STAT_N; y++) {
								a.fr[i][0] = x, a.fr[i][1] = y;
								State u = s;
								put(u, 0, a);
								const double v = value(u, f, 0);
								if (v > bv)
									bv = v, b0 = x, b1 = y;
							}
						a.fr[i][0] = b0, a.fr[i][1] = b1;
					}
			}
			put(s, 0, a), put(s, 1, b);
		} else {
			const unsigned long long q = r.next();
			az::random_lineup(s, 0, q), az::random_lineup(s, 1, same ? q : r.next());
		}
		for (int t = 0; t < 2; t++)
			az::assign_slots(s, t, tc, so[t]), slots_form(tc, so[t], f[t]);
		if (!strcmp(mode, "slot"))
			best_slots(s, f[1], 0, tc, so[0]), slots_form(tc, so[0], f[0]);
		const double v = value(s, f, 0);
		int w[3] = {};
		for (int g = 0; g < G; g++) {
			const int x = play(kick(s, f, g % 2), so, tac, sims, r);
			w[x == 0 ? 0 : x == -1 ? 1 : 2]++;
		}
		printf("P %.4f %d %d %d %d\n", v, w[0], w[1], w[2], tc);
		fflush(stdout);
	}
	return 0;
}
