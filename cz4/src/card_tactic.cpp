// 전술 대본 3판 (11-22 사용자 「막대는 유저가 직접 조절한다고 상상 — 중복·우리 게임에 없는 것은 없애고 단순하게」)
// 설계 = docs/전술_대본_2026-11-22.md — 막대 13개(공 가진 선수 4 · 공 없는 선수 4 · 달려드는 선수 2 · 자리 지키는 선수 3 — 5판, 전술끼리 3 이상 벌어짐) · 국면(지공·역습·역압박·수비) · 직업 역할표.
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

// ---------- 막대 기본값 (문서 3절 5판 — 번호 1~13) ----------
// 사용자 11-22 「공 있을 때 공 있는 선수·공 없는 선수, 공 없을 때도 따로 나눠 세분화」 「상중하 말고 숫자로 · 전술끼리 분명히 나뉘게 · 남는 수비 0·1·2 명확히 · 공격 태세 없애」
// — 값 0~10, 막대마다 세 전술이 3 이상 벌어진다(높은·가운데·낮은 쪽을 하나씩). 7·8·9 는 수 그대로(칸·명).
// 공 가진 선수   1 패스↔드리블(0 드리블 · 10 늘 패스)  2 앞뒤(0 옆·뒤로 돌림 · 10 늘 앞으로)  3 중앙·측면(0 가운데 · 10 측면)  4 길이(0 짧게 1칸 · 10 길게 5칸)
// 공 없는 선수   5 받으러↔침투(0 받으러 옴 · 10 앞으로 침투)  6 움직이는 방향(0 가운데 · 10 측면)  7 받으러 갈 거리(1·2·3칸)  8 남는 수비(0·1·2명)
// 달려드는 선수 9 인원(0·1·2명, 막 뺏기면 +1 — 역압박)  10 태클 세기(0 따라만 감 · 10 붙어서 태클·「강하게」 다가가기)
// 자리 지키는 선수 11 수비 라인(0 우리 골대 앞 · 10 상대 진영)  12 마크(0 지역 · 10 사람)  13 존 세우기(0 공 쪽으로 끌려감 · 10 제자리에서 존 세워 인터셉트)
// 모두          14 「강하게」(0 아낌 · 10 자주 — 포인트 2개를 한 선수에: 공 임자 = 패스·슛·드리블 +1 · 공 없는 선수 = 디펜스 +1, 11-22 밤)
//               15 골대 지킴(0 골대 칸 비움 · 10 늘 한 명 세움 — 12-05 사용자 · 기본 5 = 덤 없음)
//                      1  2  3  4  5  6  7  8  9 10 11 12 13 14 15
float SL[TAC_N][SL_N] = { { 5, 9, 2, 5, 8, 2, 2, 0, 2, 9, 8, 0, 2, 2, 9 },    // 게겐프레싱 — 앞으로·침투·가운데로 · 남는 수비 0 · 둘이 달려들어 세게 · 높은 라인
                          { 9, 3, 8, 2, 2, 3, 1, 1, 0, 2, 5, 2, 8, 5, 3 },    // 티키타카 — 늘 패스·옆뒤로·짧게 · 1칸 곁으로 받으러 옴 · 가까이(6 = 3) · 달려들지 않고 제자리 존(9 = 0 · 10 = 2 · 13 = 8 — 12-08 게겐과 겹침 없앰)
                          { 2, 6, 5, 8, 5, 5, 3, 2, 0, 2, 1, 0, 8, 8, 9 } };  // 카테나치오 — 드리블 운반·길게 · 3칸 멀리서 받음 · 남는 수비 2 · 내려앉아 제자리 존 · 사람 마크
constexpr float SL_LO[SL_N] = { 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0 };    // 막대마다 범위 (7 = 칸 · 8·9 = 명)
constexpr float SL_HI[SL_N] = { 10, 10, 10, 10, 10, 10, 3, 2, 2, 10, 10, 10, 10, 10, 10 };
// 12-07 상황판 실측 (tools/cz/scenm — 400판씩 · 전술 없는 팀과 같은 자리에서 견줌): 마크 12 = 게겐 5 → 0 · 카테 8 → 0 (사람 마크 10 은 실점 +7 %p · 지역 0 이 되찾음 1.5배),
//   골대 지킴 15 = 게겐 1 → 9 (비우면 실점 +15 %p · 세우면 되찾음 0.30 → 0.46), 카테 수비 폭 5 → 0 (가운데로 좁힘 — 벌리면 실점 +11 %p)
enum { PASS, FWD, WIDE, LEN, RUN, RWIDE, RDIST, REST, PRESS, TACKLE, LINE, MARK, ZONE, STRONG, KEEP };
// 실측 후보 막대 (12-07 사용자 「실제 축구에서 가져올 수 있는 대로 · 없는 것도 넣어서 다 재라」) — 기본값은 덤 없음(지금 게임과 같다). 재서 남길 것만 남긴다
//   0 드리블 길이(−1 = 막대 4 와 같이 · 0 1칸 ~ 10 5칸)  1 앞뒤 간격(0 촘촘 · 10 벌림)  2 수비 폭(0 가운데로 좁힘 · 10 측면까지)  3 슛 거리(0 가까이서만 · 10 멀리서도)
//   4 안전 ↔ 모험(0 상대 없는 데로 · 10 상대 곁으로도)  5 역압박 인원(막 뺏겼을 때 더 달려드는 0·1·2명)  6 역습(0 뺏어도 천천히 · 10 곧장 길게 — 5 = 지금)
float XS[TAC_N][X_N] = { { -1, 5, 5, 5, 5, 1, 5, 5, 0, 0 }, { -1, 5, 5, 5, 5, 1, 5, 5, 0, 0 }, { -1, 5, 0, 5, 5, 1, 5, 5, 4, 1 } };   // 카테나치오 = 셋은 깊이 3 안으로 내려서고 한 명만 깊이 4 이상에서 기다림 — 어느 칸인지는 AI 가 고름 (12-08 사용자 「위치는 AI 스스로」) · 옛 3: 깊이 4 가운데 고정 (12-08 사용자 「앞에 한 명 · 패스 범위 안 · 내 진영 최전방」 — 계산: 깊이 0~3 에서 뺏으면 64 % 닿음 · 상대 골대 5칸 / 실측 같은 시드 600판: 모두 내려섬 대비 +0.4 ±3.1 · 공 따라 대기(옛 2) −0.6 ±3.0) · 옛: 앞에 한 명 남김 · 마크는 제 자리 안에서만 (12-07 실측 — 깊이 3.4 → 3.1 · 긴 패스 2배)
// 12-07 사용자 「한 명을 골대 바로 곁에 대기 · 최대한 빠르게 넘겨라」: 카테 앞에 남는 인원 8 = 2 (처음엔 상대 골대 곁 대기 → 같은 날 「패스 닿는 범위 내에서」로 고침 · 닿는 대로 그에게). 실측 240·400판: 깊은 수비 실점 62 → 56 % · 온 경기 승률 34 → 35 % (그대로 — 패스 4칸이라 닿는 차례 7 %)
enum { X_DLEN, X_GAP, X_DWIDE, X_SHOT, X_RISK, X_CPRESS, X_CTR, X_DGAP, X_OUT, X_MZONE };   // 8 앞에 남는 인원(0·1 — 가장 앞 선수가 수비 때도 깊이 5~7 에 남고, 뺏으면 그에게 길게) · 9 마크는 제 자리 안에서만(1)
constexpr int DANGER_D = 3;   // 위험 지대 = 우리 골대 앞 깊이 3 안 (슛 평균 거리 2칸 + 한 걸음)
constexpr float EPS = 0.06f;   // 허용 폭 (유저 막대 아님)
int WAIT_D = 4;          // 카테 대기 자리 깊이 (모드 3) — 측정 도구가 바꿔 본다 (set_wait)
float WAIT_Y = 2.5f;     // 그 줄 (2.5 = 가운데)
float ARCH_PULL = 0.6f;   // 개인 역할 자리로 끄는 힘 (칸마다) — 측정 도구가 바꿔 본다 (set_arch_pull)

// ---------- 직업 역할 (문서 5절 — 자리 깊이 · 임무) ----------
enum : unsigned { R_PRESS1 = 1, R_MARK = 2, R_RUN = 4, R_FIN = 8, R_CARRY = 16, R_LINK = 32, R_REST = 64, R_OUTLET = 128, R_KEEP = 256 };
struct Role {
	int d0, d1;   // 공 없을 때 깊이 (막대 11 라인이 이 위에서 옮긴다)
	int a0, a1;   // 우리 공일 때 깊이
	unsigned f;
	int dy = -1, ay = -1;   // 개인 역할의 줄(가로 칸 y 0~5 — 공 없을 때 · 우리 공일 때 · −1 = 없음) — 12-08 사용자 「누가 누구 곁에 · 위아래·좌우·대각까지 모든 위치」
};
constexpr int JOB_N = 16;   // 직업 번호 0~15 (15 = 엔진 — 12-08 15 로 두어 ROLE[.][ENGINE] 이 표 밖을 써서 측정·사다리 도구가 죽었다)
Role ROLE[TAC_N][JOB_N];
const Role MID{ 3, 5, 4, 6, 0 };   // 유망주·역할표 밖 = 중원

void set_roles() {
	for (auto &t : ROLE)
		for (Role &r : t)
			r = MID;
	auto put = [](int tac, int job, Role r) { ROLE[tac][job] = r; };
	put(0, HUNTER, { 4, 7, 5, 7, R_PRESS1 });
	put(0, MARKER, { 4, 6, 4, 6, R_MARK });
	put(0, SPRINTER, { 5, 7, 7, 9, R_RUN });
	put(0, CANNON, { 5, 7, 6, 8, R_FIN });
	put(0, STRIKER, { 5, 7, 7, 9, R_FIN });
	put(0, TRICKSTER, { 4, 6, 5, 8, R_CARRY });
	put(0, WALL, { 2, 4, 3, 4, R_REST });
	put(0, TITAN, { 3, 4, 3, 5, R_REST });
	put(1, TRICKSTER, { 4, 5, 5, 7, R_CARRY });
	put(1, SPRINTER, { 4, 5, 5, 8, 0 });
	put(1, CANNON, { 5, 6, 6, 8, R_FIN });
	put(1, STRIKER, { 5, 6, 7, 9, R_FIN });
	put(1, HUNTER, { 3, 5, 4, 5, R_PRESS1 });
	put(1, MARKER, { 3, 5, 4, 5, R_MARK });
	put(1, WALL, { 2, 4, 3, 4, R_REST });
	put(1, TITAN, { 3, 4, 4, 6, 0 });
	put(2, WALL, { 0, 2, 1, 3, R_REST });
	put(2, HUNTER, { 2, 3, 2, 4, R_PRESS1 });
	put(2, MARKER, { 1, 3, 2, 3, R_MARK });
	put(2, TITAN, { 1, 2, 1, 3, R_REST });
	put(2, SPRINTER, { 2, 3, 6, 9, R_RUN });   // 12-08 사용자 「카테 = 모두 내려섬」 — 옛 수비 깊이 4~5 · 앞에 남는 선수(R_OUTLET) 없앰 · 뺏으면 뛰어나감
	put(2, CANNON, { 2, 3, 5, 7, R_FIN });
	put(2, STRIKER, { 2, 3, 6, 8, R_FIN });
	put(2, TRICKSTER, { 2, 3, 4, 7, R_CARRY });
	for (int j : { ENGINE, CANNON, MULTI })   // 12-08 사용자 「역습 베스트 = 엔진 무료 이동 후 무료 패스 · 롱패서·멀티 5칸 롱패스」 — 뺏은 뒤 첫 공은 이 셋에게
		ROLE[2][j].f |= R_LINK;
}
struct Init {
	Init() { set_roles(); }
} init_roles;

inline int depth(int team, V2 t) { return team == HOME ? t.x : W - 1 - t.x; }   // 우리 골대 쪽 끝 0 → 상대 끝 W − 1
inline bool wide(V2 t) { return t.y <= 1 || t.y >= H - 2; }
inline int zone_gap(int d, int lo, int hi) { return d < lo ? lo - d : (d > hi ? d - hi : 0); }
// 개인 역할 (12-07 사용자 「개인 전술 — 위치·조합·역할을 임의로 정하지 말고 직접 재서」): 선수마다 자리(공 없을 때·있을 때 깊이)와 임무를 **따로따로** 덮어쓴다 (set_role).
// 묶음(「연결형」「침투형」)을 미리 만들지 않는다 — 어느 직업에 어느 자리·임무가 맞는지는 측정(tools/cz/rolem)이 정한다.
Role g_role[PLAYERS];
bool g_role_on[PLAYERS] = {};
inline bool has_arch(const Player &p) { return p.uid >= 0 && p.uid < PLAYERS && g_role_on[p.uid]; }
bool g_no_job_role = false;   // 측정용: 직업 역할표를 끈다 (모두 중원) — 막대만의 효과를 잴 때
const Role &role_of(int tac, const Player &p) {
	if (has_arch(p))
		return g_role[p.uid];
	if (g_no_job_role)
		return MID;
	return p.position >= 0 && p.position < JOB_N ? ROLE[tac][p.position] : MID;
}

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
	bool lost_now;     // 막 뺏김 (뺏긴 차례·다음 우리 차례) — 역압박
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
	const int age = std::max(0, (s.turn_count - s.poss_turn + 1) / 2);
	x.lost_now = !x.atk && age <= 1;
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

// 공 있을 때 앞뒤 간격 (후보): 골대 칸 선수를 뺀 우리 선수의 가장 앞 − 가장 뒤 깊이가 이 수로 얼마나 바뀌나
int gap_delta(const State &s, int team, const Player &p, V2 dest) {
	int lo0 = 99, hi0 = -1, lo1 = 99, hi1 = -1;
	for (const Player &q : s.players)
		if (q.placed() && q.team == team) {
			if (!is_goal_of(team, q.pos)) {
				const int d = depth(team, q.pos);
				lo0 = std::min(lo0, d), hi0 = std::max(hi0, d);
			}
			const V2 t = q.uid == p.uid ? dest : q.pos;
			if (!is_goal_of(team, t)) {
				const int d = depth(team, t);
				lo1 = std::min(lo1, d), hi1 = std::max(hi1, d);
			}
		}
	return (hi1 < 0 ? 0 : hi1 - lo1) - (hi0 < 0 ? 0 : hi0 - lo0);
}

// 앞에서 기다리는 선수 (12-08): 개인 역할이 있으면 「앞에 남기」 임무를 받은 선수 · 없으면 막대 「앞에 남는 인원」 ≥ 1 일 때 가장 앞 선수. 골대 칸 선수는 아님 · 없으면 −1
int waiter(const State &s, const Sit &x, int tac) {
	bool arch = false;
	for (int i = 0; i < x.nn; i++) {
		const Player &q = s.players[x.deep[i]];
		if (has_arch(q)) {
			arch = true;
			if ((g_role[q.uid].f & R_OUTLET) && !is_goal_of(x.team, q.pos))
				return q.uid;
		}
	}
	if (arch || XS[tac][X_OUT] < 1 || x.nn < 3 || is_goal_of(x.team, s.players[x.deep[x.nn - 1]].pos))
		return -1;
	return x.deep[x.nn - 1];
}
inline float out_mode(const State &s, int uid, int tac) { return uid >= 0 && has_arch(s.players[uid]) ? 2.0f : XS[tac][X_OUT]; }
// 공 임자가 기다리는 선수에게 닿게 하는 거리: 패스 범위 · 엔진은 포인트 없이 먼저 옮겨 갈 수 있어 이동 범위를 더한다 (12-08 사용자 「엔진으로 무료 이동 후 무료 패스」 — 이동·패스 체력 둘 몫 — 12-08 부터 3+3)
int deliver_range(const State &s, const Player &hp) {
	return act_range(s, hp, C_KICK) + (hp.position == ENGINE && stam(hp) >= 2 * ENGINE_COST ? move_stat(hp) : 0);
}

// 공 가진 선수 (막대 1~4 · 역습이면 앞으로·길게가 더 세짐)
float holder(const State &s, const Sit &x, const float *S, int tac, const Player &p, const Action &a) {
	const int gain = depth(x.team, a.dest) - depth(x.team, p.pos);
	const float *X = XS[tac];
	const float ck = X[X_CTR] / 5.0f;   // 역습 세기 (1 = 지금)
	const float fwd = x.counter ? std::max(S[FWD], std::min(10.0f, S[FWD] + (9.0f - S[FWD]) * ck)) : S[FWD];
	const float len0 = a.t == A_DRIBBLE && X[X_DLEN] >= 0 ? X[X_DLEN] : S[LEN];
	const float len = x.counter ? std::min(10.0f, len0 + 2.0f * ck) : len0;
	const Role &me = role_of(tac, p);
	float b = 0.0f;
	auto common = [&](int d) {
		b += (fwd - 5) * 0.15f * float(gain);                                       // 2 앞뒤
		b += wide(a.dest) ? (S[WIDE] - 5) * 0.15f : (a.dest.y == 3 ? -(S[WIDE] - 5) * 0.1f : 0.0f);   // 3 중앙·측면
		b -= 0.4f * std::fabs(float(d) - (1.0f + len * 0.4f));                     // 4 길이 (1칸 ~ 5칸)
		b += (X[X_RISK] - 5) * 0.15f * float(foes_next(s, x.team, a.dest));           // 안전 ↔ 모험 (후보)
	};
	switch (a.t) {
	case A_PASS: {
		const int d = manhattan(p.pos, a.dest);
		const int r = player_at(s, a.dest);
		b += (S[PASS] - 5) * 0.5f;
		common(d);
		if (r >= 0) {
			const Role &rr = role_of(tac, s.players[r]);
			if (x.first_pass && (rr.f & R_LINK) && !(me.f & R_LINK))
				b += 1.5f;   // 뺏은 뒤 첫 공은 연결 직업에게 (역할표)
			if ((x.counter || x.first_pass) && (rr.f & (R_RUN | R_OUTLET)) && gain > 0)
				b += (me.f & R_LINK) ? 2.0f : 1.5f;   // 역습·뺏은 뒤 첫 공 = 앞의 침투 선수에게 · 연결이 차면 더 (12-07 — 옛 식은 연결이 찰 때만이라, 연결 직업이 없던 표에서는 한 번도 안 걸렸다)
			const int wt = waiter(s, x, tac);
			const bool to_out = wt >= 0 && r == wt;
			if (wt >= 0 && wt != p.uid && out_mode(s, wt, tac) >= 2) {   // 앞에서 기다리는 선수에게 = 닿는 대로 곧장 (12-07 사용자 「최대한 빠르게 공을 넘겨줘라」) · 안 닿으면 그쪽으로 더 가까운 동료에게
				const V2 o = s.players[wt].pos;
				b += to_out ? 4.0f : 0.5f * float(std::max(0, manhattan(p.pos, o) - manhattan(a.dest, o) - 1));
			} else if (wt >= 0 && gain >= 3 && to_out)
				b += x.first_pass || x.counter ? 3.0f : 1.0f;   // 앞에 남은 선수에게 길게 (뺏은 직후·역습이면 더)
			if ((rr.f & R_FIN) && depth(x.team, a.dest) >= 6)
				b += 0.8f;   // 슛 자리의 마무리 선수에게
		}
		return b;
	}
	case A_DRIBBLE:
		b -= (S[PASS] - 5) * 0.5f;
		common(manhattan(p.pos, a.dest));
		if (me.f & R_CARRY)
			b += 0.3f * std::max(0, gain);
		if (const int wt = waiter(s, x, tac); wt >= 0 && wt != p.uid && out_mode(s, wt, tac) >= 2) {   // 기다리는 선수에게 찰 수 있는 데까지만 몰고 간다
			const V2 o = s.players[wt].pos;
			b += 0.4f * float(manhattan(p.pos, o) - manhattan(a.dest, o));
		}
		return b;
	case A_STANCE:   // 공 임자 태세 (14 — 다음 행동 +1) — 슛 지대(깊이 6+)에서 더 (11-26 묶음 7)
		return (S[STRONG] - 5) * (depth(x.team, p.pos) >= 6 ? 0.35f : 0.2f);
	case A_SHOT:   // 슛 거리 (후보) — 5 = 덤 없음
		return (X[X_SHOT] - 5) * 0.2f * float(W - 1 - depth(x.team, p.pos) - 2);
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

float runner(const State &s, const Sit &x, const float *S, int tac, const Player &p, const Action &a) {
	if (a.t != A_MOVE || s.ball_owner < 0)
		return 0.0f;
	const int wt = waiter(s, x, tac);
	if (wt == p.uid && out_mode(s, wt, tac) >= 2) {   // 앞에서 기다리는 선수 — 공 임자의 패스가 닿는 범위 안 가장 앞
		const Player &hp = s.players[s.ball_owner];
		const int rng = deliver_range(s, hp);
		return wait_spot(x.team, hp.pos, rng, a.dest) - wait_spot(x.team, hp.pos, rng, p.pos);
	}
	const Role &me = role_of(tac, p);
	const V2 h = s.players[s.ball_owner].pos;
	const int dd = depth(x.team, a.dest), gain = dd - depth(x.team, p.pos);
	const int dist = int(S[RDIST]);   // 7 받으러 갈 거리 1·2·3칸
	float b = (10.0f - S[RUN]) * 0.3f * support_rank(x.team, h, a.dest, dist) * (foes_next(s, x.team, a.dest) == 0 ? 1.0f : 0.5f);
	b += (S[RUN] * 0.05f + ((me.f & R_RUN) ? (x.counter ? 0.4f : 0.2f) : 0.0f)) * float(std::max(0, gain));
	if (has_arch(p) && (me.f & R_REST) && dd > me.a1)
		b -= 0.8f;   // 뒤에 남는 역할은 제 자리 위로 안 올라간다 (개인 역할)
	b += wide(a.dest) ? (S[RWIDE] - 5) * 0.12f : (a.dest.y == 3 ? -(S[RWIDE] - 5) * 0.08f : 0.0f);   // 6 움직이는 방향 중앙·측면
	if (has_arch(p) && me.ay >= 0)
		b += ARCH_PULL * float(std::abs(p.pos.y - me.ay) - std::abs(a.dest.y - me.ay));   // 개인 역할 줄
	const int rest = int(S[REST]);   // 0·1·2명
	if (rank_of(x.deep, x.nn, p.uid) < rest && dd > 3)
		b -= 0.8f;   // 8 남는 수비 (우리 골대에 가까운 n명은 깊이 3 안)
	const float pull = has_arch(p) ? ARCH_PULL : 0.2f;   // 개인 역할 자리는 세게 (12-08 실측: 0.2 면 정한 자리에서 평균 4~7칸 떨어짐)
	b += pull * float(zone_gap(depth(x.team, p.pos), me.a0, me.a1) - zone_gap(dd, me.a0, me.a1));
	b += (XS[tac][X_GAP] - 5) * 0.15f * float(gap_delta(s, x.team, p, a.dest));   // 공 있을 때 앞뒤 간격 (후보)
	return b;
}

// 공 없을 때 (막대 9~13)
float defend(const State &s, const Sit &x, const float *S, int tac, const Player &p, const Action &a) {
	const Role &me = role_of(tac, p);
	const int dd = depth(x.team, a.dest);
	const int closer = manhattan(p.pos, x.ball) - manhattan(a.dest, x.ball);
	const int rk = rank_of(x.near, x.nn, p.uid);
	// 9 달려드는 인원 = 0·1·2명 (막 뺏긴 차례엔 +1 — 역압박) · 10 태클 세기
	const bool danger = x.ball_d <= DANGER_D;   // 위험 = 상대 공이 우리 골대 앞 — 어느 전술이든 가까운 둘이 막으러 간다 (12-07 사용자 「만사를 제쳐두고 수비하러」)
	const int n = std::max(danger ? 2 : 0, int(S[PRESS]) + (x.lost_now && S[PRESS] >= 1 ? int(XS[tac][X_CPRESS]) : 0));   // 0·1·2명
	const bool out = waiter(s, x, tac) == p.uid;   // 앞에 남는 선수 (막대 「앞에 남는 인원」이면 가장 앞 선수 · 개인 역할이면 「앞에 남기」 임무)
	if (out) {
		if (a.t == A_MOVE && out_mode(s, p.uid, tac) >= 4) {   // 4 = 깊이 4(우리 진영 맨 앞) 뒤로만 안 내려오면 대본은 상관 안 함 — 자리는 망·탐색이 고른다 (12-08 사용자)
			auto gap = [&](V2 t) { return float(std::max(0, WAIT_D - depth(x.team, t))); };
			return 0.5f * (gap(p.pos) - gap(a.dest));
		}
		if (a.t == A_MOVE && out_mode(s, p.uid, tac) >= 3) {   // 3 = 우리 진영 맨 앞(깊이 4) 가운데에 서서 기다림 — 어디서 뺏든 닿기 쉽고 바로 나감 (12-08 사용자)
			auto far = [&](V2 t) { return float(std::abs(depth(x.team, t) - WAIT_D)) + std::fabs(float(t.y) - WAIT_Y); };
			return 0.5f * (far(p.pos) - far(a.dest));
		}
		if (a.t == A_MOVE && out_mode(s, p.uid, tac) >= 2)   // 2 = 뺏으면 바로 받게, 공에서 패스 닿는 범위(기본 킥 범위) 안 가장 앞에서 기다린다 (12-07 사용자)
			return wait_spot(x.team, x.ball, KICK_RANGE, a.dest) - wait_spot(x.team, x.ball, KICK_RANGE, p.pos);
		if (a.t == A_MOVE)
			return 0.4f * float(zone_gap(depth(x.team, p.pos), 5, 7) - zone_gap(dd, 5, 7)) + (foes_next(s, x.team, a.dest) == 0 ? 0.2f : 0.0f);
		return 0.0f;
	}
	const bool presser = !(me.f & R_OUTLET) && !(has_arch(p) && (me.f & R_REST)) && (rk < n || ((me.f & R_PRESS1) && S[PRESS] >= 1 && manhattan(p.pos, x.ball) <= 3));
	if (presser) {
		const float tk = std::max(danger ? 8.0f : 2.0f, S[TACKLE]);   // 하 = 따라만 감 (그래도 달려드는 선수는 공 쪽으로)
		if (a.t == A_MOVE)
			return 0.25f * tk * std::max(-2, std::min(3, closer));
		if (a.t == A_STANCE)   // 태세 = 이어서 다가가 태클 (+1) · 14 세기
			return manhattan(p.pos, x.ball) <= 3 ? 0.3f * tk + 0.5f + (S[STRONG] - 5) * 0.3f : 0.0f;
		return 0.0f;
	}
	// 자리 지키는 선수: 11 라인 + 역할 자리 · 12 마크(사람이면 위험한 상대 곁, 지역이면 자리)
	const int line = int(std::lround(S[LINE] * 0.7f));
	const bool fixed = (me.f & R_OUTLET) || has_arch(p);   // 개인 역할 자리는 라인 막대로 안 옮긴다 (측정이 자리 자체를 정한다)
	const int lo = fixed ? me.d0 : std::max(0, std::min(me.d0, line) + (line - me.d0) / 2), hi = fixed ? me.d1 : std::max(lo, std::max(me.d1, line) + (line - me.d1) / 2);
	if (a.t == A_MOVE) {
		float b = (has_arch(p) ? ARCH_PULL : 0.25f) * float(zone_gap(depth(x.team, p.pos), lo, hi) - zone_gap(dd, lo, hi));   // 11 라인 — 12-07: 마크 막대와 떼어 늘 같은 무게 (옛 (10 − 마크) × 0.04 는 사람 마크 팀에서 0 에 가까워 카테가 내려앉지 않았다 — 실측 수비 깊이 3.3 = 전술 없음)
		const int k = rank_of(x.deep, x.nn, p.uid);   // 사람 마크: 우리 골대에 가까운 순서대로 위험한 상대에게 하나씩
		if (k < x.nf && !(XS[tac][X_MZONE] >= 1 && dd > hi + 1)) {
			const V2 f = s.players[x.foe[k]].pos;
			b += ((me.f & R_MARK) ? std::max(S[MARK], 9.0f) : S[MARK]) * 0.06f * float(manhattan(p.pos, f) - manhattan(a.dest, f));
		}
		b += (XS[tac][X_DGAP] - 5) * 0.15f * float(gap_delta(s, x.team, p, a.dest));   // 공 없을 때 앞뒤 간격 (후보)
		b += wide(a.dest) ? (XS[tac][X_DWIDE] - 5) * 0.12f : ((a.dest.y == H / 2 - 1 || a.dest.y == H / 2) ? -(XS[tac][X_DWIDE] - 5) * 0.08f : 0.0f);   // 수비 폭 (후보)
		if (closer > 0 && S[ZONE] > 5)
			b -= (S[ZONE] - 5) * 0.1f;   // 13 존 세우기 상 = 공으로 끌려가지 않음 (내려앉아 기다리면 상대가 들어온다)
		if (has_arch(p) && me.dy >= 0)
			b += ARCH_PULL * float(std::abs(p.pos.y - me.dy) - std::abs(a.dest.y - me.dy));   // 개인 역할 줄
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
	float k = (S[KEEP] - 5.0f) * 0.3f;
	if (has_arch(p))   // 개인 역할이 정해졌으면 골대는 골대 역할의 몫 (팀 막대 대신)
		k = (g_role[p.uid].f & R_KEEP) ? 1.5f : -0.5f;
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
	const float b = x.atk ? (s.ball_owner == a.uid ? holder(s, x, S, st.tac, p, a) : runner(s, x, S, st.tac, p, a)) : defend(s, x, S, st.tac, p, a);
	return b + keep_goal(s, S, p, a);
}

// 시작 대형 점수 (12-07 사용자 「전술마다 어떤 선수가 어디에 — 골키퍼가 없어도 · 다 최전방이어도」): 경기 중 대본과 같은 막대로
//   11 라인 + 직업 역할 깊이(수비 때 자리 d0~d1 — defend 와 같은 식 · 자기 진영이라 깊이 4 까지) · 15 골대 지킴 · 6 측면(가운데 두 줄 ↔ 바깥 줄) · 8 남는 수비
float form_score(const State &tmpl, int team, const V2 tiles[PER_TEAM], const Style &st) {
	if (st.tac < 0 || st.tac >= TAC_N)
		return 0.0f;
	const float *S = SL[st.tac];
	const int line = int(std::lround(S[LINE] * 0.7f)), top = W / 2 - 1;
	float b = 0.0f;
	int keep = 0, deepn = 0;
	bool arch = false;
	for (int i = 0; i < PER_TEAM; i++) {
		const Player &p = tmpl.players[team * PER_TEAM + i];
		const Role &me = role_of(st.tac, p);
		const V2 t = tiles[i];   // 공격 +x 좌표 = 깊이
		const bool in_goal = t.x == 0 && t.y >= GOAL_Y0 && t.y < GOAL_Y0 + GOAL_N;
		if (has_arch(p)) {
			arch = true;
			if ((me.f & R_KEEP) || in_goal) {   // 골대 역할은 골대 칸 · 다른 역할은 골대 밖
				b += ((me.f & R_KEEP) != 0) == in_goal ? 2.0f : -2.0f;
				keep += in_goal;
				if (in_goal)
					continue;
			}
		} else if (in_goal) {
			keep++;
			continue;
		}
		const bool fixed = has_arch(p);
		const int lo = std::min(top, fixed ? me.d0 : std::max(0, std::min(me.d0, line) + (line - me.d0) / 2)), hi = std::min(top, fixed ? std::max(lo, me.d1) : std::max(lo, std::max(me.d1, line) + (line - me.d1) / 2));
		b -= float(zone_gap(t.x, lo, hi));
		if (fixed && me.dy >= 0)
			b -= 0.5f * float(std::abs(t.y - me.dy));
		b += (t.y <= 1 || t.y >= H - 2) ? (S[RWIDE] - 5) * 0.06f : -(S[RWIDE] - 5) * 0.06f;
		deepn += t.x <= 1;
	}
	if (!arch)
		b += (S[KEEP] - 5.0f) * 0.3f * (keep ? 1.0f : -1.0f);
	b -= 0.5f * float(std::max(0, int(S[REST]) - deepn - keep));   // 남는 수비 n명은 뒤에
	return b;
}

struct Reg {
	Reg() { g_tac_score = score, g_tac_form = form_score; }
} reg;

} // namespace

// ---------- 개인 역할 모형 (12-08 사용자 「모든 선수 조합 · 모든 위치 · 근처에 누가 위아래·좌우·대각 — 모든 전술에서」) ----------
// tools/cz/rolem 실측 → tools/cz/rolem_fit.py 덧셈 모형: 상수 · 직업 12 · 직업×시작 자리 16(골대 + 깊이 5 × 줄 셋) · 직업×공격 때 올라가는 칸 6 · 직업×임무 7 ·
//   직업 짝 66 · 직업 짝×시작 자리 관계 7(앞에 붙음 · 뒤에 붙음 · 옆에 붙음 · 앞 대각 · 뒤 대각 · 2칸 · 3칸+). 순서·번호는 rolem_fit.py 와 같다
namespace {
constexpr int MJ = 12, MC = 16, MP = MJ * (MJ - 1) / 2, MR = 7, MS = 29;
constexpr int O_JOB = 1, O_JS = O_JOB + MJ, O_JSH = O_JS + MJ * MC, O_JD = O_JSH + MJ * 6, O_P = O_JD + MJ * 7, O_PR = O_P + MP, M_N = O_PR + MP * MR;
constexpr int MJOB[MJ] = { CANNON, TOWER, TRICKSTER, TITAN, MARKER, HUNTER, MULTI, WALL, STRIKER, SPRINTER, BOOSTER, ENGINE };   // 직업 번호 오름차순 = rolem_fit JS
constexpr unsigned MDUTY[7] = { DUTY_PRESS, DUTY_MARK, DUTY_RUN, DUTY_FIN, DUTY_CARRY, DUTY_LINK, DUTY_STAY };
std::vector<float> g_model[TAC_N];
int mjob(int pos) {
	for (int i = 0; i < MJ; i++)
		if (MJOB[i] == pos)
			return i;
	return -1;
}
V2 mspot(int k) {   // 시작 자리 29 = (0,2) 골대 + 칸 28 (x 0~4 × y 0~5 · (0,3) 뺌) — 우리 골대 쪽 x = 0
	const int c = k >= 3 ? k + 1 : k;
	return V2{ c / 6, c % 6 };
}
int mclass(V2 t) { return t.x == 0 && t.y == GOAL_Y0 ? 0 : 1 + t.x * 3 + std::min(t.y, H - 1 - t.y); }
int mrel(V2 a, V2 b) {   // a 가 b 에 대해
	const int dd = a.x - b.x, dy = std::abs(a.y - b.y), m = std::abs(dd) + dy;
	if (m == 1)
		return dd == 1 ? 0 : dd == -1 ? 1 : 2;
	if (m == 2 && std::abs(dd) == 1 && dy == 1)
		return dd == 1 ? 3 : 4;
	return m == 2 ? 5 : 6;
}
int mpair(int a, int b) { return a * (2 * MJ - a - 1) / 2 + (b - a - 1); }   // a < b — itertools.combinations 순서
} // namespace

bool set_role_model(int tac, const std::vector<float> &w) {
	if (tac < 0 || tac >= TAC_N || (!w.empty() && int(w.size()) != M_N))
		return false;
	g_model[tac] = w;
	return true;
}

bool auto_roles(const State &s, int team, int tac, V2 tiles[PER_TEAM]) {
	if (tac < 0 || tac >= TAC_N || g_model[tac].empty() || s.team_n != PER_TEAM)
		return false;
	const float *w = g_model[tac].data();
	int j[PER_TEAM];
	for (int i = 0; i < PER_TEAM; i++)
		if ((j[i] = mjob(s.players[team * PER_TEAM + i].position)) < 0)
			return false;
	float U[PER_TEAM][MS], P[PER_TEAM][PER_TEAM][MR];
	int rl[MS][MS];
	for (int a = 0; a < MS; a++)
		for (int b = 0; b < MS; b++)
			rl[a][b] = mrel(mspot(a), mspot(b));
	for (int i = 0; i < PER_TEAM; i++) {
		for (int k = 0; k < MS; k++)
			U[i][k] = w[O_JS + j[i] * MC + mclass(mspot(k))];
		for (int q = i + 1; q < PER_TEAM; q++) {
			const bool sw = j[i] > j[q];   // 모형은 작은 직업 번호 쪽에서 본 관계
			const int pi = sw ? mpair(j[q], j[i]) : mpair(j[i], j[q]);
			for (int r = 0; r < MR; r++)   // P[i][q][r] = i 가 q 에 대해 r 일 때 — 뒤집힌 짝이면 관계도 뒤집어 읽는다 (앞↔뒤 · 앞 대각↔뒤 대각)
				P[i][q][r] = w[O_PR + pi * MR + (sw ? (r == 0 ? 1 : r == 1 ? 0 : r == 3 ? 4 : r == 4 ? 3 : r) : r)];
		}
	}
	float best = -1e30f;
	int bk[PER_TEAM] = { 0, 1, 2, 3 };
	for (int a = 0; a < MS; a++)
		for (int b = 0; b < MS; b++) {
			if (b == a)
				continue;
			const float vab = U[0][a] + U[1][b] + P[0][1][rl[a][b]];
			for (int c = 0; c < MS; c++) {
				if (c == a || c == b)
					continue;
				const float vc = vab + U[2][c] + P[0][2][rl[a][c]] + P[1][2][rl[b][c]];
				for (int d = 0; d < MS; d++) {
					if (d == a || d == b || d == c)
						continue;
					const float v = vc + U[3][d] + P[0][3][rl[a][d]] + P[1][3][rl[b][d]] + P[2][3][rl[c][d]];
					if (v > best)
						best = v, bk[0] = a, bk[1] = b, bk[2] = c, bk[3] = d;
				}
			}
		}
	for (int i = 0; i < PER_TEAM; i++) {
		const V2 t = mspot(bk[i]);
		tiles[i] = t;
		int sh = 0;
		for (int k = 1; k < 6; k++)
			if (w[O_JSH + j[i] * 6 + k] > w[O_JSH + j[i] * 6 + sh])
				sh = k;
		unsigned duty = 0;
		for (int b = 0; b < 7; b++)
			if (w[O_JD + j[i] * 7 + b] > 0.0f)
				duty |= MDUTY[b];
		const bool keep = mclass(t) == 0;
		set_role(team * PER_TEAM + i, keep ? -1 : t.x, keep ? -1 : t.x, std::min(W - 1, keep ? sh : t.x + sh), std::min(W - 1, keep ? sh : t.x + sh), duty, keep ? -1 : t.y, t.y);
	}
	return true;
}

void set_role(int uid, int d0, int d1, int a0, int a1, unsigned duty, int dy, int ay) {
	if (uid < 0 || uid >= PLAYERS)
		return;
	g_role[uid] = Role{ d0, d1, a0, a1, duty | (d0 < 0 ? unsigned(R_KEEP | R_REST) : 0u), dy, ay };   // d0 < 0 = 골대 칸
	if (d0 < 0)
		g_role[uid].d0 = g_role[uid].d1 = 0;
	g_role_on[uid] = true;
}
void set_job_roles(bool on) { g_no_job_role = !on; }
void set_arch_pull(float v) { ARCH_PULL = v; }
void clear_roles() {
	for (bool &a : g_role_on)
		a = false;
}

float tac_slider(int tac, int i) { return tac >= 0 && tac < TAC_N && i >= 0 && i < SL_N ? SL[tac][i] : 5.0f; }
void set_tac_slider(int tac, int i, float v) {
	if (tac >= 0 && tac < TAC_N && i >= 0 && i < SL_N)
		SL[tac][i] = std::max(SL_LO[i], std::min(SL_HI[i], i >= RDIST && i <= PRESS ? std::round(v) : v));   // 7·8·9 = 칸·명 (정수)
}
float tac_extra(int tac, int i) { return tac >= 0 && tac < TAC_N && i >= 0 && i < X_N ? XS[tac][i] : 5.0f; }
void set_tac_extra(int tac, int i, float v) {
	if (tac >= 0 && tac < TAC_N && i >= 0 && i < X_N)
		XS[tac][i] = v;
}
void set_wait(int d, float y) { WAIT_D = d, WAIT_Y = y; }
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
