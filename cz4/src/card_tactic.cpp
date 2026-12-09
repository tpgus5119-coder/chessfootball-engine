// 전술 대본 — 막대 한 벌 (12-08 사용자 「전술 막대 한 종류만 · 중복·불필요·과거·비효율 모두 삭제」).
// 옛 겹: 성격 덤(STYLE_W 11-21) · 측정 후보 막대 10개(XS 12-07) · 직업 역할표 · 게임의 1.4배 벌림(TAC_POW) — 모두 지우고 막대 16개만 남김.
// 규칙은 하나도 바꾸지 않는다(AI 버릇만). card_az.cpp search() 뿌리가 g_tac_score 로 부른다:
// 대본 점수가 높은 수 넷은 꼭 탐색 · 값이 최선 − ε 안인 수 중 점수가 가장 높은 수를 둔다 · 이기는 쪽 슛은 가로채지 않는다(보이면 슛).
#include <algorithm>
#include <cmath>

#include "card_az.h"
#include "card_hash.h"
#include "card_tactic.h"

namespace cf {
namespace card {
namespace az {

namespace {

// ---------- 막대 16개 (번호 1~16 = 칸 0~15 · 값 0~10, 7·8·9·10 은 수 그대로) — core/career.gd TAC_SL 과 같다 (시험이 맞춰 봄) ----------
// 공 가진 선수  1 드리블↔패스  2 옆뒤↔앞으로  3 가운데↔측면  4 짧게(1칸)↔길게(5칸)
// 공 없는 선수  5 받으러↔침투  6 가운데↔측면  7 받으러 갈 거리(1~3칸)  8 남는 수비(0~2명 — 우리 골대에 가까운 n명은 깊이 3 안)
// 수비          9 덤비는 거리(0~5칸 — 공 가진 적이 이 칸 안이면 다가가 태클 · 12-08 사용자)  10 앞에 남는 인원(0·1명 — 가장 앞 선수가 깊이 4 뒤로 안 내려오고 뺏으면 그에게 곧장)
//               11 내려앉음↔높은 라인  12 지역↔사람 마크  13 끌려감↔제자리 존  14 수비 폭 가운데↔측면
// 모두          15 강하게(태세 아낌↔자주)  16 골대 지킴(비움↔늘 한 명)
// 값 = 12-06 사용자 「극도의 세 전술」(옛 게임이 기본값을 중립에서 1.4배 벌려 쓰던 값을 그대로 막대에 옮김) · 9·10·14 는 12-08 새로 (옛 달려드는 인원·태클 세기·후보 막대 대신)
//                      1   2   3   4   5   6   7   8   9  10  11  12  13  14  15  16
float SL[TAC_N][SL_N] = { { 5, 10,  1,  5,  9,  1,  2,  0,  4,  0,  9,  0,  1,  5,  1,  2 },    // 게겐프레싱 — 앞으로·침투 · 멀리서부터 덤빔 · 높은 라인 · 골대 비움 (12-09 합격표: 16 = 10 이면 골대 지킴 0.63 ≈ 전술 없음 0.62 → 2 로 0.30, 승률 그대로)
                          { 10, 2,  9,  1,  1,  2,  1,  1,  2,  0,  5,  1,  9,  5,  5,  2 },    // 티키타카 — 늘 패스·옆뒤로·짧게 · 1칸 곁으로 받으러 옴 · 제자리 존
                          { 1,  6,  5,  9,  5,  5,  3,  2,  2,  1,  0,  0,  9,  0,  9, 10 } };  // 카테나치오 — 드리블 운반·길게 · 내려앉음 · 곁에 오면 덤빔 · 한 명 앞에 남김 · 가운데로 좁힘
constexpr float SL_LO[SL_N] = { 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
constexpr float SL_HI[SL_N] = { 10, 10, 10, 10, 10, 10, 3, 2, 5, 1, 10, 10, 10, 10, 10, 10 };
enum { PASS, FWD, WIDE, LEN, RUN, RWIDE, RDIST, REST, PRESS, OUT, LINE, MARK, ZONE, DWIDE, STRONG, KEEP };
constexpr int DANGER_D = 3;   // 위험 지대 = 우리 골대 앞 깊이 3 안 (슛 평균 거리 2칸 + 한 걸음) — 어느 전술이든 가까운 둘이 막으러 감 (12-07 사용자)
constexpr int WAIT_D = 4;     // 앞에 남는 선수가 안 내려오는 깊이 = 우리 진영 맨 앞 (12-08 사용자 · 자리는 AI 가 고름)
constexpr float EPS = 0.06f;   // 허용 폭 (유저 막대 아님)

// 팀 자리 (12-08 사용자 「개인 역할 지우고 팀전술만」 — 범위 차이 1칸이라 직업마다 자리를 나눌 까닭이 없음): 모두 같은 중원 깊이 · 막대 11 라인이 이 위에서 옮긴다
constexpr int D0 = 3, D1 = 5, A0 = 4, A1 = 6;   // 공 없을 때 · 우리 공일 때 깊이 (자가학습 gen3 이 쓰던 MID 그대로)

inline int depth(int team, V2 t) { return team == HOME ? t.x : W - 1 - t.x; }   // 우리 골대 쪽 끝 0 → 상대 끝 W − 1
inline bool wide(V2 t) { return t.y <= 1 || t.y >= H - 2; }
inline int zone_gap(int d, int lo, int hi) { return d < lo ? lo - d : (d > hi ? d - hi : 0); }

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

// ---------- 국면 (문서 2절) ----------
struct Sit {
	int team, opp;
	bool atk;          // 우리 공
	bool counter;      // 역습 = 상대 수비가 안 갖춰짐 + 공 앞에 치고 갈 공간 (사용자 11-22)
	bool first_pass;   // 뺏은 뒤 아직 패스 전
	V2 ball;
	int ball_d;
	int near[PLAYERS], nn;   // 공에서 가까운 우리 선수
	int deep[PLAYERS];       // 우리 골대에 가까운 순서
	int foe[PLAYERS], nf;    // 상대 선수 (공 임자 빼고, 우리 골대에 가까운 = 위험한 순서)
};

// 공 앞(상대 골대 쪽) 치고 갈 공간: 공 임자 레인 ±1 에서 앞으로 1~3칸 안에 상대가 없다
bool space_ahead(const State &s, int team, V2 b) {
	for (const Player &q : s.players)
		if (q.placed() && q.team != team) {
			const int ahead = depth(team, q.pos) - depth(team, b);
			if (ahead >= 1 && ahead <= 3 && std::abs(q.pos.y - b.y) <= 1)
				return false;
		}
	return true;
}

Sit read(const State &s) {
	Sit x{};
	x.team = s.turn_team, x.opp = opponent(s.turn_team);
	x.ball = s.ball_owner >= 0 ? s.players[s.ball_owner].pos : UNPLACED;
	x.atk = s.ball_team() == x.team;
	x.ball_d = in_bounds(x.ball) ? depth(x.team, x.ball) : 4;
	if (x.atk && in_bounds(x.ball)) {
		int behind = 0;   // 상대 필드 선수 중 공보다 자기 골대 쪽 = 갖춰진 수비
		for (const Player &q : s.players)
			if (q.placed() && q.team == x.opp && depth(x.team, q.pos) > x.ball_d)
				behind++;
		const bool org = behind >= std::max(1, s.team_n - 1);
		x.counter = !org && space_ahead(s, x.team, x.ball);
	}
	x.first_pass = x.atk && s.touch_team == x.team && __builtin_popcount(unsigned(s.touch_mask)) <= 1;
	for (const Player &q : s.players)
		if (q.placed() && q.team == x.team)
			x.near[x.nn] = x.deep[x.nn] = q.uid, x.nn++;
		else if (q.placed() && q.uid != s.ball_owner)
			x.foe[x.nf++] = q.uid;
	std::sort(x.near, x.near + x.nn, [&](int a, int b) { return manhattan(s.players[a].pos, x.ball) < manhattan(s.players[b].pos, x.ball); });
	std::sort(x.deep, x.deep + x.nn, [&](int a, int b) { return depth(x.team, s.players[a].pos) < depth(x.team, s.players[b].pos); });
	std::sort(x.foe, x.foe + x.nf, [&](int a, int b) { return depth(x.team, s.players[a].pos) < depth(x.team, s.players[b].pos); });
	return x;
}

int rank_of(const int *ord, int n, int uid) {
	for (int i = 0; i < n; i++)
		if (ord[i] == uid)
			return i;
	return n;
}

// 앞에 남는 선수 (막대 10 = 1): 가장 앞 선수 · 골대 칸 선수는 아님 · 없으면 −1
int waiter(const State &s, const Sit &x, const float *S) {
	if (S[OUT] < 1 || x.nn < 3 || is_goal_of(x.team, s.players[x.deep[x.nn - 1]].pos))
		return -1;
	return x.deep[x.nn - 1];
}
// 공 임자가 기다리는 선수에게 닿게 하는 거리: 패스 범위 · 엔진은 포인트 없이 먼저 옮겨 갈 수 있어 이동 범위를 더한다 (12-08 사용자 「엔진으로 무료 이동 후 무료 패스」 — 이동·패스 체력 둘 몫 — 12-08 부터 3+3)
int deliver_range(const State &s, const Player &hp) {
	return act_range(s, hp, C_KICK) + (hp.position == ENGINE && stam(hp) >= 2 * ENGINE_COST ? move_stat(hp) : 0);
}

// 공 가진 선수 (막대 1~4 · 역습이면 앞으로·길게가 더 세짐)
float holder(const State &s, const Sit &x, const float *S, const Player &p, const Action &a) {
	const int gain = depth(x.team, a.dest) - depth(x.team, p.pos);
	const float fwd = x.counter ? std::max(S[FWD], 9.0f) : S[FWD];   // 역습(상대 수비가 안 갖춰짐 + 앞에 공간)이면 앞으로·길게
	const float len = x.counter ? std::min(10.0f, S[LEN] + 2.0f) : S[LEN];
	float b = 0.0f;
	auto common = [&](int d) {
		b += (fwd - 5) * 0.15f * float(gain);                                       // 2 앞뒤
		b += wide(a.dest) ? (S[WIDE] - 5) * 0.15f : (a.dest.y == 3 ? -(S[WIDE] - 5) * 0.1f : 0.0f);   // 3 중앙·측면
		b -= 0.4f * std::fabs(float(d) - (1.0f + len * 0.4f));                     // 4 길이 (1칸 ~ 5칸)
	};
	switch (a.t) {
	case A_PASS: {
		const int d = manhattan(p.pos, a.dest);
		const int r = player_at(s, a.dest);
		b += (S[PASS] - 5) * 0.5f;
		common(d);
		if (r >= 0) {
			const int wt = waiter(s, x, S);
			const bool to_out = wt >= 0 && r == wt;
			if (wt >= 0 && wt != p.uid) {   // 앞에서 기다리는 선수에게 = 닿는 대로 곧장 (12-07 사용자 「최대한 빠르게 공을 넘겨줘라」) · 안 닿으면 그쪽으로 더 가까운 동료에게
				const V2 o = s.players[wt].pos;
				b += to_out ? 4.0f : 0.5f * float(std::max(0, manhattan(p.pos, o) - manhattan(a.dest, o) - 1));
			}
		}
		return b;
	}
	case A_DRIBBLE:
		b -= (S[PASS] - 5) * 0.5f;
		common(manhattan(p.pos, a.dest));
		if (const int wt = waiter(s, x, S); wt >= 0 && wt != p.uid) {   // 기다리는 선수에게 찰 수 있는 데까지만 몰고 간다
			const V2 o = s.players[wt].pos;
			b += 0.4f * float(manhattan(p.pos, o) - manhattan(a.dest, o));
		}
		return b;
	case A_STANCE:   // 공 임자 태세 (14 — 다음 행동 +1) — 슛 지대(깊이 6+)에서 더 (11-26 묶음 7)
		return (S[STRONG] - 5) * (depth(x.team, p.pos) >= 6 ? 0.35f : 0.2f);
	default:
		return 0.0f;   // 슛은 보이면 쏜다 — 탐색 값이 정한다 (이기는 쪽 슛은 대본이 가로채지 않음)
	}
}

// 공 없는 우리 선수 (막대 5~8). 받으러 갈 자리 = 공에서 정확히 dist 칸(맨해튼, 막대 7) — 우선순위: 옆 → 앞 → 앞 대각 → 뒤 대각 → 뒤 (사용자 11-22)
float support_rank(int team, V2 h, V2 t, int dist) {
	if (manhattan(h, t) != dist)
		return 0.0f;
	const int dx = depth(team, t) - depth(team, h), dy = std::abs(t.y - h.y);
	if (dx == 0) return 1.0f;               // 옆
	if (dy == 0 && dx > 0) return 0.8f;     // 앞
	if (dx > 0) return 0.6f;                // 앞 대각
	if (dy > 0) return 0.4f;                // 뒤 대각
	return 0.2f;                            // 뒤
}

// 앞에서 기다리는 선수의 자리 값 (12-07 사용자 「패스 닿는 범위 내에서 기다리고 있어라」): 공에서 패스가 닿는 거리(rng) 안이면서 가장 앞 — 범위 밖이면 벗어난 칸만큼 감점
float wait_spot(int team, V2 ball, int rng, V2 t) {
	const int d = manhattan(t, ball);
	return d >= 1 && d <= rng ? 1.0f + 0.3f * float(depth(team, t)) : -0.6f * float(std::abs(d - rng));
}

float runner(const State &s, const Sit &x, const float *S, const Player &p, const Action &a) {
	if (a.t != A_MOVE || s.ball_owner < 0)
		return 0.0f;
	if (waiter(s, x, S) == p.uid) {   // 앞에서 기다리는 선수 — 공 임자의 패스가 닿는 범위 안 가장 앞
		const Player &hp = s.players[s.ball_owner];
		const int rng = deliver_range(s, hp);
		return wait_spot(x.team, hp.pos, rng, a.dest) - wait_spot(x.team, hp.pos, rng, p.pos);
	}
	const V2 h = s.players[s.ball_owner].pos;
	const int dd = depth(x.team, a.dest), gain = dd - depth(x.team, p.pos);
	const int dist = int(S[RDIST]);   // 7 받으러 갈 거리 1·2·3칸
	float b = (10.0f - S[RUN]) * 0.3f * support_rank(x.team, h, a.dest, dist) * (foes_next(s, x.team, a.dest) == 0 ? 1.0f : 0.5f);
	b += S[RUN] * 0.05f * float(std::max(0, gain));
	b += wide(a.dest) ? (S[RWIDE] - 5) * 0.12f : (a.dest.y == 3 ? -(S[RWIDE] - 5) * 0.08f : 0.0f);   // 6 움직이는 방향 중앙·측면
	const int rest = int(S[REST]);   // 0·1·2명
	if (rank_of(x.deep, x.nn, p.uid) < rest && dd > 3)
		b -= 0.8f;   // 8 남는 수비 (우리 골대에 가까운 n명은 깊이 3 안)
	b += 0.2f * float(zone_gap(depth(x.team, p.pos), A0, A1) - zone_gap(dd, A0, A1));
	return b;
}

// 공 없을 때 (막대 9~13)
float defend(const State &s, const Sit &x, const float *S, const Player &p, const Action &a) {
	const int dd = depth(x.team, a.dest);
	const int closer = manhattan(p.pos, x.ball) - manhattan(a.dest, x.ball);
	// 9 덤비는 거리: 공 가진 적이 이 칸 안이면 다가가 태클 (12-08 사용자) · 위험 지대면 어느 전술이든 가까운 둘이 덤빔
	const bool danger = x.ball_d <= DANGER_D;   // 위험 = 상대 공이 우리 골대 앞 — 「만사를 제쳐두고 수비하러」 (12-07 사용자)
	if (waiter(s, x, S) == p.uid)   // 10 앞에 남는 선수: 깊이 4 뒤로만 안 내려오면 대본은 상관 안 함 — 자리는 망·탐색이 고른다
		return a.t == A_MOVE ? 0.5f * float(std::max(0, WAIT_D - depth(x.team, p.pos)) - std::max(0, WAIT_D - dd)) : 0.0f;
	const bool presser = manhattan(p.pos, x.ball) <= int(S[PRESS]) || (danger && rank_of(x.near, x.nn, p.uid) < 2);
	if (presser) {
		constexpr float tk = 8.0f;   // 덤비면 붙어서 태클 (옛 태클 세기 막대는 덤비는 거리로 합침)
		if (a.t == A_MOVE)
			return 0.25f * tk * std::max(-2, std::min(3, closer));
		if (a.t == A_STANCE)   // 태세 = 이어서 다가가 태클 (+1) · 14 세기
			return manhattan(p.pos, x.ball) <= 3 ? 0.3f * tk + 0.5f + (S[STRONG] - 5) * 0.3f : 0.0f;
		return 0.0f;
	}
	// 자리 지키는 선수: 11 라인 + 역할 자리 · 12 마크(사람이면 위험한 상대 곁, 지역이면 자리)
	const int line = int(std::lround(S[LINE] * 0.7f));
	const int lo = std::max(0, std::min(D0, line) + (line - D0) / 2), hi = std::max(lo, std::max(D1, line) + (line - D1) / 2);
	if (a.t == A_MOVE) {
		float b = 0.25f * float(zone_gap(depth(x.team, p.pos), lo, hi) - zone_gap(dd, lo, hi));   // 11 라인 — 12-07: 마크 막대와 떼어 늘 같은 무게 (옛 (10 − 마크) × 0.04 는 사람 마크 팀에서 0 에 가까워 카테가 내려앉지 않았다 — 실측 수비 깊이 3.3 = 전술 없음)
		const int k = rank_of(x.deep, x.nn, p.uid);   // 사람 마크: 우리 골대에 가까운 순서대로 위험한 상대에게 하나씩
		if (k < x.nf) {
			const V2 f = s.players[x.foe[k]].pos;
			b += S[MARK] * 0.06f * float(manhattan(p.pos, f) - manhattan(a.dest, f));
		}
		b += wide(a.dest) ? (S[DWIDE] - 5) * 0.12f : ((a.dest.y == H / 2 - 1 || a.dest.y == H / 2) ? -(S[DWIDE] - 5) * 0.08f : 0.0f);   // 14 수비 폭
		if (closer > 0 && S[ZONE] > 5)
			b -= (S[ZONE] - 5) * 0.1f;   // 13 존 세우기 상 = 공으로 끌려가지 않음 (내려앉아 기다리면 상대가 들어온다)
		return b;
	}
	if (a.t == A_STANCE)   // 13 존 세우기 — 높을수록 제자리에서 존을 세워 인터셉트
		return zone_gap(depth(x.team, p.pos), lo, hi) == 0 ? 0.08f * S[ZONE] : 0.0f;
	return 0.0f;
}

// 15 골대 지킴 (12-05): 공 없는 선수 이동만 — 자기 골대로 들어가는 수 +(막대 − 5)·0.3 · 골대 칸 선수가 나가는 수 −(막대 − 5)·0.3 ·
// 골대가 비었을 때는 덤 두 배 (0 = 비우는 쪽 · 10 = 늘 한 명 세우는 쪽 · 5 = 덤 없음). 규칙이 아니라 대본 점수
float keep_goal(const State &s, const float *S, const Player &p, const Action &a) {
	if (a.t != A_MOVE || s.ball_owner == a.uid)
		return 0.0f;
	const float k = (S[KEEP] - 5.0f) * 0.3f;
	if (is_goal_of(p.team, a.dest))
		return s.goalie(p.team) < 0 ? 2.0f * k : k;
	if (is_goal_of(p.team, p.pos))
		return -k;
	return 0.0f;
}

float score(const State &s, const Action &a, const Style &st) {
	if (s.phase != PLAY || a.uid < 0 || a.uid >= PLAYERS || st.tac < 0 || st.tac >= TAC_N)
		return 0.0f;
	const Player &p = s.players[a.uid];
	if (p.team != s.turn_team || !p.placed())
		return 0.0f;
	const float *S = SL[st.tac];
	const Sit x = read(s);
	const float b = x.atk ? (s.ball_owner == a.uid ? holder(s, x, S, p, a) : runner(s, x, S, p, a)) : defend(s, x, S, p, a);
	return b + keep_goal(s, S, p, a);
}

// 시작 대형 점수 (12-07 사용자 「전술마다 어떤 선수가 어디에 — 골키퍼가 없어도 · 다 최전방이어도」): 경기 중 대본과 같은 막대로
//   11 라인 + 팀 자리 깊이(수비 때 D0~D1 — defend 와 같은 식 · 자기 진영이라 깊이 4 까지) · 15 골대 지킴 · 6 측면(가운데 두 줄 ↔ 바깥 줄) · 8 남는 수비
float form_score(const State &, int, const V2 tiles[PER_TEAM], const Style &st) {
	if (st.tac < 0 || st.tac >= TAC_N)
		return 0.0f;
	const float *S = SL[st.tac];
	const int line = int(std::lround(S[LINE] * 0.7f)), top = W / 2 - 1;
	float b = 0.0f;
	int keep = 0, deepn = 0;
	for (int i = 0; i < PER_TEAM; i++) {
		const V2 t = tiles[i];   // 공격 +x 좌표 = 깊이
		if (t.x == 0 && t.y >= GOAL_Y0 && t.y < GOAL_Y0 + GOAL_N) {
			keep++;
			continue;
		}
		const int lo = std::min(top, std::max(0, std::min(D0, line) + (line - D0) / 2)), hi = std::min(top, std::max(lo, std::max(D1, line) + (line - D1) / 2));
		b -= float(zone_gap(t.x, lo, hi));
		b += (t.y <= 1 || t.y >= H - 2) ? (S[RWIDE] - 5) * 0.06f : -(S[RWIDE] - 5) * 0.06f;
		deepn += t.x <= 1;
	}
	b += (S[KEEP] - 5.0f) * 0.3f * (keep ? 1.0f : -1.0f);
	b -= 0.5f * float(std::max(0, int(S[REST]) - deepn - keep));   // 남는 수비 n명은 뒤에
	return b;
}

struct Reg {
	Reg() { g_tac_score = score, g_tac_form = form_score; }
} reg;

} // namespace


float tac_slider(int tac, int i) { return tac >= 0 && tac < TAC_N && i >= 0 && i < SL_N ? SL[tac][i] : 5.0f; }
void set_tac_slider(int tac, int i, float v) {
	if (tac >= 0 && tac < TAC_N && i >= 0 && i < SL_N)
		SL[tac][i] = std::max(SL_LO[i], std::min(SL_HI[i], i >= RDIST && i <= OUT ? std::round(v) : v));   // 7·8·9 = 칸·명 (정수)
}
float tac_eps(int tac) { return tac >= 0 && tac < TAC_N ? EPS : 0.0f; }

uint32_t pos_key(const State &s) {
	Fnv f;
	f.i(s.phase); f.i(s.turn_team); f.i(s.pts); f.i(s.ball_owner); f.i(s.keeper);
	for (int t = 0; t < 2; t++)
		f.i(s.goals[t]);
	for (const Player &p : s.players)   // 칸만 (체력·태세·버티는 힘은 뺌 — 그것만 다른 판을 돌아도 같은 판으로 본다)
		f.v(p.pos);
	return f.h;
}

int fresh_pick(const State &s, const Result &r, const std::vector<uint32_t> &seen, const Net *net, int exclude_uid) {
	if (!r.found || s.phase != PLAY)
		return -1;
	auto fresh = [&](const Action &a) {
		State t = s;
		std::vector<V2> drawn;
		if (net && net->loaded())
			value_path(t, a, state_value, net, drawn);
		g_path = drawn.empty() ? nullptr : &drawn;
		const bool ok = apply_action(t, a);
		g_path = nullptr;
		return ok && std::find(seen.begin(), seen.end(), pos_key(t)) == seen.end();
	};
	int first = -1;
	for (size_t i = 0; i < r.acts.size(); i++)
		if (r.acts[i].t == r.action.t && r.acts[i].uid == r.action.uid && r.acts[i].dest == r.action.dest)
			first = int(i);
	if (first >= 0 && r.action.uid != exclude_uid && fresh(r.action))
		return first;
	std::vector<int> ord;
	for (size_t i = 0; i < r.acts.size() && i < r.policy.size(); i++)
		if (r.acts[i].uid != exclude_uid)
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
