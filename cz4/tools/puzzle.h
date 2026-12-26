#pragma once
// 수읽기 판정 (12-26): 규칙에 난수가 없으니 수 순서를 다 세면 정확하다 — puzzle.cpp(문제집) · gen3(문제 국면 시작 판) 이 같이 쓴다
#include "../src/card.h"

#include <vector>

namespace puz {
using namespace cf::card;

// 지금 차례 팀이 이번 차례 남은 행동 left 안에 골을 넣을 수 있나 → 필요한 행동 수 (0 = 없음). 골 = 슛으로만 (card.cpp do_shot) → 마지막 행동은 슛만 본다
inline int score_in(const State &s, int left, long long *nodes = nullptr) {
	if (s.phase != cf::PLAY || s.pts < 1 || left < 1)
		return 0;
	const int T = s.turn_team, g0 = s.goals[T];
	std::vector<Action> acts;
	enumerate_actions(s, acts);
	for (const Action &a : acts) {
		if (a.t != A_SHOT)
			continue;
		State c = s;
		if (nodes)
			++*nodes;
		apply_action(c, a);
		if (c.goals[T] > g0)
			return 1;
	}
	if (left < 2)
		return 0;
	int best = 0;
	for (const Action &a : acts) {
		State c = s;
		if (nodes)
			++*nodes;
		apply_action(c, a);
		if (c.phase != cf::PLAY || c.turn_team != T)
			continue;
		const int k = score_in(c, left - 1, nodes);
		if (k && (best == 0 || k + 1 < best)) {
			best = k + 1;
			if (best == 2)
				return 2;
		}
	}
	return best;
}

// 팀 T 의 차례가 막 끝난 판 → 상대가 이번 차례에 반드시 넣을 수 있나 (실점 위협)
inline bool threat_after(const State &s, int T, long long *nodes = nullptr) {
	return s.phase == cf::PLAY && s.turn_team == 1 - T && score_in(s, cf::POINTS_PER_TURN, nodes) > 0;
}
}  // namespace puz
