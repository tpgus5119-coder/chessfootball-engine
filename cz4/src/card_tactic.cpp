// 전술 대본 — 막대 10개 + 망의 이 팀 전술 입력(g_team_tac). 규칙은 하나도 바꾸지 않는다(AI 버릇만). card_az.cpp search() 뿌리가 g_tac_score 로 부른다:
// 대본 점수가 높은 수 넷은 꼭 탐색 · 값이 최선 − TAC_EPS 안인 수 중 점수가 가장 높은 수를 둔다 · 이기는 쪽 슛은 가로채지 않는다(보이면 슛).
#include <algorithm>
#include <cmath>

#include "card_az.h"
#include "card_hash.h"
#include "card_tactic.h"

namespace cf {
namespace card {
namespace az {

namespace {

// ---------- 막대 10개 (번호 1~10 = 칸 0~9 · 값 0~10, 2·4·6·10 은 수 그대로) — 표는 여기 한 곳 ----------
// 공격  1 드리블↔패스  2 얼마나 앞으로(패스·드리블 거리 1~6칸 · 늘 앞으로)  3 공격 폭 가운데↔측면(공 가진·공 없는 선수 모두)
//       4 뒤에 남는 수(골대 포함 0~4명 — 우리 골대에 가까운 n명은 라인 높이(8) 위로 안 올라감)  5 나머지 공 없는 선수 받으러(공 곁 1~2칸)↔침투
// 수비  6 덤비는 거리(0~6칸 — 공 임자에게 가장 가까운 최대 2명이 이 칸 안이면 다가감)  7 나머지 수비 자리 지킴↔공 쪽으로 좁힘
//       8 라인 높이 내려앉음↔높은 라인  9 수비 간격 좁게 붙어 서기↔넓게 벌려 서기  10 수비 때 앞에 남는 수(0·1명 — 가장 앞 선수가 우리 진영 맨 앞 줄 뒤로 안 내려오고 뺏으면 그에게 곧장)
// 막대 밖 규칙은 하나: 앞에 남김(10 = 1) 팀은 상대 수비가 갖춰졌으면(역습 아님) 뒤에 남는 수를 1 줄여 둘이 공격
// 값 근거 = data/cz4/전술_막대10_1210.md (10×6·4대4 에서 정함) — 12-11 판 12×8·5대5 로 판에 묶인 값만 비례로 옮김:
//   칸 막대(2·6)·라인 높이(8)·간격(9) = × W/10 (1.2) · 명 막대(4) = 끝값 PER_TEAM − 2 (카테나치오 「앞 한 명 빼고 모두 뒤」 그대로)
//                        1   2   3   4   5   6   7   8   9  10
// 12-12 사용자 「모든 전술 극단적으로 · 강해야 함」: 정체성 막대를 끝값으로 (← 표시) · 근거 문서(docs/전술근거_1211.md)의 극단 방향 칸(티키 라인 8 · 압박 5)
//   망 없는 탐색 800판 실측(임시 — 새 망이 배우면 다시 잰다): 전술 없는 팀 상대 게겐 47.4 · 티키 48.7 · 카테 50.7 % (±3.5)
float SL[TAC_N][SL_N] = { { 5,  6,  3,  0,  10, 6,  10, 10, 2,  0 },    // 게겐프레싱 — 길게 앞으로← · 침투← · 가까운 둘이 끝까지 압박← · 공 쪽으로 좁힘← · 최고 라인← · 뒤에 아무도 안 남김←
                          { 10, 1,  10, 1,  0,  5,  2,  8,  5,  0 },    // 티키타카 — 늘 패스← · 한 칸씩← · 폭 끝까지← · 공 곁으로 받으러 옴← · 압박 5·라인 8 (근거: 바르사 높은 압박·높은 라인)
                          { 10, 6,  2,  4,  7,  2,  8,  0,  0,  1 } };  // 카테나치오 — 긴 패스← (근거: 전환 골 첫 행동 패스 68~77 %) · 길게← · 넷 뒤← · 최저 라인← · 붙어 섬← · 한 명 앞← · 공 쪽 좁힘 8 (강도 조정)
constexpr float BS = float(W) / 10.0f;   // 판 비례 (막대 값을 정한 10×6 기준)
constexpr float SL_LO[SL_N] = { 0, 1, 0, 0, 0, 0, 0, 0, 0, 0 };
constexpr float SL_HI[SL_N] = { 10, 6, 10, PER_TEAM - 1, 10, 6, 10, 10, 10, 1 };   // 2·6 칸 끝 = 5 × BS 반올림
constexpr bool SL_INT[SL_N] = { false, true, false, true, false, true, false, false, false, true };   // 칸·명 막대 (정수)
enum { PASS, LEN, WIDE, REST, RUN, PRESS, SHIFT, LINE, GAP, OUT };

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
// 공 임자가 기다리는 선수에게 닿게 하는 거리: 패스 범위 · 2단계 엔진은 포인트 없이 먼저 옮겨 갈 수 있어 이동 범위를 더한다 (1단계 = 한 차례 1번)
int deliver_range(const State &s, const Player &hp) {
	return act_range(s, hp, C_KICK) + (hp.position == ENGINE && spec_lv(hp) >= 2 && stam(hp) >= 2 * ENGINE_COST ? move_stat(hp) : 0);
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
	if (a.t != A_MOVE || is_goal_of(x.team, p.pos))
		return 0.0f;   // 태세는 망이 판단 · 수비 때 골대 칸 선수는 대본이 끌어내지 않는다 (라인·간격·압박 모두 — 탐색이 정한다)
	const int d0 = depth(x.team, p.pos), dd = depth(x.team, a.dest);
	const int closer = manhattan(p.pos, x.ball) - manhattan(a.dest, x.ball);
	if (waiter(s, x, S) == p.uid) {   // 10 앞에 남는 선수: 우리 진영 맨 앞 줄 뒤로만 안 내려오면 자리는 망·탐색이 고른다
		constexpr int top = W / 2 - 1;
		return 0.5f * float(std::max(0, top - d0) - std::max(0, top - dd));
	}
	if (rank_of(x.near, x.nn, p.uid) < 2 && manhattan(p.pos, x.ball) <= int(S[PRESS]))   // 6 공 임자에게 가장 가까운 둘이 이 칸 안이면 덤빔
		return 2.0f * float(std::max(-2, std::min(3, closer)));
	const int c = line_c(S), lo = c - 1, hi = c + 1;
	const float g = 1.0f + S[GAP] * 0.3f * BS;   // 9 가장 가까운 동료까지 1칸(좁게) ~ 1 + 3·BS 칸(넓게 — 12×8 이면 4.6)
	return 0.25f * float(zone_gap(d0, lo, hi) - zone_gap(dd, lo, hi))                                   // 8 라인
			+ (S[SHIFT] - 5) * 0.1f * float(std::max(-2, std::min(2, closer)))                          // 7 자리 지킴 ↔ 공 쪽으로 좁힘
			- 0.2f * (std::fabs(float(mate_gap(s, p, a.dest)) - g) - std::fabs(float(mate_gap(s, p, p.pos)) - g));   // 9 간격
}

float g_role_w = ROLE_W;   // 임무 맞춤 무게 (측정 도구만 set_role_weight 로 바꿈)

// 공 없는 선수의 임무 맞춤: 이 수 뒤 임무에 맞으면 +무게 · 맞던 것을 깨면 −무게 · 압박 임무의 태클(곁 태세) = +무게 (공 임자는 holder 가 맡음)
float role_term(const State &s, const Sit &x, int tac, const Player &p, const Action &a) {
	if (g_role_w == 0.0f || (a.t != A_MOVE && a.t != A_STANCE) || s.ball_owner == p.uid)
		return 0.0f;
	int r[PLAYERS];
	roles_of(s, x.team, tac, x.atk ? PH_ATK : PH_DEF, r);   // 화면 이름표와 같은 계산 (전환 국면 셈은 화면 몫 — 대본은 공격·수비 둘)
	const int role = r[p.uid];
	if (role == RL_NONE)
		return 0.0f;
	if (a.t == A_STANCE)
		return (role == RL_PRESS1 || role == RL_CAGE || role == RL_PRESS) && manhattan(p.pos, x.ball) == 1 ? g_role_w : 0.0f;
	return g_role_w * (float(role_ok(s, tac, role, p.uid, a.dest)) - float(role_ok(s, tac, role, p.uid, p.pos)));
}

float score(const State &s, const Action &a, const Style &st) {
	if (s.phase != PLAY || s.ball_owner < 0 || a.uid < 0 || a.uid >= PLAYERS || st.tac < 0 || st.tac >= TAC_N)
		return 0.0f;
	const Player &p = s.players[a.uid];
	if (p.team != s.turn_team || !p.placed())
		return 0.0f;
	const float *S = SL[st.tac];
	const Sit x = read(s);
	return (x.atk ? (s.ball_owner == a.uid ? holder(s, x, S, p, a) : runner(s, x, S, p, a)) : defend(s, x, S, p, a)) + role_term(s, x, st.tac, p, a);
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

struct Reg {
	Reg() { g_tac_score = score, g_tac_form = form_score; }
} reg;

} // namespace

// ---------- 임무(역할) 이름 — 막대가 나눠 준 몫에 이름만 붙인다 (점수 없음 · 표 = docs/spec.md 임무 절) ----------
// 겹치면 키퍼 > 압박 > 뒤에 남음 > 앞에 남음 > 나머지 (앞 단계가 붙인 선수는 건너뜀) · 위치로 매번 다시 (고정 없음)
void roles_of(const State &s, int team, int tac, int phase, int out[PLAYERS]) {
	for (int i = 0; i < PLAYERS; i++)
		out[i] = RL_NONE;
	if (team < 0 || team > 1 || s.phase != PLAY)
		return;
	const bool atk = phase == PH_ATK || phase == PH_ATK_TR;
	const float *S = tac >= 0 && tac < TAC_N ? SL[tac] : nullptr;   // 전술 없음 = 막대 없음
	const bool four = s.team_n < PER_TEAM;   // 4명 판 = 게겐 가두기 · 티키 침투 · 카테 길목차단 하나를 뺀다
	bool hb = false;
	Sit x = read_team(s, team, hb);
	if (phase == PH_ATK_TR)
		x.counter = true;   // 공격 전환 = 역습 (뒤에 남는 수를 줄이지 않는다)
	auto free_ = [&](int u) { return out[u] == RL_NONE; };
	// 1 키퍼 = 우리 골대 칸
	for (int i = 0; i < x.nn; i++)
		if (is_goal_of(team, s.players[x.near[i]].pos))
			out[x.near[i]] = RL_KEEPER;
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
		if (out[u] == RL_KEEPER) continue;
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
	// 5 나머지: 공격 = 막대 3 바깥 줄 → 폭 · 막대 5 받으러(가장 가까운 = 축 · 그 밖 연결) ↔ 침투 / 수비 = 전술 없음만 길목차단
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
}

bool role_ok(const State &s, int tac, int role, int uid, V2 d) {
	const Player &p = s.players[uid];
	const int team = p.team;
	bool hb = false;
	const Sit x = read_team(s, team, hb);
	const V2 b = x.ball;
	switch (role) {
		case RL_KEEPER:
			return is_goal_of(team, d);
		case RL_PRESS1: case RL_CAGE: case RL_PRESS:
			return manhattan(d, b) <= 1 || manhattan(d, b) < manhattan(p.pos, b);
		case RL_LAST: case RL_LIBERO: case RL_BLOCK: {
			if (x.atk)   // 공격 = 라인(막대 8) 위로 안 올라감 · 전술 없음 = 우리 진영
				return depth(team, d) <= (tac >= 0 && tac < TAC_N ? line_c(SL[tac]) + 1 : W / 2 - 1);
			const int db = depth(team, b), dd = depth(team, d);   // 수비 = 공과 우리 골대 가운데를 잇는 줄 ±1
			const float gy = 0.5f * float(H - 1), yl = gy + (float(b.y) - gy) * float(dd) / float(std::max(1, db));
			return dd < db && std::fabs(float(d.y) - yl) <= 1.5f;
		}
		case RL_FRONT: case RL_COUNTER:
			return depth(team, d) >= W / 2 - 1;
		case RL_WIDE:
			return d.y <= 1 || d.y >= H - 2;
		case RL_RUN: {
			int last = 0;   // 상대 필드 선수 가운데 그 골대에 가장 가까운 깊이 (우리 쪽에서 본 깊이 = 큰 값)
			for (const Player &q : s.players)
				if (q.placed() && q.team != team && !is_goal(q.pos))
					last = std::max(last, depth(team, q.pos));
			return depth(team, d) >= last;
		}
		case RL_PIVOT: case RL_LINK: {
			const int m = manhattan(d, b);
			return m >= 1 && m <= 2;
		}
	}
	return false;
}

void set_role_weight(float w) { g_role_w = w; }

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
		if (r.acts[i].t == r.action.t && r.acts[i].uid == r.action.uid && r.acts[i].dest == r.action.dest)
			first = int(i);
	if (first >= 0 && may(r.action.uid) && fresh(r.action))
		return first;
	std::vector<int> ord;
	for (size_t i = 0; i < r.acts.size() && i < r.policy.size(); i++)
		if (may(r.acts[i].uid) && r.policy[i] > 0.0f)   // 정책 0 = 탐색 뿌리에서 뺀 수 (성 ① — card_az search)
			ord.push_back(int(i));
	std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) { return r.policy[size_t(a)] > r.policy[size_t(b)]; });
	for (int i : ord)
		if (fresh(r.acts[size_t(i)]))
			return i;
	return first;
}

} // namespace az
} // namespace card
} // namespace cf
