// 전술 상황판 (12-07 사용자 「임의로 그 상황이 되게 세팅」): 경기 전 준비가 끝난 판(PLAY)의 선수들을 그 전술이 드러나는 자리에 다시 세운다.
//   규칙 값은 안 건드린다 — 자리·공 임자·차례만. 골대 칸에 선 선수는 그대로. 깊이 = 그 팀(team) 골대 쪽 0 → 상대 끝 W − 1.
//   gen3(자가학습 시작 국면)·scenm(실측)이 같이 쓴다.
#pragma once
// (card.h 를 먼저 넣은 뒤에 넣는다 — gen3·scenm 이 넣는 길이 달라서)
#include <algorithm>
#include <vector>
namespace scen {
using namespace cf;
using namespace cf::card;
enum { CATE_COUNTER, CATE_BLOCK, GEG_LOST, TIKI_BUILD, KIND_N };
inline const char *name(int k) {
	static const char *N[KIND_N] = { "카테 역습(깊은 데서 막 뺏음·앞에 한 명)", "카테 깊은 수비(상대 공 중앙)", "게겐 역압박(상대 진영에서 막 뺏김)", "티키 빌드업(우리 공·가까운 동료)" };
	return N[k];
}
inline unsigned long long xs(unsigned long long &s) { s ^= s >> 12; s ^= s << 25; s ^= s >> 27; return s * 0x2545F4914F6CDD1Dull; }
inline int tactic_kind(int tac, unsigned long long &r) { return tac == 0 ? GEG_LOST : tac == 1 ? TIKI_BUILD : (xs(r) % 2 ? CATE_COUNTER : CATE_BLOCK); }
struct Slot { int dlo, dhi, ref, near; };   // 깊이 범위 · ref ≥ 0 이면 그 슬롯(먼저 놓인 우리·−2 = 공)에서 near 칸 안
inline bool setup(State &s, int team, int kind, unsigned long long &r) {
	if (s.phase != PLAY)
		return false;
	std::vector<int> me, op;
	for (const Player &p : s.players)
		if (p.placed() && !is_goal(p.pos))
			(p.team == team ? me : op).push_back(p.uid);
	if (me.size() < 3 || op.size() < 3)
		return false;
	bool used[NT] = {};
	for (const Player &p : s.players)
		if (p.placed() && is_goal(p.pos))
			used[idx(p.pos)] = true;
	auto tile = [&](int d, int y) { return V2{ team == HOME ? d : W - 1 - d, y }; };
	V2 ball{ 0, 0 };
	auto put = [&](int uid, int dlo, int dhi, const V2 *ref, int near) {
		dlo = std::max(1, dlo), dhi = std::min(W - 2, std::max(dlo, dhi));
		V2 best = UNPLACED;
		for (int k = 0; k < 200; k++) {
			const V2 t = tile(dlo + int(xs(r) % (dhi - dlo + 1)), int(xs(r) % H));
			if (used[idx(t)])
				continue;
			if (ref && k < 150 && (manhattan(t, *ref) > near || manhattan(t, *ref) < 1))
				continue;
			best = t;
			break;
		}
		if (best.x < 0)
			for (int k = 0; k < NT && best.x < 0; k++) {
				const V2 t{ k % W, k / W };
				if (!used[k] && !is_goal(t) && t.x >= 1 && t.x <= W - 2)
					best = t;
			}
		used[idx(best)] = true;
		s.players[uid].pos = best;
		return best;
	};
	// 섞기 (누가 어느 자리인지 무작위)
	for (auto *v : { &me, &op })
		for (size_t i = v->size(); i > 1; i--)
			std::swap((*v)[i - 1], (*v)[xs(r) % i]);
	int owner = -1, turn = team, first_touch = 1, fresh = 0;
	const int nm = int(me.size()), no = int(op.size());
	if (kind == CATE_COUNTER) {   // 우리가 깊은 데서 막 뺏음 · 상대는 올라와 있음 · 앞에 한 명 남아 있음 → 길게 한 번에
		ball = put(me[0], 2, 3, nullptr, 0);
		const V2 out = put(me[1], 5, 7, &ball, 4);   // 앞에 남은 선수 (킥 범위 4 안)
		(void)out;
		put(me[2], 1, 3, &ball, 2);
		if (nm > 3)
			put(me[3], 1, 2, nullptr, 0);
		put(op[0], 3, 4, &ball, 2);   // 막 뺏긴 상대
		put(op[1], 2, 5, nullptr, 0);
		put(op[2], 3, 5, nullptr, 0);
		if (no > 3)
			put(op[3], 6, 8, nullptr, 0);
		owner = me[0], turn = team, fresh = 1;
	} else if (kind == CATE_BLOCK) {   // 상대 공이 중앙 · 우리는 내려앉음 + 앞에 한 명
		ball = put(op[0], 5, 6, nullptr, 0);
		put(op[1], 4, 6, &ball, 3);
		put(op[2], 4, 7, nullptr, 0);
		if (no > 3)
			put(op[3], 6, 8, nullptr, 0);
		put(me[0], 1, 3, nullptr, 0);
		put(me[1], 1, 3, nullptr, 0);
		put(me[2], nm > 3 ? 1 : 5, nm > 3 ? 3 : 7, nullptr, 0);
		if (nm > 3)
			put(me[3], 5, 7, nullptr, 0);
		owner = op[0], turn = opponent(team), first_touch = 0;
	} else if (kind == GEG_LOST) {   // 상대 진영에서 막 뺏김 · 우리 둘이 공 곁 → 곧바로 되뺏기
		ball = put(op[0], 6, 8, nullptr, 0);
		put(me[0], 5, 8, &ball, 2);
		put(me[1], 5, 8, &ball, 2);
		put(me[2], 4, 6, &ball, 4);
		if (nm > 3)
			put(me[3], 3, 5, nullptr, 0);
		put(op[1], 5, 8, &ball, 3);
		put(op[2], 5, 8, nullptr, 0);
		if (no > 3)
			put(op[3], 4, 7, nullptr, 0);
		owner = op[0], turn = opponent(team), fresh = 1;
	} else {   // TIKI_BUILD: 우리 공 · 동료 둘이 2칸 안 · 상대는 앞을 막음
		ball = put(me[0], 3, 5, nullptr, 0);
		put(me[1], 2, 6, &ball, 2);
		put(me[2], 2, 6, &ball, 2);
		if (nm > 3)
			put(me[3], 3, 7, &ball, 3);
		put(op[0], 4, 7, &ball, 2);
		put(op[1], 5, 8, nullptr, 0);
		put(op[2], 5, 8, nullptr, 0);
		if (no > 3)
			put(op[3], 6, 8, nullptr, 0);
		owner = me[0], turn = team, first_touch = 0;
	}
	for (Player &p : s.players)
		p.stance = p.tai = p.aut = p.acted = 0;
	const Player &o = s.players[owner];
	s.ball_owner = owner, s.keeper = -1, s.turn_team = turn, s.pts = POINTS_PER_TURN;
	s.role[o.team] = R_ATK, s.role[opponent(o.team)] = R_DEF;
	s.touch_team = o.team, s.touch_mask = 1 << owner;
	if (!first_touch)   // 이미 한 번 돌린 공 (뺏은 직후 아님)
		for (const Player &p : s.players)
			if (p.team == o.team && p.uid != owner && p.placed() && !is_goal(p.pos)) {
				s.touch_mask |= 1 << p.uid;
				break;
			}
	s.poss_turn = fresh ? s.turn_count : s.turn_count - 4;
	s.hold = act_power(s, o, U_DRIBBLE);
	return true;
}
}   // namespace scen
