#pragma once
// 수읽기 판정 (12-26 · 12-27 한 차례 = 행동 하나): 규칙에 난수가 없으니 수를 다 세면 정확하다 — puzzle.cpp(문제집) · gen3(문제 국면 시작 판) 이 같이 쓴다
//   깊이는 팀 차례로 센다 (12-27 두 행동 규칙 — 한 차례 = 수 하나 또는 둘). 다음에 둘 팀 = 판의 turn_team (엔진이 정한다)
#include "../src/card.h"

#include <vector>

namespace puz {
using namespace cf::card;

struct Count {
	long long nodes = 0, cap = 0;   // cap > 0 = 이만큼 세면 그만 (모름 = 실패로 셈 → 거짓 「강제 골」은 안 나옴)
	bool over() const { return cap > 0 && nodes >= cap; }
};

// 팀 T 가 판의 turn_count 가 end 가 되기 전에(= 팀 차례 단위) 상대가 어떻게 두든 반드시 넣나 (상대가 먼저 넣으면 실패 · 경기 끝도 실패)
//   한 팀 차례 = 수(ply) 하나 또는 둘 (12-27 공 없는 행동 + 공 행동) — 같은 팀이 이어 두는 것은 엔진 turn_team 이 정한다
//   T 차례: 수 하나라도 (골 · 또는 그 뒤 반드시) · 상대 차례: 모든 수가 (그 뒤 반드시)
//   T 의 마지막 차례: 슛 · 공 없는 행동만 더 본다 (드리블·패스 = 공 행동을 써서 그 차례엔 슛이 없다) · 상대의 마지막 차례 = T 가 더 못 둠 = 실패
inline bool forced_goal_until(const State &s, int T, int end, Count &c) {
	if (s.phase != cf::PLAY || s.turn_count >= end || c.over())
		return false;
	const bool mine = s.turn_team == T;
	if (!mine && s.turn_count + 1 >= end)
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
		const bool last = s.turn_count + 1 >= end;
		for (const Action &a : acts) {
			if (a.t == A_SHOT)
				continue;   // 막힌 슛 = 공을 잃음 (위에서 이미 봄 — 막힌 슛 뒤 강제 골은 드물어 셈을 아낀다 · 놓쳐도 「없음」 쪽이라 거짓 정답은 없음)
			if (last && (a.t == A_DRIBBLE || a.t == A_PASS))
				continue;   // 마지막 차례에 공 행동을 쓰면 그 차례 슛이 없다
			State x = s;
			c.nodes++;
			apply_action(x, a);
			if (forced_goal_until(x, T, end, c))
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
		if (x.goals[1 - T] > o0 || !forced_goal_until(x, T, end, c))
			return false;
	}
	return true;
}

// k = 팀 차례 수 (지금 차례 = 1 — 반쯤 둔 차례도 1): 1 = 이번 차례에 · 3 = 다음 우리 차례까지
inline bool forced_goal(const State &s, int T, int k, Count &c) { return forced_goal_until(s, T, s.turn_count + k, c); }

// 팀 T 가 상대의 이번 차례에 실점하나 (상대가 지금 둘 차례인 판)
inline bool concede_now(const State &s, int T, Count &c) { return s.phase == cf::PLAY && s.turn_team == 1 - T && forced_goal(s, 1 - T, 1, c); }

// 실점 위협 깊이 k 차례: 상대가 k 차례 안에 반드시 넣음 (지금 상대 차례인 판)
inline bool threat(const State &s, int T, int k, Count &c) { return s.phase == cf::PLAY && s.turn_team != T && forced_goal(s, 1 - T, k, c); }

// 팀 T 의 이번 차례(남은 수 모두)를 다 둘러: 차례가 끝난 판(turn_count 가 바뀜 · 경기 끝)마다 f(판) — 참인 길이 하나라도 있나 (막는 길 찾기 · 셈 상한)
template <class F>
inline bool some_turn_from(const State &s, int T, int tc0, Count &c, const F &f) {
	if (s.phase != cf::PLAY || s.turn_count != tc0 || s.turn_team != T)
		return f(s);
	std::vector<Action> acts;
	enumerate_actions(s, acts);
	if (acts.empty()) {
		State x = s;
		end_turn(x);
		return f(x);
	}
	for (const Action &a : acts) {
		State x = s;
		c.nodes++;
		apply_action(x, a);
		if (some_turn_from(x, T, tc0, c, f))
			return true;
		if (c.over())
			return false;
	}
	return false;
}
template <class F>
inline bool some_turn(const State &s, int T, Count &c, const F &f) { return some_turn_from(s, T, s.turn_count, c, f); }
}  // namespace puz
