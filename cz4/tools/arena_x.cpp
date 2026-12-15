// 감독 모드 아레나 — A vs B (loopf.py 가 사다리·고정 기준 측정에 부른다). 망 = 파일 · - (망 없음 = 손평가 가치 탐색 — 고정 기준)
//   arena3 <A> <B> <판수> <탐색> <시드>
//   수 고르기 = 탐색 → keeper_research → meaning_pick (게임 ai_pick · gen3 과 같음 — 전술 대본이 없어 crisis_pick 은 안 거침)
//   두 판씩 같은 경기 전 꼴(random_prematch — 선수단·대형)에서 A 가 홈·원정을 바꾼다. 처음 두 수만 무작위
//   줄마다: 판 번호 · A 결과(1 승 · 0 무 · −1 패) · A골:B골
//   끝 줄: #arena3 A승 무 B승 · A·B 수당 시간(ms) · A 골 · B 골 (loopf.py 가 칸 번호로 읽는다)
#include "../src/card_az.h"
#include "../src/card_tactic.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace cf::card;
using cf::AWAY;
using cf::GAME_OVER;
using cf::HOME;

struct Side {
	az::Net f;
	double ms = 0.0;
	long long moves = 0;
	bool raw = false, norm = false, all = false;
	double cs = 1.0;
	bool load(const char *path) { return strcmp(path, "-") == 0 || f.load(path); }
	bool act(const State &s, int sims, unsigned long long seed, Action &a) {
		auto t0 = std::chrono::steady_clock::now();
		az::Params p;
		p.sims = sims, p.seed = seed, p.top_m = 16, p.c_scale = cs, p.root_all = all;
		az::Result r = az::search(s, f, p);
		moves++;
		a = r.action;
		if (r.found && s.phase == cf::PLAY && !raw) {   // 수 고르기 뒤처리 = 게임 ai_pick · gen3 과 같게 (12-13: 빠져 있어 자가대전과 다른 판을 쟀음 — 챔피언 vs 9단 날것 49.5 % · 뒤처리 57.8 %)
			az::keeper_research(s, f, p, a);
			az::meaning_pick(s, f.loaded() ? &f : nullptr, a);
		}
		ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		return r.found;
	}
};

struct Rng {
	unsigned long long s;
	explicit Rng(unsigned long long seed) : s(seed ? seed : 0x9E3779B97F4A7C15ull) {}
	unsigned long long next() { return az::xs(s); }
};

int main(int argc, char **argv) {
	if (argc < 6) {
		fprintf(stderr, "arena3 <A> <B> <판수> <탐색> <시드>\n");
		return 1;
	}
	static Side A, B;
	if (!A.load(argv[1]) || !B.load(argv[2])) {
		fprintf(stderr, "망을 못 읽음\n");
		return 1;
	}
	A.all = getenv("ALL_A"), B.all = getenv("ALL_B");
	A.raw = getenv("RAW_A"), B.raw = getenv("RAW_B"), A.norm = getenv("NORM_A"), B.norm = getenv("NORM_B");
	if (getenv("CS_A")) A.cs = atof(getenv("CS_A"));
	if (getenv("CS_B")) B.cs = atof(getenv("CS_B"));
	const int games = atoi(argv[3]), sims = atoi(argv[4]);
	const unsigned long long seed = strtoull(argv[5], nullptr, 10);
	int aw = 0, dr = 0, bw = 0;
	long long gf = 0, ga = 0;
	for (int g = 0; g < games; g++) {
		Rng rng(seed * 7919ull + g / 2);   // 두 판이 같은 꼴
		const int a_team = g % 2 ? AWAY : HOME;
		State s;
		new_match(s, AWAY);
		az::random_prematch(s, rng.next());   // 경기 전 무작위 (선수단·대형 — gen3 과 같음)
		int guard = 0, ply = 0;
		while (s.phase != GAME_OVER && guard++ < 8000) {
			Action a;
			if (ply < 2) {
				std::vector<Action> acts;
				enumerate_actions(s, acts);
				if (acts.empty()) {
					end_turn(s);
					continue;
				}
				a = acts[rng.next() % acts.size()];
			} else if (!(s.turn_team == a_team ? A : B).act(s, s.turn_team == a_team ? sims : (getenv("CF_SIMS_B") ? atoi(getenv("CF_SIMS_B")) : sims), rng.next(), a)) {
				end_turn(s);
				continue;
			}
			apply_action(s, a);
			ply++;
		}
		gf += s.goals[a_team], ga += s.goals[1 - a_team];
		const int win = s.phase == GAME_OVER ? s.winner : -1;
		(win == -1 ? dr : win == a_team ? aw : bw)++;
		printf("%d %d %d:%d\n", g, win == -1 ? 0 : win == a_team ? 1 : -1, s.goals[a_team], s.goals[1 - a_team]);
		fflush(stdout);
	}
	printf("#arena3 %d %d %d %.3f %.3f %lld %lld\n", aw, dr, bw, A.ms / std::max(1LL, A.moves), B.ms / std::max(1LL, B.moves), gf, ga);
	return 0;
}
