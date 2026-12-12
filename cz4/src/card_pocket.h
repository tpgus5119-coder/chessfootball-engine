#pragma once
// 성 ① 수 판정 — 유저 입력용 (감독 모드 · 선수 모드 내 선수 · 12-12 사용자 「감독 모드에서도 유저가 성 못 만들게 해줘」).
// AI 는 card_az.cpp search 뿌리에서 같은 판정을 쓴다 (그 파일은 자가학습 규칙 지문 안이라 손대지 않고 줄을 따로 둠 —
// 같은지는 tools/cz/test.cpp 「유저 성 막기 = AI 뿌리 판정과 같음」이 무작위 판으로 잰다). 규칙 아님 — card.cpp 는 그대로.
#include "card.h"

#include <vector>

namespace cf {
namespace card {

// a 를 두면 둔 팀(차례 팀) 공 임자가 주머니(성 ① — ball_pocketed)인가. 엔진 기본 길로 둔다 (AI 뿌리와 같음)
inline bool pocket_move(const State &s, const Action &a) {
	if (s.phase != PLAY)
		return false;
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	g_events = nullptr, g_path = nullptr;
	State u = s;
	const bool r = apply_action(u, a) && u.ball_owner >= 0 && u.players[u.ball_owner].team == s.turn_team && ball_pocketed(u);
	g_events = ev, g_path = gp;
	return r;
}

// acts 가운데 막을 수 (1 = 성 ①) — may(uid) 인 선수 수만 보고, 그 수가 모두 성 ①이면 하나도 막지 않는다 (AI 와 같음)
template <class May>
std::vector<char> pocket_mask(const State &s, const std::vector<Action> &acts, May may) {
	std::vector<char> box(acts.size(), 0);
	if (s.phase != PLAY)
		return box;
	size_t nm = 0, nb = 0;
	for (size_t i = 0; i < acts.size(); i++) {
		if (!may(acts[i].uid))
			continue;
		nm++;
		if (pocket_move(s, acts[i]))
			box[i] = 1, nb++;
	}
	if (nb == nm)
		box.assign(acts.size(), 0);
	return box;
}

} // namespace card
} // namespace cf
