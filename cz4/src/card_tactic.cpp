// 전술 대본 — 막대 12개 + 망의 이 팀 전술 입력(g_team_tac). 규칙은 하나도 바꾸지 않는다(AI 버릇만). card_az.cpp search() 뿌리가 g_tac_score 로 부른다:
// 대본 점수가 높은 수 넷은 꼭 탐색 · 값이 최선 − TAC_EPS 안인 수 중 점수가 가장 높은 수를 둔다 · 이기는 쪽 슛은 가로채지 않는다(보이면 슛).
#include <algorithm>
#include <cmath>
#include <cstring>

#include "card_az.h"
#include "card_hash.h"
#include "card_tactic.h"

namespace cf {
namespace card {
namespace az {

static int g_meaning_rule = 7;   // 의미 없이 두지 않기 비트 (1 A · 2 B · 4 C · 8 D 대본 · 16 E 되풀이) — 기본 = A·B·C
static bool meaning_null_cached(const State &s, const Action &a);

namespace {

// ---------- 막대 12개 (번호 1~12 = 칸 0~11 · 값 0~10, 2·4·6·10·11·12 는 수 그대로) — 표는 여기 한 곳 ----------
// 공격  1 드리블↔패스  2 얼마나 앞으로(패스·드리블 거리 1~6칸 · 늘 앞으로)  3 공격 폭 가운데↔측면(공 가진·공 없는 선수 모두)
//       4 뒤에 남는 수(골대 포함 0~4명 — 우리 골대에 가까운 n명은 라인 높이(8) 위로 안 올라감)  5 나머지 공 없는 선수 받으러(공 곁 1~2칸)↔침투
// 수비  6 덤비는 거리(0~6칸 — 공 임자에게 가장 가까운 최대 2명이 이 칸 안이면 다가감)  7 나머지 수비 자리 지킴↔공 쪽으로 좁힘
//       8 라인 높이 내려앉음↔높은 라인  9 수비 간격 좁게 붙어 서기↔넓게 벌려 서기  10 수비 때 앞에 남는 수(0·1명 — 가장 앞 선수가 우리 진영 맨 앞 줄 뒤로 안 내려오고 뺏으면 그에게 곧장)
// 막대 밖 규칙은 하나: 앞에 남김(10 = 1) 팀은 상대 수비가 갖춰졌으면(역습 아님) 뒤에 남는 수를 1 줄여 둘이 공격
// 값 근거 = data/cz4/전술_막대10_1210.md (10×6·4대4 에서 정함) — 12-11 판 12×8·5대5 로 판에 묶인 값만 비례로 옮김:
//   칸 막대(2·6)·라인 높이(8)·간격(9) = × W/10 (1.2) · 명 막대(4) = 끝값 PER_TEAM − 2 (카테나치오 「앞 한 명 빼고 모두 뒤」 그대로)
// 키퍼 11 나가 뺏기(공 깊이 한도 0~6칸 — 우리 선수가 모두 공보다 앞이고 공이 이 깊이 안이면 키퍼가 나가 뺏고 앞으로 잇는다 · 0 = 안 나감)
//       12 빌드업 전진(0~2칸 — 우리 지공 · 공이 우리 진영이면 키퍼가 골대 앞 이 칸 안으로 나와 패스 받을 곳이 된다 · 0 = 골대에 남음) — 조건·근거 = keeper_out
//                        1   2   3   4   5   6   7   8   9  10 11 12
// 12-12 사용자 「모든 전술 극단적으로 · 강해야 함」: 정체성 막대를 끝값으로 (← 표시) · 근거 문서(docs/전술근거_1211.md)의 극단 방향 칸(티키 라인 8 · 압박 5)
//   망 없는 탐색 800판 실측(임시 — 새 망이 배우면 다시 잰다): 전술 없는 팀 상대 게겐 47.4 · 티키 48.7 · 카테 50.7 % (±3.5)
float SL[TAC_N][SL_N] = { { 5,  6,  3,  0,  10, 6,  10, 10, 2,  0, 5, 0 },    // 게겐프레싱 — 길게 앞으로← · 침투← · 가까운 둘이 끝까지 압박← · 공 쪽으로 좁힘← · 최고 라인← · 뒤에 아무도 안 남김←
                          { 10, 1,  10, 1,  0,  5,  2,  8,  5,  0, 0, 2 },    // 티키타카 — 늘 패스← · 한 칸씩← · 폭 끝까지← · 공 곁으로 받으러 옴← · 압박 5·라인 8 (근거: 바르사 높은 압박·높은 라인)
                          { 10, 6,  2,  4,  7,  2,  8,  0,  0,  1, 0, 0 } };  // 카테나치오 — 긴 패스← (근거: 전환 골 첫 행동 패스 68~77 %) · 길게← · 넷 뒤← · 최저 라인← · 붙어 섬← · 한 명 앞← · 공 쪽 좁힘 8 (강도 조정)
constexpr float BS = float(W) / 10.0f;   // 판 비례 (막대 값을 정한 10×6 기준)
constexpr float SL_LO[SL_N] = { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
constexpr float SL_HI[SL_N] = { 10, 6, 10, PER_TEAM - 1, 10, 6, 10, 10, 10, 1, W / 2, 2 };   // 2·6 칸 끝 = 5 × BS 반올림
constexpr bool SL_INT[SL_N] = { false, true, false, true, false, true, false, false, false, true, true, true };   // 칸·명 막대 (정수)
enum { PASS, LEN, WIDE, REST, RUN, PRESS, SHIFT, LINE, GAP, OUT, KOUT, KBUILD };

inline int depth(int team, V2 t) { return team == HOME ? t.x : W - 1 - t.x; }   // 우리 골대 쪽 끝 0 → 상대 끝 W − 1
inline int zone_gap(int d, int lo, int hi) { return d < lo ? lo - d : (d > hi ? d - hi : 0); }
// 3 공격 폭: 바깥 두 줄 +(막대 − 5) · 가운데 두 줄 −(막대 − 5)
inline float lane(const float *S, V2 t) {
	return t.y <= 1 || t.y >= H - 2 ? (S[WIDE] - 5) * 0.12f : (t.y == H / 2 - 1 || t.y == H / 2 ? -(S[WIDE] - 5) * 0.08f : 0.0f);
}
// 8 라인: 수비 자리 깊이 [c − 1, c + 1] · c = 1 (내려앉음) ~ 1 + W/2 (높은 라인 — 12×8 이면 7 · 10×6 이면 6)
inline int line_c(const float *S) { return 1 + int(std::lround(S[LINE] * 0.5f * BS)); }

int foes_next(const State &s, int team, V2 t) {
	int n = 0;
	for (const Player &q : s.players)
		if (q.placed() && q.team != team && manhattan(q.pos, t) == 1)
			n++;
	return n;
}

int player_at(const State &s, V2 t) {
	for (const Player &q : s.players)
		if (q.placed() && q.pos == t)
			return q.uid;
	return -1;
}

// ---------- 국면 ----------
struct Sit {
	int team;
	bool atk;          // 우리 공
	bool counter;      // 역습 = 상대 수비가 안 갖춰짐 + 공 앞에 치고 갈 공간
	V2 ball;
	int near[PLAYERS], nn;   // 공에서 가까운 우리 선수
	int deep[PLAYERS];       // 우리 골대에 가까운 순서
};

// 공 앞(상대 골대 쪽) 치고 갈 공간: 공 임자 레인 ±1 에서 앞으로 1~3칸 안에 상대가 없다
bool space_ahead(const State &s, int team, V2 b) {
	for (const Player &q : s.players)
		if (q.placed() && q.team != team) {
			const int ahead = depth(team, q.pos) - depth(team, b);
			if (ahead >= 1 && ahead <= int(std::lround(3 * BS)) && std::abs(q.pos.y - b.y) <= 1)   // 앞 1~3칸 × BS (12×8 이면 4)
				return false;
		}
	return true;
}

// team 쪽에서 본 국면 — 공 = 임자 칸 · 키퍼가 쥔 공이면 그 골대 칸 · 공이 없으면 has_ball 거짓 (대본 score 는 늘 임자가 있을 때만 부른다)
Sit read_team(const State &s, int team, bool &has_ball) {
	Sit x{};
	x.team = team;
	has_ball = s.ball_owner >= 0 || s.keeper >= 0;
	x.ball = s.ball_owner >= 0 ? s.players[s.ball_owner].pos : (s.keeper >= 0 ? goal_of(s.keeper) : V2{ W / 2, H / 2 });
	x.atk = has_ball && s.ball_team() == x.team;
	if (x.atk) {
		int behind = 0;   // 상대 필드 선수 중 공보다 자기 골대 쪽 = 갖춰진 수비
		for (const Player &q : s.players)
			if (q.placed() && q.team != x.team && depth(x.team, q.pos) > depth(x.team, x.ball))
				behind++;
		x.counter = behind < std::max(1, s.team_n - 1) && space_ahead(s, x.team, x.ball);
	}
	for (const Player &q : s.players)
		if (q.placed() && q.team == x.team)
			x.near[x.nn] = x.deep[x.nn] = q.uid, x.nn++;
	std::sort(x.near, x.near + x.nn, [&](int a, int b) { return manhattan(s.players[a].pos, x.ball) < manhattan(s.players[b].pos, x.ball); });
	std::sort(x.deep, x.deep + x.nn, [&](int a, int b) { return depth(x.team, s.players[a].pos) < depth(x.team, s.players[b].pos); });
	return x;
}

Sit read(const State &s) {
	bool hb = false;
	return read_team(s, s.turn_team, hb);
}

int rank_of(const int *ord, int n, int uid) {
	for (int i = 0; i < n; i++)
		if (ord[i] == uid)
			return i;
	return n;
}

// 10 앞에 남는 선수 (= 1): 가장 앞 선수 · 골대 칸 선수는 아님 · 없으면 −1
int waiter(const State &s, const Sit &x, const float *S) {
	if (S[OUT] < 1 || x.nn < 3 || is_goal_of(x.team, s.players[x.deep[x.nn - 1]].pos))
		return -1;
	return x.deep[x.nn - 1];
}
// 4 뒤에 남는 수 — 앞에 남김 팀은 상대 수비가 갖춰졌으면 한 명 줄임 (막대 밖 규칙 하나)
int rest_n(const Sit &x, const float *S) {
	return std::max(0, int(S[REST]) - (S[OUT] >= 1 && !x.counter ? 1 : 0));
}
// 공 임자가 기다리는 선수에게 닿게 하는 거리: 패스 범위 · 엔진은 공짜 두 번(체력 4 이상)이면 포인트 없이 먼저 옮겨 갈 수 있어 이동 범위를 더한다 (12-15 ④안)
int deliver_range(const State &s, const Player &hp) {
	return act_range(s, hp, C_KICK) + (hp.position == ENGINE && stam(hp) >= ENGINE_FREE_N * ENGINE_COST ? move_stat(hp) : 0);
}

// 공 가진 선수 (막대 1~3 · 10 이면 앞 선수에게 곧장)
float holder(const State &s, const Sit &x, const float *S, const Player &p, const Action &a) {
	if (a.t != A_PASS && a.t != A_DRIBBLE)
		return 0.0f;   // 슛은 보이면 쏜다 — 탐색 값이 정한다 · 태세는 망이 판단
	const float L = S[LEN];
	const int d = manhattan(p.pos, a.dest), gain = depth(x.team, a.dest) - depth(x.team, p.pos);
	float b = 0.5f * std::min(float(gain), L) - 0.4f * std::fabs(float(d) - L) + lane(S, a.dest);   // 2 늘 앞으로 · L칸 안팎 · 3 폭
	b += (a.t == A_PASS ? 1.0f : -1.0f) * (S[PASS] - 5) * 0.5f;                                      // 1 드리블 ↔ 패스
	const int wt = waiter(s, x, S);
	if (wt < 0 || wt == p.uid)
		return b;
	const V2 o = s.players[wt].pos;
	if (a.t == A_DRIBBLE)   // 앞 선수에게 찰 수 있는 데까지 몰고 간다
		return b + 0.4f * float(manhattan(p.pos, o) - manhattan(a.dest, o));
	const int r = player_at(s, a.dest);   // 앞 선수에게 = 닿는 대로 곧장 · 안 닿으면 그쪽으로 더 가까운 동료에게
	if (r >= 0)
		b += r == wt ? 4.0f : 0.5f * float(std::max(0, manhattan(p.pos, o) - manhattan(a.dest, o) - 1));
	return b;
}

// 5 받을 자리 값: 공에서 1~2칸이면 옆 → 앞 → 앞 대각 → 뒤 대각 → 뒤 · 곁에 상대가 있으면 반 · 멀면 칸마다 감점
float support(const State &s, int team, V2 h, V2 t) {
	const int d = manhattan(h, t);
	if (d > 2)
		return -0.3f * float(d - 2);
	const int dx = depth(team, t) - depth(team, h), dy = std::abs(t.y - h.y);
	const float r = dx == 0 ? 1.0f : (dy == 0 && dx > 0) ? 0.8f : dx > 0 ? 0.6f : dy > 0 ? 0.4f : 0.2f;
	return foes_next(s, team, t) == 0 ? r : 0.5f * r;
}

// 앞에서 기다리는 선수의 자리 값: 패스가 닿는 거리(rng) 안이면서 가장 앞 — 범위 밖이면 벗어난 칸만큼 감점
float wait_spot(int team, V2 ball, int rng, V2 t) {
	const int d = manhattan(t, ball);
	return d >= 1 && d <= rng ? 1.0f + 0.3f * float(depth(team, t)) : -0.6f * float(std::abs(d - rng));
}

// 공 없는 우리 선수 (막대 3·4·5·10)
float runner(const State &s, const Sit &x, const float *S, const Player &p, const Action &a) {
	if (a.t != A_MOVE)
		return 0.0f;
	const Player &hp = s.players[s.ball_owner];
	if (waiter(s, x, S) == p.uid) {
		const int rng = deliver_range(s, hp);
		return wait_spot(x.team, hp.pos, rng, a.dest) - wait_spot(x.team, hp.pos, rng, p.pos);
	}
	const int d0 = depth(x.team, p.pos), dd = depth(x.team, a.dest);
	if (rank_of(x.deep, x.nn, p.uid) < rest_n(x, S)) {   // 4 뒤에 남는 선수: 라인 높이(8) 위로 안 올라감
		const int hi = line_c(S) + 1;
		return 0.5f * float(zone_gap(d0, 0, hi) - zone_gap(dd, 0, hi));
	}
	return (10.0f - S[RUN]) * 0.3f * (support(s, x.team, hp.pos, a.dest) - support(s, x.team, hp.pos, p.pos))   // 5 받으러
			+ S[RUN] * 0.05f * float(std::max(0, dd - d0))                                                  // 5 침투
			+ lane(S, a.dest) - lane(S, p.pos);                                                             // 3 폭
}

// 9 수비 간격: 가장 가까운 동료까지 칸
int mate_gap(const State &s, const Player &p, V2 t) {
	int g = 99;
	for (const Player &q : s.players)
		if (q.placed() && q.team == p.team && q.uid != p.uid)
			g = std::min(g, manhattan(q.pos, t));
	return g;
}

// 공 없을 때 (막대 6~10)
float defend(const State &s, const Sit &x, const float *S, const Player &p, const Action &a) {
	const int closer = manhattan(p.pos, x.ball) - manhattan(a.dest, x.ball);
	const auto lunge = [&] { return 2.0f * float(std::max(-2, std::min(3, closer))); };   // 덤빔
	if (a.t != A_MOVE || is_goal_of(x.team, p.pos))   // 태세는 망이 판단 · 수비 때 골대 칸 선수는 대본이 끌어내지 않는다 (라인·간격·압박 모두 — 탐색이 정한다) · 나가 뺏기(11)만 덤비는 선수와 같은 점수
		return a.t == A_MOVE && keeper_of(s, x.team) == p.uid && keeper_out(s, p.uid, a.dest, a.strong) == KO_SWEEP ? lunge() : 0.0f;
	const int d0 = depth(x.team, p.pos), dd = depth(x.team, a.dest);
	if (waiter(s, x, S) == p.uid) {   // 10 앞에 남는 선수: 우리 진영 맨 앞 줄 뒤로만 안 내려오면 자리는 망·탐색이 고른다
		constexpr int top = W / 2 - 1;
		return 0.5f * float(std::max(0, top - d0) - std::max(0, top - dd));
	}
	if (rank_of(x.near, x.nn, p.uid) < 2 && manhattan(p.pos, x.ball) <= int(S[PRESS]))   // 6 공 임자에게 가장 가까운 둘이 이 칸 안이면 덤빔
		return lunge();
	const int c = line_c(S), lo = c - 1, hi = c + 1;
	const float g = 1.0f + S[GAP] * 0.3f * BS;   // 9 가장 가까운 동료까지 1칸(좁게) ~ 1 + 3·BS 칸(넓게 — 12×8 이면 4.6)
	return 0.25f * float(zone_gap(d0, lo, hi) - zone_gap(dd, lo, hi))                                   // 8 라인
			+ (S[SHIFT] - 5) * 0.1f * float(std::max(-2, std::min(2, closer)))                          // 7 자리 지킴 ↔ 공 쪽으로 좁힘
			- 0.2f * (std::fabs(float(mate_gap(s, p, a.dest)) - g) - std::fabs(float(mate_gap(s, p, p.pos)) - g));   // 9 간격
}

int g_slot1[PLAYERS] = {};   // 자리 + 1 (0 = 없음 · set_slot — 게임만)
int g_pref1[PLAYERS] = {};   // 선호 묶음 + 1 (0 = 없음 · set_role_pref — 선수 모드만)
int g_fix1[PLAYERS] = {};   // 정해 준 자리 + 1 (0 = 없음 · fix_slot — 감독이 바꾼 자리 · 지친 선수를 골대로 · 게임만)
float g_role_w = ROLE_W;   // 임무 맞춤 무게 (측정 도구만 set_role_weight 로 바꿈)

bool holder_role(int r) { return r >= RL_SHOOT && r <= RL_HOLD; }

} // namespace

// ---------- 실점 위기 막기 (12-12 사용자 「실제 축구처럼」 — 압박 → 커버 → 균형 · 임무보다 먼저, 가장 가까운 1~2명만) ----------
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
	t.turn_team = opp, t.pts = POINTS_PER_TURN, t.bonus1 = 0, t.keeper = -1;
	for (Player &q : t.players)
		if (q.team == opp)
			q.acted = 0;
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
static bool g_crisis_on = true;   // 측정 도구만 끔 (set_crisis)
void set_crisis(bool on) { g_crisis_on = on; }
static bool g_keeper_rule = true;   // 키퍼 의미 있는 수만 (측정 도구가 끄고 「고치기 전」을 잼)
void set_keeper_rule(bool on) { g_keeper_rule = on, g_cr_hash = 0; }
int crisis_guards(const State &s, int team, int uid_out[2], V2 at_out[2]) {
	if (!g_crisis_on || s.phase != PLAY || team < 0 || team > 1 || s.ball_owner < 0 || s.players[s.ball_owner].team == team)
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
// 막는 수인가: 막는 선수가 위기 칸으로 다가가는 이동 · 곁에서 태세
static bool block_move(const State &s, const Action &a, const int g[2], const V2 at[2], int n) {
	for (int i = 0; i < n; i++)
		if (a.uid == g[i])
			return (a.t == A_MOVE && manhattan(a.dest, at[i]) < manhattan(s.players[a.uid].pos, at[i])) || (a.t == A_STANCE && manhattan(s.players[a.uid].pos, at[i]) <= 1);
	return false;
}
static float g_guard_eps = GUARD_EPS;
void set_guard_eps(float e) { g_guard_eps = e; }
bool crisis_pick(const State &s, const void *net, Action &a, unsigned uid_mask) {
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
//   ⑤ 나가 뺏기 · ⑥ 빌드업 받을 곳 — 전술 막대 11·12 (keeper_out)
int keeper_of(const State &s, int team) {
	for (int i = 0; i < PER_TEAM; i++) {
		const int u = team * PER_TEAM + i;
		if (u >= 0 && u < PLAYERS && g_slot1[u] == 1 && s.players[u].placed() && s.players[u].team == team)
			return u;
	}
	return -1;
}
// 키퍼 전진 — 모든 팀이 같은 함수 · 전술 막대 11(나가 뺏기)·12(빌드업) 값만 다르다 (규칙 아님 · 판만 보는 결정론)
//   나가 뺏기 (게겐 · 12-15 대표님 「아군이 모두 적진에 올라간 상황에서 갑자기 적이 공을 몰고 우리 진영으로 왔다 … 키퍼가 올라와서 뺏고 다시 전방으로 패스 연결할 수 있다면」 — 노이어):
//     ① 상대 공 임자가 막대 11 깊이 안 ② 놓인 우리 필드 선수 모두 공보다 상대 골대 쪽 (뒤에 키퍼뿐) ③ 엔진으로 그대로 둬 봄: 이번 차례에 d 로 가서(공 임자 곁) 태클하면 우리 공
//     ④ 뺏은 키퍼가 그 자리에서 앞(공보다 상대 쪽) 동료에게 바로 패스할 수 있음 (뺏기 덤 = 공짜 한 번 · 5.1)
//   빌드업 받을 곳 (티키 · 「우리 지공일 때 키퍼 올라와서 연결고리 역할을 한 명 늘려도 됨」 — 에데르송): 규칙상 골대 칸 동료에게는 패스 못 함(5.4) → 나와야 받을 곳 하나가 는다
//     ① 우리 공(임자 = 키퍼 아님) · 국면 = 공격(공격 전환 = 역습이면 아님) ② 공이 우리 진영 ③ d = 골대 밖 · 깊이 막대 12 안 · 공 뒤(공 깊이 이하) ④ 공 임자 땅볼 패스가 닿고 곁에 상대 없음
static bool g_keeper_out = true;
void set_keeper_out(bool on) { g_keeper_out = on; }
static bool build_time(const State &s, int uid) {   // 빌드업 ①② — 이 동안 좋은 자리의 키퍼는 골대로 안 돌아간다
	const int team = s.players[uid].team, tac = g_team_tac[team], bo = s.ball_owner;
	return g_keeper_out && s.phase == PLAY && tac >= 0 && tac < TAC_N && SL[tac][KBUILD] >= 1 && bo >= 0 && bo != uid && s.players[bo].team == team &&
			depth(team, s.players[bo].pos) < W / 2 && phase_of(s, team) == PH_ATK;
}
int keeper_out(const State &s, int uid, V2 d, bool strong) {
	if (!g_keeper_out || s.phase != PLAY || uid < 0 || uid >= PLAYERS || !in_bounds(d) || is_goal(d) || s.ball_owner < 0 || s.ball_owner == uid)
		return KO_NONE;
	const int team = s.players[uid].team, tac = g_team_tac[team];
	if (tac < 0 || tac >= TAC_N)
		return KO_NONE;
	const Player &o = s.players[s.ball_owner];
	const int bd = depth(team, o.pos);
	if (o.team == team)
		return build_time(s, uid) && depth(team, d) <= std::min(int(SL[tac][KBUILD]), bd) && foes_next(s, team, d) == 0 && ball_can_reach(s, uid, d) ? KO_BUILD : KO_NONE;
	if (s.turn_team != team || bd > int(SL[tac][KOUT]) || SL[tac][KOUT] < 1 || manhattan(d, o.pos) != 1 || d == s.players[uid].pos)
		return KO_NONE;
	for (const Player &q : s.players)
		if (q.placed() && q.team == team && q.uid != uid && depth(team, q.pos) <= bd)
			return KO_NONE;
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	g_events = nullptr, g_path = nullptr;
	State u = s;
	bool ok = apply_action(u, Action{ A_MOVE, uid, d, strong });
	if (ok && u.ball_owner != uid)
		ok = u.phase == PLAY && u.turn_team == team && apply_action(u, Action{ A_STANCE, uid, d });
	ok = ok && u.phase == PLAY && u.ball_owner == uid && u.turn_team == team;
	if (ok) {
		std::vector<Action> v;
		enumerate_actions(u, v);
		ok = std::any_of(v.begin(), v.end(), [&](const Action &a) { return a.t == A_PASS && a.uid == uid && depth(team, a.dest) > bd; });
	}
	g_events = ev, g_path = gp;
	return ok ? KO_SWEEP : KO_NONE;
}
// 나가 뺏기 끝맺음: 나가 선 키퍼(골대 밖 · 상대 공 임자 곁 · 공이 막대 11 깊이 안)가 지금 태클하면 우리 공 = 그 태클 — 나가 놓고 다른 선수가 두면 골대만 빈다.
//   이미 고른 수가 공을 얻으면 그대로
static bool keeper_finish(const State &s, Action &a, unsigned uid_mask) {
	const int team = s.turn_team, tac = g_team_tac[team], bo = s.ball_owner;
	if (!g_keeper_out || s.phase != PLAY || tac < 0 || tac >= TAC_N || bo < 0 || s.players[bo].team == team)
		return false;
	const int gk = keeper_of(s, team);
	if (gk < 0 || (uid_mask && !(uid_mask >> gk & 1u)) || is_goal_of(team, s.players[gk].pos) || manhattan(s.players[gk].pos, s.players[bo].pos) != 1 ||
			SL[tac][KOUT] < 1 || depth(team, s.players[bo].pos) > int(SL[tac][KOUT]))
		return false;
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	g_events = nullptr, g_path = nullptr;
	const Action t{ A_STANCE, gk, s.players[gk].pos };
	State u = s, w = s;
	const bool ours = apply_action(w, a) && w.ball_team() == team;
	const bool ok = !ours && apply_action(u, t) && u.ball_owner == gk;
	g_events = ev, g_path = gp;
	if (ok)
		a = t;
	return ok;
}
int keeper_meaning(const State &s, const Action &a) {
	if (a.uid < 0 || a.uid >= PLAYERS || g_slot1[a.uid] != 1 || s.phase != PLAY)
		return -1;   // 키퍼 수 아님
	const Player &p = s.players[a.uid];
	const int team = p.team;
	if (s.ball_owner == a.uid)
		return a.t == A_PASS ? 3 : 0;
	if (a.t == A_MOVE) {
		const bool out = keeper_out(s, a.uid, p.pos) == KO_BUILD;   // 이미 빌드업 받을 곳에 있음 = 골대로도 딴 칸으로도 안 감 (연결고리 그대로)
		if (is_goal_of(team, a.dest))
			return is_goal_of(team, p.pos) || out ? 0 : 4;
		const int k = keeper_out(s, a.uid, a.dest, a.strong);
		if (k == KO_SWEEP)
			return 5;
		if (k == KO_BUILD)
			return out ? 0 : 6;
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
	for (size_t i = 0; i < v.size(); i++) {
		if ((uid_mask && !(uid_mask >> v[i].uid & 1u)) || keeper_meaning(s, v[i]) == 0)
			continue;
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
// 나간 키퍼의 뺏기 먼저 (keeper_finish) · 의미 없는 키퍼 수를 골랐으면 키퍼를 빼고 다시 탐색 (같은 탐색 · 같은 망 — 한 수 값보다 강함) → 위기 막기 → 그래도 안 되면 keeper_pick
bool keeper_research(const State &s, const Net &net, const Params &p0, Action &a) {
	if (g_keeper_rule && keeper_finish(s, a, p0.uid_mask))
		return true;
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
// ---------- 의미 없이 두지 않기 (12-12 · docs/AI진단_1212.md — 판정 = 진단 도구 diag.cpp 와 같은 정의) ----------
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
		o.turn_team = t, o.pts = POINTS_PER_TURN;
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
static bool m_roles(const State &s, const State &u, const Action &a, int T) {
	if (s.ball_owner < 0)
		return false;
	const int tac = g_team_tac[T];
	int r1[PLAYERS], r2[PLAYERS];
	roles_of(s, T, tac, phase_of(s, T), r1, r2);
	for (const int role : { r1[a.uid], r2[a.uid] }) {
		if (role == RL_NONE)
			continue;
		if (role >= RL_SHOOT && role <= RL_HOLD) {
			if (role_act_ok(s, tac, role, a))
				return true;
		} else if (a.t == A_STANCE) {
			if ((role == RL_PRESS1 || role == RL_CAGE || role == RL_PRESS) && manhattan(s.players[a.uid].pos, s.players[s.ball_owner].pos) == 1)
				return true;
		} else if (u.phase == PLAY) {
			if (role_hold_ok(u, tac, role, a.uid) && !role_hold_ok(s, tac, role, a.uid))
				return true;
		}
	}
	return false;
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
	j.role = m_roles(s, u, a, T);
	j.cls = j.role ? MN_ROLE : MN_NULL;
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
static bool meaning_null_cached(const State &s, const Action &a) {
	static thread_local State last;
	static thread_local bool have = false;
	static thread_local MFeat f0;
	if (!have || std::memcmp(&last, &s, sizeof(State)) != 0)
		last = s, have = true, f0 = meaning_feat(s, s.turn_team);
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	g_events = nullptr, g_path = nullptr;
	State u = s;
	const bool ok = apply_action(u, a);
	g_events = ev, g_path = gp;
	return ok && judge_meaning(s, u, a, s.turn_team, f0).cls == MN_NULL;
}
static bool m_real(int cls) { return cls == MN_SHOTG || cls == MN_GAIN || cls == MN_REAL; }
// 차례 끝에 키퍼만 남음: 아직 우리 차례이고 둘 수 있는 수가 모두 키퍼 자리 선수의 의미 없는 수
static bool keeper_dead_end(const State &u, int T) {
	if (u.phase != PLAY || u.turn_team != T || keeper_of(u, T) < 0)
		return false;
	std::vector<Action> v;
	enumerate_actions(u, v);
	if (v.empty())
		return false;
	for (const Action &x : v)
		if (keeper_meaning(u, x) != 0)
			return false;   // 키퍼 아닌 선수의 수(−1) · 의미 있는 키퍼 수가 있음
	return true;
}
bool meaning_pick(const State &s, const void *net, Action &a, unsigned uid_mask) {
	if (!g_meaning_rule || s.phase != PLAY)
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
	const bool dead_a = aok && keeper_dead_end(ua, T);
	const float va = !aok ? -2.0f : net ? state_value(ua, T, net) : 0.0f;
	if (aok && g_shape_w > 0.0f && g_tac_shape && g_team_tac[T] >= 0) {   // 팀 모양을 만드는 수 = 의미 있음 (전술 팀 · 12-13)
		Style sty;
		sty.tac = g_team_tac[T];
		if (g_tac_shape(ua, T, sty) > g_tac_shape(s, T, sty) + 1e-4f) {
			g_events = ev, g_path = gp;
			return false;
		}
	}
	const bool want_a = (g_meaning_rule & 1) && ja.cls == MN_NULL;
	const bool want_b = (g_meaning_rule & 2) && dead_a;
	const bool want_c = (g_meaning_rule & 4) && ja.cls == MN_NULL && (ja.wor & 7);
	if (!want_a && !want_b && !want_c) {
		g_events = ev, g_path = gp;
		return false;
	}
	std::vector<Action> v;
	enumerate_actions(s, v);
	struct C { size_t i; float val; };
	std::vector<C> cand;
	std::vector<State> after(v.size());
	for (size_t i = 0; i < v.size(); i++) {
		if (uid_mask && !(uid_mask >> v[i].uid & 1u))
			continue;
		if (v[i].t == a.t && v[i].uid == a.uid && v[i].dest == a.dest && v[i].strong == a.strong)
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
	// A: 실질 이득 수 (값 ≥ 고른 수 − TAC_EPS · 차례 끝 키퍼만 남지 않음) — B 로 바꿀 때는 고른 수가 의미 있으면 의미 있는 수 먼저
	if (want_a || (want_b && ja.cls != MN_NULL)) {
		const float floor = va - (want_a ? TAC_EPS : GUARD_EPS);
		for (const C &c : cand) {
			if (c.val < floor)
				break;
			const Meaning j = judge_meaning(s, after[c.i], v[c.i], T, f0);
			if ((want_a ? m_real(j.cls) : j.cls != MN_NULL) && !(j.wor & 7) && !keeper_dead_end(after[c.i], T)) {
				pick = int(c.i);
				break;
			}
		}
	}
	// B · C: 해롭지 않고 차례 끝에 키퍼만 남지 않는 수 (값 ≥ 고른 수 − GUARD_EPS)
	if (pick < 0 && (want_b || want_c)) {
		for (const C &c : cand) {
			if (c.val < va - GUARD_EPS)
				break;
			if (keeper_dead_end(after[c.i], T))
				continue;
			const Meaning j = judge_meaning(s, after[c.i], v[c.i], T, f0);
			if (!(j.wor & 7) || (!want_c && j.cls != MN_NULL)) {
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
			if (c.val < va - GUARD_EPS)
				break;
			if (keeper_dead_end(after[c.i], T))
				continue;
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
void wall_back(const State &s, int uid, V2 t, std::vector<int> &out) {
	out.clear();
	if (s.phase != PLAY || uid < 0 || uid >= PLAYERS)
		return;
	const int team = opponent(s.players[uid].team);
	std::vector<int> off;
	for (const Player &q : s.players)
		if (q.team == team && q.position == WALL && spec_lv(q) >= 2 && q.placed() && !q.tai && manhattan(q.pos, t) == 1)
			off.push_back(q.uid);
	if (off.empty())
		return;
	std::vector<Event> evs;
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	g_events = &evs, g_path = nullptr;
	State u = s;
	while (u.phase == PLAY && u.turn_team != team)   // 그 월 팀의 다음 차례 시작까지 (엔진 end_turn → turn_start 그대로)
		end_turn(u);
	g_events = ev, g_path = gp;
	if (u.turn_team != team)
		return;
	for (const int w : off) {
		bool stood = (u.players[w].tai && u.players[w].aut) || u.ball_owner == w;   // 다시 섬 (곁 공 임자를 바로 뺏었으면 공 임자)
		for (const Event &e : evs)
			stood = stood || (e.kind == 0 && (e.a == w || e.b == w));   // 다시 서며 겨룸 (지면 꺼짐)
		if (stood)
			out.push_back(w);
	}
}
bool crisis_guard(const State &s, int uid) {
	if (uid < 0 || uid >= PLAYERS)
		return false;
	int g[2];
	const int n = crisis_guards(s, s.players[uid].team, g, nullptr);
	return (n > 0 && g[0] == uid) || (n > 1 && g[1] == uid);
}

namespace {

// 임무 맞춤 (임무 둘 다): 공 임자 = 그 수가 임무에 맞으면 +무게 · 공 없는 선수 = 이 수 뒤 임무에 맞으면 +무게, 맞던 것을 깨면 −무게 · 압박 임무의 태클(곁 태세) = +무게
float role_term(const State &s, const Sit &x, int tac, const Player &p, const Action &a) {
	if (g_role_w == 0.0f)
		return 0.0f;
	{   // 1 실점 위기 막기 = 임무보다 먼저 (그 선수만 · 임무 가산점 끔): 위기 칸으로 다가가는 이동 · 곁에서 태세(태클·존) = +무게
		int g[2];
		V2 at[2];
		const int n = crisis_guards(s, x.team, g, at);
		for (int i = 0; i < n; i++)
			if (g[i] == p.uid) {
				if (a.t == A_MOVE)
					return manhattan(a.dest, at[i]) < manhattan(p.pos, at[i]) ? g_role_w : 0.0f;
				return a.t == A_STANCE && manhattan(p.pos, at[i]) <= 1 ? g_role_w : 0.0f;
			}
	}
	int r1[PLAYERS], r2[PLAYERS];
	roles_of(s, x.team, tac, phase_of(s, x.team), r1, r2);   // 화면 이름표와 같은 계산 · 같은 4국면 (State.poss_tc — 12-12)
	float sum = 0.0f;
	for (const int role : { r1[p.uid], r2[p.uid] }) {
		if (role == RL_NONE)
			continue;
		if (holder_role(role))
			sum += role_act_ok(s, tac, role, a) ? g_role_w : 0.0f;
		else if (a.t == A_STANCE)
			sum += (role == RL_PRESS1 || role == RL_CAGE || role == RL_PRESS) && manhattan(p.pos, x.ball) == 1 ? g_role_w : 0.0f;
		else if (a.t == A_MOVE)
			sum += g_role_w * (keeper_role(role) && keeper_out(s, p.uid, a.dest, a.strong) ? float(!keeper_out(s, p.uid, p.pos))   // 키퍼 전진할 때 = 나가는 수 +무게 (골대에 남는 것도 임무라 차이 0 이 되지 않게)
					: float(role_ok(s, tac, role, p.uid, a.dest)) - float(role_ok(s, tac, role, p.uid, p.pos)));
	}
	return sum;
}

float score(const State &s, const Action &a, const Style &st) {
	if (s.phase != PLAY || s.ball_owner < 0 || a.uid < 0 || a.uid >= PLAYERS || st.tac < 0 || st.tac >= TAC_N)
		return 0.0f;
	const Player &p = s.players[a.uid];
	if (p.team != s.turn_team || !p.placed())
		return 0.0f;
	const float *S = SL[st.tac];
	const Sit x = read(s);
	const float sc = (x.atk ? (s.ball_owner == a.uid ? holder(s, x, S, p, a) : runner(s, x, S, p, a)) : defend(s, x, S, p, a)) + role_term(s, x, st.tac, p, a);
	if ((g_meaning_rule & 8) && meaning_null_cached(s, a))   // D (12-12 AI 진단): 엔진 판정으로 의미 없는 수 = 대본 점수 0 이하 − 임무 무게 (칸 막대 점수만으로 고르지 않게 · 꼭 탐색할 넷에도 안 듦)
		return std::min(sc, 0.0f) - g_role_w;
	return sc;
}

// 시작 대형 점수: 경기 중 대본과 같은 막대로 — 8 라인 자리(자기 진영까지) · 3 폭 · 10 앞에 남김(가장 앞 선수는 우리 진영 맨 앞 줄)
float form_score(const State &, int, const V2 tiles[PER_TEAM], const Style &st) {
	if (st.tac < 0 || st.tac >= TAC_N)
		return 0.0f;
	const float *S = SL[st.tac];
	constexpr int top = W / 2 - 1;
	const int c = line_c(S), lo = std::min(top, c - 1), hi = std::min(top, c + 1);
	int front = 0;
	float b = -4.0f;   // 골대 칸 선수가 없는 대형 = 감점 (대본이 키퍼를 라인으로 끌어내지 않게 — 12-12 실측: 게겐·티키 대형이 60/60 골대를 비움)
	for (int i = 0; i < PER_TEAM; i++) {
		const V2 t = tiles[i];   // 공격 +x 좌표 = 깊이
		if (is_goal_of(HOME, t)) {   // 골대 칸 선수는 라인·폭 셈 밖
			b += 4.0f;
			continue;
		}
		b -= float(zone_gap(t.x, lo, hi)) - 0.5f * lane(S, t);
		front = std::max(front, t.x);
	}
	return S[OUT] >= 1 ? b - float(top - front) : b;
}

// 팀 모양 점수 (12-13 대표님 「팀 모양 목표」 — 수 하나 점수가 아니라 차례 끝 팀 배치가 목표 모양에 가까운 정도) — 탐색이 마디 값에 더한다 (card_az g_tac_shape)
//   필드 선수 = 골대 칸·키퍼 자리 빼고 · 깊이 = 우리 골 0 → 상대 골 W−1 · 띠에서 벗어난 칸 수(zone_gap) 평균의 음수 = 0 이 목표
//   게겐 (무게 0.1): 상대 공 = 전원 상대 진영(W/2~) + 가장 가까운 선수가 공 곁 · 우리 공 = 높은 선(상대 진영 띠 · 반 무게 — 잃자마자 압박할 자리)
//   티키 (0.05): 우리 공 = 전원 공 깊이 −2 ~ +1 (함께 전진) + 공 곁 2칸 안 동료 둘 (짧은 패스 길)
//   카테 (0.3): 상대 공 = 가장 앞 한 명은 상대 진영(W/2~) · 나머지는 뒤 1/3(~3)
//     우리 공 = 「더 기다렸다가 한 번에 역습」(대표님 12-13): 상대 필드 3명 미만이 우리 진영이면 기다림(우리 진영에서 공 지킴 덤)
//     · 3명 이상 들어오면(뒷공간 — 측정 근거 docs/전술_1213.md) 공 임자 빼고 가장 깊은 한 명이 공이 올 수 있는 칸(엔진 패스 판정 why_not + 실제로 차서 공이 남음)에 서면 덤 · 상대 마지막 필드 줄 뒤면 가장 큼
//   우리 공 덤은 0 이상 (벌점 꼴이면 뺏는 순간이 나빠 보여 뺏기가 4.0 → 2.3/판으로 줄었음)
static float shape_raw(const State &s, int team, int tac) {
	if (s.phase != PLAY || (s.ball_owner < 0 && s.keeper < 0))
		return 0.0f;
	bool hb = false;
	const Sit x = read_team(s, team, hb);
	int d[PLAYERS], u[PLAYERS], n = 0;
	for (int i = 0; i < x.nn; i++) {
		const int q = x.deep[i];
		if (is_goal_of(team, s.players[q].pos) || g_slot1[q] == 1)
			continue;
		u[n] = q, d[n++] = depth(team, s.players[q].pos);   // 얕은 → 깊은 순
	}
	if (!n)
		return 0.0f;
	const int bd = depth(team, x.ball);
	float gap = 0.0f, extra = 0.0f;
	if (tac == 0) {
		if (x.atk) {
			for (int i = 0; i < n; i++)
				gap += float(zone_gap(d[i], W / 2, W - 1));
			return -0.5f * gap / float(n);
		}
		int near = 99;
		for (int i = 0; i < n; i++)
			gap += float(zone_gap(d[i], W / 2, W - 1)), near = std::min(near, manhattan(s.players[u[i]].pos, x.ball));
		extra = float(std::max(0, near - 1));
	} else if (tac == 1) {
		if (!x.atk)
			return 0.0f;
		int sup = 0;
		for (int i = 0; i < n; i++) {
			gap += float(zone_gap(d[i], bd - 2, bd + 1));
			sup += u[i] != s.ball_owner && manhattan(s.players[u[i]].pos, x.ball) <= 2;
		}
		extra = float(std::max(0, 2 - sup));
	} else {
		if (x.atk) {
			if (s.ball_owner < 0)
				return 0.0f;
			int k = 0, last = 0;
			for (const Player &q : s.players)
				if (q.placed() && q.team != team && !is_goal(q.pos) && g_slot1[q.uid] != 1) {
					k += depth(team, q.pos) <= W / 2 - 1;
					last = std::max(last, depth(team, q.pos));
				}
			if (k < 3)
				return bd <= W / 2 - 1 ? 0.5f : 0.25f;   // 기다림 = 우리 진영에서 공 지킴
			int r = -1;
			for (int i = n - 1; i >= 0; i--)
				if (u[i] != s.ball_owner) {
					r = i;
					break;
				}
			if (r < 0)
				return 0.5f;
			const V2 rp = s.players[u[r]].pos;
			bool ok = why_not(s, A_PASS, s.ball_owner, rp).ok;
			if (ok) {
				State t = s;
				ok = apply_action(t, Action{ A_PASS, s.ball_owner, rp }) && t.ball_team() == team;
			}
			if (!ok)
				return 0.5f;
			const float run = d[r] > last ? 1.0f : 0.5f * std::max(0.0f, 1.0f - float(zone_gap(d[r], W / 2 + 1, W - 1)) / float(W / 2));
			return 0.5f + 0.5f * run;
		}
		for (int i = 0; i < n; i++)
			gap += float(i == n - 1 ? zone_gap(d[i], W / 2, W - 1) : zone_gap(d[i], 0, 3));
	}
	return -(gap / float(n) + 0.5f * extra);
}

float shape_score(const State &s, int team, const Style &st) {
	static constexpr float SHAPE_W[TAC_N] = { 0.5f, 0.1f, 0.5f };   // 게겐·티키·카테 — 대표님 12-14 (나) 확정 (3×3 상성만 기준 · docs/전술_1213.md)
	if (st.tac < 0 || st.tac >= TAC_N)
		return 0.0f;
	return SHAPE_W[st.tac] * shape_raw(s, team, st.tac);
}

// 탐색 임무 덤 (card_az g_tac_role — 12-13): 대본 임무 맞춤(role_term · 위기 막기 먼저)과 같은 셈 × 무게 — 대본이 따로 셈하지 않게 한 함수
float g_role_search = ROLE_SEARCH_W;
float role_reward(const State &s, const Action &a, const Style &st) {
	if (g_role_search == 0.0f || s.phase != PLAY || s.ball_owner < 0 || a.uid < 0 || a.uid >= PLAYERS || st.tac < 0 || st.tac >= TAC_N)
		return 0.0f;
	const Player &p = s.players[a.uid];
	if (p.team != s.turn_team || !p.placed())
		return 0.0f;
	return g_role_search * role_term(s, read(s), st.tac, p, a);
}

// 망 입력 임무 (card_az g_tac_roles): 그 팀 전술·국면 그대로 — 화면 이름표·대본과 같은 계산
void roles_now(const State &s, int team, int out[PLAYERS], int out2[PLAYERS]) {
	roles_of(s, team, g_team_tac[team], phase_of(s, team), out, out2);
	for (int u = 0; u < PLAYERS; u++)
		out[u] = net_role(out[u]), out2[u] = net_role(out2[u]);
}

struct Reg {
	Reg() { g_tac_score = score, g_tac_form = form_score, g_tac_shape = shape_score, g_tac_role = role_reward, g_tac_roles = roles_now; }
} reg;

} // namespace

// ---------- 임무(역할) 이름 — 막대가 나눠 준 몫에 이름만 붙인다 (점수 없음 · 표 = docs/spec.md 임무 절) ----------
// 겹치면 공 임자 > 키퍼 > 압박 > 뒤에 남음 > 앞에 남음 > 나머지 > 빈칸 채움 (앞 단계가 붙인 선수는 건너뜀) · 위치로 매번 다시 (고정 없음)
static void roles_core(const State &s, int team, int tac, int phase, int out[PLAYERS], int out2[PLAYERS]) {
	int dummy[PLAYERS];
	if (!out2)
		out2 = dummy;
	for (int i = 0; i < PLAYERS; i++)
		out[i] = out2[i] = RL_NONE;
	if (team < 0 || team > 1 || s.phase != PLAY)
		return;
	const bool atk = phase == PH_ATK || phase == PH_ATK_TR;
	const float *S = tac >= 0 && tac < TAC_N ? SL[tac] : nullptr;   // 전술 없음 = 막대 없음
	const bool four = s.team_n < PER_TEAM;   // 4명 판 = 게겐 가두기 · 티키 침투 · 카테 길목차단 하나를 뺀다 (뺀 선수는 6 채움 임무)
	bool hb = false;
	Sit x = read_team(s, team, hb);
	// 자리 모드 = 팀 선수가 모두 포메이션 자리를 가짐 (게임만 — 자가학습·측정 기본은 아님) · 공 없는 판에도 자리 × 국면 임무 그대로
	bool slots = x.nn > 0;
	for (int i = 0; i < x.nn; i++)
		slots = slots && g_slot1[x.near[i]] > 0;
	if (!hb && !slots)
		return;   // 자리 없는 판에서 공이 없으면 (킥오프 전 · 공이 나는 중) = 임무 없음 (12-12 — 판 가운데를 공으로 치지 않음)
	if (phase == PH_ATK_TR)
		x.counter = true;   // 공격 전환 = 역습 (뒤에 남는 수를 줄이지 않는다)
	auto free_ = [&](int u) { return out[u] == RL_NONE; };
	// 0 공 임자 (우리 공) = 전술 근거(docs/전술근거_1211.md · 임무퀘스트_1212.md 3장) 두 임무:
	//   게겐 = 전진 + 슛 (클롭 「뺏고 빨리 앞으로·슛」 · 막대 2 길게 앞으로) · 티키 = 짧은 연결 + 버티기 (한 연결당 패스 5.3 · 막대 1·2)
	//   카테 = 롱볼 + 슛 (인테르 롱패스 역습 「한 방」 · 막대 1 = 10) · 없음 = 슛 + 버티기
	const int bo = s.ball_owner;
	if (bo >= 0 && s.players[bo].team == team && s.players[bo].placed()) {
		static const int HR[TAC_N + 1][2] = { { RL_SHOOT, RL_HOLD }, { RL_ADVANCE, RL_SHOOT }, { RL_SHORT, RL_HOLD }, { RL_LONG, RL_SHOOT } };   // 없음 · 게겐 · 티키 · 카테
		const int k = S ? tac + 1 : 0;
		out[bo] = HR[k][0], out2[bo] = HR[k][1];
	}
	// 1 키퍼 = 자리 모드면 포메이션 키퍼 자리(골대를 비워도 키퍼 · 사용자 12-12 「키퍼는 공격 때도 키퍼 임무만」) — 공을 쥐면 배급 임무 하나(게겐·티키 짧은 연결 · 카테 롱볼 · 없음 버티기 — 슛·전진 없음 · 둘째 없음)
	//   자리 모드가 아니면 우리 골대 칸 선수
	for (int i = 0; i < x.nn; i++) {
		const int u = x.near[i];
		if (slots ? g_slot1[u] - 1 == 0 : (free_(u) && is_goal_of(team, s.players[u].pos))) {
			out[u] = tac == 0 ? RL_SWEEPER : tac == 1 ? RL_BUILDER : RL_KEEPER, out2[u] = RL_NONE;   // 이름 = 자리 표(SLOT_ROLES 키퍼 줄)와 같음
			if (slots && u == bo)
				out[u] = tac == 0 || tac == 1 ? RL_SHORT : tac == 2 ? RL_LONG : RL_HOLD;
		}
	}
	// 자리 모드: 공 임자·키퍼 뒤 나머지는 자기 자리의 그 국면 임무 — 같은 사람이 같은 자리 몫 (골대 칸에 선 필드 선수도 자기 자리 임무) · 그 밖 압박은 둘째 임무(7)로
	if (slots) {
		Slot f[PER_TEAM];
		formation_of(tac, f);
		for (int i = 0; i < x.nn; i++) {
			const int u = x.near[i];
			if (free_(u)) {
				const Slot &sl = f[g_slot1[u] - 1];
				const int ph = std::clamp(phase, 0, 3);
				out[u] = sl.r[ph], out2[u] = sl.r2[ph];
			}
		}
		return;   // 자리 모드 = 자리 × 국면 표 그대로 (12-12 사용자 「그 포지션에 맞는 임무만」 — 공과의 거리·자리 밖 위치로 바꿔 주지 않음 · 둘째도 표 · 국면이 바뀔 때만 바뀜)
	}
	// 2 압박 = 막대 6: 공 임자에게 가장 가까운 둘이 그 칸 안 (대본 defend 와 같은 조건) · 전술 없음 = 가장 가까운 하나
	if (!atk && hb) {
		for (int i = 0, k = 0; i < std::min(x.nn, S ? 2 : 1); i++) {
			const int u = x.near[i];
			if (!free_(u) || (S && manhattan(s.players[u].pos, x.ball) > int(S[PRESS])))
				continue;
			const int r = tac == 0 ? (k == 0 ? RL_PRESS1 : RL_CAGE) : RL_PRESS;
			k++;
			if (!(four && r == RL_CAGE))
				out[u] = r;
		}
	}
	// 3 뒤에 남음 = 막대 4: 우리 골대에 가까운 n명 (골대 칸 포함) · 전술 없음 = 키퍼 + 최후방 하나
	const int n = S ? (atk ? rest_n(x, S) : int(S[REST])) : 2;
	int blocks = 0;
	for (int i = 0, first = 1; i < std::min(n, x.nn); i++) {
		const int u = x.deep[i];
		if (keeper_role(out[u])) continue;
		if (!free_(u)) { first = 0; continue; }
		int r = !S ? RL_LAST : (tac == 2 && first ? RL_LIBERO : RL_BLOCK);
		first = 0;
		if (r == RL_BLOCK && tac == 2 && four && blocks++ >= 1)
			continue;   // 카테 4명 판 = 길목차단 하나 뺌
		out[u] = r;
	}
	// 4 앞에 남음 = 막대 10 (대본 waiter 와 같은 선수) · 전술 없음 = 가장 앞 선수 (골대 칸 아님 · 셋 이상)
	const int wt = S ? waiter(s, x, S) : (x.nn >= 3 && !is_goal_of(team, s.players[x.deep[x.nn - 1]].pos) ? x.deep[x.nn - 1] : -1);
	if (wt >= 0 && free_(wt))
		out[wt] = tac == 2 ? RL_COUNTER : RL_FRONT;
	// 5 나머지 공격: 막대 3 바깥 줄 → 폭 · 막대 5 받으러(가장 가까운 = 축 · 그 밖 연결) ↔ 침투 / 수비 = 전술 없음만 길목차단
	int pivots = 0;
	for (int i = 0; i < x.nn; i++) {
		const int u = x.near[i];
		if (!free_(u)) continue;
		const V2 t = s.players[u].pos;
		if (!atk) {
			if (!S) out[u] = RL_BLOCK;
			continue;
		}
		if (!S) continue;
		if (S[WIDE] > 5 && (t.y <= 1 || t.y >= H - 2))
			out[u] = RL_WIDE;
		else if (S[RUN] >= 5)
			out[u] = four && tac == 1 ? RL_NONE : RL_RUN;
		else
			out[u] = pivots++ == 0 ? RL_PIVOT : RL_LINK;
	}
	// 6 빈칸 채움 (임무 없음 0 — 12-12): 공격 = 게겐 침투 · 티키·카테·없음 연결 (공 임자 곁에서 받을 곳)
	//   수비 = 게겐 좁히기(막대 7 공 쪽으로 좁힘 끝 — 압박 둘 뒤를 받침) · 티키 패스길 막기(막대 6·8 높은 압박 · 길 끊기) · 카테 대인 마크(에레라 인테르 대인 수비 4) · 없음 길목차단
	for (int i = 0; i < x.nn; i++) {
		const int u = x.near[i];
		if (!free_(u)) continue;
		if (atk)
			out[u] = tac == 0 ? RL_RUN : RL_LINK;
		else
			out[u] = tac == 0 ? RL_SHIFT : tac == 1 ? RL_LANE : tac == 2 ? RL_MARK : RL_BLOCK;
	}
	// 7 둘째 임무 (한 상황에 둘까지 · 톱니): 수비 = 뒤에 남은 선수가 공 2칸 안이면 + 압박 · 채움 선수가 공 2칸 안이면 + 압박
	//   공격 = 침투가 바깥 줄이면 + 폭(막대 3 > 5) · 폭이 침투 막대(5 ≥ 5)면 + 침투 · 축 + 연결 없음(한 사람 한 자리)
	for (int i = 0; i < x.nn; i++) {
		const int u = x.near[i];
		const int r = out[u];
		if (u == bo || keeper_role(r))
			continue;
		const V2 t = s.players[u].pos;
		if (!atk) {
			const bool near_b = hb && manhattan(t, x.ball) <= 2;
			if (near_b && (r == RL_LAST || r == RL_LIBERO || r == RL_BLOCK || r == RL_SHIFT || r == RL_LANE || r == RL_MARK || (slots && (r == RL_FRONT || r == RL_COUNTER))))
				out2[u] = RL_PRESS;
		} else if (S) {
			if (r == RL_RUN && S[WIDE] > 5 && (t.y <= 1 || t.y >= H - 2))
				out2[u] = RL_WIDE;
			else if (r == RL_WIDE && S[RUN] >= 5 && !(four && tac == 1))
				out2[u] = RL_RUN;
		}
	}
	// 8 선호 묶음 (선수 모드 내 선수 — set_role_pref): 몫은 그대로 · 선수끼리 맞바꿈만 (톱니 유지 · 임무 없음 0 그대로)
	for (int u = 0; u < PLAYERS; u++) {
		const int g = g_pref1[u] - 1;
		if (slots || g < RG_ATK || g > RG_DEF || s.players[u].team != team || !s.players[u].placed() || u == bo || keeper_role(out[u]) || role_group(out[u]) == g)
			continue;
		int best = -1, bd = 1 << 20;
		for (int i = 0; i < x.nn; i++) {
			const int v = x.near[i];
			if (v == u || v == bo || keeper_role(out[v]) || role_group(out[v]) != g)
				continue;
			const int d = manhattan(s.players[u].pos, s.players[v].pos);
			if (d < bd || (d == bd && v < best))
				bd = d, best = v;
		}
		if (best >= 0)
			std::swap(out[u], out[best]), std::swap(out2[u], out2[best]);
	}

}

// ---------- 능력상 해낼 수 있는 임무만 (12-12 사용자 「감독은 그 선수가 능력상 해낼 수 없는 임무를 주지 않는다」) ----------
// 판정 = 선수 능력값만 (직업 · 단계 · 성장) — 그 판 상황(마커 곁 −1 · 지친 멀티)은 안 봄 → 결정론 · 국면 동안 고정.
// 능력 최대 범위 = 빈 판에 그 선수 하나 · 체력 가득 (멀티 +단계 포함 · 마커 없음) 의 act_range
static int reach_max(const Player &p, int want) {
	State e;
	Player q = p;
	q.fat = 0, q.pos = { 0, 0 }, q.placed_order = 0;
	const int u = q.uid >= 0 && q.uid < PLAYERS ? q.uid : 0;
	q.uid = u;
	e.players[u] = q;
	return act_range(e, q, want);
}
int kick_reach(const Player &p) { return reach_max(p, C_KICK); }
int move_reach(const Player &p) { return reach_max(p, C_MOVE); }
// 임무마다 능력 조건 (role_ok · role_act_ok 가 요구하는 최소 수치):
//   롱볼 = 킥 범위 ≥ 공중볼 거리 (LONG_PASS_MIN 6 — 기본 킥 5 는 절대 못 함) · 전진 = 3칸 앞 패스·드리블 (킥 또는 무브 범위 ≥ 3)
//   짧은 연결 = 2칸 패스 (킥 ≥ 2) · 슛 = 킥 ≥ 1 · 버티기 = 앞 1칸 (무브 ≥ 1) · 칸 임무(키퍼·압박·뒤에 남음·침투·폭 …) = 그 칸으로 이동 (무브 ≥ 1 — 여러 차례면 어디든)
bool role_able(int role, const Player &p) {
	switch (role) {
		case RL_NONE: return true;
		case RL_LONG: return kick_reach(p) >= LONG_PASS_MIN;
		case RL_ADVANCE: return std::max(kick_reach(p), move_reach(p)) >= 3;
		case RL_SHORT: return kick_reach(p) >= 2;
		case RL_SHOOT: return kick_reach(p) >= 1;
		default: return move_reach(p) >= 1;
	}
}
// 공 임자 임무 순서 [전술 + 1] — 첫째·둘째 = HR 표 · 못 하면 그 전술의 다음 공 임자 임무 (이미 맡은 것·못 하는 것은 건너뜀)
//   카테 롱볼 → 전진 (둘째 슛은 이미 맡음) · 키퍼(배급)는 슛·전진 없음: 카테 롱볼 → 짧은 연결
static const int HOLDER_SEQ[TAC_N + 1][4] = { { RL_SHOOT, RL_HOLD, RL_ADVANCE, RL_SHORT }, { RL_ADVANCE, RL_SHOOT, RL_SHORT, RL_HOLD },
	{ RL_SHORT, RL_HOLD, RL_ADVANCE, RL_SHOOT }, { RL_LONG, RL_SHOOT, RL_ADVANCE, RL_SHORT } };
static const int KEEPER_SEQ[TAC_N + 1][3] = { { RL_HOLD, RL_SHORT, RL_NONE }, { RL_SHORT, RL_HOLD, RL_NONE }, { RL_SHORT, RL_HOLD, RL_NONE }, { RL_LONG, RL_SHORT, RL_HOLD } };
int able_role(int tac, int role, int other, const Player &p, bool keeper) {
	if (role == RL_NONE || role_able(role, p))
		return role;
	const int k = tac >= 0 && tac < TAC_N ? tac + 1 : 0;
	if (holder_role(role)) {
		const int *q = keeper ? KEEPER_SEQ[k] : HOLDER_SEQ[k];
		const int n = keeper ? 3 : 4;
		int i = 0;
		while (i < n && q[i] != role)
			i++;
		for (int j = i + 1; j < n; j++)
			if (q[j] != RL_NONE && q[j] != other && role_able(q[j], p))
				return q[j];
		return RL_NONE;
	}
	return RL_NONE;   // 칸 임무는 무브 ≥ 1 이면 늘 됨 (여기 안 옴 — 시험 「불가능 임무 0」)
}

void roles_of(const State &s, int team, int tac, int phase, int out[PLAYERS], int out2[PLAYERS]) {
	int dummy[PLAYERS];
	if (!out2)
		out2 = dummy;
	roles_core(s, team, tac, phase, out, out2);
	for (int u = 0; u < PLAYERS; u++) {
		if (out[u] == RL_NONE && out2[u] == RL_NONE)
			continue;
		const Player &p = s.players[u];
		const bool keeper = g_slot1[u] == 1 || (g_slot1[u] == 0 && is_goal_of(p.team, p.pos));
		out[u] = able_role(tac, out[u], out2[u], p, keeper);
		out2[u] = able_role(tac, out2[u], out[u], p, keeper);
		if (out[u] == RL_NONE)
			out[u] = out2[u], out2[u] = RL_NONE;
		if (out2[u] == out[u])
			out2[u] = RL_NONE;
	}
}

// 공이 올 수 있는 곳 (침투 — 12-12 「패스가 닿는 칸」): 우리 공 임자(나 아님)의 킥 범위 안 · 공중볼 거리(LONG_PASS_MIN) 아래면 땅볼 길 하나가 열려 있음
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
			if (!ix && !iy)
				continue;
			const V2 t{ o.pos.x + sx * ix, o.pos.y + sy * iy };
			if (foe[t.y * W + t.x] || is_goal(t))
				continue;
			ok[t.y * W + t.x] = (ix && ok[t.y * W + t.x - sx]) || (iy && ok[(t.y - sy) * W + t.x]);
		}
	return ok[d.y * W + d.x];
}

bool role_ok(const State &s, int tac, int role, int uid, V2 d) {
	const Player &p = s.players[uid];
	const int team = p.team;
	bool hb = false;
	const Sit x = read_team(s, team, hb);
	const V2 b = x.ball;
	if (!hb && !keeper_role(role) && role != RL_WIDE && role != RL_FRONT && role != RL_COUNTER && role != RL_RUN)
		return false;   // 공 없는 판 = 공에 기대는 임무(압박·뒤에 남음·축·연결·좁히기·패스길·마크)는 판정 안 함 (12-12)
	switch (role) {
		case RL_KEEPER: case RL_SWEEPER: case RL_BUILDER:   // 키퍼 = 골대 칸 · 전진할 때(keeper_out)면 그 칸도
			return is_goal_of(team, d) || keeper_out(s, uid, d) != KO_NONE;
		case RL_PRESS: case RL_PRESS1: case RL_CAGE: {   // 압박 = 공 임자 곁 1칸 (다가가기만은 실패 · 12-12)
			if (manhattan(d, b) > 1)
				return false;
			if (role == RL_PRESS1) {   // 1차 압박 = 우리 선수 중 처음 붙음 (이미 곁에 다른 우리 선수가 있으면 아님 — 클롭 「첫 사람이 간다」)
				for (const Player &q : s.players)
					if (q.placed() && q.team == team && q.uid != uid && manhattan(q.pos, b) <= 1)
						return false;
			}
			if (role == RL_CAGE)   // 가두기 = 곁 칸 가운데 공 임자가 빠질 앞(우리 골대 쪽)·옆 칸 — 뒤로만 돌려 보내기 (게겐 「가두기」)
				return depth(team, d) <= depth(team, b);
			return true;
		}
		case RL_LAST: case RL_LIBERO: case RL_BLOCK: {
			// 맨 뒤 = 우리 필드 선수(키퍼 자리·골대 칸 빼고 · 나 빼고) 가운데 가장 얕은 깊이 others
			int others = W;
			for (const Player &q : s.players)
				if (q.placed() && q.team == team && q.uid != uid && !is_goal(q.pos) && g_slot1[q.uid] != 1)
					others = std::min(others, depth(team, q.pos));
			const int dd = depth(team, d);
			if (role == RL_LAST && dd > others)
				return false;   // 최후방 = 맨 뒤 (같은 줄 포함)
			if (role == RL_LIBERO && !(dd < others && dd >= others - 2))
				return false;   // 리베로 = 다른 필드 선수보다 1~2줄 뒤 (수비 줄 뒤 공간 — 베켄바워·피키의 스위퍼)
			if (x.atk)   // 공격 = 라인(막대 8) 위로 안 올라감 · 전술 없음 = 우리 진영
				return dd <= (tac >= 0 && tac < TAC_N ? line_c(SL[tac]) + 1 : W / 2 - 1);
			if (role == RL_LIBERO)
				return dd < depth(team, b);   // 수비 = 공보다 우리 골대 쪽 (줄 뒤를 덮음 · 공 줄 맞추기는 최후방·길목차단 몫)
			const int db = depth(team, b);   // 최후방·길목차단 수비 = 공과 우리 골대 가운데를 잇는 줄 ±1
			const float gy = 0.5f * float(H - 1), yl = gy + (float(b.y) - gy) * float(dd) / float(std::max(1, db));
			return dd < db && std::fabs(float(d.y) - yl) <= 1.5f;
		}
		case RL_FRONT:   // 전방 = 우리 진영 맨 앞 줄부터 앞에 남음
			return depth(team, d) >= W / 2 - 1;
		case RL_COUNTER:   // 역습수 = 상대 진영 두 줄째부터 깊이 남음 (전방보다 두 줄 더 — 에레라 인테르 「앞에 한 명 높이」)
			return depth(team, d) >= W / 2 + 1;
		case RL_WIDE:
			return d.y <= 1 || d.y >= H - 2;
		case RL_RUN: {   // 침투 = 상대 마지막 필드 수비보다 한 줄 더 깊이 (12-12) — 상대 키퍼는 어디 있든 늘 뺌
			int gk = -1;   // 상대 키퍼 = 포메이션 키퍼 자리 선수 · 자리가 없으면 그 골대 칸 선수
			for (const Player &q : s.players)
				if (q.placed() && q.team != team && g_slot1[q.uid] == 1)
					gk = q.uid;
			if (gk < 0)
				gk = s.goalie(1 - team);
			int last = 0;   // 우리 쪽에서 본 깊이 = 큰 값
			for (const Player &q : s.players)
				if (q.placed() && q.team != team && q.uid != gk)
					last = std::max(last, depth(team, q.pos));
			return depth(team, d) > last && ball_can_reach(s, uid, d);   // + 공이 올 수 있는 곳 (12-12)
		}
		case RL_PIVOT: case RL_LINK: {
			const int m = manhattan(d, b);
			if (m < 1 || m > 2)
				return false;
			if (role == RL_PIVOT)   // 축 = 공과 같은 줄이거나 뒤 (부스케츠 — 공 뒤 안전한 받을 곳)
				return depth(team, d) <= depth(team, b);
			return ball_can_reach(s, uid, d);   // 연결 = 땅볼 패스가 닿는 칸 (패스길 열림 — 사비 「다음 패스를 받을 곳」)
		}
		case RL_SHIFT:   // 좁히기 = 공 줄 ±2 · 공보다 우리 골대 쪽 (공과 우리 골대 사이로 모임)
			return std::abs(d.y - b.y) <= 2 && depth(team, d) <= depth(team, b);
		case RL_LANE:   // 패스길 막기 = 공 임자와 상대 동료(골대 칸 빼고) 사이 곧은 길 위 칸
			for (const Player &q : s.players)
				if (q.placed() && q.team != team && q.uid != s.ball_owner && !is_goal(q.pos) && d != b && d != q.pos && manhattan(b, d) + manhattan(d, q.pos) == manhattan(b, q.pos))
					return true;
			return false;
		case RL_MARK:   // 대인 마크 = 상대 필드 선수(공 임자 빼고) 곁
			for (const Player &q : s.players)
				if (q.placed() && q.team != team && q.uid != s.ball_owner && !is_goal(q.pos) && manhattan(d, q.pos) == 1)
					return true;
			return false;
	}
	return false;   // 공 임자 임무는 칸이 아니라 수로 (role_act_ok)
}

bool role_hold_ok(const State &s, int tac, int role, int uid) {
	if (uid < 0 || uid >= PLAYERS || s.phase != PLAY || holder_role(role) || !s.players[uid].placed())
		return false;
	return role_ok(s, tac, role, uid, s.players[uid].pos);
}

bool role_act_ok(const State &s, int tac, int role, const Action &a, const std::vector<V2> *path) {
	if (a.uid < 0 || a.uid >= PLAYERS || s.phase != PLAY)
		return false;
	const Player &p = s.players[a.uid];
	if (holder_role(role)) {
		if (s.ball_owner != a.uid)
			return false;
		switch (role) {
			case RL_SHOOT:   // 슛 = 슛을 찬다
				return a.t == A_SHOT;
			case RL_ADVANCE:   // 전진 = 앞으로 3칸 이상 가는 패스·드리블 (게겐 막대 2 길게 앞으로 · 임무퀘스트 「앞으로」)
				return (a.t == A_PASS || a.t == A_DRIBBLE) && depth(p.team, a.dest) - depth(p.team, p.pos) >= 3;
			case RL_SHORT:   // 짧은 연결 = 2칸 안 동료에게 패스 (티키 막대 2 한 칸씩)
				return a.t == A_PASS && manhattan(p.pos, a.dest) <= 2;
			case RL_LONG:   // 롱볼 = 공중볼 거리(LONG_PASS_MIN) 이상 패스 (카테 막대 1 긴 패스)
				return a.t == A_PASS && manhattan(p.pos, a.dest) >= LONG_PASS_MIN;
			case RL_HOLD: {   // 버티기 (12-12) = 둔 뒤에도 우리 공 + (공을 앞으로 1칸 이상 옮김 · 또는 경합을 이기고 지킴) — 슛·태세·제자리 = 실패
				if (a.t == A_SHOT || a.t == A_STANCE || a.t == A_PLACE || a.dest == p.pos)
					return false;
				std::vector<Event> *ev = g_events;
				const std::vector<V2> *gp = g_path;
				std::vector<Event> mine;
				g_events = &mine, g_path = path;   // 화면이 그린 길(또는 apply 가 고를 길)로 — 실제로 두는 길과 같게 (12-12)
				State u = s;
				const bool kept = apply_action(u, a) && u.phase == PLAY && u.ball_owner >= 0 && u.players[u.ball_owner].team == p.team;
				g_events = ev, g_path = gp;
				if (!kept)
					return false;
				if (depth(p.team, u.players[u.ball_owner].pos) - depth(p.team, p.pos) >= 1)
					return true;
				for (const Event &e : mine)
					if (e.kind == 0 || e.kind == 7)   // 경합·몸 통과를 겪고도 우리 공 = 이기고 지킴
						return true;
				return false;
			}
		}
		return false;
	}
	if (a.t == A_STANCE)
		return (role == RL_PRESS1 || role == RL_CAGE || role == RL_PRESS) ? s.ball_owner >= 0 && manhattan(p.pos, s.players[s.ball_owner].pos) == 1 && role_ok(s, tac, role, a.uid, p.pos) : role_ok(s, tac, role, a.uid, p.pos);
	if (a.t != A_MOVE)
		return false;
	return role_ok(s, tac, role, a.uid, a.dest);
}

// 임무 묶음 — spec 9.1 전술별 이름 표(사용자 승인 「그 표대로 ㄱ」)의 수비 / 미드 / 공격 칸을 먼저 따르고, 표에 없는 임무는 근거 문서로:
//   공격: 전방·역습수(표 공격 칸 — 앞에 남음) · 침투(표 티키 공격 칸 · 제3자 움직임) · 슛·전진(공 임자 — 게겐 「빨리 앞으로·슛」 · 카테 「한 방」 = 공격수 몫)
//   미드: 1차 압박·가두기(표 게겐 미드 칸 — 전술근거 2-2 는 1차 압박을 공격으로도 봄, 표를 따름) · 압박(표 전술 없음 미드 칸) · 축·연결·폭(표 티키 미드 칸)
//         · 좁히기(전술근거 2-2 「미드는 가두기·2차 압박」) · 패스길 막기(티키 미드 높은 압박 · 길 끊기) · 짧은 연결·버티기(티키 미드 점유 — 공 임자) · 롱볼(카테 롱패스 출발점 = 미드 수아레스 · 전술근거 2-2)
//   수비: 최후방·리베로·길목차단(표 수비 칸 — 뒤에 남음 · 표 전술 없음은 길목차단을 미드에도 적었으나 다른 셋 전술은 수비라 수비) · 대인 마크(에레라 인테르 대인 수비 4 = 수비수 몫)
//   키퍼·없음 = 묶음 없음 (키퍼는 어느 묶음에도 안 넣음)
int role_group(int r) {
	switch (r) {
		case RL_FRONT: case RL_COUNTER: case RL_RUN: case RL_SHOOT: case RL_ADVANCE:
			return RG_ATK;
		case RL_PRESS1: case RL_CAGE: case RL_PRESS: case RL_SHIFT: case RL_LANE: case RL_PIVOT: case RL_LINK: case RL_WIDE: case RL_SHORT: case RL_LONG: case RL_HOLD:
			return RG_MID;
		case RL_LAST: case RL_LIBERO: case RL_BLOCK: case RL_MARK:
			return RG_DEF;
	}
	return RG_NONE;
}
// ---------- 포메이션 · 자리 ----------
// 자리 임무 표 (한 곳): [전술 + 1][자리] = { 이름 임무, 기본 묶음, 공격 · 수비 · 공격 전환 · 수비 전환 국면 첫째 임무 } · 자리 0 = 키퍼 (키퍼 전용 규칙 없음 — 늘 골대 칸)
//   근거 = docs/전술근거_1211.md · spec 9.1 전술별 이름 표 · 12-12 사용자 「수비 2명이면 최후방(가장 뒤 · 가운데)과 리베로(그 앞 · 커버)」 · 「국면에 따라 미드필더가 공격수가 될 수도」
//   없음  기본 1·2·1·1 — 국면 몫 그대로 (막대 없음 = 바뀌는 몫 없음): 최후방 · 길목차단 / 압박(수비 = 공에 다가감 · 공격 = 연결) / 전방
//   게겐  기본 1·1·2·1 — 공격 전환 = 1차 압박이 침투(공격 2 — 클롭 「뺏고 빨리 앞으로」) · 수비 전환 = 전방도 압박(뺏긴 곳에서 곧장 되찾기 — 게겐프레싱 자체)
//   티키  기본 1·1·2·1 — 수비 = 축·폭 패스길 막기 · 침투는 앞에 남아 첫 줄 · 수비 전환 = 축·침투 압박(바르사 「6초 규칙」)
//   카테  기본 1·2·1·1 — 수비 = 연결이 대인 마크(수비 3 · 에레라 인테르 대인 수비) · 공격 전환 = 연결이 침투(공격 2 · 역습 「한 방」) · 수비 전환 = 좁히기
const int SLOT_ROLES[TAC_N + 1][PER_TEAM][6] = {
	{ { RL_KEEPER, RG_NONE, RL_KEEPER, RL_KEEPER, RL_KEEPER, RL_KEEPER }, { RL_LAST, RG_DEF, RL_LAST, RL_LAST, RL_LAST, RL_LAST }, { RL_BLOCK, RG_DEF, RL_BLOCK, RL_BLOCK, RL_BLOCK, RL_BLOCK },
		{ RL_PRESS, RG_MID, RL_LINK, RL_PRESS, RL_LINK, RL_PRESS }, { RL_PRESS, RG_MID, RL_LINK, RL_PRESS, RL_LINK, RL_PRESS }, { RL_FRONT, RG_ATK, RL_FRONT, RL_FRONT, RL_FRONT, RL_FRONT } },
	{ { RL_SWEEPER, RG_NONE, RL_SWEEPER, RL_SWEEPER, RL_SWEEPER, RL_SWEEPER }, { RL_LAST, RG_DEF, RL_LAST, RL_LAST, RL_LAST, RL_LAST }, { RL_PRESS1, RG_MID, RL_LINK, RL_PRESS1, RL_RUN, RL_PRESS1 },
		{ RL_CAGE, RG_MID, RL_LINK, RL_CAGE, RL_LINK, RL_CAGE }, { RL_CAGE, RG_MID, RL_LINK, RL_CAGE, RL_LINK, RL_CAGE }, { RL_FRONT, RG_ATK, RL_RUN, RL_FRONT, RL_RUN, RL_PRESS } },
	{ { RL_BUILDER, RG_NONE, RL_BUILDER, RL_BUILDER, RL_BUILDER, RL_BUILDER }, { RL_LAST, RG_DEF, RL_LAST, RL_LAST, RL_LAST, RL_LAST }, { RL_PIVOT, RG_MID, RL_PIVOT, RL_LANE, RL_PIVOT, RL_PRESS },
		{ RL_WIDE, RG_MID, RL_WIDE, RL_LANE, RL_WIDE, RL_LANE }, { RL_WIDE, RG_MID, RL_WIDE, RL_LANE, RL_WIDE, RL_LANE }, { RL_RUN, RG_ATK, RL_RUN, RL_FRONT, RL_RUN, RL_PRESS } },
	{ { RL_KEEPER, RG_NONE, RL_KEEPER, RL_KEEPER, RL_KEEPER, RL_KEEPER }, { RL_LAST, RG_DEF, RL_LAST, RL_LAST, RL_LAST, RL_LAST }, { RL_LIBERO, RG_DEF, RL_LIBERO, RL_LIBERO, RL_LIBERO, RL_LIBERO },
		{ RL_LINK, RG_MID, RL_LINK, RL_MARK, RL_RUN, RL_SHIFT }, { RL_LINK, RG_MID, RL_LINK, RL_MARK, RL_RUN, RL_SHIFT }, { RL_COUNTER, RG_ATK, RL_COUNTER, RL_COUNTER, RL_COUNTER, RL_COUNTER } },
};
// 둘째 임무 표 [전술 + 1][자리][국면] (12-12 사용자 「국면마다 임무 1~2개」 · 「그 포지션에 맞는 임무만」 — 위치로 안 바뀜 · 없음 = 0):
//   게겐 = 전방이 수비 때 + 압박(앞에서부터 누름 — 클롭 「전방이 첫 수비수」) · 수비 전환 때 압박 + 길목차단(뺏긴 곳 되찾기 + 뒤로 가는 패스길 끊기)
//   티키 = 축·침투가 수비 전환 때 압박 + 패스길 막기(바르사 「6초 규칙」 — 누르며 가까운 패스길을 닫음)
//   카테 = 역습수가 공격 전환 때 + 침투(뺏자마자 수비 뒤로 「한 방」) · 연결이 수비 전환 때 좁히기 + 대인 마크(내려앉으며 붙음)
//   없음 = 둘째 없음 (막대 없음)
const int SLOT_ROLES2[TAC_N + 1][PER_TEAM][4] = {   // 6대6 (12-15): 자리 4 = 셋째 미드(자리 3 복사 [임시]) · 자리 5 = 공격
	{ {}, {}, {}, {}, {}, {} },
	{ {}, {}, {}, {}, {}, { 0, RL_PRESS, 0, RL_BLOCK } },
	{ {}, {}, { 0, 0, 0, RL_LANE }, {}, {}, { 0, 0, 0, RL_LANE } },
	{ {}, {}, {}, { 0, 0, 0, RL_MARK }, { 0, 0, 0, RL_MARK }, { 0, 0, RL_RUN, 0 } },
};
// 자리 맞는 직업 [전술 + 1][자리][직업 번호 0~15] — 0 안 맞음 · 1 보통 · 2 잘 맞음. 12-14 측정으로 채움 (docs/전술_1213.md 직업×자리 180칸 — 64탐색 6,000판 ·
//   같은 자리 평균 대비 승률 효과가 95 % 폭의 1.5배 넘게 0 에서 먼 칸만 · 나머지 보통). 전술 없음 = 세 전술 모두 같은 쪽으로 뚜렷한 키퍼 칸만 (헌터 +21~24 · 스프린터 −13~−14 %p)
int JOB_FIT[TAC_N + 1][PER_TEAM][16];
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
		JOB_FIT[1][5][2] = 0;   // 게겐 자리 5(공격) 타워
		JOB_FIT[1][5][15] = 0;   // 게겐 자리 5(공격) 엔진
		JOB_FIT[2][0][6] = 2;   // 티키 자리 0 헌터
		JOB_FIT[2][0][10] = 0;   // 티키 자리 0 스프린터
		JOB_FIT[2][1][15] = 0;   // 티키 자리 1 엔진
		JOB_FIT[2][3][15] = 0;   // 티키 자리 3 엔진
		JOB_FIT[2][5][15] = 0;   // 티키 자리 5(공격) 엔진
		JOB_FIT[3][0][2] = 2;   // 카테 자리 0 타워
		JOB_FIT[3][0][3] = 0;   // 카테 자리 0 트릭스터
		JOB_FIT[3][0][6] = 2;   // 카테 자리 0 헌터
		JOB_FIT[3][0][10] = 0;   // 카테 자리 0 스프린터
		JOB_FIT[3][1][8] = 2;   // 카테 자리 1 월
		JOB_FIT[3][1][15] = 0;   // 카테 자리 1 엔진
		JOB_FIT[3][2][14] = 2;   // 카테 자리 2 부스터
		JOB_FIT[3][2][15] = 0;   // 카테 자리 2 엔진
		JOB_FIT[3][3][14] = 2;   // 카테 자리 3 부스터
		JOB_FIT[3][3][15] = 0;   // 카테 자리 3 엔진
		JOB_FIT[3][5][10] = 2;   // 카테 자리 5(공격) 스프린터
		JOB_FIT[3][5][15] = 0;   // 카테 자리 5(공격) 엔진
		JOB_FIT[1][4][15] = 0;   // 게겐 자리 4 엔진 (셋째 미드 = 자리 3 복사 [임시] 12-15)
		JOB_FIT[2][4][15] = 0;   // 티키 자리 4 엔진 (셋째 미드 = 자리 3 복사 [임시] 12-15)
		JOB_FIT[3][4][14] = 2;   // 카테 자리 4 부스터 (셋째 미드 = 자리 3 복사 [임시] 12-15)
		JOB_FIT[3][4][15] = 0;   // 카테 자리 4 엔진 (셋째 미드 = 자리 3 복사 [임시] 12-15)
	}
} fit_init;

void formation_of(int tac, Slot out[PER_TEAM]) {
	const int k = tac >= 0 && tac < TAC_N ? tac + 1 : 0;
	const float *S = k ? SL[tac] : nullptr;
	constexpr int top = W / 2 - 1;   // 우리 진영 맨 앞 줄
	int nd = 0;
	for (int i = 0; i < PER_TEAM; i++) {
		const int *r = SLOT_ROLES[k][i];
		out[i].name_role = r[0], out[i].group = r[1];
		for (int ph = 0; ph < 4; ph++)
			out[i].r[ph] = r[2 + ph], out[i].r2[ph] = SLOT_ROLES2[k][i][ph];
		nd += r[1] == RG_DEF;
	}
	// 극단 (12-12 사용자 「극한으로 전술 구현」): 8 라인 → 수비 줄 = 라인 가운데 − 3 (게겐 10 → 4 = 키퍼 빼고 전원 높이 · 티키 8 → 3 · 카테 0 → 1 = 깊게) · 없음 = 기본 대형 뒤 줄 W/2 − 3
	//   미드 줄 = 내려앉음(라인 < 5)이면 수비 줄 + 1 (카테 = 골대 앞에 넷) · 아니면 수비 줄 + 수비 인원 · 공격 = 우리 진영 맨 앞 줄 (카테 = 앞에 한 명만)
	const int xd = std::clamp(S ? line_c(S) - 3 : W / 2 - 3, 1, top - 1);
	const int xm = std::clamp(S && S[LINE] < 5 ? xd + 1 : xd + nd, 2, top - 1);
	const float wide = S ? S[WIDE] : 5.0f, gap = S ? S[GAP] : 10.0f;   // 없음 = 기본 대형 (폭 가운데 · 뒤 둘 넓게)
	const float h = 0.5f + wide * 0.3f;   // 3 폭: 미드 둘 = 가운데 ± h (막대 0 → 붙음 · 10 → 양 끝 줄)
	int di = 0, mi = 0, nm = 0;
	for (int i = 0; i < PER_TEAM; i++)
		nm += out[i].group == RG_MID;
	for (int i = 0; i < PER_TEAM; i++) {
		Slot &sl = out[i];
		if (sl.group == RG_NONE)
			sl.t = { 0, GOAL_Y0 };
		else if (sl.group == RG_DEF)   // 수비 첫째 = 최후방 (가장 뒤 · 가운데) · 둘째 = 9 간격 좁음(< 5) → 바로 앞 칸 커버(리베로) · 넓음 → 같은 줄 옆(H − 2)
			sl.t = di++ == 0 ? V2{ xd, GOAL_Y0 } : (gap < 5 ? V2{ xd + 1, GOAL_Y0 } : V2{ xd, H - 2 });
		else if (sl.group == RG_MID) {
			int y = nm == 1 ? GOAL_Y0 + 1 : int(std::lround((H - 1) / 2.0f + (mi == 0 ? -h : h)));
			if (sl.name_role == RL_PIVOT)
				y = GOAL_Y0;   // 축 = 가운데
			if (mi >= 2)
				y = GOAL_Y0 + 1;   // 셋째 미드 (6대6 12-15 [임시]) = 가운데 — 겹치면 아래에서 옆 칸
			mi++;
			sl.t = { xm, std::clamp(y, 0, H - 1) };
		} else
			sl.t = { top, GOAL_Y0 + 1 };
	}
	for (int i = 1; i < PER_TEAM; i++)   // 겹친 자리 = 같은 세로줄에서 가장 가까운 빈 칸 (위 먼저 · 결정론)
		for (int d = 0; d < 2 * H; d++) {
			bool hit = false;
			for (int j = 0; j < i; j++)
				hit = hit || out[j].t == out[i].t;
			if (!hit)
				break;
			const int y = out[i].t.y + (d % 2 == 0 ? -(d / 2 + 1) : d / 2 + 1);
			if (y >= 0 && y < H)
				out[i].t.y = y;
		}
}

int job_fit(int tac, int slot, int position) {
	const int k = tac >= 0 && tac < TAC_N ? tac + 1 : 0;
	return slot >= 0 && slot < PER_TEAM && position >= 0 && position < 16 ? JOB_FIT[k][slot][position] : 1;
}

// 직업 계열 → 묶음 (화면 선호 첫 값과 같은 규칙 — family_of): 킥 계열 = 공격 · 디펜스 계열 = 수비 · 무브·체력 계열·신입생 = 미드
int family_group(int position) {
	const int fam = family_of(position);
	return fam == ST_KICK ? RG_ATK : fam == ST_DEF ? RG_DEF : RG_MID;
}
// 스탯 점수 (자리 묶음별): 키퍼 = 디펜스 · 수비 = 디펜스 · 미드 = 체력 + 킥 + 무브 · 공격 = 킥 + 무브 — 성장 + 그 계열 직업 단계
static int slot_stat(const Player &p, int group) {
	const int fam = family_of(p.position), lv = spec_lv(p);
	const int kick = p.bonus[ST_KICK] + (fam == ST_KICK ? lv : 0), def = p.bonus[ST_DEF] + (fam == ST_DEF ? lv : 0);
	const int mv = p.bonus[ST_DRIBBLE] + (fam == ST_DRIBBLE ? lv : 0), sta = p.bonus[ST_STAM] + (fam == ST_STAM ? lv : 0);
	switch (group) {
		case RG_NONE: case RG_DEF: return 2 * def;
		case RG_MID: return sta + kick + mv;
		default: return kick + mv;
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
		for (int k = 0; forced[i] < 0 && g >= RG_ATK && k < PER_TEAM; k++)
			if (f[k].group == g && !taken[k]) {
				forced[i] = k, taken[k] = true;
				break;
			}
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

void set_role_pref(int uid, int group) {
	if (uid >= 0 && uid < PLAYERS)
		g_pref1[uid] = group >= RG_ATK && group <= RG_DEF ? group + 1 : 0;
}
int phase_of(const State &s, int team) {
	const int d = s.turn_count - s.poss_tc;   // 화면 player_mode.phase_of 와 같은 셈 (공격 전환 3 · 수비 전환 4 — 엔진 차례 수)
	if (s.poss_team == team)
		return d < 3 ? PH_ATK_TR : PH_ATK;
	return d < 4 ? PH_DEF_TR : PH_DEF;
}
void clear_prefs() {
	for (int &v : g_pref1)
		v = 0;
}
int role_pref(int uid) { return uid >= 0 && uid < PLAYERS ? g_pref1[uid] - 1 : RG_NONE; }

const char *role_name(int r) {
	static const char *N[RL_ALL] = { "", "키퍼", "최후방", "리베로", "길목차단", "1차 압박", "가두기", "전방", "역습수", "축", "연결", "침투", "폭", "압박",
		"슛", "전진", "짧은 연결", "롱볼", "버티기", "좁히기", "패스길 막기", "대인 마크", "스위퍼 키퍼", "빌드업 키퍼" };
	return r >= 0 && r < RL_ALL ? N[r] : "";
}
const char *role_desc(int r) {
	static const char *D[RL_ALL] = { "",
		"우리 골대 칸을 지킨다",
		"우리 필드 선수 가운데 맨 뒤에 선다 — 수비 땐 공과 우리 골대 사이 줄 위 · 공격 땐 라인 위로 안 올라감",
		"다른 필드 선수보다 1~2줄 뒤에서 그 뒤 공간을 덮는다 — 수비 땐 공보다 우리 골대 쪽 · 공격 땐 라인 위로 안 올라감",
		"공과 우리 골대 사이 줄 위에 선다 — 공격 땐 라인 위로 안 올라감",
		"우리 선수 가운데 처음으로 공 임자 곁(1칸)에 붙는다",
		"공 임자 곁(1칸) 가운데 우리 골대 쪽·옆 칸을 막는다",
		"우리 진영 맨 앞 줄부터 앞에 남는다",
		"상대 진영 두 줄째부터 깊이 남는다",
		"공 임자 곁 1~2칸 · 공과 같은 줄이거나 뒤에서 받을 곳이 된다",
		"공 임자 곁 1~2칸 · 땅볼 패스가 닿는 칸에 선다",
		"상대 마지막 필드 수비보다 깊이 · 우리 공 임자 패스가 닿는 칸으로 뛰어든다",
		"바깥 두 줄(위·아래 끝 줄과 그 옆 줄)에 선다",
		"공 임자 곁(1칸)에 붙는다 — 태세면 태클",
		"슛을 찬다",
		"앞으로 3칸 이상 패스하거나 드리블한다",
		"2칸 안 동료에게 패스한다",
		"6칸 이상(공중볼) 패스한다",
		"공을 앞으로 1칸 이상 옮기거나 경합을 이기고 우리 공으로 남는다",
		"공 줄 ±2 안 · 공보다 우리 골대 쪽으로 모인다",
		"공 임자와 상대 동료(골대 칸 빼고) 사이 곧은 길 위에 선다",
		"상대 필드 선수 하나 곁(1칸)에 붙는다 — 공 임자·골대 칸 선수 빼고",
		"우리 골대 칸을 지키다가, 우리 선수가 모두 공보다 앞에 있을 때 나가서 공을 뺏고 앞으로 패스한다",
		"우리 골대 칸을 지키다가, 우리 진영에서 공을 돌릴 때 골대 앞으로 나와 패스를 받아 준다" };
	return r >= 0 && r < RL_ALL ? D[r] : "";
}

void set_role_weight(float w) { g_role_w = w; }
void set_role_search(float w) { g_role_search = w; }

float tac_slider(int tac, int i) { return tac >= 0 && tac < TAC_N && i >= 0 && i < SL_N ? SL[tac][i] : 5.0f; }
void set_tac_slider(int tac, int i, float v) {
	if (tac >= 0 && tac < TAC_N && i >= 0 && i < SL_N)
		SL[tac][i] = std::max(SL_LO[i], std::min(SL_HI[i], SL_INT[i] ? std::round(v) : v));
}

uint32_t pos_key(const State &s) {
	Fnv f;
	f.i(s.phase); f.i(s.turn_team); f.i(s.pts); f.i(s.ball_owner); f.i(s.keeper);
	for (int t = 0; t < 2; t++)
		f.i(s.goals[t]);
	for (const Player &p : s.players)   // 칸만 (체력·태세·버티는 힘은 뺌 — 그것만 다른 판을 돌아도 같은 판으로 본다)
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
		if (r.acts[i].t == r.action.t && r.acts[i].uid == r.action.uid && r.acts[i].dest == r.action.dest && r.acts[i].strong == r.action.strong)
			first = int(i);
	if (first >= 0 && may(r.action.uid) && fresh(r.action))
		return first;
	std::vector<int> ord;
	for (size_t i = 0; i < r.acts.size() && i < r.policy.size(); i++)
		if (may(r.acts[i].uid) && r.policy[i] > 0.0f)   // 정책 0 = 탐색 뿌리에서 뺀 수 (성 ① — card_az search)
			ord.push_back(int(i));
	std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) { return r.policy[size_t(a)] > r.policy[size_t(b)]; });
	if (g_meaning_rule & 16)   // E (12-12 AI 진단): 되풀이 피하기 대안 = 의미 있는 수 먼저 (그 안에서 정책 순)
		std::stable_partition(ord.begin(), ord.end(), [&](int i) { return act_meaning(s, r.acts[size_t(i)]).cls != MN_NULL; });
	for (int i : ord)
		if (fresh(r.acts[size_t(i)]))
			return i;
	return first;
}

} // namespace az
} // namespace card
} // namespace cf
