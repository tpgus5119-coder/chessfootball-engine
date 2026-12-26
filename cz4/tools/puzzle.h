#pragma once
// 수읽기 판정 (12-26 · 12-27 한 차례 = 행동 하나): 규칙에 난수가 없으니 수를 다 세면 정확하다 — puzzle.cpp(문제집) · gen3(문제 국면 시작 판) 이 같이 쓴다
//   한 수(ply) = 행동 하나. 다음에 둘 팀 = 판의 turn_team (뺏은 선수 한 번 더 = 같은 팀이 또 둠 — 엔진이 정한다)
#include "../src/card.h"

#include <vector>

namespace puz {
using namespace cf::card;

struct Count {
	long long nodes = 0, cap = 0;   // cap > 0 = 이만큼 세면 그만 (모름 = 실패로 셈 → 거짓 「강제 골」은 안 나옴)
	bool over() const { return cap > 0 && nodes >= cap; }
};

// 팀 T 가 앞으로 plies 수 안에 상대가 어떻게 두든 반드시 넣나 (상대가 먼저 넣으면 실패 · 경기 끝도 실패)
//   T 차례: 수 하나라도 (골 · 또는 그 뒤 반드시) · 상대 차례: 모든 수가 (그 뒤 반드시) — 마지막 수는 슛만 본다 (골 = 슛으로만)
inline bool forced_goal(const State &s, int T, int plies, Count &c) {
	if (s.phase != cf::PLAY || plies < 1 || c.over())
		return false;
	const bool mine = s.turn_team == T;
	if (!mine && plies < 2)
		return false;
	std::vector<Action> acts;
	enumerate_actions(s, acts);
	if (acts.empty())
		return false;
	const int g0 = s.goals[T], o0 = s.goals[1 - T];
	if (mine) {
		for (const Action &a : acts)   // 바로 넣기 먼저
			if (a.t == A_SHOT) {
				State x = s;
				c.nodes++;
				apply_action(x, a);
				if (x.goals[T] > g0)
					return true;
			}
		if (plies < 2)
			return false;
		for (const Action &a : acts) {
			if (a.t == A_SHOT)
				continue;   // 막힌 슛 = 공을 잃음 (위에서 이미 봄 — 막힌 슛 뒤 강제 골은 드물어 셈을 아낀다 · 놓쳐도 「없음」 쪽이라 거짓 정답은 없음)
			State x = s;
			c.nodes++;
			apply_action(x, a);
			if (forced_goal(x, T, plies - 1, c))
				return true;
			if (c.over())
				return false;
		}
		return false;
	}
	for (const Action &a : acts) {
		State x = s;
		c.nodes++;
		apply_action(x, a);
		if (x.goals[1 - T] > o0 || !forced_goal(x, T, plies - 1, c))
			return false;
	}
	return true;
}

// 팀 T 가 바로 다음 상대 수에 실점하나 (상대가 지금 둘 차례인 판)
inline bool concede_now(const State &s, int T, Count &c) { return s.phase == cf::PLAY && s.turn_team == 1 - T && forced_goal(s, 1 - T, 1, c); }

// 실점 위협 깊이 k: 상대가 k 수 안에 반드시 넣음 (지금 상대 차례인 판)
inline bool threat(const State &s, int T, int k, Count &c) { return s.phase == cf::PLAY && s.turn_team != T && forced_goal(s, 1 - T, k, c); }
}  // namespace puz
