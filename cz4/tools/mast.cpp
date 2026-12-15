// 영역별 익힘 (12-15) — 망이 수 종류마다 얼마나 혼자 아나
//   mast <판정 망> <견줄 망> <판수> <시드>
//   판정 망이 64회로 자가대전한 국면을 뽑아(CF_P 몫) 깊은 탐색(512회)이 고른 수 D 와 견준다. 값 = 그 수를 둔 뒤 256회 탐색한 가치 (판정 망)
//   줄: M 영역 강하게 전술 뺏기덤 v(D) v(망 1순위) v(견줄 망 1순위) v(64회) v(무작위) 1순위=D? 견줄=D? 64=D?
#include "../src/card_az.h"
#include "../src/card_tactic.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace cf::card;
using cf::GAME_OVER;
using cf::PER_TEAM;

static az::Net J, O;
static int kind(const State &s, const Action &a) {
	const auto &p = s.players[a.t == A_PLACE ? 0 : a.uid];
	switch (a.t) {
		case A_MOVE: return cf::is_goal(a.dest) ? 1 : s.ball_team() == s.turn_team ? 0 : 2;   // 0 공격 이동 · 1 골대로 · 2 수비 이동
		case A_DRIBBLE: return 3;
		case A_PASS: return 4;
		case A_SHOT: return 5;
		case A_STANCE: return p.tai ? 7 : 6;
		default: return 8;   // 배치
	}
}
static bool same(const Action &a, const Action &b) { return a.t == b.t && a.uid == b.uid && a.dest == b.dest && a.strong == b.strong; }
static double val(const State &s, const Action &a, unsigned long long seed) {
	const int me = s.turn_team;
	State c = s;
	if (!apply_action(c, a))
		return -1;
	if (c.phase == GAME_OVER)
		return c.winner == -1 ? 0 : c.winner == me ? 1 : -1;
	az::Params p;
	p.sims = 256, p.seed = seed, p.root_all = true, p.gumbel = false;
	for (int g = 0; g < 8; g++) {
		az::Result r = az::search(c, J, p);
		if (r.found)
			return c.turn_team == me ? r.root_v : -r.root_v;
		end_turn(c);
		if (c.phase == GAME_OVER)
			return c.winner == -1 ? 0 : c.winner == me ? 1 : -1;
	}
	return 0;
}
static Action top(const State &s, const az::Net &n, const std::vector<Action> &acts) {
	az::NetInput in;
	az::net_input(s, s.turn_team, in, &acts);
	std::vector<int> ai(acts.size());
	std::vector<float> lg(acts.size());
	for (size_t i = 0; i < acts.size(); i++)
		ai[i] = az::action_index(s, acts[i]);
	az::net_eval(n, in, ai.data(), int(ai.size()), lg.data());
	return acts[std::max_element(lg.begin(), lg.end()) - lg.begin()];
}
int main(int argc, char **argv) {
	if (argc < 5 || !J.load(argv[1]) || !O.load(argv[2]))
		return 1;
	const int games = atoi(argv[3]);
	unsigned long long r = strtoull(argv[4], nullptr, 10) * 1000003ull + 99;
	const bool atk = getenv("CF_ATK") != nullptr;   // 공 가진 팀 국면만 · 깊은 탐색이 이동·드리블을 고른 줄만 (끝에 망 1순위 종류 · D 순위 · 망 확률 D·1순위 · 합법 수 · 64회 종류)
	const double P = getenv("CF_P") ? atof(getenv("CF_P")) : 0.12;
	auto u = [&] { return double(az::xs(r) >> 11) / 9007199254740992.0; };
	for (int g = 0; g < games; g++) {
		State s;
		new_match(s, int(u() * 2));
		for (int t = 0; t < 2; t++)
			az::random_lineup(s, t, az::xs(r));
		int tac[2];
		for (int t = 0; t < 2; t++)
			az::g_team_tac[t] = tac[t] = int(u() * 4) - 1;
		az::clear_slots();
		for (int t = 0; t < 2; t++) {
			int so[PER_TEAM];
			az::assign_slots(s, t, tac[t], so);
			for (int i = 0; i < PER_TEAM; i++)
				az::set_slot(t * PER_TEAM + i, so[i]);
		}
		for (int k = 0; s.phase != GAME_OVER && k < 8000; k++) {
			std::vector<Action> acts;
			enumerate_actions(s, acts);
			if (acts.empty()) {
				end_turn(s);
				continue;
			}
			az::Params p;
			p.sims = 64, p.seed = az::xs(r), p.root_all = true;
			const az::Result q = az::search(s, J, p);
			if (acts.size() > 1 && u() < (s.phase == cf::PLAY ? P : atk ? 0.0 : P / 2) && (!atk || s.ball_team() == s.turn_team)) {   // 전술 대본 없이 (이기는 수만 본다)
				az::Params d = p;
				d.sims = 512, d.gumbel = false;
				const Action D = az::search(s, J, d).action;
				if (!atk || kind(s, D) == 0 || kind(s, D) == 3) {
				const Action A = top(s, J, acts), B = top(s, O, acts), R = acts[size_t(u() * acts.size())];
				const unsigned long long sd = az::xs(r);
				const double vd = val(s, D, sd);
				printf("M %d %d %d %d %.4f %.4f %.4f %.4f %.4f %d %d %d", kind(s, D), D.strong, tac[s.turn_team], int(s.bonus1 != 0), vd, same(A, D) ? vd : val(s, A, sd), same(B, D) ? vd : val(s, B, sd),
						same(q.action, D) ? vd : val(s, q.action, sd), same(R, D) ? vd : val(s, R, sd), same(A, D), same(B, D), same(q.action, D));
				if (atk) {
					az::NetInput in;
					az::net_input(s, s.turn_team, in, &acts);
					std::vector<int> ai(acts.size());
					std::vector<float> lg(acts.size());
					for (size_t i = 0; i < acts.size(); i++)
						ai[i] = az::action_index(s, acts[i]);
					az::net_eval(J, in, ai.data(), int(ai.size()), lg.data());
					double sum = 0, mx = *std::max_element(lg.begin(), lg.end()), ld = 0;
					for (size_t i = 0; i < acts.size(); i++) {
						sum += std::exp(lg[i] - mx);
						if (same(acts[i], D))
							ld = lg[i];
					}
					int rk = 1;
					for (float x : lg)
						rk += x > ld;
					printf(" %d %d %.4f %.4f %d %d", kind(s, A), rk, std::exp(ld - mx) / sum, 1 / sum, int(acts.size()), kind(s, q.action));
				}
				printf("\n");
				fflush(stdout);
				}
			}
			apply_action(s, k < 4 && s.phase == cf::PLAY ? acts[size_t(u() * acts.size())] : q.action);
		}
	}
	return 0;
}
