// 전술 대본 — 전술마다 덤 하나 (아래 표) + 망의 이 팀 전술 입력(g_team_tac). 규칙은 하나도 바꾸지 않는다(AI 버릇만). card_az.cpp search() 뿌리가 g_tac_score 로 부른다:
// 점수가 높은 수 넷은 꼭 탐색 · 탐색 값 + 세기(TAC_W) × 점수가 가장 높은 수를 둔다 · 이번 차례 골과 상대 다음 차례 골 막기가 먼저.
#include <algorithm>
#include <cmath>
#include <cstring>

#include "card_az.h"
#include "card_hash.h"
#include "card_tactic.h"

namespace cf {
namespace card {
namespace az {

static int g_meaning_rule = 5;   // 의미 없이 두지 않기 비트 (1 A · 4 C · 16 E 되풀이) — 기본 = A·C (2 B = 차례 끝에 키퍼만 남음 — 한 차례 행동 하나라 없앰 12-27)

namespace {

// ---------- 전술 = 덤 하나씩 (12-27 대표님 · 카테만 둘) ----------
//          뺏기면                                   가지면
// 게겐     전원 상대 진영 높은 줄에서 공으로 달려들어 뺏기        (망만)
// 티키     (망만)                                   짧은 패스 · 공 없는 선수는 짧은 패스를 받을 수 있는 자리로
// 카테     전원 뒤로 내려서 수비                       가장 빨리 슛
// 균형     (망만)                                   (망만)
// 점수 = 그 수로 그 전술다워진 만큼 (phi 앞뒤 차 · score). 탐색 값에 세기를 곱해 더한다. 그 밖(자리·키퍼·때)은 망이 배운다
inline int depth(int team, V2 t) { return team == HOME ? t.x : W - 1 - t.x; }   // 우리 골대 쪽 끝 0 → 상대 끝 W − 1
int g_slot1[PLAYERS] = {};   // 자리 + 1 (0 = 없음 · set_slot — 게임만)
int g_pref1[PLAYERS] = {};   // 선호 묶음 + 1 (0 = 없음 · set_pos_pref — 선수 모드만)
int g_fix1[PLAYERS] = {};   // 정해 준 자리 + 1 (0 = 없음 · fix_slot — 감독이 바꾼 자리 · 지친 선수를 골대로 · 게임만)

} // namespace

// ---------- 실점 위기 막기 (12-12 사용자 「실제 축구처럼」 — 압박 → 커버 → 균형 — 가장 가까운 1~2명만) ----------
// 위기 = 상대 공일 때 ① 상대 공 임자가 다음 차례 첫 수로 슛하면 골 (엔진 apply 로 그대로 둬 봄) ② 우리 마지막 필드 선수보다 우리 골대 쪽에 선 상대에게
//   공 임자 패스가 닿음 (ball_can_reach — 침투 판정과 같은 길 검사). 막는 선수 = ① 공 임자에게 · ② 그 상대에게 가장 가까운 우리 필드 선수 (키퍼·골대 칸 빼고 · 같은 거리 uid 순)
bool ball_can_reach(const State &s, int uid, V2 d);
static thread_local uint32_t g_cr_hash = 0;
static thread_local int g_cr_team = -1, g_cr_n = 0, g_cr_uid[2], g_cr_at[2][2];
// 상대(1 − team)가 지금 공 임자로 다음 차례 첫 수에 슛하면 골인가 (엔진 apply 로 그대로 둬 봄)
static bool shot_scores(const State &s, int team) {
	if (s.phase != PLAY || s.ball_owner < 0 || s.players[s.ball_owner].team == team)
		return false;
	const int opp = 1 - team, bo = s.ball_owner;
	State t = s;
	t.turn_team = opp, t.keeper = -1, t.used = 0;
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	g_events = nullptr, g_path = nullptr;
	bool goal = false;
	for (int k = 0; k < GOAL_N && !goal; k++) {
		State u = t;
		goal = apply_action(u, Action{ A_SHOT, bo, goal_tile(team, k) }) && u.goals[opp] > s.goals[opp];
	}
	g_events = ev, g_path = gp;
	return goal;
}
static bool g_keeper_rule = true;   // 키퍼 의미 있는 수만 (측정 도구가 끄고 「고치기 전」을 잼)
void set_keeper_rule(bool on) { g_keeper_rule = on, g_cr_hash = 0; }
int crisis_guards(const State &s, int team, int uid_out[2], V2 at_out[2]) {
	if (s.phase != PLAY || team < 0 || team > 1 || s.ball_owner < 0 || s.players[s.ball_owner].team == team)
		return 0;
	const uint32_t h = state_hash(s);
	if (!(h == g_cr_hash && team == g_cr_team)) {
		g_cr_hash = h, g_cr_team = team, g_cr_n = 0;
		const int opp = 1 - team, bo = s.ball_owner;
		V2 threat[2];
		bool behind[2] = {};   // ② 수비 뒤 공간 = 키퍼도 후보 (스위퍼 키퍼 — 12-12 사용자 「의미 있이 나가는 건 완전 좋지」)
		int nt = 0;
		if (shot_scores(s, team))   // ① 슛하면 골 — 키퍼는 골대에 남는 것이 막기 (후보 아님)
			threat[nt++] = s.players[bo].pos;
		{   // ② 마지막 줄 뒤 상대에게 패스가 닿음 (가장 깊은 하나)
			int last = W;   // 우리 마지막 필드 선수 깊이 (우리 쪽에서 본 깊이 — 작을수록 우리 골대 쪽)
			for (const Player &q : s.players)
				if (q.placed() && q.team == team && !is_goal(q.pos))
					last = std::min(last, depth(team, q.pos));
			int best = -1;
			for (const Player &q : s.players)
				if (q.placed() && q.team == opp && q.uid != bo && !is_goal(q.pos) && depth(team, q.pos) < last && ball_can_reach(s, q.uid, q.pos) &&
						(best < 0 || depth(team, q.pos) < depth(team, s.players[best].pos)))
					best = q.uid;
			if (best >= 0 && nt < 2)
				behind[nt] = g_keeper_rule, threat[nt++] = s.players[best].pos;
		}
		for (int i = 0; i < nt; i++) {
			int pick = -1, pd = 1 << 20;
			for (const Player &q : s.players) {
				const bool kp = g_slot1[q.uid] == 1;
				if (!q.placed() || q.team != team || (kp ? !behind[i] : is_goal(q.pos)) || (g_cr_n && g_cr_uid[0] == q.uid))
					continue;
				const int d = manhattan(q.pos, threat[i]);
				if (d < pd)
					pd = d, pick = q.uid;   // uid 오름차순으로 돌므로 같은 거리 = 작은 uid
			}
			if (pick >= 0)
				g_cr_uid[g_cr_n] = pick, g_cr_at[g_cr_n][0] = threat[i].x, g_cr_at[g_cr_n][1] = threat[i].y, g_cr_n++;
		}
	}
	for (int i = 0; i < g_cr_n; i++) {
		if (uid_out)
			uid_out[i] = g_cr_uid[i];
		if (at_out)
			at_out[i] = V2{ g_cr_at[i][0], g_cr_at[i][1] };
	}
	return g_cr_n;
}
// 막는 수인가: 막는 선수가 위기 칸으로 다가가는 이동 · 곁에서 태클
static bool block_move(const State &s, const Action &a, const int g[2], const V2 at[2], int n) {
	for (int i = 0; i < n; i++)
		if (a.uid == g[i])
			return (a.t == A_MOVE && manhattan(a.dest, at[i]) < manhattan(s.players[a.uid].pos, at[i])) || (a.t == A_TACKLE && manhattan(s.players[a.uid].pos, at[i]) <= 1);
	return false;
}
static float g_guard_eps = GUARD_EPS;
void set_guard_eps(float e) { g_guard_eps = e; }
bool crisis_pick(const State &s, const void *net, Action &a, unsigned uid_mask) {
	if (goal_path(s, a))   // 넣을 골은 넣는다 (12-27)
		return false;
	if (s.phase != PLAY || s.ball_owner < 0)
		return false;
	const int team = s.turn_team;
	int g[2];
	V2 at[2];
	const int n = crisis_guards(s, team, g, at);
	if (!n || block_move(s, a, g, at, n))
		return false;
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	g_events = nullptr, g_path = nullptr;
	State c = s;
	const bool cok = apply_action(c, a);
	const float vc = !cok ? -2.0f : net ? state_value(c, team, net) : 0.0f;
	const bool c_hole = cok && shot_scores(c, team);
	std::vector<Action> v;
	enumerate_actions(s, v);
	int best = -1;
	float bv = -1e9f;
	for (size_t i = 0; i < v.size(); i++) {
		if ((uid_mask && !(uid_mask >> v[i].uid & 1u)) || !block_move(s, v[i], g, at, n))
			continue;
		State u = s;
		if (!apply_action(u, v[i]))
			continue;
		const float vu = net ? state_value(u, team, net) : 0.0f;
		if (vu < vc - g_guard_eps || (shot_scores(u, team) && !c_hole))   // 상한: 값이 허용 폭보다 더 떨어지거나 그 수로 상대 슛 골이 새로 열림 = 안 둠
			continue;
		if (vu > bv)
			bv = vu, best = int(i);
	}
	g_events = ev, g_path = gp;
	if (best < 0)
		return false;
	a = v[size_t(best)];
	return true;
}
// ---------- 키퍼는 의미 있는 수만 (12-12 사용자 「한 턴에 최대 3명만 할 수 있는데 … 키퍼가 의미 없이 나가는 게 이상한 거임. 의미 있이 나가는 건 완전 좋지」) ----------
// AI 행동이지 규칙이 아님 · 잠그지 않음. 키퍼 자리(포메이션 자리 0) 선수에게 쓰는 수는 아래일 때만 — 아니면 그 행동은 필드 선수 몫:
//   ① 공을 얻음 (태클·루즈볼·패스 끊기 — 그 수 뒤 공이 우리 팀으로) · 실제 축구: 키퍼가 나와 공을 먼저 잡음 (노이어식 스위퍼 키퍼)
//   ② 실점 위기 막기 — 수비 뒤 공간 위기(crisis ②)에 키퍼가 가장 가까운 막는 선수이고 막는 수 (새로 슛 골을 열지 않음 · 스위퍼 키퍼)
//   ③ 공을 쥐면 배급 = 패스 (드리블로 나가기 아님 — 실제 축구 키퍼는 손·발 배급)
//   ④ 골대 밖에 있으면 골대 칸으로 돌아오는 이동 (나간 뒤 제자리로 — 골대가 빈 채 두지 않음)
int keeper_of(const State &s, int team) {
	for (int i = 0; i < PER_TEAM; i++) {
		const int u = team * PER_TEAM + i;
		if (u >= 0 && u < PLAYERS && g_slot1[u] == 1 && s.players[u].placed() && s.players[u].team == team)
			return u;
	}
	return -1;
}
int keeper_meaning(const State &s, const Action &a) {
	if (a.t == A_END || a.uid < 0 || a.uid >= PLAYERS || g_slot1[a.uid] != 1 || s.phase != PLAY)
		return -1;   // 키퍼 수 아님
	const Player &p = s.players[a.uid];
	const int team = p.team;
	if (s.ball_owner == a.uid) {   // 골대 칸에서는 킥이든 드리블이든 공을 골대 밖으로 내보내는 수면 뜻 있음
		const bool boxed = is_goal_of(team, p.pos);
		return a.t == A_PASS || (boxed && (a.t == A_SHOT || (a.t == A_DRIBBLE && !is_goal_of(team, a.dest)))) ? 3 : 0;
	}
	if (a.t == A_MOVE) {
		if (is_goal_of(team, a.dest))
			return is_goal_of(team, p.pos) ? 0 : 4;
	}
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	g_events = nullptr, g_path = nullptr;
	State u = s;
	const bool ok = apply_action(u, a);
	g_events = ev, g_path = gp;
	if (!ok)
		return 0;
	const bool ours0 = s.ball_owner >= 0 && s.players[s.ball_owner].team == team;
	const bool ours1 = u.ball_owner >= 0 && u.players[u.ball_owner].team == team;
	if (!ours0 && ours1)
		return 1;
	int g[2];
	V2 at[2];
	const int n = crisis_guards(s, team, g, at);
	if (n && block_move(s, a, g, at, n) && !(shot_scores(u, team) && !shot_scores(s, team)))
		return 2;
	return 0;
}
// 시간 한도가 있으면 수 목록을 띄엄띄엄 돈다 — 도중에 끊겨도 앞 번호 선수 수만 보지 않게 (없으면 1 = 목록 순서 그대로)
static size_t clock_step(size_t n) { return MoveClock::on() && n % 97 ? 97 : 1; }
bool keeper_pick(const State &s, const void *net, Action &a, unsigned uid_mask) {
	if (!g_keeper_rule || s.phase != PLAY || keeper_meaning(s, a) != 0)
		return false;   // 키퍼 수가 아니거나 의미 있는 수 = 그대로
	const int team = s.turn_team;
	std::vector<Action> v;
	enumerate_actions(s, v);
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	g_events = nullptr, g_path = nullptr;
	int best = -1;
	float bv = -1e9f;
	const size_t step = clock_step(v.size());
	for (size_t j = 0; j < v.size(); j++) {
		const size_t i = j * step % v.size();
		if ((uid_mask && !(uid_mask >> v[i].uid & 1u)) || keeper_meaning(s, v[i]) == 0)
			continue;
		if (best >= 0 && MoveClock::late())
			break;
		State u = s;
		if (!apply_action(u, v[i]))
			continue;
		const float vu = net ? state_value(u, team, net) : 0.0f;
		if (vu > bv)
			bv = vu, best = int(i);
	}
	g_events = ev, g_path = gp;
	if (best < 0)
		return false;   // 다른 수가 없음 (키퍼 혼자 둘 수 있는 판) = 그대로
	a = v[size_t(best)];
	return true;
}
// 의미 없는 키퍼 수를 골랐으면 키퍼를 빼고 다시 탐색 (같은 탐색 · 같은 망 — 한 수 값보다 강함) → 위기 막기 → 그래도 안 되면 keeper_pick
bool keeper_research(const State &s, const Net &net, const Params &p0, Action &a) {
	if (goal_path(s, a))   // 넣을 골은 넣는다 (12-27)
		return false;
	if (!g_keeper_rule || s.phase != PLAY || keeper_meaning(s, a) != 0)
		return false;
	Params p = p0;
	p.uid_mask = (p0.uid_mask ? p0.uid_mask : ~0u) & ~(1u << a.uid);
	if (!p.uid_mask)   // 짚은 선수가 키퍼 하나뿐(선수 모드 동료 키 A·S·D·F) — 0 은 「모두」라 다른 선수가 두던 것 (12-15) · 키퍼 수 안에서만
		return keeper_pick(s, net.loaded() ? &net : nullptr, a, p0.uid_mask);
	const Result r = search(s, net, p);
	if (r.found && keeper_meaning(s, r.action) != 0) {
		a = r.action;
		if (p0.style.tac >= 0)
			crisis_pick(s, net.loaded() ? &net : nullptr, a, p.uid_mask);
		return true;
	}
	return keeper_pick(s, net.loaded() ? &net : nullptr, a, p0.uid_mask);
}
// ---------- 의미 없이 두지 않기 (12-12) ----------
static int m_depth(int team, V2 t) { return team == HOME ? t.x : W - 1 - t.x; }
MFeat meaning_feat(const State &s, int T) {
	MFeat f;
	if (s.phase != PLAY)
		return f;
	const int O = opponent(T);
	const int bt = s.ball_team();
	f.own = bt == T;
	f.goalie = s.goalie(T) >= 0;
	std::vector<Action> v;
	bool seen[2][NT];
	for (int t = 0; t < 2; t++) {
		memset(seen, 0, sizeof(seen));
		State o = s;
		o.turn_team = t, o.used = 0;
		enumerate_actions(o, v);
		for (const Action &a : v) {
			if (a.t == A_SHOT)
				(t == T ? f.shotT : f.shotO)++;
			else if (a.t == A_PASS && in_bounds(a.dest) && !seen[0][idx(a.dest)])
				seen[0][idx(a.dest)] = true, (t == T ? f.passT : f.passO)++;
			else if (t == O && a.t == A_DRIBBLE && a.uid == s.ball_owner && in_bounds(a.dest) && !seen[1][idx(a.dest)])
				seen[1][idx(a.dest)] = true, f.reachO++;
		}
	}
	if (bt == O && s.ball_owner >= 0) {
		int g[2];
		V2 at[2];
		f.crisis = crisis_guards(s, T, g, at);
		for (const Player &q : s.players)
			if (q.placed() && q.team == T && !is_goal(q.pos))
				f.pressD = std::min(f.pressD, manhattan(q.pos, s.players[s.ball_owner].pos));
		f.ohold = s.hold;
	}
	if (bt == T && s.ball_owner >= 0)
		f.bdepth = m_depth(T, s.players[s.ball_owner].pos);
	return f;
}
static int m_improved(const MFeat &a, const MFeat &b) {
	int m = 0;
	const bool def = !a.own && !b.own;
	if (b.shotT > a.shotT && b.own) m |= 1;
	if (a.own && b.own && b.passT > a.passT) m |= 2;
	if (a.own && b.own && b.bdepth > a.bdepth) m |= 4;
	if (b.shotO < a.shotO) m |= 8;
	if (def && b.crisis < a.crisis) m |= 16;
	if (def && b.pressD < a.pressD) m |= 32;
	if (def && b.passO < a.passO) m |= 64;
	if (def && b.reachO < a.reachO) m |= 128;
	if (!a.goalie && b.goalie) m |= 256;
	if (def && b.ohold < a.ohold) m |= 512;
	return m;
}
static int m_worsened(const MFeat &a, const MFeat &b) {
	int m = 0;
	if (b.shotO > a.shotO) m |= 1;
	if (!a.own && !b.own && b.crisis > a.crisis) m |= 2;
	if (a.goalie && !b.goalie) m |= 4;
	if (a.own && !b.own) m |= 8;
	return m;
}
Meaning judge_meaning(const State &s, const State &u, const Action &a, int T, const MFeat &f0) {
	Meaning j;
	if (a.t == A_SHOT || u.goals[T] != s.goals[T]) {
		j.cls = MN_SHOTG;
		return j;
	}
	const bool own0 = s.ball_team() == T;
	const bool own1 = u.phase == PLAY ? u.ball_team() == T : false;
	if (!own0 && own1) {
		j.cls = MN_GAIN;
		return j;
	}
	const MFeat f1 = meaning_feat(u, T);
	j.imp = m_improved(f0, f1);
	j.wor = m_worsened(f0, f1);
	if (own0 && !own1 && u.phase == PLAY) {
		j.cls = MN_LOSE;
		return j;
	}
	if (j.imp) {
		j.cls = MN_REAL;
		return j;
	}
	j.cls = MN_NULL;
	return j;
}
Meaning act_meaning(const State &s, const Action &a) {
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	g_events = nullptr, g_path = nullptr;
	Meaning j;
	State u = s;
	if (s.phase == PLAY && apply_action(u, a))
		j = judge_meaning(s, u, a, s.turn_team, meaning_feat(s, s.turn_team));
	g_events = ev, g_path = gp;
	return j;
}
void set_meaning_rule(int m) { g_meaning_rule = m; }
static bool m_real(int cls) { return cls == MN_SHOTG || cls == MN_GAIN || cls == MN_REAL; }
bool meaning_pick(const State &s, const void *net, Action &a, unsigned uid_mask) {
	if (goal_path(s, a))   // 넣을 골은 넣는다 (12-27)
		return false;
	if (!g_meaning_rule || s.phase != PLAY || a.t == A_END)   // 그만 = 체력을 아끼는 선택
		return false;
	const int T = s.turn_team;
	const int km = keeper_meaning(s, a);
	if (km > 0)
		return false;   // 의미 있는 키퍼 수
	int cg[2];
	V2 cat[2];
	const int cn = crisis_guards(s, T, cg, cat);
	if (cn && block_move(s, a, cg, cat, cn))
		return false;   // 위기 막는 수
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	g_events = nullptr, g_path = nullptr;
	const MFeat f0 = meaning_feat(s, T);
	State ua = s;
	const bool aok = apply_action(ua, a);
	const Meaning ja = aok ? judge_meaning(s, ua, a, T, f0) : Meaning{};
	const float va = !aok ? -2.0f : net ? state_value(ua, T, net) : 0.0f;
	Style sty;
	sty.tac = g_team_tac[T];
	if (aok && g_tac_score(s, a, sty) > 0.0f) {   // 전술 두 줄에 맞는 수 = 의미 있음
		g_events = ev, g_path = gp;
		return false;
	}
	const bool want_a = (g_meaning_rule & 1) && ja.cls == MN_NULL;
	const bool want_c = (g_meaning_rule & 4) && ja.cls == MN_NULL && (ja.wor & 7);
	if (!want_a && !want_c) {
		g_events = ev, g_path = gp;
		return false;
	}
	std::vector<Action> v;
	enumerate_actions(s, v);
	struct C { size_t i; float val; };
	std::vector<C> cand;
	std::vector<State> after(v.size());
	const size_t step = clock_step(v.size());
	for (size_t j = 0; j < v.size() && !MoveClock::late(AFTER_MS * 0.5); j++) {
		const size_t i = j * step % v.size();
		if (uid_mask && !(uid_mask >> v[i].uid & 1u))
			continue;
		if (v[i].t == a.t && v[i].uid == a.uid && v[i].dest == a.dest)
			continue;
		if (km != 0 && keeper_meaning(s, v[i]) == 0)
			continue;   // 의미 없는 키퍼 수는 대안이 아님 (keeper_pick 과 같음) — 고른 수가 이미 의미 없는 키퍼 수(키퍼만 둘 수 있음)면 덜 나쁜 키퍼 수(C)는 됨
		after[i] = s;
		if (!apply_action(after[i], v[i]))
			continue;
		cand.push_back({ i, net ? state_value(after[i], T, net) : 0.0f });
	}
	std::stable_sort(cand.begin(), cand.end(), [](const C &x, const C &y) { return x.val > y.val; });
	int pick = -1;
	// 값 매기기는 고르기 몫의 절반까지 · 나머지 절반에 뜻을 가린다 — 시계가 다 되면 거기까지 본 것으로 (못 찾았으면 고른 수 그대로)
	// A: 실질 이득 수 (값 ≥ 고른 수 − TAC_EPS)
	if (want_a) {
		const float floor = va - TAC_EPS;
		for (const C &c : cand) {
			if (c.val < floor || MoveClock::late())
				break;
			const Meaning j = judge_meaning(s, after[c.i], v[c.i], T, f0);
			if (m_real(j.cls) && !(j.wor & 7)) {
				pick = int(c.i);
				break;
			}
		}
	}
	// C: 해롭지 않은 수 (값 ≥ 고른 수 − GUARD_EPS)
	if (pick < 0 && want_c) {
		for (const C &c : cand) {
			if (c.val < va - GUARD_EPS || MoveClock::late())
				break;
			const Meaning j = judge_meaning(s, after[c.i], v[c.i], T, f0);
			if (!(j.wor & 7)) {
				pick = int(c.i);
				break;
			}
		}
	}
	// C 마지막: 해롭지 않은 수가 없으면 덜 해로운 수 — 해로움 가짓수 적게 · 골대를 비우는 키퍼는 골대 곁 칸(골대 칸에서 가까운 칸)
	if (pick < 0 && want_c) {
		auto bad = [&](const Action &x, int wor) {
			int b = __builtin_popcount(unsigned(wor & 7)) * 16;
			if (wor & 4)
				b += manhattan(x.dest, s.players[x.uid].pos);   // 골대 칸에서 떠난 거리
			return b;
		};
		int best = bad(a, ja.wor);
		float bv = va;
		for (const C &c : cand) {
			if (c.val < va - GUARD_EPS || MoveClock::late())
				break;
			const Meaning j = judge_meaning(s, after[c.i], v[c.i], T, f0);
			const int b = bad(v[c.i], j.wor);
			if (b < best || (b == best && pick >= 0 && c.val > bv))
				best = b, bv = c.val, pick = int(c.i);
		}
	}
	g_events = ev, g_path = gp;
	if (pick < 0)
		return false;
	a = v[size_t(pick)];
	return true;
}
namespace {

constexpr float GOAL_ACT = 9.0f;

// 우리 필드 선수 = 놓였고 골대 칸·키퍼 자리가 아님
bool field_of(const Player &q, int team) { return q.placed() && q.team == team && !is_goal(q.pos) && g_slot1[q.uid] != 1; }

// t 가 from 보다 상대 골대에서 멂
bool backward(int team, V2 from, V2 t) { return goal_dist(opponent(team), t) > goal_dist(opponent(team), from); }

// 공 가진 상대가 다음에 땅볼로 안전하게 줄 수 있는 선수 수 — 킥 힘이 우리 몸·존에 안 지는 칸만 밟아 범위 안에 닿는 받을 선수
int safe_lanes(const State &s, int team) {
	const Player &o = s.players[s.ball_owner];
	const int range = std::min(act_range(s, o, C_KICK), LONG_PASS_MIN - 1), pow = act_power(s, o, U_PASS);
	bool shut[W * H] = {}, seen[W * H] = {};
	for (const Player &m : s.players)
		if (m.placed() && m.team == team) {
			shut[m.pos.y * W + m.pos.x] |= def_now(m) > pow;
			V2 z[ZONE_N];
			for (int k = def_now(m) > pow ? zone_tiles(s, m, z) : 0; k-- > 0;)
				shut[z[k].y * W + z[k].x] = true;
		}
	V2 q[W * H] = { o.pos };   // 넓이 우선 (걸음 수 = 거리)
	int step[W * H] = {}, n = 0;
	seen[o.pos.y * W + o.pos.x] = true;
	for (int i = 0, e = 1; i < e; i++)
		for (const V2 &d : DIRS) {
			const V2 t = q[i] + d;
			const int k = t.y * W + t.x, from = q[i].y * W + q[i].x;
			if (!in_bounds(t) || seen[k] || shut[k] || step[from] >= range)
				continue;
			seen[k] = true, step[k] = step[from] + 1, q[e++] = t;
			for (const Player &m : s.players)
				n += m.placed() && m.team != team && m.uid != o.uid && m.pos == t;
		}
	return n;
}

// 그 전술다운 정도 (클수록 그 전술) — 머리 표 네 칸이 여기 한 곳. 티키의 뺏기면 · 게겐의 가지면 · 균형 = 늘 0 (망만)
float phi(const State &s, int team, int tac) {
	const V2 ball = s.players[s.ball_owner].pos;
	const bool ours = s.ball_team() == team;
	float v = 0.0f;
	if (tac == 2 && ours) {   // 카테 · 가지면: 가장 빨리 슛 — 공 임자나 바로 받을 동료(한 번 더 걸림)가 킥이 골대에 닿기까지 남은 칸
		int best = 99;
		for (const Player &q : s.players)
			if (q.placed() && q.team == team && (q.uid == s.ball_owner || ball_can_reach(s, q.uid, q.pos)))
				best = std::min(best, std::max(0, goal_dist(opponent(team), q.pos) - act_range(s, q, C_KICK)) + (q.uid != s.ball_owner));
		return -float(best);
	}
	float press = -999.0f;
	int near = 99;   // 공까지 가장 가까운 거리
	for (const Player &q : s.players) {
		if (!field_of(q, team))
			continue;
		const int d = manhattan(q.pos, ball);
		near = std::min(near, d);
		if (tac == 0 && !ours)   // 게겐 · 뺏기면: 전원 높은 줄(상대 진영까지 모자란 칸) · 가장 가까운 한 명은 공으로(닿는 거리 · 체력 남음 = 존·태클 가능) · 나머지는 줄 길 막기
			v -= float(std::max(0, W / 2 - depth(team, q.pos))), press = std::max(press, (zone_on(s, q) && d <= act_range(s, q, C_MOVE) + 1 ? 3.0f : 0.0f) - 4.0f * float(d));   // 4 × 거리 = 더 먼 선수의 존은 안 침
		else if (tac == 1 && ours)   // 티키 · 가지면: 공보다 뒤가 아닌 곳에서 짧은 패스(2칸 안)를 받을 수 있는 동료
			v += q.uid != s.ball_owner && d <= 2 && !backward(team, ball, q.pos) && ball_can_reach(s, q.uid, q.pos) ? 2.0f : 0.0f;
		else if (tac == 2) {   // 카테 · 뺏기면: 전원 골대 앞 뒤 1/3 로 — 구석 줄(맨 위·아래)은 골대 앞이 아니라 1칸 모자람 (12-31 대표님 「구석지로 간다」) · 1칸 0.25점 (1점이면 앞에 받을 동료가 없어 뺏고도 못 쏜다 — 12-28)
			// 공이 상대 진영이면 (01-01 대표님 「멍청해서」): 이번에 공에 닿는 선수는 물러나도 덤 없음 · 그 줄보다 더 뒤도 모자람 (압박하다 물러남 37 → 8 % · 깊은 선수가 더 뒤로 11 → 3 %)
			const bool far = depth(team, ball) >= W / 2;
			const int off = depth(team, q.pos) - (W / 3 - 1);
			if (!far || !zone_on(s, q) || d > act_range(s, q, C_MOVE) + 1)
				v -= 0.25f * float((far ? std::abs(off) : std::max(0, off)) + (q.pos.y == 0 || q.pos.y == H - 1));
		}
	}
	if (tac == 0 && !ours)
		v += press + 3.0f * float(near) - 2.0f * float(safe_lanes(s, team));
	return v;
}

// 수 하나의 전술 점수 = 그 수로 그 전술다워진 만큼. 전술의 목표 행동(게겐 뺏음 · 티키 뒤로 안 가는 짧은 패스 · 카테 슛)은 가장 높게 (0 = 상관없음)
float score(const State &s, const Action &a, const Style &st) {
	if (s.phase != PLAY || s.ball_owner < 0 || a.uid < 0 || a.uid >= PLAYERS || a.t == A_END || st.tac < 0 || st.tac >= TAC_N)
		return 0.0f;
	const Player &p = s.players[a.uid];
	const int team = s.turn_team, tac = st.tac;
	const bool had = s.ball_team() == team;
	if (p.team != team || !p.placed() || (!had && !field_of(p, team)))
		return 0.0f;   // 골대에 선 선수가 나가는 것은 망이 정한다
	if (tac == 2 && a.t == A_SHOT)
		return GOAL_ACT;
	State u = s;
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	g_events = nullptr, g_path = nullptr;
	const bool ok = apply_action(u, a);
	g_events = ev, g_path = gp;
	if (!ok || u.phase != PLAY || u.ball_owner < 0)
		return 0.0f;
	const bool has = u.ball_team() == team;
	if (had != has)
		return has && tac == 0 ? GOAL_ACT : 0.0f;
	if (tac == 1 && a.t == A_PASS)
		return manhattan(p.pos, a.dest) <= 2 && !backward(team, p.pos, a.dest) ? GOAL_ACT : 0.0f;   // 뒤로 돌리는 패스는 덤 없음 (망이 정한다)
	if (tac == 1 && a.t != A_MOVE)
		return 0.0f;
	// 못 뺏은 태클도 홀드을 깎는다 (게겐 — 다음 동료가 뺏게)
	return phi(u, team, tac) - phi(s, team, tac) + (tac == 0 && !had ? 2.0f * float(s.hold - u.hold) : 0.0f);
}

// 시작 대형 점수: 그 전술 자리 칸(formation_of)에서 벗어난 칸 수
float form_score(const State &, int, const V2 tiles[PER_TEAM], const Style &st) {
	Slot sl[PER_TEAM];
	formation_of(st.tac, sl);
	int off = 0;
	for (const Slot &q : sl) {
		int d = 99;
		for (int i = 0; i < PER_TEAM; i++)
			d = std::min(d, manhattan(q.t, tiles[i]));
		off += d;
	}
	return -float(off);
}

struct Reg {
	Reg() { g_tac_score = score, g_tac_form = form_score; }
} reg;

} // namespace

// 공이 올 수 있는 곳 (실점 위기 ② — 12-12 「패스가 닿는 칸」): 우리 공 임자(나 아님)의 킥 범위 안 · 공중볼 거리(LONG_PASS_MIN) 아래면 땅볼 길 하나가 열려 있음
//   (가장 짧은 길 가운데 상대 몸·골대 칸을 안 지나는 것 — 위아래·옆 한 칸씩)
bool ball_can_reach(const State &s, int uid, V2 d) {
	const int bo = s.ball_owner;
	if (bo < 0 || bo == uid || s.players[bo].team != s.players[uid].team)
		return false;
	const Player &o = s.players[bo];
	const int dist = manhattan(o.pos, d);
	if (dist < 1 || dist > act_range(s, o, C_KICK))
		return false;
	if (dist >= LONG_PASS_MIN)
		return true;
	bool foe[W * H] = {};
	for (const Player &q : s.players)
		if (q.placed() && q.team != o.team && in_bounds(q.pos))
			foe[q.pos.y * W + q.pos.x] = true;
	if (foe[d.y * W + d.x])
		return false;
	bool ok[W * H] = {};
	ok[o.pos.y * W + o.pos.x] = true;
	const int sx = d.x > o.pos.x ? 1 : -1, sy = d.y > o.pos.y ? 1 : -1;
	for (int ix = 0; ix <= std::abs(d.x - o.pos.x); ix++)
		for (int iy = 0; iy <= std::abs(d.y - o.pos.y); iy++) {
			const V2 t{ o.pos.x + sx * ix, o.pos.y + sy * iy };
			if ((!ix && !iy) || foe[t.y * W + t.x] || is_goal(t))
				continue;
			ok[t.y * W + t.x] = (ix && ok[t.y * W + t.x - sx]) || (iy && ok[(t.y - sy) * W + t.x]);
		}
	return ok[d.y * W + d.x];
}

// ---------- 동료 지시 (선수 모드) ----------
int order_tier(const State &s, int user, int kind, const Action &a) {
	if (a.uid < 0 || a.uid == user || a.t > A_TACKLE || s.players[a.uid].team != s.players[user].team)
		return 0;
	const int team = s.players[user].team, own = s.ball_owner, mid2 = H - 1;
	const bool ours = own >= 0 && s.players[own].team == team, theirs = own >= 0 && !ours;
	const Player &p = s.players[a.uid];
	if (kind == ORD_PASS)
		return ours && a.t == A_PASS && a.uid == own && a.dest == s.players[user].pos ? 1 : 0;
	if (kind == ORD_PRESS ? !theirs : kind == ORD_BACK ? !theirs : !ours)
		return 0;
	if (kind == ORD_PRESS) {
		if (a.t == A_TACKLE)
			return 2;
		const V2 b = s.players[own].pos;
		const int was = manhattan(p.pos, b), now = manhattan(a.dest, b);
		if (a.t != A_MOVE || is_goal(a.dest) || now >= was && now > 1)
			return 0;
		return now > 1 ? 1 : goal_dist(team, a.dest) < goal_dist(team, b) ? 3 : 2;   // 붙기 · 우리 골대 쪽에서 붙으면 길까지 막는다
	}
	if (a.t != A_MOVE && (a.t != A_DRIBBLE || kind == ORD_NEAR))
		return 0;
	const bool goal = is_goal(a.dest);
	if (kind == ORD_BACK) {   // 공과 우리 골대 사이 · 골대 가까이 (빈 골대에 서는 것도)
		const V2 b = s.players[own].pos;
		if (goal_dist(team, a.dest) >= goal_dist(team, p.pos) || (a.dest.x - p.pos.x) * (team == HOME ? 1 : -1) > 0)   // 앞으로 나가는 것은 「내려와」가 아니다
			return 0;
		return goal || goal_dist(team, a.dest) < goal_dist(team, b) ? 2 : 1;
	}
	if (goal)
		return 0;
	const int fwd = (a.dest.x - p.pos.x) * (team == HOME ? 1 : -1);
	State u = s;
	u.players[a.uid].pos = a.dest;
	const int get = a.t == A_DRIBBLE || ball_can_reach(u, a.uid, a.dest) ? 2 : 0;   // 옮긴 자리에서 패스를 받을 수 있나
	if (kind == ORD_RUN)
		return fwd <= 0 ? 0 : 1 + get + (fwd >= 2);
	if (kind == ORD_NEAR) {
		const V2 b = s.players[own].pos;
		const int now = manhattan(a.dest, b);
		return now >= manhattan(p.pos, b) ? 0 : 1 + get + (now <= 2);
	}
	const int was = std::abs(2 * p.pos.y - mid2), now = std::abs(2 * a.dest.y - mid2);   // 벌려 = 가까운 옆줄로 · 이미 옆줄이면 앞으로
	if (was == mid2)
		return now == mid2 && fwd > 0 && (2 * a.dest.y - mid2) * (2 * p.pos.y - mid2) > 0 ? 1 + get : 0;
	return now > was && (2 * a.dest.y - mid2) * (2 * p.pos.y - mid2) > 0 ? 1 + get + (now == mid2) : 0;
}

bool order_pick(const State &s, const Net *net, int user, int kind, Action &out) {
	std::vector<Action> v;
	if (s.phase != PLAY || user < 0 || s.turn_team != s.players[user].team)
		return false;
	enumerate_actions(s, v);
	std::vector<std::pair<float, Action>> c;
	for (const Action &a : v) {
		const int t = order_tier(s, user, kind, a);
		State u = s;
		if (t && apply_action(u, a))
			c.push_back({ float(t) + 0.4f * (net ? state_value(u, s.turn_team, net) : float(std::tanh(heuristic(u, s.turn_team)))), a });
	}
	if (c.empty())
		return false;
	std::stable_sort(c.begin(), c.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
	out = c[0].second;
	for (const auto &x : c)
		if (!lets_goal(s, x.second)) {
			out = x.second;
			break;
		}
	return true;
}

// ---------- 포메이션 · 자리 ----------
// 자리 표 (한 곳): [전술 + 1][자리] = 기본 묶음 · 홈 좌표 칸 (원정은 x 거울) · 자리 0 = 골대 칸 (키퍼 전용 규칙 없음)
//   12×8·5대5 (2027-01-02) = 옛 12×8·5대5 (12-15 · 09b470fd) 의 식이 전술 막대로 내던 칸 그대로 · 뜻: 자리 1 최후방 · 2 둘째 · 3 미드 · 4 공격
constexpr Slot SLOTS[TAC_N + 1][PER_TEAM] = {
	{ { RG_NONE, { 0, 3 } }, { RG_DEF, { 3, 3 } }, { RG_DEF, { 3, 6 } }, { RG_MID, { 4, 4 } }, { RG_ATK, { 5, 4 } } },   // 없음
	{ { RG_NONE, { 0, 3 } }, { RG_DEF, { 4, 3 } }, { RG_MID, { 4, 2 } }, { RG_MID, { 4, 5 } }, { RG_ATK, { 5, 4 } } },   // 게겐 — 키퍼 빼고 전원 높이
	{ { RG_NONE, { 0, 3 } }, { RG_DEF, { 3, 3 } }, { RG_MID, { 4, 3 } }, { RG_MID, { 4, 7 } }, { RG_ATK, { 5, 4 } } },   // 티키 — 축 + 폭 끝까지
	{ { RG_NONE, { 0, 3 } }, { RG_DEF, { 1, 3 } }, { RG_DEF, { 2, 3 } }, { RG_MID, { 2, 4 } }, { RG_ATK, { 5, 4 } } },   // 카테 — 골대 앞 넷 · 앞에 한 명
};
// 자리 맞는 직업 [전술 + 1][자리][직업 번호 0~15] — 0 안 맞음 · 1 보통 · 2 잘 맞음. 12-14 12×8·5대5 측정으로 채움 (옛 규칙 — 지금 규칙으로는 안 잼 · docs/전술_1213.md 직업×자리 180칸 — 64탐색 6,000판 ·
//   같은 자리 평균 대비 승률 효과가 95 % 폭의 1.5배 넘게 0 에서 먼 칸만 · 나머지 보통). 전술 없음 = 세 전술 모두 같은 쪽으로 뚜렷한 키퍼 칸만 (헌터 +21~24 · 스프린터 −13~−14 %p)
int JOB_FIT[TAC_N + 1][PER_TEAM][17];   // 16 스크리너 = 모두 1 보통 [미측정 — 12-16 새 직업, 직업×자리 표를 다시 잴 때 채운다]
struct FitInit {
	FitInit() {
		for (auto &a : JOB_FIT)
			for (auto &b : a)
				for (int &v : b)
					v = 1;
		JOB_FIT[0][0][6] = 2;   // 없음 자리 0 헌터
		JOB_FIT[0][0][10] = 0;   // 없음 자리 0 스프린터
		JOB_FIT[1][0][6] = 2;   // 게겐 자리 0 헌터
		JOB_FIT[1][0][10] = 0;   // 게겐 자리 0 스프린터
		JOB_FIT[1][1][10] = 2;   // 게겐 자리 1 스프린터
		JOB_FIT[1][1][15] = 0;   // 게겐 자리 1 엔진
		JOB_FIT[1][2][15] = 0;   // 게겐 자리 2 엔진
		JOB_FIT[1][3][15] = 0;   // 게겐 자리 3 엔진
		JOB_FIT[1][4][2] = 0;   // 게겐 자리 4(공격) 타워
		JOB_FIT[1][4][15] = 0;   // 게겐 자리 4(공격) 엔진
		JOB_FIT[2][0][6] = 2;   // 티키 자리 0 헌터
		JOB_FIT[2][0][10] = 0;   // 티키 자리 0 스프린터
		JOB_FIT[2][1][15] = 0;   // 티키 자리 1 엔진
		JOB_FIT[2][3][15] = 0;   // 티키 자리 3 엔진
		JOB_FIT[2][4][15] = 0;   // 티키 자리 4(공격) 엔진
		JOB_FIT[3][0][2] = 2;   // 카테 자리 0 타워
		JOB_FIT[3][0][6] = 2;   // 카테 자리 0 헌터
		JOB_FIT[3][0][10] = 0;   // 카테 자리 0 스프린터
		JOB_FIT[3][1][15] = 0;   // 카테 자리 1 엔진
		JOB_FIT[3][2][15] = 0;   // 카테 자리 2 엔진
		JOB_FIT[3][3][15] = 0;   // 카테 자리 3 엔진
		JOB_FIT[3][4][10] = 2;   // 카테 자리 4(공격) 스프린터
		JOB_FIT[3][4][15] = 0;   // 카테 자리 4(공격) 엔진
	}
} fit_init;

void formation_of(int tac, Slot out[PER_TEAM]) {
	std::copy(SLOTS[tac >= 0 && tac < TAC_N ? tac + 1 : 0], SLOTS[tac >= 0 && tac < TAC_N ? tac + 1 : 0] + PER_TEAM, out);
}

int job_fit(int tac, int slot, int position) {
	const int k = tac >= 0 && tac < TAC_N ? tac + 1 : 0;
	return slot >= 0 && slot < PER_TEAM && position >= 0 && position <= 16 ? JOB_FIT[k][slot][position] : 1;
}

// 직업 계열 → 묶음 (화면 선호 첫 값과 같은 규칙 — family_of): 킥·홀드 계열 = 공격 · 디펜스 계열 = 수비 · 무브·체력 계열·신입생 = 미드
int family_group(int position) {
	const int fam = family_of(position);
	return fam == ST_KICK || fam == ST_HOLD ? RG_ATK : fam == ST_DEF ? RG_DEF : RG_MID;
}
// 스탯 점수 (자리 묶음별): 키퍼 = 디펜스 · 수비 = 디펜스 · 미드 = 체력 + 킥 + 무브 + 홀드 · 공격 = 킥 + 무브 + 홀드 — 성장 + 그 계열 직업 단계
static int slot_stat(const Player &p, int group) {
	const int fam = family_of(p.position), lv = spec_lv(p);
	const int kick = p.bonus[ST_KICK] + (fam == ST_KICK ? lv : 0), def = p.bonus[ST_DEF] + (fam == ST_DEF ? lv : 0);
	const int mv = p.bonus[ST_DRIBBLE] + (fam == ST_DRIBBLE ? lv : 0), sta = p.bonus[ST_STAM] + (fam == ST_STAM ? lv : 0), hold = p.bonus[ST_HOLD] + (fam == ST_HOLD ? lv : 0);
	switch (group) {
		case RG_NONE: case RG_DEF: return 2 * def;
		case RG_MID: return sta + kick + mv + hold;
		default: return kick + mv + hold;
	}
}

void assign_slots(const State &s, int team, int tac, int slot_of_[PER_TEAM]) {
	Slot f[PER_TEAM];
	formation_of(tac, f);
	int forced[PER_TEAM];   // 선수 i → 꼭 설 자리 (정해 준 자리 · 선호 묶음 첫 자리 · −1 = 없음)
	bool taken[PER_TEAM] = {};
	for (int i = 0; i < PER_TEAM; i++) {   // 정해 준 자리(fix_slot)가 먼저
		const int k = g_fix1[team * PER_TEAM + i] - 1;
		forced[i] = k >= 0 && !taken[k] ? k : -1;
		if (forced[i] >= 0)
			taken[k] = true;
	}
	for (int i = 0; i < PER_TEAM; i++) {
		const int g = g_pref1[team * PER_TEAM + i] - 1;
		if (forced[i] >= 0 || g < RG_ATK)
			continue;
		// 고른 묶음의 첫 자리 · 없으면 골대 자리를 뺀 필드 자리 중 줄 높이가 그 묶음에 가장 가까운 자리 (공격 = 맨 앞줄 · 수비 = 맨 뒷줄 · 미드 = 그 가운데 · 같으면 앞 번호)
		int lo = W, hi = 0, best = 1 << 20;
		for (int k = 0; k < PER_TEAM; k++)
			if (f[k].group >= RG_ATK)
				lo = std::min(lo, f[k].t.x), hi = std::max(hi, f[k].t.x);
		const int want = g == RG_ATK ? 2 * hi : g == RG_DEF ? 2 * lo : lo + hi;
		for (int k = 0; k < PER_TEAM; k++) {
			const int c = f[k].group == g ? 0 : 1 + std::abs(2 * f[k].t.x - want);
			if (f[k].group >= RG_ATK && !taken[k] && c < best)
				best = c, forced[i] = k;
		}
		if (forced[i] >= 0)
			taken[forced[i]] = true;
	}
	int ix[PER_TEAM], best_sc = -(1 << 30);
	for (int i = 0; i < PER_TEAM; i++)
		ix[i] = i, slot_of_[i] = i;
	do {   // ix[i] = 선수 i 의 자리
		int sc = 0;
		bool ok = true;
		for (int i = 0; i < PER_TEAM && ok; i++) {
			const Player &p = s.players[team * PER_TEAM + i];
			ok = forced[i] < 0 ? !taken[ix[i]] : ix[i] == forced[i];
			sc += 100 * job_fit(tac, ix[i], p.position) + 50 * (f[ix[i]].group >= RG_ATK && f[ix[i]].group == family_group(p.position)) + slot_stat(p, f[ix[i]].group);
		}
		if (ok && sc > best_sc)
			best_sc = sc, std::copy(ix, ix + PER_TEAM, slot_of_);
	} while (std::next_permutation(ix, ix + PER_TEAM));
}

static float kickoff_value(const State &tmpl, int team, const Form &fm, const Form &opp, const Net &net) {
	float v = 0.0f;
	int k = 0;
	for (int first = 0; first < 2; first++) {
		State t = tmpl;
		t.first_team = t.opener = t.turn_team = first;
		t.role[first] = R_DEF;
		t.role[opponent(first)] = R_ATK;
		Form f2[2];
		f2[team] = fm, f2[opponent(team)] = opp;
		place_forms(t, f2);
		if (t.phase != PLAY)
			continue;
		v += state_value(t, team, &net), k++;
	}
	return k ? v / float(k) : -2.0f;
}

Form tune_form(const State &tmpl, int team, const Form &base, const Form &opp, const Net &net, int radius, int sweeps) {
	Form best = base;
	if (radius <= 0 || !net.loaded())
		return best;
	float bv = kickoff_value(tmpl, team, best, opp, net);
	for (int sw = 0; sw < sweeps; sw++) {
		bool moved = false;
		for (int i = 0; i < PER_TEAM; i++) {
			if (is_goal(base.t[i]))
				continue;
			for (int dx = -radius; dx <= radius; dx++)
				for (int dy = -radius; dy <= radius; dy++) {
					const V2 t{ base.t[i].x + dx, base.t[i].y + dy };
					if (std::abs(dx) + std::abs(dy) > radius || !is_own_half(HOME, t) || is_goal(t) || t == best.t[i])
						continue;
					bool used = false;
					for (int j = 0; j < PER_TEAM; j++)
						used = used || (j != i && best.t[j] == t);
					if (used)
						continue;
					Form c = best;
					c.t[i] = t;
					const float v = kickoff_value(tmpl, team, c, opp, net);
					if (v > bv + 1e-6f)
						bv = v, best = c, moved = true;
				}
		}
		if (!moved)
			break;
	}
	return best;
}

static int slot_dist(const Form &f, const Form &want) {
	int d = 0;
	for (int i = 0; i < PER_TEAM; i++)
		d += manhattan(f.t[i], want.t[i]);
	return d;
}

Form shape_form(const State &tmpl, int team, const Form &want, const Form &opp, const Net &net, float eps, int sampled, unsigned long long seed, float *v_out) {
	if (!net.loaded())
		return want;
	std::vector<Form> cand{ want };
	cand.insert(cand.end(), CAREER_FORMS, CAREER_FORMS + 3);
	float bv = -3.0f;
	Form best = search_form(tmpl, team, opp, cand, sampled, 2, true, seed, net, &bv, nullptr, nullptr);
	const float floor_v = bv - eps;
	const float vw = kickoff_value(tmpl, team, want, opp, net);
	if (vw >= floor_v) {
		if (v_out)
			*v_out = vw;
		return want;
	}
	float cur_v = bv;
	int cd = slot_dist(best, want);
	for (int sw = 0; sw < 6 && cd > 0; sw++) {
		bool moved = false;
		auto consider = [&](const Form &c) {
			const int d = slot_dist(c, want);
			if (d >= cd)
				return;
			const float v = kickoff_value(tmpl, team, c, opp, net);
			if (v >= floor_v)
				cd = d, cur_v = v, best = c, moved = true;
		};
		for (int i = 0; i < PER_TEAM; i++) {
			for (int x = 0; x < W / 2; x++)
				for (int y = 0; y < H; y++) {
					const V2 t{ x, y };
					if (manhattan(t, want.t[i]) >= manhattan(best.t[i], want.t[i]) || (is_goal(t) && !is_goal(want.t[i])))
						continue;
					bool used = false;
					for (int j = 0; j < PER_TEAM; j++)
						used = used || (j != i && best.t[j] == t);
					if (used)
						continue;
					Form c = best;
					c.t[i] = t;
					consider(c);
				}
			for (int j = i + 1; j < PER_TEAM; j++) {
				Form c = best;
				std::swap(c.t[i], c.t[j]);
				consider(c);
			}
		}
		if (!moved)
			break;
	}
	if (v_out)
		*v_out = cur_v;
	return best;
}

void set_slot(int uid, int slot) {
	if (uid >= 0 && uid < PLAYERS)
		g_slot1[uid] = slot >= 0 && slot < PER_TEAM ? slot + 1 : 0;
}
int slot_of(int uid) { return uid >= 0 && uid < PLAYERS ? g_slot1[uid] - 1 : -1; }
void clear_slots() {
	for (int &v : g_slot1)
		v = 0;
}

void fix_slot(int uid, int slot) {
	if (uid >= 0 && uid < PLAYERS)
		g_fix1[uid] = slot >= 0 && slot < PER_TEAM ? slot + 1 : 0;
}
void clear_fixes() {
	for (int &v : g_fix1)
		v = 0;
}

void set_pos_pref(int uid, int group) {
	if (uid >= 0 && uid < PLAYERS)
		g_pref1[uid] = group >= RG_ATK && group <= RG_DEF ? group + 1 : 0;
}
void clear_prefs() {
	for (int &v : g_pref1)
		v = 0;
}
int pos_pref(int uid) { return uid >= 0 && uid < PLAYERS ? g_pref1[uid] - 1 : RG_NONE; }

uint32_t pos_key(const State &s) {
	Fnv f;
	f.i(s.phase); f.i(s.turn_team); f.i(s.used); f.i(s.ball_owner); f.i(s.keeper);
	for (int t = 0; t < 2; t++)
		f.i(s.goals[t]);
	for (const Player &p : s.players)   // 칸만 (체력·홀드은 뺌 — 그것만 다른 판을 돌아도 같은 판으로 본다)
		f.v(p.pos);
	return f.h;
}

bool fresh_action(const State &s, const Action &a, const std::vector<uint32_t> &seen, const Net *net) {
	State t = s;
	std::vector<V2> drawn;
	if (net && net->loaded())
		value_path(t, a, state_value, net, drawn);
	g_path = drawn.empty() ? nullptr : &drawn;
	const bool ok = apply_action(t, a);
	g_path = nullptr;
	return ok && std::find(seen.begin(), seen.end(), pos_key(t)) == seen.end();
}

int fresh_pick(const State &s, const Result &r, const std::vector<uint32_t> &seen, const Net *net, uint32_t uid_mask) {
	auto may = [&](int uid) { return uid_mask == 0 || (uid >= 0 && (uid_mask >> uid & 1u)); };
	if (!r.found || s.phase != PLAY)
		return -1;
	auto fresh = [&](const Action &a) { return fresh_action(s, a, seen, net); };
	int first = -1;
	for (size_t i = 0; i < r.acts.size(); i++)
		if (r.acts[i].t == r.action.t && r.acts[i].uid == r.action.uid && r.acts[i].dest == r.action.dest)
			first = int(i);
	if (first >= 0 && may(r.action.uid) && fresh(r.action))
		return first;
	std::vector<int> ord;
	for (size_t i = 0; i < r.acts.size() && i < r.policy.size(); i++)
		if (may(r.acts[i].uid) && r.policy[i] > 0.0f)   // 정책 0 = 탐색 뿌리에서 뺀 수
			ord.push_back(int(i));
	std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) { return r.policy[size_t(a)] > r.policy[size_t(b)]; });
	if (g_meaning_rule & 16)   // E (12-12 AI 진단): 되풀이 피하기 대안 = 의미 있는 수 먼저 (그 안에서 정책 순)
		std::stable_partition(ord.begin(), ord.end(), [&](int i) { return act_meaning(s, r.acts[size_t(i)]).cls != MN_NULL; });
	for (int i : ord)
		if (fresh(r.acts[size_t(i)]))
			return i;
	return first;
}

void post_pick(const State &s, const Net &net, const Params &p, Result &r, const std::vector<uint32_t> *seen) {
	if (!r.found || s.phase != cf::PLAY)
		return;
	const Net *pn = net.loaded() ? &net : nullptr;
	if (seen) {   // 이번 경기에 나온 판으로 돌아가는 수는 다른 수가 있으면 피함 (같은 판을 돌면 안 끝남)
		const int k = fresh_pick(s, r, *seen, &net, p.uid_mask);
		if (k >= 0)
			r.action = r.acts[size_t(k)];
	}
	if (p.style.tac >= 0)   // 실점 위기 막기 (12-12 — 막는 선수 1~2명은 허용 폭 GUARD_EPS)
		crisis_pick(s, pn, r.action, p.uid_mask);
	keeper_research(s, net, p, r.action);   // 키퍼는 의미 있는 수만 (12-12) — 의미 없는 키퍼 수면 키퍼 빼고 다시 탐색
	meaning_pick(s, pn, r.action, p.uid_mask);   // 의미 없이 두지 않기 (12-12)
	must_first(s, pn, p.style, r.action, p.uid_mask);   // 넣을 골·막을 골이 전술과 위 뒤처리보다 먼저 (12-27) — 전술 없는 균형 팀도 (12-28: 빠져 있어 균형 학교가 넣을 골을 놓쳤다)
}

} // namespace az
} // namespace card
} // namespace cf
