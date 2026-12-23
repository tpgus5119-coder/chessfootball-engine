// 감독·선수 모드 규칙 엔진 — card.h 설명
// 구성: 상태·도우미 → 선수 수치 → 배치 → 시간 → 존·경합 → 길 → 액션 → 열거 → 손평가
#include "card.h"

#include <cstring>

#include <algorithm>
#include <cstdlib>

namespace cf {
namespace card {

thread_local std::vector<Event> *g_events = nullptr;   // 스레드마다 따로 (AI 탐색 스레드가 유저 수를 덮지 않게 · 12-12)
thread_local const std::vector<V2> *g_path = nullptr;

int pool_slot(int position) {
	for (int k = 0; k < CARD_POOL_N; k++)
		if (DRAFT_POOL[k] == position)
			return k;
	return -1;
}

static thread_local unsigned g_met = 0;   // 이 수에서 이미 겨룬 선수(uid 비트) — 존에 놓인 공 경합이 같은 수에서 두 번 겨루지 않게

static void emit(const Event &e) {
	if (e.kind == 0 && e.a >= 0 && e.b >= 0)
		g_met |= (1u << e.a) | (1u << e.b);
	if (g_events)
		g_events->push_back(e);
}

// ---------- 직업 능력 (단계 1 = 전직 · 2 = 사다리 ③ — spec_lv · 12-11 사용자 확정 표) ----------
// 스나이퍼(CANNON) 킥 범위 +1/+2 · 캐논(STRIKER) 킥 힘 +1/+2 (패스·슛 둘 다) · 스프린터 무브 범위 +1/+2 · 트릭스터 무브 힘 +1/+2 (뺏은 버팀도 = 무브)
// 헌터 디펜스 +1/+2 · 타워 = 공을 쥐면 버팀 +1/+2 · 마커 = 곁 적 범위 −1/−2 (겨루기 없이)
// 월 = 1단계 켠 태세 중에도 차례 시작 회복 · 2단계 = 그대로 + 상시 존 (12-12 사용자 확정 — 옛 2단계 디펜스 +1 없앰) · 타이탄 = 도착 때 곁 적 1칸 밀기 (2단계 = 그대로 + 무브 +1)
// 멀티 = 체력 가득일 때 행동 힘·범위 +1/+2 (태세는 힘만) · 부스터 = 곁 아군 행동 체력 −1 (2단계 = 그대로 + 곁 아군 차례 회복 +1)
// 엔진 = 체력 최대 +1 (stam_max) · 2단계 = 그대로 + 공짜 행동(포인트 0 · 체력 ENGINE_COST) — 드는 체력이 있으면 늘 · 횟수 제한 없음 · 모자라면 보통 값 (engine_free)
// 밀기·잡기는 그 선수가 공을 쥐거나 태세 중이면 꺼지고, 태세 수치는 안 건드린다
int family_of(int pos) {
	switch (pos) {
		case CANNON: case STRIKER: case TOWER: return ST_KICK;
		case SPRINTER: case TRICKSTER: case TITAN: case SCREENER: return ST_DRIBBLE;
		case HUNTER: case WALL: case MARKER: return ST_DEF;
		case MULTI: case BOOSTER: case ENGINE: return ST_STAM;
		default: return -1;
	}
}
int spec_lv(const Player &p) { return family_of(p.position) < 0 ? 0 : p.lv >= 2 ? 2 : 1; }
static int lv_if(const Player &p, int job) { return p.position == job ? spec_lv(p) : 0; }   // 그 직업이면 능력 단계 1·2 · 아니면 0
static int lv2_if(const Player &p, int job) { return lv_if(p, job) >= 2 ? 1 : 0; }      // 2단계에 스탯 +1 이 붙는 직업 (타이탄 무브)

// 성장 사다리 5단계 (card.h): ① 계열 +1 ② 전직 ③ 능력 2단계 ④⑤ 자유 +1 (free_k[0]·[1]) — 성장하는 선수는 ② 에서 늘 전직한다 (신입생 사다리 없음)
// detail = 신입생 ① 스탯 (직업이면 그 계열로 고정) · 자유 +1 은 같은 스탯 두 번도 된다 · 범위 밖 칸은 건너뜀 · 직업 없는데 단계 ≥ 2 = 1 로 자름
void grow_steps(int pos, int detail, int steps, const int free_k[2], int out[GROW_W]) {
	for (int k = 0; k < GROW_W; k++)
		out[k] = 0;
	const bool job = family_of(pos) >= 0;
	steps = std::min(steps, job ? GROW_STEPS : 1);
	if (job)
		detail = family_of(pos), out[GW_LV] = steps >= 3 ? 2 : steps >= 2 ? 1 : 0;
	if (detail < 0 || detail >= STAT_N || steps < 1)
		return;
	out[detail] += 1;   // ①
	for (int i = 0; i < steps - 3; i++)   // ④⑤
		if (free_k[i] >= 0 && free_k[i] < STAT_N)
			out[free_k[i]] += 1;
}

static void rep_add(State &s, int uid, int job) {
	if (uid < 0 || uid >= PLAYERS)
		return;
	const int j = pool_slot(job);
	if (j >= 0 && s.rep[uid][j] < 255)
		s.rep[uid][j] += 1;
}

// ---------- 상태 도우미 ----------

int State::ball_team() const {
	if (keeper >= 0)
		return keeper;   // 키퍼가 쥔 공
	if (ball_owner != -1)
		return players[ball_owner].team;
	return opponent(first_team);   // 킥오프 전 = 후공 팀이 공격 측
}

// 골대 칸 선수 = 그 순간의 골키퍼 — 자기 골대 두 칸(한 자리 · 대표 칸 k0 에 선다)에 선 선수
int State::goalie(int team) const {
	for (const Player &q : players)
		if (q.team == team && q.placed() && is_goal_of(team, q.pos))
			return q.uid;
	return -1;
}

static bool in_goal(const Player &p) { return p.placed() && is_goal_of(p.team, p.pos); }

static const Player *player_at(const State &s, V2 t) {
	for (const Player &q : s.players)
		if (q.placed() && q.pos == t)
			return &q;
	return nullptr;
}

// ---------- 성 꼴 판정 (규칙 아님 — 포위 규칙은 12-12 없앰 · AI 버릇·망 힌트만 씀) ----------
// 네 면 막힘: 막는 것 = 판 밖 · 선수(적·아군 — 선수가 선 골대는 두 칸 다). 빈 칸(빈 골대 칸 포함)만 열린 면.
// 골대 칸 선수 = 두 칸이 한 자리 — 둘레 네 칸(위·아래·앞 둘 · 뒤는 라인). 저장하지 않는다 — 그 순간 판에서 잰다.
// sealed = p 가 at 에 섰을 때 네 면이 막히나 — mu 선수는 mpos 에 선 것으로 친다 (mu −1 = 지금 판)
static int open_sides(const State &s, const Player &p, V2 at, int mu = -1, V2 mpos = UNSET) {
	const bool g = is_goal_of(p.team, at);
	const int no = g ? GOAL_N : 1;
	int open = 0;   // 열린 면 수 = 판 안 곁 칸 − 선수가 선 곁 칸
	for (int i = 0; i < no; i++)
		for (const V2 &d : DIRS) {
			const V2 t = (g ? goal_tile(p.team, i) : at) + d;
			open += in_bounds(t) && !(g && is_goal(t));   // 골대 칸 선수의 다른 골대 칸 = 제 자리
		}
	for (const Player &q : s.players) {
		if (q.uid == p.uid)
			continue;
		const V2 qp = q.uid == mu ? mpos : q.pos;
		if (q.uid == mu ? !in_bounds(qp) : !q.placed())
			continue;
		const bool qg = is_goal_of(q.team, qp);
		for (int j = 0; j < (qg ? GOAL_N : 1); j++)   // 골대 칸 선수는 두 칸을 다 막는다
			for (int i = 0; i < no; i++)
				open -= manhattan(g ? goal_tile(p.team, i) : at, qg ? goal_tile(q.team, j) : qp) == 1;
	}
	return std::max(0, open);
}
static bool sealed(const State &s, const Player &p, V2 at, int mu = -1, V2 mpos = UNSET) { return open_sides(s, p, at, mu, mpos) == 0; }
bool surrounded(const State &s, const Player &p) { return p.placed() && sealed(s, p, p.pos); }

// 주머니 (빈칸길 — 성 ①): 공 임자 p 가 at 에 섰을 때 (mu 선수는 mpos 에 선 것으로 침)
//   E = p 곁 빈 칸에서 빈 칸(골대 칸 빼고)으로만 상하좌우로 이어지는 칸들. 어느 상대도 p 곁·E 곁에 붙어 있지 않으면 갇힘
//   (= p 와 E 의 둘레가 라인·골대 칸·우리 몸뿐 — 상대가 걸어 들어올 빈칸길이 없다). 골대 칸 선수는 네 면 막힘처럼 두 칸 모두.
//   판에 상대가 하나도 없으면 갇힘 아님 (시험판).
using Bits = unsigned __int128;   // 판 칸 비트 (NT ≤ 128)
static_assert(NT <= 128, "판 칸 비트");
static constexpr Bits bit(int i) { return Bits(1) << i; }
struct BoardBits {
	Bits all = 0, col0 = 0, colW = 0, goal = 0;
	BoardBits() {
		for (int i = 0; i < NT; i++) {
			all |= bit(i);
			if (i % W == 0)
				col0 |= bit(i);
			if (i % W == W - 1)
				colW |= bit(i);
		}
		for (int t = 0; t < 2; t++)
			for (int j = 0; j < GOAL_N; j++)
				goal |= bit(idx(goal_tile(t, j)));
	}
};
static const BoardBits BB;
static inline Bits nbr(Bits r) {   // 상하좌우 곁 칸 (판 안)
	return ((r & ~BB.colW) << 1 | (r & ~BB.col0) >> 1 | r << W | r >> W) & BB.all;
}
// 선수가 차지한 칸 (골대 칸 선수 = 두 칸 · 판 밖 = 없음)
static inline Bits body_bits(int team, V2 t) {
	if (!in_bounds(t))
		return 0;
	if (!is_goal_of(team, t))
		return bit(idx(t));
	Bits b = 0;
	for (int j = 0; j < GOAL_N; j++)
		b |= bit(idx(goal_tile(team, j)));
	return b;
}
struct Bodies {   // 팀마다 차지한 칸 — 수마다 다시 세지 않게 한 번 만든다 (선수끼리 칸이 안 겹친다)
	Bits team[2] = {};
	explicit Bodies(const State &s) {
		for (const Player &q : s.players)
			if (q.placed())
				team[q.team] |= body_bits(q.team, q.pos);
	}
};
static bool pocketed(const State &s, const Player &p, V2 at, int mu = -1, V2 mpos = UNSET, const Bodies *bd = nullptr) {
	const Bodies b = bd ? *bd : Bodies(s);
	Bits foe = b.team[opponent(p.team)], own = b.team[p.team];
	if (p.placed())
		own &= ~body_bits(p.team, p.pos);
	if (mu >= 0 && mu != p.uid) {
		const Player &q = s.players[mu];
		Bits &x = q.team == p.team ? own : foe;
		if (q.placed())
			x &= ~body_bits(q.team, q.pos);
		x |= body_bits(q.team, mpos);
	}
	const Bits occ = own | foe;
	if (!foe)
		return false;
	const Bits me = body_bits(p.team, at);   // p 자리 (골대 칸 선수 = 두 칸)
	const Bits empty = BB.all & ~occ & ~BB.goal & ~me;
	Bits r = me;   // p 자리 → 빈 칸(골대 칸 빼고)으로 퍼짐 · 곁에 상대가 있으면 열림
	for (;;) {
		const Bits n = nbr(r);
		if (n & foe)
			return false;
		const Bits g = r | (n & empty);
		if (g == r)
			return true;
		r = g;
	}
}
// 지금 판에서 — 네 면 막힘(누구나) · 주머니(공 임자만)
bool caged(const State &s, const Player &p) {
	return surrounded(s, p) || (p.uid == s.ball_owner && p.placed() && in_bounds(p.pos) && pocketed(s, p, p.pos));
}
bool ball_pocketed(const State &s) {
	if (s.ball_owner < 0)
		return false;
	const Player &p = s.players[s.ball_owner];
	return p.placed() && in_bounds(p.pos) && pocketed(s, p, p.pos);
}
// 망 힌트 (card_az CAGE_HINT): 막힌 면 수 0~4 — 판 밖·선수로 막힌 면 (골대 칸 선수는 둘레 네 칸) · caged 면 4
int cage_sides(const State &s, const Player &p) { return !p.placed() || !in_bounds(p.pos) ? 0 : caged(s, p) ? 4 : 4 - std::min(4, open_sides(s, p, p.pos)); }

static int move_base(const Player &p) { return BASE_MOVE + p.bonus[ST_DRIBBLE] + lv_if(p, TRICKSTER) + lv2_if(p, TITAN); }
int move_stat(const Player &p) { return std::max(1, move_base(p)); }

// ---------- 체력 ----------
int stam_max(const Player &p) { return BASE_STAM + p.bonus[ST_STAM] + (p.position == ENGINE ? 1 : 0); }   // 엔진 = +1 (1단계부터 · 12-15)
int stam(const Player &p) { return std::max(0, stam_max(p) - p.fat); }
int rest_gain(int position) { (void)position; return 1; }

void set_stamina(State &s, int team, const int st[PER_TEAM]) {
	for (int i = 0; i < PER_TEAM; i++) {
		Player &p = s.players[team * PER_TEAM + i];
		const int mx = stam_max(p);
		p.fat = mx - std::max(0, std::min(mx, st[i]));
	}
}

// 체력 쓰기 — 행동·태세마다 1 (부스터 곁 −1)
static bool spent_out(const Player &p) { return stam(p) < 1; }
int hold_now(const State &s) { return s.ball_owner < 0 || spent_out(s.players[s.ball_owner]) ? 0 : s.hold; }
// 체력 0 = 행동 불가 (엔진도 같음 — 엔진 공짜 행동이 안 되면 보통 선수처럼 둔다)
static bool cant_act(const Player &p) { return stam(p) < 1 || p.acted >= ACT_MAX; }   // 체력 0 · 이번 차례 두 번 다 씀
// 부스터: 행동을 시작할 때 곁(4방향)에 우리 부스터가 있으면 그 행동 체력 −1 — 공·태세와 상관없이 늘 켜짐
// 곁 우리 부스터 가운데 가장 높은 단계 (0 = 없음 · 2 = 차례 회복 +1 더)
static int boost_lv(const State &s, const Player &p) {
	int lv = 0;
	for (const Player &b : s.players)
		if (b.position == BOOSTER && b.team == p.team && b.uid != p.uid && b.placed() && p.placed() &&
				manhattan(b.pos, p.pos) <= BOOSTER_RANGE)
			lv = std::max(lv, spec_lv(b));
	return lv;
}
static bool boosted(const State &s, const Player &p) { return boost_lv(s, p) > 0; }

// 멀티: 행동을 시작하는 순간(그 행동 체력을 쓰기 전) 체력이 가득이면 그 행동 힘 +1 · 범위 +1 (태세 = 힘만 — 존·태클).
// pay_point 가 체력을 쓰기 전에 g_multi 에 적어 두어, 체력을 쓴 뒤 같은 행동 안의 힘(이동 끝 태클·태세 존)도 +1
static thread_local int g_multi = -1;
static thread_local int g_strong = -1;
// 카드 모드 보정 — g_cu = 그 선수 uid (−2 = 두는 팀 모두 · 열거) · g_cm = −1·0·+1 · g_cc = 쓰임 (0 킥 · 1 무브 · 2 태세 · −1 모두) · g_card·g_cslot = pay_point 가 쓸 카드
static thread_local int g_cu = -1, g_cm = 0, g_cc = -1, g_card = 0, g_cslot = 0;
static bool card_hit(const State &s, const Player &p, int cls) { return (p.uid == g_cu || (g_cu == -2 && p.team == s.turn_team)) && (g_cc < 0 || g_cc == cls); }
static int card_cls(int t) { return t == A_PASS || t == A_SHOT ? 0 : t == A_STANCE ? 2 : 1; }
CardMod::CardMod(int uid, int card, int t) : sv{ g_cu, g_cm, g_cc } { g_cu = card > 0 ? uid : -1, g_cm = card - 2, g_cc = card_cls(t); }
CardMod::~CardMod() { g_cu = sv[0], g_cm = sv[1], g_cc = sv[2]; }   // 지금 강하게 두는 선수 uid (apply_action·열거 안에서만 — 힘·범위 +1)
struct StrongGuard {   // 그 범위 안에서만 강하게 셈 (-1 = 보통)
	int sv;
	explicit StrongGuard(int u) : sv(g_strong) { g_strong = u; }
	~StrongGuard() { g_strong = sv; }
};
int multi_bonus(const Player &p) { return p.position == MULTI && (p.fat <= 0 || (g_multi >= 0 && g_multi == p.uid)) ? spec_lv(p) : 0; }

static int stam_cost(const State &s, const Player &p, int base) { return std::max(0, base - (boosted(s, p) ? 1 : 0)); }

// 엔진 공짜 행동 (대표님 확정 12-15 「1차 = 체력 +1 · 2차 = 0액포 소모 + 2체력 소모 · 횟수제한 없음」) — 규칙 하나: 공짜 값(포인트 0)에 드는 체력이 있으면 공짜, 없으면 보통 선수 값.
// 드는 체력 = ENGINE_COST + 강하게 STRONG_STAM − 부스터 곁 1 · 유저가 고르지 않는다. 지금 강하게 두는 중(g_strong)이면 강하게 값으로
bool engine_free(const State &s, const Player &p) {
	return p.position == ENGINE && spec_lv(p) >= 2 && stam(p) >= stam_cost(s, p, ENGINE_COST + (g_strong == p.uid ? STRONG_STAM : 0));
}

static void tire(State &s, int uid, int base = 1) {
	if (uid < 0 || uid >= PLAYERS)
		return;
	const int c = stam_cost(s, s.players[uid], base);
	if (c <= 0)
		return;
	s.players[uid].fat += c;
}

// 스크리너 (대표님 확정 12-16): 공 없이 상대 곁에 서 있으면 그 상대의 존이 네 칸 모두 꺼지고 태클도 못 한다 · 2단계 = 와서 서면 태세도 풀림(월 상시 존은 떠날 때까지 안 섬).
// 골대 칸도 보통 칸 — 골대 칸 선수 곁·골대 칸에 선 스크리너 모두 같다 (두 칸 = 한 자리)
int scr_lv(const Player &p) { return p.position == SCREENER ? spec_lv(p) : 0; }
static bool next_to(const Player &a, const Player &b);
static const Player *scr_by(const State &s, const Player &p) {   // 곁에 선 상대 스크리너 (공 없음)
	for (const Player &q : s.players)
		if (scr_lv(q) && q.team != p.team && q.placed() && q.uid != s.ball_owner && next_to(q, p))
			return &q;
	return nullptr;
}
static void release(Player &p) { p.tai = 0, p.stance = 0, p.aut = 0; }

static int power(const State &s, const Player &p, int use, int dist);

static void wall_stand(State &s, int team);

// 태세 수치: 존·태클 = 디펜스(헌터 +1 · 멀티 +1) — 태세는 공 없는 팀만
static int zone_stat(const State &s, const Player &p);

// 공이 상대 팀으로 넘어감 = 양 팀 모든 태세 풀림 → 새로 공 없는 팀의 월이 저절로 존
static void flip(State &s, int new_team) {
	for (Player &q : s.players)
		release(q);
	wall_stand(s, opponent(new_team));
}

static int tower_hold(const Player &p) { return lv_if(p, TOWER); }   // 타워 = 공을 쥐면 버티는 힘 +1 (쥐는 순간마다 — 태클·경합으로 깎일 때는 다시 안 붙음 · 12-11 기본 모드에도)

static void set_owner(State &s, int uid) {
	s.keeper = -1;   // 공이 다른 선수에게 갔다 = 키퍼가 쥔 공 끝 (막은 순간은 do_shot 이 이 뒤에 다시 켠다)
	const int old_team = s.ball_team();
	s.ball_owner = uid;
	s.pass_from = -1;   // 공 임자가 바뀜 = 주고받기 셈 끝 (패스로 받으면 do_pass 가 이 뒤에 다시 적음)
	s.hold = 0;
	if (uid != -1) {
		Player &p = s.players[uid];
		if (p.team != old_team)
			flip(s, p.team);
		release(p);   // 공 임자는 태세가 없다 — 받든·뺏든·줍든 공 임자가 되는 순간 풀림
		s.hold = power(s, p, U_DRIBBLE, 0) + tower_hold(p);   // 안전한 기본값 (부르는 쪽이 그 행동의 남은 힘으로 고쳐 쓴다 — get_hold)
		if (s.touch_team != p.team) {
			s.touch_team = p.team;
			s.touch_mask = 0;
		}
		s.touch_mask |= 1 << uid;
	}
}

// 공을 받은·뺏은 선수의 힘 (숫자 하나): 들어온 값 (타워가 패스를 받으면 do_pass 가 거리로 안 준 값을 준다)
static void get_hold(State &s, int uid, int val) {
	release(s.players[uid]);   // 공 임자는 태세가 없다 — 공 임자의 숫자는 s.hold 하나 (들어온 공의 남은 힘)
	s.hold = std::max(0, val) + tower_hold(s.players[uid]);
}

// 상대 공을 가져온다 (태클·존·몸 통과로 뺏음 · 골대 칸 선수가 슛을 막아 쥠 — 모든 길이 여기)
// steal = 경합으로 뺏음: 버티는 힘 = 그 경합에서 남은 힘(margin — 패스·드리블과 같은 꼴) · 대표 행동 기록 ·
// 키퍼가 슛을 막아 쥔 공(steal = false)은 뺏기가 아님 · 버티는 힘 = 그 선수 무브 수치 (그대로)
static void take_ball(State &s, int uid, bool steal = true, int margin = 0) {
	set_owner(s, uid);
	if (!steal) {
		get_hold(s, uid, move_stat(s.players[uid]));
		return;
	}
	rep_add(s, uid, HUNTER);
	get_hold(s, uid, margin);
}

bool kickoff_turn(const State &s) {
	return s.phase == PLAY && s.keeper < 0 && s.ball_owner == -1 && s.turn_team == opponent(s.first_team);
}

// 공 가진 팀 = 공격
static void sync_roles(State &s) {
	const int bt = s.ball_team();
	for (int t = 0; t < 2; t++)
		s.role[t] = t == bt ? R_ATK : R_DEF;
}

// 곁인가 — 골대 안 선수는 골대 두 칸 어느 쪽으로든 (두 칸 = 한 자리 · 위아래 대칭)
static bool next_to(const Player &a, const Player &b) {
	for (int i = 0; i < (in_goal(a) ? GOAL_N : 1); i++)
		for (int j = 0; j < (in_goal(b) ? GOAL_N : 1); j++)
			if (manhattan(in_goal(a) ? goal_tile(a.team, i) : a.pos, in_goal(b) ? goal_tile(b.team, j) : b.pos) == 1)
				return true;
	return false;
}

static bool grabs(const State &s, const Player &m, const Player &p) {   // 마커 m 이 곁 적 p 를 잡는다 — 겨루기 없이 무조건 · 공을 쥐거나 태세 중인 마커는 안 잡음
	return m.team != p.team && m.position == MARKER && m.placed() && p.placed() && s.ball_owner != m.uid && !m.tai && next_to(m, p);
}

int mark_lv(const State &s, const Player &p) {   // 곁 상대 마커에게 잡힘 (겨루기 없음) — 범위 −단계 (여러 마커여도 가장 큰 것 하나)
	int lv = 0;
	if (p.placed())
		for (const Player &m : s.players)
			if (grabs(s, m, p))
				lv = std::max(lv, spec_lv(m));
	return lv;
}
bool marked(const State &s, const Player &p) { return mark_lv(s, p) > 0; }

// ---------- 선수 수치 ----------

// 판정 힘 — 늘 1 이상 (디펜스는 골대에서 깎인 양 dmg 를 빼고 0 까지). 킥·드리블(공)·이동: 힘 = 수치 + 1 − 거리 (거리 0 = 공을 잡고 선 힘 = 수치) · 태클·존(U_STANCE) = 디펜스 그대로 (거리 감쇠 없음)
static int power(const State &s, const Player &p, int use, int dist) {
	const bool kick = use == U_PASS || use == U_SHOT;
	int v;
	if (kick)
		v = BASE_KICK + p.bonus[ST_KICK] + lv_if(p, STRIKER);   // 패스·슛 같은 힘
	else if (use == U_STANCE)
		v = BASE_DEF + p.bonus[ST_DEF] + lv_if(p, HUNTER) - p.dmg;
	else
		v = move_base(p);
	v += multi_bonus(p);   // 멀티 (태세 힘 포함)
	if (use != U_STANCE && p.uid == g_strong)
		v += 1;   // 강하게 = 힘 +1 (태세 힘은 아님)
	if (g_cu != -1 && card_hit(s, p, kick ? 0 : use == U_STANCE ? 2 : 1))
		v += g_cm;   // 카드 모드: 1 = −1 · 2 = 그대로 · 3 = +1
	if (kick || use == U_DRIBBLE || use == U_MOVE)
		v += 1 - std::max(1, dist);   // 공 없는 이동도 같은 감쇠 — 몸 통과 경합 힘
	return std::max(use == U_STANCE ? 0 : 1, v);
}
int act_power(const State &s, const Player &p, int use, int dist, bool strong) {
	const StrongGuard sg(strong && use != U_STANCE ? p.uid : g_strong);
	return power(s, p, use, dist);
}

// 범위 = 기본 + 직업 범위(스나이퍼 킥 — 패스·슛 · 스프린터 무브 — +단계 1·2) + 1차 성장 · 멀티 가득 +단계 · 마커 곁 −단계 (마커 2단계 −2 · 늘 1 이상)
// 1차 성장(킥·무브) = 범위 +1 — 그 계열 직업(전직 = 1차를 지남) · 1차로 그 계열을 고른 신입생 (디펜스·체력은 스탯 +1 만) — st = ST_KICK·ST_DRIBBLE
static int grown(const Player &p, int st) { return family_of(p.position) == st || (p.position == PROSPECT && p.bonus[st] >= 1) ? 1 : 0; }

int act_range(const State &s, const Player &p, int want, bool strong) {
	if (strong && g_strong != p.uid) {
		const StrongGuard sg(p.uid);
		return act_range(s, p, want, false);
	}
	int r = want == C_MOVE ? BASE_MOVE + lv_if(p, SPRINTER) + grown(p, ST_DRIBBLE) : BASE_KICK + lv_if(p, CANNON) + grown(p, ST_KICK);
	r += multi_bonus(p);   // 멀티
	r -= mark_lv(s, p);   // 마커 −1·−2 (12×8 기본 범위 4·5 라 늘 2 이상 남는다)
	if (p.uid == g_strong)
		r += 1;   // 강하게 = 범위 +1
	if (g_cu != -1 && card_hit(s, p, want == C_MOVE ? 1 : 0))
		r += g_cm;   // 카드 모드 범위 ±1
	return std::max(1, r);
}

int assist_value(const State &s, int team) {
	return s.touch_team == team ? std::min(s.team_n, __builtin_popcount(unsigned(s.touch_mask))) : 0;
}

// ---------- 배치 ----------

static int team_at(const State &s, int i) {
	int cnt[2] = { 0, 0 };
	int who = 0;
	for (int k = 0; k <= i; k++) {
		who = (k / 2) % 2;
		if (cnt[who] >= s.team_n)
			who = 1 - who;
		cnt[who] += 1;
	}
	return who == 0 ? s.first_team : opponent(s.first_team);
}

static int placement_team(const State &s) {
	if (s.phase != PLACEMENT || s.placement_index >= 2 * s.team_n)
		return -1;
	return team_at(s, s.placement_index);
}

static bool is_drafted(const State &s, int position, int team) {   // 드래프트는 팀 안에서만 겹치지 않는다
	for (const Player &q : s.players)
		if (q.team == team && q.position == position)
			return true;
	return false;
}

static int next_free_uid(const State &s, int team) {
	for (const Player &q : s.players)
		if (q.team == team && !q.placed() && q.position < 0)
			return q.uid;
	return -1;
}

static int unplaced_with(const State &s, int team, int position) {
	for (const Player &q : s.players)
		if (q.team == team && q.position == position && !q.placed())
			return q.uid;
	return -1;
}

static int slot_pos(int slot) { return slot == SLOT_PROSPECT ? PROSPECT : DRAFT_POOL[slot]; }
static int unplaced_extra(const State &s, int team) { return unplaced_with(s, team, PROSPECT); }   // 신입생 칸(PROSPECT) = 드래프트 풀 밖 선수

static bool slot_open(const State &s, int team, int slot) {
	if (slot == SLOT_PROSPECT)
		return s.redeploy && unplaced_extra(s, team) != -1;
	return s.redeploy ? unplaced_with(s, team, DRAFT_POOL[slot]) != -1 : !is_drafted(s, DRAFT_POOL[slot], team);
}

// 골대 칸 = 한 자리 (두 칸 어느 쪽이든 그 자리 — 대표 칸에 선다)
static V2 spot(V2 t) {
	for (int team = 0; team < 2; team++)
		if (is_goal_of(team, t))
			return goal_tile(team, 0);
	return t;
}
static bool spot_free(const State &s, V2 t) { return !player_at(s, spot(t)); }

// 골대 둘러싸기 금지 (12-12 사용자 「골대 주변 4칸 중 3칸 이하」): 골대(끝줄 가운데 두 칸) 곁 칸 = 위 · 아래 · 앞 두 칸 = 4칸.
// 그 팀 자기 골대 곁 4칸 가운데 그 팀 선수가 선 칸 수 (상대 선수·골대 칸은 안 셈)
static bool ring_tile(int team, V2 t) {
	const int x0 = team == HOME ? 0 : W - 1, xf = team == HOME ? 1 : W - 2;
	return (t.x == x0 && (t.y == GOAL_Y0 - 1 || t.y == GOAL_Y0 + GOAL_N)) || (t.x == xf && t.y >= GOAL_Y0 && t.y < GOAL_Y0 + GOAL_N);
}
int goal_ring(const State &s, int team) {
	int n = 0;
	for (const Player &q : s.players)
		n += q.team == team && q.placed() && in_bounds(q.pos) && ring_tile(team, q.pos);
	return n;
}

// 배치 = 자기 진영 어디든 (자기 골대 칸 포함) · 골대 곁 4칸을 다 채우는 칸은 안 됨 (배치는 늘 다른 칸이 있다)
static bool place_tile_ok(const State &s, int team, V2 t) {
	return is_own_half(team, t) && spot_free(s, t) && (!is_goal(t) || is_goal_of(team, t)) && !(ring_tile(team, t) && goal_ring(s, team) >= 3);
}

static int zone_stat(const State &s, const Player &p) { return power(s, p, U_STANCE, 0); }

// 지금 디펜스 (화면 D) — 태세 중 = 태세 힘(선 순간의 디펜스) · 아니면 디펜스(헌터·멀티 포함). 존·태클·몸 통과가 모두 이 값으로 겨룬다 (12-15)
int def_now(const State &s, const Player &p) { return p.tai ? p.stance : zone_stat(s, p); }

// 상시 존 (월 2단계 — 12-12 사용자 확정): 공 없는 팀의 월 — 체력 있음 (골대 칸에서도 같음). 서 있으면 다시 채움(큰 쪽).
// 태세와 같은 꼴 (「상시 존도 태클할 수 있어야지 당연히」): 곁 공 임자 = 존 칸이라 그 수 끝·차례 시작 경합(zone_ball)에서 바로 태클 · 지면 꺼짐 · 다른 점 = 공짜로 저절로 섬 · 끌 수 없음
static void wall_stand(State &s, int team) {
	if (s.phase != PLAY || team == s.ball_team())
		return;
	for (Player &p : s.players) {
		if (p.team != team || p.position != WALL || (scr_by(s, p) && scr_lv(*scr_by(s, p)) == 2) || spec_lv(p) < 2 || !p.placed() || stam(p) < 1)
			continue;
		const int v = zone_stat(s, p);
		if (!p.tai)
			p.tai = 1, p.aut = 1, p.stance = v, p.st_ord = 0;
		else
			p.stance = std::max(p.stance, v);
	}
}

static void zone_ball(State &s);

static void turn_start(State &s, int team) {   // 우리 차례 시작: 포인트 3 · 체력 +1(켠 태세는 부스터 곁·월일 때만) · 태세는 안 풀린다 · 월 상시 존 다시 섬
	for (Player &p : s.players) {
		if (p.team == team && p.position >= 0 && s.tturn[team] > 0   // 경기 첫 차례는 회복 없음 — 홈에서 보던 체력 그대로 시작
				&& (!(p.tai && !p.aut) || boosted(s, p) || p.position == WALL))   // 켠 태세는 회복 없음 — 부스터 곁 · 월(1단계부터 · 12-12)이면 회복 · 상시 존(aut)은 켠 태세가 아니라 회복
			p.fat = std::max(0, p.fat - REST_TURN - (boost_lv(s, p) >= 2 ? 1 : 0));   // 2단계 부스터 곁 = 회복 +1 더
	}
	s.pts = POINTS_PER_TURN;
	for (Player &p : s.players)
		p.acted = 0;
	s.tturn[team] += 1;
	wall_stand(s, team);   // 다시 선 상시 존 곁(존 칸)에 상대 공 임자 = 바로 태클 (태세를 켤 때와 같음 · 새 차례 = 새 경합 — 지난 수에서 진 월도 다시 겨룸)
	g_met = 0;
	if (s.ball_owner >= 0 && s.players[s.ball_owner].team != team) {
		zone_ball(s);
		sync_roles(s);
	}
}

static void commit_place(State &s, int uid, int position, V2 t) {
	Player &p = s.players[uid];
	p.position = position;
	p.pos = spot(t);
	p.placed_order = s.placement_index;
	s.placement_index += 1;
	if (s.placement_index >= 2 * s.team_n) {
		s.phase = PLAY;
		s.turn_team = s.first_team;
		for (const Player &q : s.players) {   // 경기 시작 대형 — 골 뒤에 그대로 돌아온다
			s.half_pos[q.uid] = q.pos;
			s.half_order[q.uid] = q.placed_order;
		}
		wall_stand(s, s.first_team);   // 공 없는 팀 월 = 상시 존
		turn_start(s, s.turn_team);
	} else {
		s.turn_team = placement_team(s);
	}
}

static bool do_place(State &s, int slot, V2 t) {
	if (s.phase != PLACEMENT || slot < 0 || slot > SLOT_PROSPECT)
		return false;
	int team = placement_team(s);
	if (team < 0 || !slot_open(s, team, slot) || !place_tile_ok(s, team, t))
		return false;
	int uid = s.redeploy ? (slot == SLOT_PROSPECT ? unplaced_extra(s, team) : unplaced_with(s, team, slot_pos(slot))) : next_free_uid(s, team);
	if (uid < 0)
		return false;
	commit_place(s, uid, s.redeploy ? s.players[uid].position : slot_pos(slot), t);
	return true;
}

static void refresh_if_stuck(State &s);

// 골 뒤: 두 팀 모두 경기 시작 대형 · 공·가담·태세를 비우고 경기 시작처럼 — 넣은 팀이 공 없이 먼저, 실점한 팀이 그다음 차례에 킥오프 (먼저 두면 바로 득점)
static void restart_half(State &s, int scorer) {
	for (Player &p : s.players) {
		p.pos = s.half_pos[p.uid];
		p.placed_order = s.half_order[p.uid];
		p.stance = p.tai = p.aut = 0;
		if (p.team != scorer)
			p.dmg = 0;   // 골을 먹힌 팀만 깎인 디펜스가 돌아온다 (넣은 팀은 그대로)
	}
	s.ball_owner = -1;
	s.pass_from = -1;
	s.keeper = -1;
	s.hold = 0;
	s.touch_team = -1;
	s.touch_mask = 0;
	s.hand[0] = s.hand[1] = 0x3F;   // 카드 모드: 골 뒤 두 팀 새로 받음
	s.first_team = scorer;   // first_team = 공 없는 쪽 (kickoff_turn 은 그 상대 차례)
	s.role[scorer] = R_DEF;
	s.role[opponent(scorer)] = R_ATK;
	s.turn_team = scorer;
	wall_stand(s, scorer);   // 공 없는 팀 월 = 상시 존
	turn_start(s, s.turn_team);
	refresh_if_stuck(s);
}

void new_match(State &s, int first) {
	s = State();
	for (int u = 0; u < PLAYERS; u++) {
		s.players[u].uid = u;
		s.players[u].team = u < PER_TEAM ? HOME : AWAY;
	}
	s.first_team = first;
	s.opener = first;
	s.role[first] = R_DEF;
	s.role[opponent(first)] = R_ATK;
	s.turn_team = placement_team(s);
}

void set_lineup(State &s, int team, const int position[PER_TEAM], const int bonus[PER_TEAM][GROW_W]) {
	for (int i = 0; i < PER_TEAM; i++) {
		Player &p = s.players[team * PER_TEAM + i];
		p.position = i < s.team_n ? position[i] : -1;   // 시험판 인원 밖은 판에 안 선다
		for (int k = 0; k < GROW_K; k++)
			p.bonus[k] = bonus[i][k];
		p.lv = family_of(p.position) >= 0 ? std::max(1, std::min(2, bonus[i][GW_LV])) : 0;   // 직업 단계 (0 으로 주면 1단계)
		p.fat = 0;   // 체력 가득 (경기 시작 체력은 set_stamina)
		p.pos = UNPLACED;
		p.placed_order = -1;
	}
	s.redeploy = 1;   // 놓기만 — 포지션은 정해졌다
}

void set_trial(State &s, int team_n) {
	s.team_n = std::max(1, std::min(PER_TEAM, team_n));
	s.turn_team = placement_team(s);
}

// ---------- 시간 ----------

// 경기 끝 = 먼저 2골 넣은 팀 승 · 또는 두 팀 합 TURN_CAP 차례가 되면 골 많은 팀 승 · 같으면 게임은 골든골(s.golden), 자가학습만 무승부(winner −1)
static bool clock(State &s) {
	for (int t = 0; t < 2; t++)
		if (s.goals[t] >= WIN_GOALS) {
			s.phase = GAME_OVER;
			s.winner = t;
			return true;
		}
	if (s.turn_count < TURN_CAP)
		return false;
	if (s.golden && s.goals[HOME] == s.goals[AWAY])   // 골든골 — 같으면 계속, 다음 골이 나는 순간(do_shot → clock) 끝
		return false;
	s.phase = GAME_OVER;
	s.winner = s.goals[HOME] != s.goals[AWAY] ? (s.goals[HOME] > s.goals[AWAY] ? HOME : AWAY) : -1;
	return true;
}

void end_turn(State &s) {
	if (s.phase != PLAY)
		return;
	for (const Player &p : s.players)   // 월 대표 행동 — 우리 차례 둘을 이어 태세로 끝냄 (기록)
		if (p.team == s.turn_team && p.tai) {
			if (s.st_turn[p.uid] > 0 && s.st_turn[p.uid] == s.tturn[p.team] - 1)
				rep_add(s, p.uid, WALL);
			s.st_turn[p.uid] = s.tturn[p.team];
		}
	s.turn_count += 1;
	if (clock(s))
		return;
	s.turn_team = opponent(s.turn_team);
	turn_start(s, s.turn_team);
	refresh_if_stuck(s);
}

// 성 금지 · 골대 둘러싸기 금지 (12-12 사용자 확정 — 두 모드·AI·유저 모두 같은 규칙):
//   둔 팀(mover)이 그 수 뒤 ① 자기 공 임자가 주머니(성 ① — ball_pocketed) ② 자기 골대 곁 4칸을 다 채움 → 그 수는 둘 수 없다.
//   이미 그런 판(상대 수·밀림으로 저절로)이면 깨는 수만 남는다 · 깨지 않는 수밖에 없으면 막지 않는다 (판이 멈추지 않게)
static thread_local int g_trial = 0;   // 규칙 시험 두기 안 (거르기 안에서 또 거르지 않음)
static bool breaks_rule(const State &after, int mover) {
	if (after.phase != PLAY)
		return false;
	if (after.ball_owner >= 0 && after.players[after.ball_owner].team == mover && ball_pocketed(after))
		return true;
	return goal_ring(after, mover) >= 4;
}
static bool trial_breaks(const State &s, const Action &a) {
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	g_events = nullptr, g_path = nullptr;
	g_trial++;
	State u = s;
	const bool bad = apply_action(u, a) && breaks_rule(u, s.turn_team);
	g_trial--;
	g_events = ev, g_path = gp;
	return bad;
}
// 빠른 거름 (속도 — 자가학습): 그 수가 금지일 수 있나. false 면 시험 두기 없이 합법 (늘 넓게 — 애매하면 true).
//   둘러싸기 = 이미 4칸이거나 3칸에서 곁 칸으로 감 · 성 = 그 수 뒤 우리 공 임자 자리를 그대로 놓고 주머니 판정 (경합은 공을 잃게만 함 · 타이탄 밀기는 늘 시험)
static bool may_break(const State &s, const Action &a, const Bodies &bd, int ring) {   // ring = goal_ring(s, 두는 팀)
	if (s.phase != PLAY || a.uid < 0 || a.uid >= PLAYERS)
		return false;
	const int team = s.turn_team;
	const Player &m = s.players[a.uid];
	if (ring >= 4 || (ring == 3 && (a.t == A_MOVE || a.t == A_DRIBBLE) && ring_tile(team, a.dest)))
		return true;
	if (m.position == TITAN && a.t != A_STANCE)
		return true;
	const int ow = s.ball_owner;
	const bool ours = ow >= 0 && s.players[ow].team == team;
	switch (a.t) {
		case A_MOVE:
			if (ours)
				return pocketed(s, s.players[ow], ow == a.uid ? a.dest : s.players[ow].pos, a.uid, a.dest, &bd);
			return m.tai && pocketed(s, m, a.dest, a.uid, a.dest, &bd);   // 태세 다가가 태클로 뺏음
		case A_DRIBBLE:
			return pocketed(s, m, a.dest, a.uid, a.dest, &bd);
		case A_PASS: {
			const Player *r = player_at(s, a.dest);
			return !r || (r->team == team && pocketed(s, *r, r->pos, -1, UNSET, &bd));
		}
		case A_STANCE:
			return !ours && ow >= 0 && manhattan(m.pos, s.players[ow].pos) <= 3 && pocketed(s, m, m.pos, -1, UNSET, &bd);
	}
	return false;
}
static bool may_break(const State &s, const Action &a) { return s.phase == PLAY && may_break(s, a, Bodies(s), goal_ring(s, s.turn_team)); }
static void enumerate_raw(const State &s, std::vector<Action> &out, bool any = false, int only = -1);

// 행동 포인트 = 몇 번째든 1 (대표님 확정 12-15 「두번째 행동 1포인트」 · 엔진 공짜 행동 0)
static int act_cost(const State &s, const Player &p) { return engine_free(s, p) ? 0 : 1; }

// 둘 수가 하나라도 있나 — 거의 늘 있다(빈 곁 칸으로 한 걸음). 빠른 길 먼저 보고, 애매하면 수 목록을 다 만든다
static bool any_action(const State &s) {
	const bool ko = kickoff_turn(s);
	for (const Player &p : s.players) {
		if (p.team != s.turn_team || !p.placed() || ko || cant_act(p) || s.pts < act_cost(s, p))
			continue;
		for (const V2 &d : DIRS) {
			const V2 t = p.pos + d;
			if (in_bounds(t) && !player_at(s, t) && !is_goal(t))
				return true;   // 한 걸음
		}
	}
	std::vector<Action> v;
	enumerate_raw(s, v, true);   // 비어 있나만 — 두 금지 규칙은 다 막히면 막지 않으니 같은 답
	return !v.empty();
}

static void card_enum(const State &s, std::vector<Action> &out);
static void card_discards(const State &s, std::vector<Action> &out);
// 둘 수가 없으면 그 차례는 저절로 끝 (차례 끝 수는 없다)
static void refresh_if_stuck(State &s) {
	if (s.phase != PLAY || s.pts < 1)
		return;
	if (s.cards) {   // 카드 모드: 버리기도 없으면(지쳐서만 못 둠) 차례 넘김 — 수를 두는 중(카드 보정 켜짐)에 불려도 새 차례는 보정 없이 셈
		for (const Player &p : s.players)   // 빠른 길: 한 걸음 이동이 되는 선수 + 낼 무브 카드 (거의 늘)
			if (p.team == s.turn_team && p.placed() && !cant_act(p) && !kickoff_turn(s) && !(s.keeper == p.team && s.ball_owner >= 0))
				for (int v = 1; v <= std::min(3, s.pts); v++) {
					if (card_has(s, s.turn_team, 0, v) && s.ball_team() != p.team && !p.tai && s.ball_owner >= 0)
						return;   // 디펜스 카드 + 태세 켤 선수
					if (card_has(s, s.turn_team, 1, v))
						for (const V2 &d : DIRS) {
							const V2 t = p.pos + d;
							if (in_bounds(t) && !player_at(s, t) && !is_goal(t))
								return;
						}
				}
		if (kickoff_turn(s) && s.pts >= 1 && (s.hand[s.turn_team] & 0x9))   // 킥오프: 킥 1·무브 1 이 있으면 (2·3 은 아래 셈)
			for (const Player &p : s.players)
				if (p.team == s.turn_team && p.placed() && !cant_act(p))
					return;
		if (s.ball_owner >= 0 && s.players[s.ball_owner].team == s.turn_team && !cant_act(s.players[s.ball_owner]))
			for (int v = 1; v <= std::min(3, s.pts); v++)
				if (card_has(s, s.turn_team, 0, v)) {   // 킥 카드 + 공 임자의 패스·슛 (그 선수만 열거)
					const int sv0[3] = { g_cu, g_cm, g_cc };
					g_cu = s.ball_owner, g_cm = v - 2, g_cc = 0;
					std::vector<Action> k;
					enumerate_raw(s, k, false, s.ball_owner);
					g_cu = sv0[0], g_cm = sv0[1], g_cc = sv0[2];
					for (const Action &x : k)
						if (x.t == A_PASS || x.t == A_SHOT)
							return;
				}
		const int sv[5] = { g_cu, g_cm, g_cc, g_card, g_cslot };
		g_cu = -1, g_cm = 0, g_cc = -1, g_card = 0, g_cslot = 0;
		std::vector<Action> v;
		card_enum(s, v);   // 규칙 거름(성·골대 곁)은 다 막히면 안 막으니 빈지 아닌지는 같다
		if (v.empty())
			card_discards(s, v);
		g_cu = sv[0], g_cm = sv[1], g_cc = sv[2], g_card = sv[3], g_cslot = sv[4];
		static thread_local int pass_depth = 0;   // 두 팀 다 지쳐서만 못 두는 판(회복 없는 시험판) — 넘김이 끝없이 돌지 않게 한 바퀴만
		if (v.empty() && pass_depth < 2) {
			++pass_depth;
			end_turn(s);
			--pass_depth;
		}
		return;
	}
	if (any_action(s))
		return;
	end_turn(s);
}

static void zone_ball(State &s);


static void after_action(State &s, int actor) {
	for (Player &q : s.players)   // 켠 태세는 체력 0 이면 풀린다 (월 상시 존은 그대로)
		if (q.tai && q.placed() && !q.aut && stam(q) <= 0)
			release(q);
	zone_ball(s);   // 공 임자가 상대 존 칸에 있으면 그 수비수와 경합 (어떻게 곁이 됐든)
	const int r0 = s.role[actor];
	sync_roles(s);
	if (r0 == R_ATK && s.role[actor] == R_DEF && s.phase == PLAY && s.turn_team == actor) {
		s.pts = 0;   // 자기 차례에 공을 뺏기면 남은 포인트는 사라지고 바로 상대 차례
		end_turn(s);
		return;
	}
	if (s.phase == PLAY && s.pts <= 0)
		end_turn(s);
	else
		refresh_if_stuck(s);
}

// ---------- 존 · 경합 ----------

// 스크린: 존 칸에 공 없는 상대가 서 있는 동안 그 칸만 존이 아니다 — 나머지 존 칸·태클은 그대로 · 그 상대가 떠나거나 공을 받으면 그 칸도 바로 다시 존
static bool screen_tile(const State &s, int team, V2 t) {
	const Player *q = player_at(s, spot(t));
	return q && q->team != team && q->uid != s.ball_owner;
}

// 태세 선수의 존 칸 = 곁 네 칸 — 공 없는 팀만 (수치 0 이어도 존). 판 밖·자기 골대 칸은 빠진다 (상대 골대 칸 = 보통 칸 — 거기서 공을 쥐거나 받는 선수도 보통 공 임자 · 대표님 12-15)
static bool own_goal(const Player &p, V2 t) { return is_goal_of(p.team, t); }
// scr = 스크린 칸 뺌 (보통). false = 받는 칸 — 공을 받는 순간 그 선수는 스크린이 아니므로 존이 살아 있다
static int zone_tiles_x(const State &s, const Player &p, V2 out[4], bool scr) {
	if (!p.tai || !p.placed() || p.team == s.ball_team())
		return 0;
	int n = 0;
	if (const Player *b = scr_by(s, p)) {   // 네 칸 모두 꺼짐 · 스크리너가 그 자리에서 공을 받는 길 끝만 다시 존
		if (!scr)
			out[n++] = b->pos;
		return n;
	}
	for (int k = 0; k < (in_goal(p) ? 8 : 4); k++) {
		const V2 t = (in_goal(p) ? goal_tile(p.team, k / 4) : p.pos) + DIRS[k % 4];
		if (in_bounds(t) && !own_goal(p, t) && !(scr && screen_tile(s, p.team, t)))
			out[n++] = t;
	}
	return n;
}
int zone_tiles(const State &s, const Player &p, V2 out[4]) { return zone_tiles_x(s, p, out, true); }

static bool in_zone(const State &s, const Player &p, V2 t, bool scr = true) {
	V2 z[4];
	const int n = zone_tiles_x(s, p, z, scr);
	for (int i = 0; i < n; i++)
		if (spot(z[i]) == spot(t))   // 골대 두 칸 = 한 자리
			return true;
	return false;
}

// 존 겹침: 한 칸에 존이 여럿이면 수비수마다 차례로 겨룬다. 순서 = 월 상시 존 먼저 → 먼저 건 태세 → 같은 때 선 것은 센 존부터 → 먼저 놓인 선수.
// 공은 처음 진 수비수가 갖는다
static bool zone_before(const State &s, const Player &a, const Player &b) {
	if (a.aut != b.aut)
		return a.aut > b.aut;
	if (a.st_ord != b.st_ord)
		return a.st_ord < b.st_ord;
	if (a.stance != b.stance)
		return a.stance > b.stance;
	return a.placed_order < b.placed_order;
}

static int zone_list(const State &s, int team, V2 t, int out[PER_TEAM], bool scr = true) {   // 칸 t 를 존으로 덮는 team 수비수 (겨루는 순서)
	int n = 0;
	for (const Player &q : s.players)
		if (q.team == team && in_zone(s, q, t, scr))
			out[n++] = q.uid;
	std::sort(out, out + n, [&](int a, int b) { return zone_before(s, s.players[a], s.players[b]); });
	return n;
}

// 경합: 동점이면 공 쪽이 이긴다 — 존(공 힘 ≥ 태세) · 태클(버티는 힘 ≥ 태클 힘이면 지킴) · 슛(남은 힘 ≥ 골대 체력 = 골)
static inline bool ball_wins(int ball, int def) { return ball >= def; }

// 존 경합: 공 든 쪽이 그 칸의 수비수 태세에 건다 (협동 수비 없음) · 진 수비수는 태세가 풀린다 (이긴 수비수는 공을 뺏는다 — 부르는 쪽)
static bool zone_contest(State &s, const Player &atk, int atk_val, int du, V2 tile, int dv) {
	const bool win = ball_wins(atk_val, dv);
	emit({ 0, atk.uid, du, tile, atk_val, dv, win ? 1 : 0, {} });
	combo_win(s, win ? atk.team : s.players[du].team, win ? atk.uid : du, win ? du : atk.uid);
	if (win)
		release(s.players[du]);
	return win;
}

// 스크린 표시: 공 가진 팀의 공 없는 선수가 이동으로 상대 태세 선수 곁에 멈추면 사건 5 (a 스크린 선수 · b 곁 태세 수비 · at 칸 · va·vb 0 · win 1) — 수비수마다 하나.
// 풀지 않고 표시만 — 그 칸 존은 서 있는 동안 저절로 빠진다 (zone_tiles)
static void arrive_screen(State &s, int uid) {
	const Player &p = s.players[uid];
	if (s.ball_owner == uid || s.ball_owner < 0 || s.ball_team() != p.team)
		return;
	for (Player &q : s.players)
		if (q.team != p.team && q.tai && q.placed() && next_to(q, p)) {
			emit({ 5, uid, q.uid, p.pos, 0, 0, 1, {} });
			if (scr_lv(s.players[uid]) == 2)
				release(q);
		}
}

// ---------- 길 ----------

struct Reach {
	int step[NT];
	V2 order[NT];
	int n = 0;
	Reach() {
		for (int i = 0; i < NT; i++)
			step[i] = -1;
	}
	bool has(V2 t) const { return in_bounds(t) && step[idx(t)] >= 0; }
};

// 넓이 우선 도달 (상하좌우). blocked 칸은 못 지난다. goal_dest = 끝 칸으로만 허용되는 골대
static void reach(V2 from, int max_steps, const bool *blocked, V2 goal_dest, Reach &out) {
	V2 frontier[NT];
	int nf = 1;
	frontier[0] = from;
	for (int step = 1; step <= max_steps; step++) {
		V2 next[NT];
		int nn = 0;
		for (int fi = 0; fi < nf; fi++)
			for (const V2 &d : DIRS) {
				V2 t = frontier[fi] + d;
				if (!in_bounds(t) || t == from || out.has(t))
					continue;
				if (t == goal_dest) {
					out.step[idx(t)] = step;
					out.order[out.n++] = t;
					continue;
				}
				if (blocked[idx(t)])
					continue;
				out.step[idx(t)] = step;
				out.order[out.n++] = t;
				next[nn++] = t;
			}
		for (int i = 0; i < nn; i++)
			frontier[i] = next[i];
		nf = nn;
		if (!nf)
			break;
	}
}

// 길의 경합 셈 (몸 통과 · 이기는 길만) — run_zones 와 같은 판정을 상태를 바꾸지 않고 센다.
// 칸마다 ① 존(공 길만 — 칸의 존 수비수마다 한 번 · 스크린이 선 칸은 존 아님 · 길 끝 받는 칸은 존) ② 적의 몸(골대 칸 빼고 — 지금 디펜스 def_now).
// 경합은 처음 힘과 상관없이 정해지므로(겨룰 상대·상대 값이 길로만 정해짐) 길마다 「이기려면 있어야 하는 처음 힘」(need)과
// 「깎인 힘 합」(spent)만 센다: 처음 힘 ≥ need 면 모두 이김 · 남은 힘 = 처음 힘 − spent.
// 동점 = 공 가진 팀 (존은 늘 공 쪽 · 공 없는 팀 선수가 공 가진 팀 몸을 지나면 더 커야 함)
struct Foe {
	const State *s;
	bool zone;   // true = 공 길(드리블·땅볼 패스·슛 — 존 경합) · false = 공 없는 이동 (몸만)
	int uid, val;   // val = 처음 힘 (use < 0 일 때 — 공중볼처럼 길이와 상관없는 힘)
	int use = -1;   // ≥ 0 = 땅 위 행동: 처음 힘 = 그 길이 실제로 지나간 칸 수로 줄인 힘 (fval)
};

// 길 하나의 처음 힘: 땅 위 행동 = 지나간 칸 수(len)로 감쇠 (옆 1칸이라도 빙 돌면 약함) · 아니면 정해진 val
static int fval(const Foe &f, int len) {
	if (f.use < 0)
		return f.val;
	return power(*f.s, f.s->players[f.uid], f.use, len);
}

struct Run {
	int need = 0, spent = 0;
	unsigned met = 0;   // 이미 겨룬 수비수 (존은 수비수마다 한 번 · 몸을 지나간 적은 풀려 존도 없다)
};

static bool body_wins(const State &s, int team, int val, int ph) { return val > ph || (val == ph && s.ball_team() == team); }

// 칸 표 (한 번 만들어 길마다 쓴다): 적의 몸 · 그 칸 존 수비수(겨루는 순서) · 선수마다 지금 디펜스
struct Tiles {
	signed char body[NT], nz[NT], zl[NT][PER_TEAM];
	signed char nzf[NT], zlf[NT][PER_TEAM];   // 받는 칸(길 끝)용 — 스크린 칸도 존
	int dn[PLAYERS];   // 지금 디펜스 (def_now) — 존·몸 같은 값
	int strict;   // 1 = 공 없는 팀이 지나감 (몸 동점 = 짐)
};

// 골대 칸 = 공·사람이 지나가는 보통 칸 · 하나뿐인 예외 = 슛의 길 (상대 골대는 슛의 끝으로만 · 대표님 확정 12-16)
static bool thru_of(const Foe &f) { return f.use >= 0 && f.use != U_SHOT; }
// 슛은 골대 선수와 골대에서 한 번만 겨룬다 — 그 선수의 존에서 막든 골대에서 막든 같은 결과 (디펜스가 슛 힘만큼 깎임 · 막은 선수만 움직임)
static bool own_goal_save(const Foe &f) { return f.use == U_SHOT; }
static void make_tiles(const State &s, const Player &me, bool zone, Tiles &T, bool thru = false, bool save = false) {
	std::memset(T.body, -1, sizeof(T.body));
	std::memset(T.nz, 0, sizeof(T.nz));
	std::memset(T.nzf, 0, sizeof(T.nzf));
	T.strict = s.ball_team() == me.team ? 0 : 1;
	int dl[PLAYERS], nd = 0;
	for (const Player &q : s.players) {
		if (q.team == me.team) {   // 겨루는 것은 적뿐
			T.dn[q.uid] = 0;
			continue;
		}
		T.dn[q.uid] = def_now(s, q);
		if (!q.placed())
			continue;
		if (q.team != me.team) {
			if (!is_goal(q.pos))
				T.body[idx(q.pos)] = (signed char)q.uid;
			else if (thru)
				for (int j = 0; j < GOAL_N; j++)
					T.body[idx(goal_tile(q.team, j))] = (signed char)q.uid;
			V2 zz[4];
			if (zone && !(save && is_goal(q.pos)) && zone_tiles_x(s, q, zz, false) > 0)
				dl[nd++] = q.uid;
		}
	}
	std::sort(dl, dl + nd, [&](int a, int b) { return zone_before(s, s.players[a], s.players[b]); });
	for (int i = 0; i < nd; i++) {
		V2 z[4];
		const int n = zone_tiles(s, s.players[dl[i]], z);
		for (int k = 0; k < n; k++)
			for (int j = 0; j < (is_goal(z[k]) ? GOAL_N : 1); j++) {   // 골대 두 칸 = 한 자리 (지나가는 길도 — 실제 경합 in_zone 과 같게)
				const int zi = idx(is_goal(z[k]) ? goal_tile(me.team, j) : z[k]);
				T.zl[zi][T.nz[zi]++] = (signed char)dl[i];
			}
		const int nf = zone_tiles_x(s, s.players[dl[i]], z, false);
		for (int k = 0; k < nf; k++)
			for (int j = 0; j < (is_goal(z[k]) ? GOAL_N : 1); j++) {   // 골대 두 칸 = 한 자리
				const int zi = idx(is_goal(z[k]) ? goal_tile(me.team, j) : z[k]);
				T.zlf[zi][T.nzf[zi]++] = (signed char)dl[i];
			}
	}
}

static void run_tile(const Tiles &T, V2 t, bool last, Run &r) {
	const int i = idx(t);
	const int nzi = last ? T.nzf[i] : T.nz[i];   // 길 끝 = 공을 받는 칸 — 그 선수 스크린은 받는 순간 끝
	if (nzi) {
		for (int k = 0; k < nzi; k++) {
			const int du = last ? T.zlf[i][k] : T.zl[i][k];
			if (r.met >> du & 1u)
				continue;
			r.met |= 1u << du;
			const int dv = T.dn[du];
			r.need = std::max(r.need, r.spent + dv);   // 동점 = 공 (ball_wins)
			r.spent += dv;
		}
	}
	const int q = T.body[i];
	if (q >= 0 && !(r.met >> q & 1u)) {   // 한 길에서 같은 수비수와는 한 번만 (존에서 이미 만났으면 몸은 그냥 지남)
		r.need = std::max(r.need, r.spent + T.dn[q] + T.strict);   // body_wins
		r.spent += T.dn[q];
		r.met |= 1u << q;
	}
}

static Run run_path(const Tiles &T, const std::vector<V2> &p) {
	Run r;
	for (size_t i = 0; i < p.size(); i++)
		run_tile(T, p[i], i + 1 == p.size(), r);
	return r;
}

// 엔진 기본 길의 순서 (망이 있으면 화면·AI 는 간 뒤의 상태로 고른다: value_path). 작을수록 좋다:
// (a) 지는 경합 (지는 길은 아예 수가 아니다 — route 가 버린다) (b) 남은 힘이 큰 길 (c) 걸음 (d) 위아래 대칭 동점 깨기
struct PathKey {
	int lose = 0, left = 0, len = 0, mid = 0;   // left = −남은 힘 (남은 힘이 큰 길)
};

// T = f 로 만든 칸 표 (여러 길을 볼 때 한 번 만들어 넘긴다 · nullptr 이면 여기서 만든다)
static PathKey path_key(const Foe *f, const std::vector<V2> &p, const Tiles *T = nullptr) {
	PathKey k;
	k.len = int(p.size());
	for (const V2 &t : p)
		k.mid += std::abs(2 * t.y - (H - 1));   // 가운데 줄에서 먼 만큼 (위아래 대칭)
	if (!f)
		return k;
	Tiles own;
	if (!T)
		make_tiles(*f->s, f->s->players[f->uid], f->zone, own, thru_of(*f), own_goal_save(*f)), T = &own;
	const Run r = run_path(*T, p);
	const int v = fval(*f, int(p.size()));
	k.lose = r.need > v;
	k.left = k.lose ? 0 : -(v - r.spent);
	return k;
}

static bool key_less(const PathKey &a, const std::vector<V2> &pa, const PathKey &b, const std::vector<V2> &pb) {
	if (a.lose != b.lose) return a.lose < b.lose;
	if (a.left != b.left) return a.left < b.left;
	if (a.len != b.len) return a.len < b.len;
	if (a.mid != b.mid) return a.mid < b.mid;
	for (size_t i = 0; i < pa.size(); i++) {   // 앞 걸음일수록 가운데 줄 가까이 → 앞 걸음의 x (둘 다 위아래 뒤집어도 같다)
		int ma = std::abs(2 * pa[i].y - (H - 1)), mb = std::abs(2 * pb[i].y - (H - 1));
		if (ma != mb) return ma < mb;
		if (pa[i].x != pb[i].x) return pa[i].x < pb[i].x;
	}
	for (size_t i = 0; i < pa.size(); i++)   // 꼭 거울상인 두 길만 여기까지 — 위쪽(y 작은 쪽) 먼저
		if (pa[i].y != pb[i].y) return pa[i].y < pb[i].y;
	return false;
}

// 같은 칸 두 번 없는 모든 길을 돈다 (범위 안 · 골대 = 슛이면 goal_dest 끝으로만, 다른 길이면 지나감 · 적의 몸은 지나갈 수 있다 — 경합은 run_tile). at(cur) → 끝에 닿은 길, cut(걸음 하한) → true 면 가지치기
template <class At, class Cut>
static void walk_paths(V2 from, V2 dest, int max_steps, V2 goal_dest, At at_dest, Cut cut, bool shot = false) {
	if (max_steps < 1 || manhattan(from, dest) > max_steps)
		return;
	std::vector<V2> cur;
	bool used[NT] = {};
	used[idx(from)] = true;
	auto go = [&](auto &&self, V2 at) -> void {
		if (at == dest && !cur.empty()) {
			at_dest(cur);
			return;
		}
		const int lb = int(cur.size()) + manhattan(at, dest);
		if (lb > max_steps || cut(lb))
			return;
		for (const V2 &d : DIRS) {
			V2 t = at + d;
			if (!in_bounds(t) || used[idx(t)] || (t == goal_dest ? t != dest : is_goal(t) && shot))
				continue;
			used[idx(t)] = true;
			cur.push_back(t);
			self(self, t);
			cur.pop_back();
			used[idx(t)] = false;
		}
	};
	go(go, from);
}

// 가운데 줄에서 먼 만큼 (PathKey.mid 한 칸 몫)
static constexpr int mid_of(int y) { return 2 * y - (H - 1) < 0 ? H - 1 - 2 * y : 2 * y - (H - 1); }
// 남은 걸음 n 으로 가로 dx 칸 떨어진 줄 y1 → y2 에 닿을 때 mid 합의 하한 (벽·되돌기 안 봄) — best_path 가지치기
constexpr int MID_N = 14;
static const struct MidLow {
	short at[MID_N + 1][W][H][H];
	MidLow() {
		for (int n = 0; n <= MID_N; n++)
			for (int dx = 0; dx < W; dx++)
				for (int y2 = 0; y2 < H; y2++)
					for (int y = 0; y < H; y++) {
						int b = n == 0 ? (dx == 0 && y == y2 ? 0 : 9999) : 9999;
						if (n > 0)
							for (int k = 0; k < 4; k++) {
								const int x = k == 0 ? std::abs(dx - 1) : k == 1 ? dx + 1 : dx, v = k == 2 ? y - 1 : k == 3 ? y + 1 : y;
								if (x < W && v >= 0 && v < H)
									b = std::min(b, at[n - 1][x][v][y2] + mid_of(v));
							}
						at[n][dx][y][y2] = short(b);
					}
	}
} g_mid_low;

// 엔진이 고르는 기본 길 (안 그린 길·AI 기본값): 이기는 길 가운데 PathKey 가 가장 작은 길 (지는 길은 버린다). f = 경합 보기 또는 null(경합 없는 행동)
static std::vector<V2> best_path(V2 from, V2 dest, int max_steps, const Foe *f, V2 goal_dest) {
	if (max_steps < 1 || manhattan(from, dest) > max_steps)
		return {};
	Tiles T;   // 칸 표는 한 번 — 길마다 같다
	if (f)
		make_tiles(*f->s, f->s->players[f->uid], f->zone, T, thru_of(*f), own_goal_save(*f));
	int fv[W + H + NT];   // 길이마다 처음 힘
	const int nfv = std::min(max_steps, NT - 1) + 1;
	for (int k = 0; k <= nfv && f; k++)
		fv[k] = fval(*f, k);
	V2 cur[NT + 1], best[NT + 1];
	int nb = 0, bleft = 0, bmid = 0;
	bool used[NT] = {};
	used[idx(from)] = true;
	const bool thru = f && thru_of(*f);
	// 앞부분 경합 셈(r)을 들고 가며 자른다: 남은 길 길이 하한 lb 로도 이미 지거나, 지금 최선보다 나을 수 없으면 그만 (모든 길을 도는 것과 고르는 길이 같다)
	auto go = [&](auto &&self, V2 at, int n, int mid, const Run &r) -> void {
		if (at == dest && n) {
			const int left = f ? -(fv[n] - r.spent) : 0;
			if (f && r.need > fv[n])
				return;
			bool less = !nb;
			if (nb) {
				if (left != bleft)
					less = left < bleft;
				else if (n != nb)
					less = n < nb;
				else if (mid != bmid)
					less = mid < bmid;
				else {   // key_less 의 끝 — 앞 걸음일수록 가운데 줄 가까이 → 앞 걸음의 x → 위쪽 먼저
					int c = 0;
					for (int i = 0; i < n && !c; i++)
						c = mid_of(cur[i].y) != mid_of(best[i].y) ? mid_of(cur[i].y) - mid_of(best[i].y) : cur[i].x - best[i].x;
					for (int i = 0; i < n && !c; i++)
						c = cur[i].y - best[i].y;
					less = c < 0;
				}
			}
			if (less)
				std::memcpy(static_cast<void *>(best), cur, sizeof(V2) * size_t(n)), nb = n, bleft = left, bmid = mid;
			return;
		}
		const int rest = manhattan(at, dest), lb = n + rest;
		if (lb > max_steps)
			return;
		if (f && r.need > fv[lb])
			return;
		if (nb) {
			const int left = f ? -(fv[lb] - r.spent) : 0;
			if (left > bleft || (left == bleft && (lb > nb || (lb == nb && rest <= MID_N && mid + g_mid_low.at[rest][std::abs(at.x - dest.x)][at.y][dest.y] > bmid))))
				return;
		}
		V2 to[4];   // 끝 칸에 가까워지는 걸음 먼저 · 그 안에선 가운데 줄 쪽 먼저 (좋은 길을 일찍 찾아 많이 자른다 — 고르는 길은 순서와 무관)
		int key[4], m = 0;
		for (const V2 &d : DIRS) {
			const V2 t = at + d;
			if (!in_bounds(t) || used[idx(t)] || (t == goal_dest ? t != dest : is_goal(t) && !thru))
				continue;
			const int k = (manhattan(t, dest) < rest ? 0 : 100) + mid_of(t.y);
			int j = m++;
			for (; j > 0 && key[j - 1] > k; j--)
				key[j] = key[j - 1], to[j] = to[j - 1];
			key[j] = k, to[j] = t;
		}
		for (int j = 0; j < m; j++) {
			const V2 t = to[j];
			Run c = r;
			if (f)
				run_tile(T, t, t == dest, c);
			used[idx(t)] = true;
			cur[n] = t;
			self(self, t, n + 1, mid + mid_of(t.y), c);
			used[idx(t)] = false;
		}
	};
	go(go, from, 0, 0, Run());
	return std::vector<V2>(best, best + nb);
}

// 그린 길이 쓸 만한가: 출발 칸에 붙어 한 칸씩, 같은 칸 두 번 ×, 범위 안, 골대 ×, 끝 = dest (골대는 끝으로만)
static bool path_ok(V2 from, const std::vector<V2> &p, V2 dest, int max_steps, V2 goal_dest, bool thru = false) {
	if (p.empty() || int(p.size()) > max_steps || p.back() != dest)
		return false;
	V2 prev = from;
	for (size_t i = 0; i < p.size(); i++) {
		V2 t = p[i];
		if (!in_bounds(t) || manhattan(prev, t) != 1 || t == from)
			return false;
		for (size_t j = 0; j < i; j++)
			if (p[j] == t)
				return false;
		if (t == goal_dest ? i + 1 != p.size() : is_goal(t) && !thru)
			return false;
		prev = t;
	}
	return true;
}

// 그린 길이 있으면 그것(쓸 수 없거나 지는 길이면 빈 길 = 실행 안 함), 없으면 엔진이 고른 길
static std::vector<V2> route(V2 from, V2 dest, int max_steps, const Foe *f, V2 goal_dest) {
	if (g_path)
		return path_ok(from, *g_path, dest, max_steps, goal_dest, f && thru_of(*f)) && !path_key(f, *g_path).lose ? *g_path : std::vector<V2>();
	return best_path(from, dest, max_steps, f, goal_dest);
}

// 슛 길 = 골대만 벽 · 다른 길 = 벽 없음 (넓이 우선 칸 순서용 — 적의 몸은 경합으로 가른다)
static struct GoalWall {
	bool b[NT] = {};
	GoalWall() {
		for (int k = 0; k < GOAL_N; k++)
			b[idx(goal_tile(HOME, k))] = b[idx(goal_tile(AWAY, k))] = true;
	}
} g_goal_wall;
static const bool *const goal_wall = g_goal_wall.b;
static const bool no_wall[NT] = {};

// 칸마다 곁 칸 (DIRS 순서 · −1 = 판 밖) · 벽 없는 넓이 우선 순서 (reach 와 같은 순서 — 먼 칸일수록 뒤라 앞에서부터 n 걸음 안만 쓴다)
static const struct Grid {
	short nb[NT][4], near[NT][NT];   // near[칸][걸음] = 그 걸음 안 칸 수
	bool goal[NT];
	V2 order[NT][NT];
	Grid() {
		for (int i = 0; i < NT; i++) {
			const V2 v{ i % W, i / W };
			goal[i] = is_goal(v);
			for (int k = 0; k < 4; k++)
				nb[i][k] = short(in_bounds(v + DIRS[k]) ? idx(v + DIRS[k]) : -1);
			Reach r;
			reach(v, W + H, no_wall, UNSET, r);
			for (int j = 0; j < r.n; j++)
				order[i][j] = r.order[j];
			for (int n = 0; n < NT; n++) {
				int c = 0;
				while (c < r.n && r.step[idx(r.order[c])] <= n)
					c++;
				near[i][n] = short(c);
			}
		}
	}
} g_grid;

// 이기는 길이 닿는 칸 (열거 — route 와 같은 판정): from 에서 rng 걸음 안 같은 칸 두 번 없는 길마다, 그 칸에서 끝날 때의 need 최솟값 → need[] (못 닿음 = NO_WAY).
// 골대 칸은 end_goal 팀 골대만 끝으로 (슛 · 키퍼 돌아가기) · cap = 가장 센 처음 힘 (need 가 넘으면 가지치기) · aim = 끝으로 볼 칸들(없으면 모든 칸 — 남은 걸음으로 못 닿으면 가지치기)
constexpr int NO_WAY = 1 << 20;
// pre = 이미 그린 앞 길 (화면 — 그 뒤로 이어지는 길만 · r0 = 앞 길의 경합 셈)
static void need_map(const Foe &f, V2 from, int rng, int cap, int end_goal, const V2 *aim, int na, int need[NT], const std::vector<V2> *pre = nullptr, const Run *r0 = nullptr) {
	const State &s = *f.s;
	const Player &me = s.players[f.uid];
	bool used[NT] = {}, want[NT] = {};
	Tiles T;
	for (int k = 0; k < na; k++)
		if (in_bounds(aim[k]))
			want[idx(aim[k])] = true;
	used[idx(from)] = true;
	int fv[W + H + 2];   // 길이마다 처음 힘 — 길마다 다시 세지 않는다
	for (int k = 0; k < W + H + 2; k++)
		fv[k] = fval(f, k);
	auto go = [&](auto &&self, V2 at, int steps, const Run &r) -> void {
		for (const V2 &d : DIRS) {
			const V2 t = at + d;
			if (!in_bounds(t) || used[idx(t)])
				continue;
			const int i = idx(t);
			const bool ge = is_goal(t) && (end_goal < 0 || !is_goal_of(end_goal, t)), goal = is_goal(t) && !thru_of(f);
			if (ge && !thru_of(f))
				continue;
			if (!ge && (!na || want[i])) {
				Run e = r;
				run_tile(T, t, true, e);
				if (f.use < 0) {
					if (e.need <= cap)
						need[i] = std::min(need[i], e.need);
				} else {   // 이 길의 힘 = 지나간 칸 수(steps+1)로 — 부르는 쪽은 직선 거리 힘과 견주므로 그 기준으로 옮겨 적는다
					const int pv = fv[steps + 1];
					if (e.need <= pv)
						need[i] = std::min(need[i], e.need - pv + fv[manhattan(from, t)]);
				}
			}
			if (goal || steps + 1 >= rng)
				continue;
			if (na) {
				int lb = NO_WAY;
				for (int k = 0; k < na; k++)
					lb = std::min(lb, manhattan(t, aim[k]));
				if (steps + 1 + lb > rng)
					continue;
			}
			Run c = r;
			run_tile(T, t, false, c);
			if (c.need > (f.use < 0 ? cap : fv[steps + 1]))   // 더 가면 힘은 줄기만 한다
				continue;
			used[i] = true;
			self(self, t, steps + 1, c);
			used[i] = false;
		}
	};
	for (int i = 0; i < NT; i++)
		need[i] = NO_WAY;
	if (rng < 1)
		return;
	if (pre && !pre->empty()) {
		make_tiles(s, me, f.zone, T, thru_of(f), own_goal_save(f));
		for (const V2 &x : *pre)
			used[idx(x)] = true;
		go(go, pre->back(), int(pre->size()), *r0);
		return;
	}
	bool foe = false;   // 경합이 날 수 있나 — 적의 몸(지나는 칸)·존(곁)이 범위 안에 없으면 넓이 우선으로 충분
	for (const Player &q : s.players)   // 골대 칸 선수 = 두 칸 (한 칸만 재면 먼 골대 칸의 존을 놓쳐 못 두는 수가 목록에 남는다 · 12-16: 한 판이 같은 수 8000번)
		foe = foe || (q.placed() && q.team != me.team && (in_goal(q) ? goal_dist(q.team, from) : manhattan(from, q.pos)) <= rng + (f.zone ? 1 : 0));
	if (foe) {
		make_tiles(s, me, f.zone, T, thru_of(f), own_goal_save(f));
		// 걸음 층마다 넓이 우선: 같은 칸 · 같은 겨룬 상대(met)면 덜 깎인 것만 남긴다 — 빙 돌아 같은 칸에 온 길은 짧은 길보다 나을 수 없다 (모든 안 겹치는 길 훑기와 결과 같음)
		struct Q { int at; Run r; };
		static thread_local std::vector<Q> cur, nxt;
		static thread_local std::vector<Run> seen[NT];
		static thread_local std::vector<int> hit;
		for (int i : hit)
			seen[i].clear();
		hit.clear();
		cur.clear();
		const int from_i = idx(from);
		const bool thru = thru_of(f);
		signed char kind[NT];   // −1 아직 · 1 지나감 · 2 끝으로 셈 · 4 경합 있는 칸
		std::memset(kind, -1, sizeof(kind));
		int alb[NT];   // 끝 칸까지 남은 걸음 하한
		const auto look = [&](int i) {
			const V2 t{ i % W, i / W };
			const bool g = g_grid.goal[i], ge = g && (end_goal < 0 || !is_goal_of(end_goal, t));
			int k = 0;
			if (!(ge && !thru))
				k = (g && !thru ? 0 : 1) | (!ge && (!na || want[i]) ? 2 : 0) | (T.nz[i] || T.nzf[i] || T.body[i] >= 0 ? 4 : 0);
			if (na) {
				alb[i] = NO_WAY;
				for (int j = 0; j < na; j++)
					alb[i] = std::min(alb[i], manhattan(t, aim[j]));
			}
			return kind[i] = (signed char)k;
		};
		cur.push_back({ from_i, Run() });
		for (int steps = 0; steps < rng && !cur.empty(); steps++) {
			nxt.clear();
			const int pv = f.use < 0 ? cap : fv[steps + 1];
			for (const Q &c0 : cur)
				for (const int i : g_grid.nb[c0.at]) {
					if (i < 0 || i == from_i)
						continue;
					const int k = kind[i] >= 0 ? kind[i] : look(i);
					if (k & 2) {
						int nd = c0.r.need;
						if (k & 4) {
							Run e = c0.r;
							run_tile(T, V2{ i % W, i / W }, true, e);
							nd = e.need;
						}
						if (nd <= pv)
							need[i] = std::min(need[i], f.use < 0 ? nd : nd - pv + fv[manhattan(from, V2{ i % W, i / W })]);
					}
					if (!(k & 1) || steps + 1 >= rng || (na && steps + 1 + alb[i] > rng))
						continue;
					Run c = c0.r;
					if (k & 4)
						run_tile(T, V2{ i % W, i / W }, false, c);
					if (c.need > pv)
						continue;
					bool dom = false;
					for (const Run &o : seen[i])
						if (o.met == c.met && o.spent <= c.spent && o.need <= c.need) {
							dom = true;
							break;
						}
					if (dom)
						continue;
					if (seen[i].empty())
						hit.push_back(i);
					seen[i].push_back(c);
					nxt.push_back({ i, c });
				}
			std::swap(cur, nxt);
		}
		return;
	}
	Reach r;
	reach(from, rng, thru_of(f) ? no_wall : goal_wall, UNSET, r);
	if (thru_of(f))
		for (int t = 0; t < 2; t++)
			for (int k = 0; k < GOAL_N; k++)
				for (int j = 0; j < r.n; j++)
					if (r.order[j] == goal_tile(t, k))
						r.order[j--] = r.order[--r.n];
	for (int k = 0; k < r.n; k++)
		if (!na || want[idx(r.order[k])])
			need[idx(r.order[k])] = 0;
	for (int k = 0; k < GOAL_N && end_goal >= 0; k++) {
		const V2 g = goal_tile(end_goal, k);
		bool hit = manhattan(from, g) == 1;
		for (const V2 &d : DIRS)
			hit = hit || (r.has(g + d) && r.step[idx(g + d)] < rng);
		if (hit)
			need[idx(g)] = 0;
	}
}

// 설 수 있는 칸 (판 위 빈 칸 · 골대 칸 × — 골대로 들어가기는 goal_ok)
static bool stand_ok(const State &s, V2 t) { return in_bounds(t) && !player_at(s, t) && !is_goal(t); }

// 골대로 들어감: 자기 골대만 · 비었을 때 (두 칸 = 한 자리) · 이미 골대 안이면 ×
static bool goal_ok(const State &s, const Player &p, V2 t) { return is_goal_of(p.team, t) && !in_goal(p) && spot_free(s, t); }

static bool move_dest_ok(const State &s, const Player &p, V2 t) { return stand_ok(s, t) || goal_ok(s, p, t); }

// 길이 떠나는 칸: 골대 안 선수는 골대 두 칸 어느 쪽에서든 (두 칸을 한 칸처럼 — 위아래 똑같이 나간다)
static int origins(const Player &p, V2 o[2]) {
	if (!in_goal(p))
		return o[0] = p.pos, 1;
	o[0] = goal_tile(p.team, 0), o[1] = goal_tile(p.team, 1);
	return 2;
}

// 출발 칸에서 t 까지 거리 — 골대 안 선수 = 골대 두 칸이 한 자리 (가까운 칸에서)
static int from_dist(const Player &p, V2 t) {
	V2 o[2];
	const int n = origins(p, o);
	int d = manhattan(o[0], t);
	for (int i = 1; i < n; i++)
		d = std::min(d, manhattan(o[i], t));
	return d;
}

// 자기 골대 칸 t 로 가는 길의 끝 칸들 — 골대 두 칸 = 한 자리 (그 밖 = 그 칸 하나)
static int ends_of(const Player &p, V2 t, V2 e[GOAL_N]) {
	if (!is_goal_of(p.team, t))
		return e[0] = t, 1;
	for (int k = 0; k < GOAL_N; k++)
		e[k] = goal_tile(p.team, k);
	return GOAL_N;
}
// 패스 거리 = 가까운 출발 칸 → 가까운 끝 칸 · at = 그 끝 칸
static int pass_dist(const Player &p, V2 t, V2 *at = nullptr) {
	V2 e[GOAL_N];
	const int n = ends_of(p, t, e);
	int d = from_dist(p, e[0]), b = 0;
	for (int k = 1; k < n; k++)
		if (from_dist(p, e[k]) < d)
			d = from_dist(p, e[k]), b = k;
	if (at)
		*at = e[b];
	return d;
}

// 타이탄 밀기 (능력 — 태세와 따로): 도착 칸 at 상하좌우의 적을 1칸 바깥으로.
// 공을 쥐거나 태세 중인 타이탄은 안 밂 · 겨루기 없이 무조건 · 밀 칸이 막히면(판 밖·사람·골대) 그 적만 그대로.
// 태세 수치는 안 건드린다. 사건 6 = 밀기 (a = 타이탄 · b = 밀린 선수 · va·vb 0 · win 늘 1)
static void titan_push(State &s, const Player &p, V2 at) {
	if (p.position != TITAN || !p.placed() || s.ball_owner == p.uid || p.tai)
		return;
	for (const V2 &d : DIRS) {
		const Player *q = player_at(s, at + d);
		if (!q || q->team == p.team)
			continue;
		const V2 to = q->pos + d;
		if (!stand_ok(s, to))
			continue;
		Player &qm = s.players[q->uid];
		emit({ 6, p.uid, qm.uid, qm.pos, 0, 0, 1, {} });
		qm.pos = to;
		emit({ 1, qm.uid, -1, qm.pos, 0, 0, 0, {} });
	}
}

// 길의 경합 (run_tile 과 같은 판정): 칸마다 ① 존(공 길만 · 그 칸 존 수비수와 차례로(zone_list) · 수비수마다 한 번)
// ② 적의 몸 = 남은 힘 : 그 적 지금 디펜스 (동점 = 공 가진 팀) — 이기면 그만큼 깎이고 지나간다 · 진 쪽(지나가게 둔 적)은 태세가 풀린다.
// 이긴 만큼 힘이 남아 다음과 겨룬다(val). 지는 길은 수가 아니므로(route) 지는 일은 상대 차례 경합뿐이지만, 지면 그 적이 공을 갖고(이긴 차이로 버팀) 끝 — 뺏긴 칸을 돌려준다 (끝까지 가면 UNSET).
// 사건 7 = 몸 통과 (a 지나간 선수 · b 몸 · at 칸 · va 내 힘 · vb 그 적 지금 디펜스 · win)
static V2 run_zones(State &s, int uid, int &val, const std::vector<V2> &path, bool zone = true) {
	bool met[PLAYERS] = {};
	const int team = s.players[uid].team, opp = opponent(team);
	const int gsave = zone && is_goal_of(opp, path.back()) ? s.goalie(opp) : -1;   // 슛 = 골대 선수와는 골대에서만
	for (size_t k = 0; k < path.size(); k++) {
		const V2 t = path[k];
		int dl[PER_TEAM];
		const int nd = zone ? zone_list(s, opp, t, dl, k + 1 != path.size()) : 0;   // 길 끝(받는 칸) = 스크린 칸도 존
		for (int i = 0; i < nd; i++) {
			const int du = dl[i];
			if (met[du] || du == gsave)
				continue;
			met[du] = true;   // 이 칸에서 만난 수비수 — 이 길에서 다시 안 겨룸 (run_tile 과 같음)
			if (!s.players[du].tai)
				continue;
			const int dv = def_now(s, s.players[du]);
			if (!zone_contest(s, s.players[uid], val, du, t, dv)) {
				take_ball(s, du, true, dv - val);   // 수비수가 제 칸에서 공을 갖는다 (남은 힘 = 존 수치 − 공 힘)
				return t;
			}
			val -= dv;
		}
		const bool shot = is_goal_of(opp, path.back());
		const Player *q = is_goal(t) && shot ? nullptr : player_at(s, spot(t));
		if (q && q->team != team && !met[q->uid]) {   // 한 길에서 같은 수비수와는 한 번만
			const int qu = q->uid, ph = def_now(s, *q);
			met[qu] = true;
			const bool win = body_wins(s, team, val, ph);
			emit({ 7, uid, qu, t, val, ph, win ? 1 : 0, {} });
			combo_win(s, win ? team : q->team, win ? uid : qu, win ? qu : uid);
			if (!win) {
				if (zone) {
					take_ball(s, qu, true, ph - val);   // 남은 힘 = 디펜스 − 공 힘
				}
				return t;
			}
			val -= ph;
			release(s.players[qu]);
		}
	}
	return UNSET;
}

// ---------- 태클 (태세 선수가 상대 공 임자 곁에 서면 — 태세 걸고 다가감 · 곁에서 태세) ----------
// 태클 힘 = 그 선수의 태세 남은 수치. 힘 > 버티는 힘이면 뺏음(이긴 차이로 버팀) · 아니면 태클한 선수만 풀리고 공 임자는 차이만 남음
static void tackle_do(State &s, int tuid, int tv) {
	const Player &h = s.players[s.ball_owner];
	const int hv = hold_now(s);
	const bool win = !ball_wins(hv, tv) || spent_out(h);
	emit({ 0, tuid, h.uid, h.pos, tv, hv, win ? 1 : 0, {} });
	combo_win(s, win ? s.players[tuid].team : h.team, win ? tuid : h.uid, win ? h.uid : tuid);
	if (win) {
		take_ball(s, tuid, true, tv - hv);   // 남은 힘 = 태클 힘 − 버티는 힘
	} else {
		s.hold = std::max(0, s.hold - tv);
		release(s.players[tuid]);
	}
}

static bool tackle_if_adjacent(State &s, int uid) {   // 곁에 상대 공 임자가 있으면 태클 (켠 태세 · 월 상시 존 같음 — 12-12)
	Player &p = s.players[uid];
	if (!p.tai || s.ball_owner < 0 || s.players[s.ball_owner].team == p.team || !next_to(p, s.players[s.ball_owner]) || scr_by(s, p))
		return false;
	tackle_do(s, uid, p.stance);   // 상시 존도 태클 (12-12 「상시 존도 태클할 수 있어야지 당연히」)
	return true;
}

// ---------- 액션 ----------

// 골대 칸 선수가 슛을 막아 공을 쥔 팀: 그 선수가 공을 손에서 뗄 때까지(킥·드리블) 그 선수만
static bool keeper_locked(const State &s, const Player &p) { return s.keeper == p.team && s.ball_owner >= 0; }

// 한 선수가 여러 번 행동해도 된다 · 체력이 모자라면 행동 불가
static bool can_act(const State &s, const Player &p) {
	return s.phase == PLAY && p.placed() && p.team == s.turn_team && s.pts >= std::max(1, act_cost(s, p)) && !cant_act(p) && !(keeper_locked(s, p) && p.uid != s.ball_owner);
}

static bool may_carry(const State &s, const Player &p) {   // 공 임자 · 킥오프 차례면 킥오프 팀 누구나 (골대 안 선수도)
	return s.ball_owner == p.uid || (kickoff_turn(s) && p.team == s.turn_team);
}

// 행동 값 = 포인트 1 · 체력 1 (부스터 곁 −1 — 출발 칸에서 잰다) · 엔진 공짜 행동 = 포인트 0 · 체력 ENGINE_COST (engine_free).
// 드리블·패스·슛은 태세가 풀린다 (keep = 이동·태세)
int card_slot(int t) { return t == A_MOVE || t == A_DRIBBLE ? 1 : 0; }
bool card_has(const State &s, int team, int slot, int v) { return (s.hand[team] >> (slot * 3 + v - 1)) & 1; }
int card_count(const State &s, int team) { return __builtin_popcount(unsigned(s.hand[team])); }
static void card_take(State &s, int team, int slot, int v) {   // 한 장 내기 · 0장 = 바로 6장 (차례 중간이라도 — 남은 포인트는 그대로)
	s.hand[team] = (unsigned char)(s.hand[team] & ~(1u << (slot * 3 + v - 1)));
	if (!s.hand[team])
		s.hand[team] = 0x3F;
}
static void pay_point(State &s, int uid, bool keep = false) {
	Player &p = s.players[uid];
	g_multi = p.position == MULTI && p.fat <= 0 ? uid : -1;   // 멀티 판정 = 체력 쓰기 전
	if (s.keeper == p.team)
		s.keeper = -1;   // 공을 쥔 골대 칸 선수(그 팀에서 혼자 행동할 수 있음)가 행동 = 공을 손에서 뗌 (킥·드리블)
	const int xs = g_strong == uid ? STRONG_STAM : 0;   // 강하게 = 체력 +1
	const int cv = g_card;
	g_card = 0;
	if (cv > 0)   // 카드 모드: 카드 한 장 · 포인트 = 숫자 (엔진 공짜 = 포인트 0 [임시])
		card_take(s, p.team, g_cslot, cv);
	if (engine_free(s, p))
		tire(s, uid, ENGINE_COST + xs), p.acted += 1;   // 엔진 공짜 행동 = 한 번으로 셈
	else
		s.pts -= cv > 0 ? cv : act_cost(s, p), tire(s, uid, 1 + xs), p.acted += 1;
	if (!keep)
		release(p);
}

// 골대 안 선수 = 두 출발 칸 어느 쪽에서든 route → 짧은 길 (같으면 앞 칸)
static std::vector<V2> route_from(const Player &p, V2 dest, int rng, const Foe &f, V2 goal_dest) {
	V2 o[2];
	const int no = origins(p, o);
	std::vector<V2> path;
	for (int i = 0; i < no; i++) {
		std::vector<V2> c = route(o[i], dest, rng, &f, goal_dest);
		if (!c.empty() && (path.empty() || c.size() < path.size()))
			path = c;
	}
	return path;
}

static bool do_move(State &s, int uid, V2 dest) {
	const Player &p = s.players[uid];
	if (!can_act(s, p) || kickoff_turn(s) || s.ball_owner == uid || !move_dest_ok(s, p, dest))
		return false;
	const int rng = act_range(s, p, C_MOVE);
	const bool home = is_goal_of(p.team, dest);   // 골대로 들어감 — 두 칸 어느 쪽에 닿아도 된다 (골대 안 선수는 못 들어가니 출발 칸은 하나)
	const Foe f{ &s, false, uid, 0, U_MOVE };   // 몸 통과 힘 = 무브 + 1 − 지나간 칸 수
	std::vector<V2> path;
	for (int j = 0; j < (home ? GOAL_N : 1); j++) {
		const V2 to = home ? goal_tile(p.team, j) : dest;
		std::vector<V2> c = route_from(p, to, rng, f, home ? to : UNSET);
		if (!c.empty() && (path.empty() || c.size() < path.size()))
			path = c;
	}
	if (path.empty())
		return false;
	int pow = fval(f, int(path.size()));
	if (home)
		dest = goal_tile(p.team, 0);   // 골대 안 = 대표 칸
	const int team = p.team;
	const V2 start = p.pos;
	emit({ 4, uid, -1, dest, pow, 0, 0, path });
	// 태세 중인 선수가 움직여도 태세는 그대로 — 몸 통과(디펜스) · 능력(타이탄 밀기) 먼저, 그 뒤 도착해서 상대 공 임자 곁이면 태클 · 공 가진 팀 선수가 상대 태세 곁이면 스크린 표시
	pay_point(s, uid, true);
	run_zones(s, uid, pow, path, false);   // 공 없는 이동 = 존 무시 · 적의 몸만
	s.players[uid].pos = dest;
	titan_push(s, s.players[uid], dest);   // 태세 중·공 쥔 타이탄은 안 밂
	if (s.players[uid].tai)
		tackle_if_adjacent(s, uid);   // 태세는 공 없는 팀만 — 공 임자 곁이면 태클
	arrive_screen(s, uid);
	if (path.size() >= 3 && (dest.x - start.x) * forward_dir(team) > 0)
		rep_add(s, uid, SPRINTER);
	after_action(s, team);
	return true;
}

static bool do_dribble(State &s, int uid, V2 dest) {
	const Player &p = s.players[uid];
	if (!can_act(s, p) || !may_carry(s, p) || !stand_ok(s, dest))
		return false;   // 골대 안 선수는 드리블해 나와도 된다 (드리블로 골대에 들어가지는 않는다)
	const Foe f{ &s, true, uid, 0, U_DRIBBLE };   // 드리블 힘 = 무브 + 1 − 지나간 칸 수
	const std::vector<V2> path = route_from(p, dest, act_range(s, p, C_MOVE), f, UNSET);
	if (path.empty())
		return false;
	int pow = fval(f, int(path.size()));
	const int team = p.team;
	const V2 from = p.pos;
	emit({ 4, uid, -1, dest, pow, 0, 0, path });
	if (s.ball_owner == -1)
		set_owner(s, uid);   // 킥오프 — 이 선수가 공을 갖고 시작한다
	pay_point(s, uid);
	const V2 cut = run_zones(s, uid, pow, path);
	const V2 end = cut == UNSET ? path.back() : cut;
	s.players[uid].pos = end;
	titan_push(s, s.players[uid], end);   // 드리블 끝 — 공을 쥔 타이탄은 안 밂 (뺏겼으면 도착 칸 곁만)
	if (s.ball_owner == uid) {
		s.hold = pow + tower_hold(s.players[uid]);   // 드리블 뒤 버티는 힘 = 그 드리블의 남은 힘 (타워 +1)
		if ((end.x - from.x) * forward_dir(team) > 0)
			rep_add(s, uid, TRICKSTER);
	}
	after_action(s, team);
	return true;
}

// 패스 받을 칸 = 동료(나 아님) 칸뿐 — 오프사이드·빈 칸 패스 없음 · 골대 칸 동료도 보통 동료 (두 칸 어느 쪽이든 · 대표님 12-15)
static bool pass_dest_ok(const State &s, const Player &p, V2 t) {
	const Player *r = player_at(s, spot(t));
	return r && r->team == p.team && r->uid != p.uid
			&& r->uid != s.pass_from;   // 바로 주고받기 × — 나에게 준 선수에게 둘 다 제자리면 되돌려 주지 못함 (pass_from 은 공 임자 것 · 12-12)
}

// 골대(gteam 팀 골대 두 칸)로 차는 길 — 슛만: 범위 안 두 칸 가운데 안 지고 · 남은 힘이 큰 쪽 (path_key). 못 차면 빈 길.
// 5칸부터 공중볼 = 길 경합 없음 (골대 칸에는 존·몸이 없다)
static std::vector<V2> goal_route(const State &s, const Player &p, int gteam, V2 &goal, int &pow) {
	const int rng = act_range(s, p, C_KICK);
	std::vector<V2> best;
	PathKey bk;
	for (int k = 0; k < GOAL_N; k++) {
		const V2 g = goal_tile(gteam, k);
		if (g_path && !g_path->empty() && g_path->back() != g)
			continue;   // 그린 길(화면·outcome_paths) = 그 끝 골대 칸만
		const int d = manhattan(p.pos, g);
		const bool air = d >= LONG_PASS_MIN;   // 공중 슛 = 직선 거리 힘 · 땅볼 슛 = 지나간 칸 수 힘
		const Foe f{ &s, true, p.uid, act_power(s, p, U_SHOT, d), air ? -1 : U_SHOT };
		std::vector<V2> path = air ? (d <= rng ? std::vector<V2>{ g } : std::vector<V2>()) : route(p.pos, g, rng, &f, g);
		if (path.empty())
			continue;
		const int pw = air ? f.val : fval(f, int(path.size()));
		const PathKey key = path_key(&f, path);
		if (best.empty() || key.lose < bk.lose || (key.lose == bk.lose && (key.left < bk.left || (key.left == bk.left && path.size() < best.size()))))
			best = path, bk = key, goal = g, pow = pw;
	}
	return best;
}

// 패스의 공 길: 5칸 이상 = 공중볼(떨어지는 칸만 경합 · 힘 = 직선 거리), 아니면 땅볼 길(힘 = 지나간 칸 수). 못 차면 빈 길 · pow = 그 길의 처음 힘
static std::vector<V2> kick_path(const State &s, const Player &p, V2 dest, int &pow) {
	const int rng = act_range(s, p, C_KICK);
	V2 at;
	const int dist = pass_dist(p, dest, &at);   // 골대 = 가까운 골대 칸에서 · 가까운 골대 칸으로
	if (dist > rng)
		return {};
	if (dist >= LONG_PASS_MIN) {   // 공중볼 = 떨어지는 칸 존만 — 지면 수가 아니다 (이기는 길만)
		const Foe f{ &s, true, p.uid, act_power(s, p, U_PASS, dist) };
		pow = f.val;
		return path_key(&f, { at }).lose ? std::vector<V2>() : std::vector<V2>{ at };
	}
	const Foe f{ &s, true, p.uid, 0, U_PASS };
	V2 e[GOAL_N];
	const int ne = ends_of(p, dest, e);
	std::vector<V2> path;
	for (int k = 0; k < ne; k++) {
		std::vector<V2> c = route_from(p, e[k], rng, f, ne > 1 ? e[k] : UNSET);
		if (!c.empty() && (path.empty() || key_less(path_key(&f, c), c, path_key(&f, path), path)))
			path = c;
	}
	pow = path.empty() ? 0 : fval(f, int(path.size()));
	return path;
}

static bool do_pass(State &s, int uid, V2 dest) {
	const Player &p = s.players[uid];
	if (!can_act(s, p) || !may_carry(s, p) || !pass_dest_ok(s, p, dest))
		return false;
	dest = spot(dest);   // 골대 = 대표 칸
	const bool aerial = pass_dist(p, dest) >= LONG_PASS_MIN;
	int pow = 0;
	std::vector<V2> path = kick_path(s, p, dest, pow);   // 힘 = 땅볼은 지나간 칸 수 · 공중볼은 직선 거리
	if (path.empty())
		return false;
	const int team = p.team;
	const int ru = player_at(s, dest)->uid;
	emit({ 4, uid, -1, dest, pow, aerial ? 1 : 0, 0, path });
	if (s.ball_owner == -1)
		set_owner(s, uid);
	pay_point(s, uid);
	if (run_zones(s, uid, pow, path) == UNSET) {   // 안 끊김 — pow = 남은 힘
		set_owner(s, ru);
		get_hold(s, ru, pow);   // 받은 선수 힘 = 그 패스의 남은 힘 (타워 +1 은 get_hold)
		s.pass_from = uid;      // 받은 선수 → 준 선수 되돌림 패스 × (둘 중 하나가 칸을 옮길 때까지 — apply_action)
	}
	after_action(s, team);
	return true;
}

// 슛을 막는 골대 체력 판정값 = 지금 골대 칸 선수의 디펜스(헌터·멀티 보탬 포함 · 깎인 양 dmg 뺌 — 태세·몸과 같은 셈) · 비면 0
int goal_hp(const State &s, int team) {
	const int g = s.goalie(team);
	return g < 0 ? 0 : zone_stat(s, s.players[g]);
}

static bool do_shot(State &s, int uid) {
	const Player &p = s.players[uid];
	if (!can_act(s, p) || !may_carry(s, p))
		return false;   // 골대 안 선수도 범위 안이면 슛 · 킥오프 차례 첫 수로도 슛
	V2 goal = opponent_goal(p.team);
	int pow = 0;
	std::vector<V2> path = goal_route(s, p, opponent(p.team), goal, pow);
	if (path.empty())
		return false;
	const int team = p.team;
	emit({ 4, uid, -1, goal, pow, 2, 0, path });
	if (s.ball_owner == -1)
		set_owner(s, uid);   // 킥오프 — 이 선수가 공을 갖고 시작한다
	pay_point(s, uid);
	if (run_zones(s, uid, pow, path) != UNSET) {   // 슛 길에서 끊김
		after_action(s, team);
		return true;
	}
	// 슛 길의 경합을 뚫고 골대에 닿았다 — 남은 힘 ≥ 골대 체력이면 골 (골대가 비면 체력 0 = 늘 골) · 아니면 슛 힘만큼 그 선수 디펜스를 깎고 막힘
	const int keeper = opponent(team);
	const int gu = s.goalie(keeper);
	const int ghp = goal_hp(s, keeper);   // 멀티 골대 칸 선수 가득 = 판정 +1
	const bool scored = ball_wins(pow, ghp) || (gu >= 0 && (g_met >> gu & 1u));   // 이 슛이 이미 존에서 이긴 키퍼와는 다시 안 겨룸
	if (!scored) {   // 막힘 = 골대 칸 선수가 공을 쥔다 → 손에서 뗄 때까지 그 팀은 그 선수만 (킥·드리블)
		s.players[gu].dmg += std::max(0, pow - multi_bonus(s.players[gu]));   // 남은 체력 = 판정 체력 − 슛 힘 (멀티 보탬도 막는 데 쓰임 · 원래 체력보다 늘지는 않음)
		take_ball(s, gu, false);
		s.keeper = keeper;
		emit({ 9, keeper, gu, goal, goal_hp(s, keeper), pow, 0, {} });
		combo_win(s, keeper, gu, uid);   // 골대 경합 — 막은 쪽 승   // 사건 9 = 골대 칸 선수가 막음 (a = 그 팀 · b = 막은 선수 uid · at = 골대 칸 · va = 막은 뒤 남은 골대 체력 · vb = 슛 남은 힘)
		after_action(s, team);   // 공을 잃었다 — 남은 포인트는 사라지고 상대 차례
		return true;
	}
	s.goals[team] += 1;
	emit({ 2, team, pow, goal, pow, 0, 1, {} });
	combo_win(s, team, uid, gu);   // 골대 경합 — 넣은 쪽 승 · 실점 팀 0 (빈 골대 = 팀만)
	s.turn_count += 1;   // 넣은 팀의 차례는 여기서 끝
	if (!clock(s))
		restart_half(s, team);
	return true;
}

// 태세 = 공 없는 팀만 제자리 · 포인트 1 · 체력 1 (존·태클 · 골대 칸에서도 같음). 킥오프 차례 = 못 함 · 곁에 공 없는 상대가 있어도 켬 (그 칸만 존 빠짐 — 스크린)
static bool can_stance(const State &s, const Player &p) {
	return can_act(s, p) && s.ball_team() != p.team && !kickoff_turn(s);
}

// 켠 태세 끄기 = 같은 입력 한 번 더 · 포인트·체력 안 씀 (월 상시 존은 끌 수 없음)
static bool can_unstance(const State &s, const Player &p) {
	return s.phase == PLAY && p.placed() && p.team == s.turn_team && s.pts >= 1 && p.tai && !p.aut;
}

static bool do_stance(State &s, int uid, V2 dest) {
	Player &p = s.players[uid];
	if (dest != p.pos)
		return false;
	if (can_unstance(s, p)) {
		release(p);
		after_action(s, p.team);
		return true;
	}
	if (!can_stance(s, p))
		return false;
	pay_point(s, uid, true);
	p.tai = 1, p.aut = 0;
	p.st_ord = ++s.st_seq;
	p.stance = zone_stat(s, p);   // 존 = 디펜스 · 곁에 상대 공 임자 = 바로 태클
	tackle_if_adjacent(s, uid);
	after_action(s, p.team);
	return true;
}

// 존과 공이 겹치면 무조건 경합: 수가 끝났을 때 공 임자가 상대 존 칸에 있으면(받은 칸·뺏은 칸·밀린 칸·드리블해 멈춘 칸 — 어떻게 곁이 됐든) 그 칸 수비수와 경합.
// 공 쪽 힘 = 버티는 힘 · 동점 = 공. 이 수에서 이미 겨룬 선수는 다시 안 겨룸. 이기면 버티는 힘이 그만큼 깎이고 수비수 태세가 풀림 · 지면 수비수가 공을 갖는다(이긴 차이)
static void zone_ball(State &s) {
	while (s.phase == PLAY && s.ball_owner >= 0) {
		const Player &h = s.players[s.ball_owner];
		int dl[PER_TEAM], du = -1;
		const int nd = zone_list(s, opponent(h.team), h.pos, dl);
		for (int i = 0; i < nd && du == -1; i++)
			if (!(g_met >> dl[i] & 1u))
				du = dl[i];
		if (du == -1)
			return;
		const int dv = s.players[du].stance;
		const int av = hold_now(s);
		if (!zone_contest(s, h, av, du, h.pos, dv) || spent_out(h)) {
			take_ball(s, du, true, dv - av);   // 남은 힘 = 존 수치 − 버티는 힘
			continue;   // 뺏은 선수가 다시 상대 존 칸이면 또 겨룸
		}
		s.hold -= dv;
	}
}

static bool apply_one(State &s, const Action &a) {
	const bool u = a.uid >= 0 && a.uid < PLAYERS;
	switch (a.t) {
		case A_PLACE: return do_place(s, a.uid, a.dest);
		case A_MOVE: return u && do_move(s, a.uid, a.dest);
		case A_DRIBBLE: return u && do_dribble(s, a.uid, a.dest);
		case A_PASS: return u && do_pass(s, a.uid, a.dest);
		case A_SHOT: return u && do_shot(s, a.uid);
		case A_STANCE: return u && do_stance(s, a.uid, a.dest);
	}
	return false;   // 차례 끝 수는 없다 — 둘 수가 없을 때만 저절로 끝
}

static bool apply_core(State &s, const Action &a);
static bool apply_plain(State &s, const Action &a);
bool strong_kind(int t) { return t >= A_MOVE && t <= A_SHOT; }
// 콤보 (12-23 · spec 5.11) — 늘 팀·선수 둘 다 센다, 강하게 잠금이 보는 단위만 combo_unit
static inline unsigned char combo_up(unsigned char c) { return (unsigned char)std::min(COMBO_MAX, c + 1); }
int combo_of(const State &s, int uid) {
	if (uid < 0 || uid >= PLAYERS)
		return 0;
	return s.combo_unit ? s.combo_p[uid] : s.combo_t[s.players[uid].team];
}
void combo_win(State &s, int win_team, int win_uid, int lose_uid) {
	if (win_team < 0 || win_team > 1)
		return;
	s.combo_t[win_team] = combo_up(s.combo_t[win_team]);
	s.combo_t[opponent(win_team)] = 0;
	if (win_uid >= 0)
		s.combo_p[win_uid] = combo_up(s.combo_p[win_uid]);
	if (lose_uid >= 0)
		s.combo_p[lose_uid] = 0;
}
void combo_reset(State &s, int uid) {
	if (uid < 0 || uid >= PLAYERS)
		return;
	s.combo_p[uid] = 0;
	s.combo_t[s.players[uid].team] = 0;
}
void combo_mission(State &s, int uid, bool ok) {
	if (uid >= 0 && uid < PLAYERS)
		s.combo_p[uid] = ok ? combo_up(s.combo_p[uid]) : 0;
}
// 강하게: 이동·드리블·패스·슛 · 체력 = 보통 값(1 · 부스터 곁 −1) + STRONG_STAM 이상 (12-15 대표님) — 엔진도 같음 (공짜 값이 모자라면 보통 값)
bool strong_ok(const State &s, const Action &a) {
	if (!a.strong)
		return true;
	if (s.phase != PLAY || !strong_kind(a.t) || a.uid < 0 || a.uid >= PLAYERS)
		return false;
	const Player &p = s.players[a.uid];
	return combo_of(s, a.uid) >= COMBO_STRONG && stam(p) >= std::max(1, stam_cost(s, p, 1 + STRONG_STAM));
}
struct CardGuard {
	int sv[5];
	CardGuard(int u, int m, int cc, int card, int slot) : sv{ g_cu, g_cm, g_cc, g_card, g_cslot } { g_cu = u, g_cm = m, g_cc = cc, g_card = card, g_cslot = slot; }
	~CardGuard() { g_cu = sv[0], g_cm = sv[1], g_cc = sv[2], g_card = sv[3], g_cslot = sv[4]; }
};
// 카드 모드 (12-22 대표님 카드 안): 수마다 손패 카드 한 장 — 포인트 = 숫자 · 1 = 세기·범위 −1 · 2 = 그대로 · 3 = +1 (태세 = 힘만) · 태세 끄기는 카드 없음
// 버리기 = 쓸 카드가 없을 때만 — 포인트가 숫자만큼 줄고(0 아래 없음) 0 이면 차례 끝 · 0장 = 바로 6장
static bool apply_card(State &s, const Action &a) {
	if (a.t == A_DISCARD) {
		if (a.uid < 0 || a.uid > 1 || a.card < 1 || a.card > 3 || !card_has(s, s.turn_team, a.uid, a.card) || s.pts < 1)
			return false;
		std::vector<Action> v;
		enumerate_actions(s, v);
		if (v.empty() || v[0].t != A_DISCARD)
			return false;   // 쓸 카드가 있으면 못 버림
		card_take(s, s.turn_team, a.uid, a.card);
		s.pts = std::max(0, s.pts - a.card);
		if (s.pts <= 0)
			end_turn(s);
		return true;
	}
	const bool off = a.t == A_STANCE && a.uid >= 0 && a.uid < PLAYERS && s.players[a.uid].tai && !s.players[a.uid].aut;
	if (off || a.t < A_MOVE || a.t > A_STANCE)
		return apply_plain(s, a);
	if (a.card < 1 || a.card > 3 || s.pts < a.card || !card_has(s, s.turn_team, card_slot(a.t), a.card))
		return false;
	const CardGuard cg(a.uid, a.card - 2, card_cls(a.t), a.card, card_slot(a.t));
	return apply_plain(s, a);
}
thread_local unsigned long long g_work = 0;
bool apply_action(State &s, const Action &a) {
	g_work++;
	if (s.cards && s.phase == PLAY && !a.strong)
		return apply_card(s, a);
	if (!a.strong)
		return apply_plain(s, a);
	if (!strong_ok(s, a))
		return false;
	const StrongGuard sg(a.uid);
	if (!apply_plain(s, a))
		return false;
	combo_reset(s, a.uid);   // 강하게를 쓰면 콤보 0 (그 수의 경합 셈 뒤 — 12-23)
	return true;
}
static bool apply_plain(State &s, const Action &a) {
	if (g_trial || s.phase != PLAY)
		return apply_core(s, a);
	const int mover = s.turn_team, g0 = s.goals[0] + s.goals[1];
	State u;
	if (!may_break(s, a)) {   // 금지일 수 없는 수 = 바로 둠 (복사 없음)
		if (!apply_core(s, a))
			return false;
	} else {
		u = s;
		if (!apply_core(u, a))
			return false;
		if (breaks_rule(u, mover)) {   // 금지 수 — 깨지 않는 다른 수가 있으면 안 됨 (없으면 막지 않음)
			std::vector<Action> v;
			enumerate_raw(s, v);
			for (const Action &b : v)
				if (!may_break(s, b) || !trial_breaks(s, b))
					return false;
		}
		s = u;
	}
	const int bt = s.ball_team();   // 임무 국면 셈 (화면 _note_poss 와 같음): 골 = 전환 아님 · 공 팀이 바뀐 수 뒤 turn_count
	if (s.goals[0] + s.goals[1] != g0)
		s.poss_team = (signed char)bt, s.poss_tc = -100;
	else if (bt >= 0 && bt != s.poss_team) {
		s.poss_tc = short(s.poss_team >= 0 ? s.turn_count : -100);
		s.poss_team = (signed char)bt;
	}
	return true;
}

static bool apply_core(State &s, const Action &a) {
	const bool u = a.uid >= 0 && a.uid < PLAYERS;
	g_met = 0;
	g_multi = -1;
	const int pf = s.pass_from, ow = s.ball_owner;   // 주고받기 셈: 준 선수·받은 선수가 이 수에서 칸을 옮기면 끝 (이동·드리블·밀림 모두)
	const V2 pa = pf >= 0 ? s.players[pf].pos : V2{}, pb = ow >= 0 ? s.players[ow].pos : V2{};
	const bool ok = apply_one(s, a);
	g_multi = -1;
	if (!ok)
		return false;
	if (pf >= 0 && s.pass_from == pf && (s.players[pf].pos != pa || s.players[ow].pos != pb))
		s.pass_from = -1;
	return true;
}

// 결과가 다른 길 후보 (승률 판단은 AI 가 한다 — 휴리스틱이 대신하지 않는다).
// 같은 행동(같은 도착 칸)을 길만 바꿔 다 해 보고, 끝 상태가 똑같은 길끼리 한 묶음 — 묶음마다 대표 하나(기본 규칙 PathKey 1등).
// out[0] = 기본 길(route 가 고르는 길)의 묶음. 이동·드리블·땅볼 패스·슛만 — 공중볼·그 밖은 빈 목록. 상태는 바꾸지 않는다
void outcome_paths(const State &s, const Action &a, std::vector<std::vector<V2>> &out) {
	out.clear();
	if (a.t < A_MOVE || a.t > A_SHOT || a.uid < 0 || a.uid >= PLAYERS || g_path)
		return;
	const Player &p = s.players[a.uid];
	const bool kick = a.t == A_PASS || a.t == A_SHOT;
	const V2 dest = a.dest;
	if ((a.t == A_PASS && pass_dist(p, dest) >= LONG_PASS_MIN) || in_goal(p) || (a.t == A_MOVE && is_goal_of(p.team, dest)))
		return;   // 공중 패스 · 골대를 드나드는 선수 = 길 하나 (엔진 기본 길)
	std::vector<Event> *ev0 = g_events, dev;
	g_events = &dev;
	State def;
	std::memcpy(static_cast<void *>(&def), &s, sizeof(State));
	const bool dok = apply_action(def, a);
	g_events = nullptr;
	std::vector<V2> dpath;
	for (const Event &e : dev)
		if (e.kind == 4 && e.a == a.uid) {
			dpath = e.path;
			break;
		}
	if (!dok || dpath.empty()) {
		g_events = ev0;
		return;
	}
	std::vector<State> ends;
	std::vector<PathKey> keys;
	auto add = [&](const std::vector<V2> &cur) {
		State t;
		std::memcpy(static_cast<void *>(&t), &s, sizeof(State));
		g_path = &cur;
		const bool ok = apply_action(t, a);
		g_path = nullptr;
		if (!ok)
			return;
		const PathKey k = path_key(nullptr, cur);
		size_t i = 0;
		while (i < ends.size() && std::memcmp(&ends[i], &t, sizeof(State)))
			i++;
		if (i == ends.size()) {
			ends.push_back(t);
			keys.push_back(k);
			out.push_back(cur);
		} else if (key_less(k, cur, keys[i], out[i])) {
			keys[i] = k;
			out[i] = cur;
		}
	};
	const int rng = act_range(s, p, kick ? C_KICK : C_MOVE);
	if (a.t == A_SHOT) {   // 슛 = 골대 두 칸 모두 (한 칸만 보면 망이 있을 때 다른 칸을 못 고른다) · 5칸부터 = 공중 슛 길 하나
		for (int k = 0; k < GOAL_N; k++) {
			const V2 g = goal_tile(opponent(p.team), k);
			if (manhattan(p.pos, g) >= LONG_PASS_MIN)
				add(std::vector<V2>{ g });
			else
				walk_paths(p.pos, g, rng, g, add, [](int) { return false; }, true);
		}
	} else {
		V2 e[GOAL_N];
		const int ne = ends_of(p, dest, e);   // 골대 칸 동료에게 패스 = 두 칸 모두
		for (int k = 0; k < ne; k++)
			walk_paths(p.pos, e[k], rng, ne > 1 ? e[k] : UNSET, add, [](int) { return false; });
	}
	g_events = ev0;
	for (size_t i = 0; i < ends.size(); i++)
		if (!std::memcmp(&ends[i], &def, sizeof(State))) {   // 기본 길의 묶음을 맨 앞으로 — 대표도 기본 길 그대로
			std::swap(out[0], out[i]);
			out[0] = dpath;
			break;
		}
}

// 길을 간 뒤의 상태로 고른다: 결과가 다른 길 후보마다 끝 상태를 val(상태, 움직인 팀, ctx) — 그 팀에 좋을수록 큼 — 로 재어
// 가장 높은 후보. val 이 null 이면 후보 맨 앞(대비책 순서 = 엔진 기본 길). 후보가 없으면 false (공중볼 등 — 길이 하나)
bool value_path(const State &s, const Action &a, PathValue val, const void *ctx, std::vector<V2> &out) {
	std::vector<std::vector<V2>> alt;
	outcome_paths(s, a, alt);
	if (alt.empty())
		return false;
	size_t bi = 0;
	if (val && alt.size() > 1) {
		std::vector<Event> *ev0 = g_events;
		g_events = nullptr;
		float bv = -1e30f;
		for (size_t i = 0; i < alt.size(); i++) {
			State t = s;
			g_path = &alt[i];
			apply_action(t, a);
			g_path = nullptr;
			const float v = val(t, s.players[a.uid].team, ctx);
			if (v > bv)
				bv = v, bi = i;   // 같은 값이면 앞 후보 (기본 길 먼저)
		}
		g_events = ev0;
	}
	out = alt[bi];
	return true;
}

// 슛이 닿는 gteam 골대 칸 (이기는 땅볼 길 · 5칸부터 공중볼 = 범위만)
static int goal_tiles(const State &s, const Player &p, int gteam, V2 out[GOAL_N]) {
	const int rng = act_range(s, p, C_KICK);
	V2 gt[GOAL_N];
	for (int k = 0; k < GOAL_N; k++)
		gt[k] = goal_tile(gteam, k);
	int need[NT];
	need_map(Foe{ &s, true, p.uid, 0, U_SHOT }, p.pos, rng, act_power(s, p, U_SHOT, 1), gteam, gt, GOAL_N, need);
	int n = 0;
	for (int k = 0; k < GOAL_N; k++) {
		const int d = manhattan(p.pos, gt[k]);
		if (d >= LONG_PASS_MIN ? d <= rng : need[idx(gt[k])] <= act_power(s, p, U_SHOT, d))
			out[n++] = gt[k];
	}
	return n;
}

// 슛이 닿는 골대 칸 — 열거·화면이 같이 쓴다
int shot_tiles(const State &s, const Player &p, V2 out[GOAL_N]) { return goal_tiles(s, p, opponent(p.team), out); }

// 그리는 중인 길 (화면 — 지는 길은 안 그려짐): 출발 칸(골대 안 선수 = 두 칸 어느 쪽)에 붙어 한 칸씩 · 같은 칸 두 번 × · 골대 × ·
// 그리고 이 길을 **이어서** 그 행동의 목적지까지 모든 경합을 이기며 갈 수 있으면 참 (지금 칸에서 끝내는 길은 apply(route)가 가른다)
bool path_can_continue(const State &s, int t, int uid, const std::vector<V2> &p) {
	if (uid < 0 || uid >= PLAYERS || t < A_MOVE || t > A_SHOT || p.empty())
		return false;
	const Player &me = s.players[uid];
	const int use = t == A_MOVE ? U_MOVE : t == A_DRIBBLE ? U_DRIBBLE : t == A_PASS ? U_PASS : U_SHOT;
	const int rng = act_range(s, me, t == A_SHOT ? C_SHOT : t == A_PASS ? C_KICK : C_MOVE);
	if (int(p.size()) >= rng)
		return false;
	V2 o[2];
	const int no = origins(me, o);
	for (int i = 0; i < no; i++) {
		bool ok = manhattan(o[i], p[0]) == 1;
		for (size_t k = 0; k < p.size() && ok; k++) {
			ok = in_bounds(p[k]) && !(t == A_SHOT && is_goal(p[k])) && p[k] != o[i] && (k == 0 || manhattan(p[k - 1], p[k]) == 1);
			for (size_t j = 0; j < k && ok; j++)
				ok = p[j] != p[k];
		}
		if (!ok)
			continue;
		const Foe f{ &s, t != A_MOVE, uid, 0, use };
		Tiles T;
		make_tiles(s, me, f.zone, T, thru_of(f), own_goal_save(f));
		Run r;
		for (const V2 &x : p)
			run_tile(T, x, false, r);
		const int cap = act_power(s, me, use, 1);
		if (r.need > fval(f, int(p.size())))   // 그린 길만큼 이미 힘이 줄었다 (지나간 칸 수)
			continue;
		const bool home = t == A_MOVE && !in_goal(me) && s.ball_owner != uid && goal_ok(s, me, goal_tile(me.team, 0));
		int need[NT];
		need_map(f, o[i], rng, cap, t == A_SHOT ? opponent(me.team) : home || t == A_PASS ? me.team : -1, nullptr, 0, need, &p, &r);
		for (int k = 0; k < NT; k++) {
			const V2 d{ k % W, k / W };
			const int dist = manhattan(o[i], d);
			if (need[k] >= NO_WAY || need[k] > act_power(s, me, use, dist))
				continue;
			const bool dest = t == A_SHOT ? (is_goal_of(opponent(me.team), d) && dist < LONG_PASS_MIN)
					: t == A_PASS ? (pass_dist(me, d) < LONG_PASS_MIN && pass_dest_ok(s, me, d))
					: t == A_DRIBBLE ? stand_ok(s, d)
					: (move_dest_ok(s, me, d) && s.ball_owner != uid);
			if (dest)
				return true;
		}
	}
	return false;
}

// ---------- 열거 ----------

// 강하게 수 (12-15): 두는 팀 선수마다 힘·범위 +1 로 다시 열거한 이동·드리블·패스·슛 — 체력이 되는 선수만 (strong_ok)
static void add_strong(const State &s, std::vector<Action> &out) {
	if (s.phase != PLAY || g_strong >= 0)
		return;
	for (const Player &p : s.players) {
		if (p.team != s.turn_team || !p.placed() || !strong_ok(s, Action{ A_MOVE, p.uid, p.pos, 1 }))
			continue;
		g_strong = p.uid;
		std::vector<Action> v;
		enumerate_raw(s, v, false, p.uid);
		g_strong = -1;
		for (Action a : v)
			if (a.uid == p.uid && strong_kind(a.t))
				a.strong = 1, out.push_back(a);
	}
}

// 카드 모드 열거: 손에 있는 숫자마다 그 보정으로 다시 열거 (같은 수라도 카드가 다르면 다른 수) · 쓸 카드가 없으면 버리기만
static void card_enum(const State &s, std::vector<Action> &out) {
	enumerate_raw(s, out);
	std::vector<Action> all, v;
	const int tm = s.turn_team;
	for (const Action &a : out)   // 태세 끄기 = 카드 없음
		if (a.t == A_STANCE && s.players[a.uid].tai && !s.players[a.uid].aut)
			all.push_back(a);
	for (int c = 1; c <= 3 && c <= s.pts; c++) {
		if (!card_has(s, tm, 0, c) && !card_has(s, tm, 1, c))
			continue;
		{
			const CardGuard cg(-2, c - 2, -1, 0, 0);
			enumerate_raw(s, v);
		}
		for (Action a : v) {
			if (a.t < A_MOVE || a.t > A_STANCE || !card_has(s, tm, card_slot(a.t), c) || (a.t == A_STANCE && s.players[a.uid].tai && !s.players[a.uid].aut))
				continue;
			a.card = c;
			all.push_back(a);
		}
	}
	out.swap(all);
}
static void card_discards(const State &s, std::vector<Action> &out) {
	if (!s.cards || s.phase != PLAY || s.pts < 1 || !out.empty())
		return;
	{   // 못 두는 까닭이 체력뿐이면(체력이 있다면 쓸 카드가 있음) 버리지 않고 차례만 넘김 (12-22 대표님 확정)
		State u = s;
		for (Player &p : u.players)
			if (p.team == u.turn_team)
				p.fat = 0;
		std::vector<Action> v;
		card_enum(u, v);
		if (!v.empty())
			return;
	}
	for (int k = 0; k < 2; k++)
		for (int c = 1; c <= 3; c++)
			if (card_has(s, s.turn_team, k, c)) {
				Action a;
				a.t = A_DISCARD, a.uid = k, a.card = c;
				out.push_back(a);
			}
}
void enumerate_actions(const State &s, std::vector<Action> &out) {
	struct Tail { const State &s; std::vector<Action> &o; ~Tail() { card_discards(s, o); } } tail{ s, out };
	if (s.cards && s.phase == PLAY && g_cu == -1) {
		card_enum(s, out);
		if (g_trial || out.empty())
			return;
		std::vector<Action> keep;
		const Bodies bd(s);
		const int ring = goal_ring(s, s.turn_team);
		for (const Action &a : out)
			if (!may_break(s, a, bd, ring) || !trial_breaks(s, a))
				keep.push_back(a);
		if (!keep.empty())
			out.swap(keep);
		return;
	}
	enumerate_raw(s, out);
	add_strong(s, out);
	if (s.phase != PLAY || g_trial || out.empty())
		return;
	std::vector<Action> keep;
	keep.reserve(out.size());
	const Bodies bd(s);
	const int ring = goal_ring(s, s.turn_team);
	for (const Action &a : out)
		if (!may_break(s, a, bd, ring) || !trial_breaks(s, a))
			keep.push_back(a);
	if (!keep.empty())
		out.swap(keep);
}

static void enumerate_raw(const State &s, std::vector<Action> &out, bool any, int only) {   // any = 하나라도 있나만 (찾으면 그만) · only = 이 선수의 수만
	out.clear();
	if (s.phase == PLACEMENT) {
		const int team = placement_team(s);
		if (team < 0)
			return;
		const int x0 = team == HOME ? 0 : W - W / 2;   // 자기 진영 절반
		for (int slot = 0; slot <= SLOT_PROSPECT; slot++) {
			if (!slot_open(s, team, slot))
				continue;
			for (int x = x0; x < x0 + W / 2; x++)
				for (int z = 0; z < H; z++) {
					const V2 t{ x, z };
					if (place_tile_ok(s, team, t) && spot(t) == t)   // 골대 = 대표 칸 하나
						out.push_back({ A_PLACE, slot, t });
				}
		}
		return;
	}
	if (s.phase != PLAY || s.pts < 1)
		return;
	const int team = s.turn_team;
	bool occ[NT] = {};   // 선수가 선 칸
	for (const Player &q : s.players)
		if (q.placed() && in_bounds(q.pos))
			occ[idx(q.pos)] = true;
	for (const Player &q : s.players) {
		if (any && !out.empty())
			return;
		if (q.team != team || (only >= 0 && q.uid != only))
			continue;
		if (!can_act(s, q)) {   // 체력 모자람 = 행동 불가 · 키퍼가 공을 쥐면 키퍼만 — 켠 태세 끄기는 체력과 상관없이 된다
			if (can_unstance(s, q))
				out.push_back({ A_STANCE, q.uid, q.pos });
			continue;
		}
		const int u = q.uid;
		const bool carry = may_carry(s, q);
		{   // 이동·드리블 — 이기는 길이 있는 칸만
			const int mr = act_range(s, q, C_MOVE);
			const int use = carry ? U_DRIBBLE : U_MOVE;
			const bool home = !carry && goal_ok(s, q, goal_tile(team, 0));   // 골대로 들어감 (두 칸 중 한 칸에 닿으면 — dest = 대표 칸 · 킥오프 차례면 carry)
			V2 from[2];
			const int nf = origins(q, from);   // 골대 안 선수 = 두 칸 어느 쪽에서든 (드리블도)
			bool ok[NT] = {};
			int pw[W + H];   // 거리마다 힘
			for (int k = 0; k < W + H; k++)
				pw[k] = power(s, q, use, k);
			V2 order[NT];   // 칸 순서 = 넓이 우선
			int no = 0;
			bool in[NT] = {};
			for (int i = 0; i < nf; i++) {   // 골대 안 선수 = 두 칸 어느 쪽에서든
				int need[NT];
				need_map(Foe{ &s, carry, u, 0, use }, from[i], mr, power(s, q, use, 1), home ? team : -1, nullptr, 0, need);
				for (int k = 0; k < NT; k++)
					if (need[k] < NO_WAY && need[k] <= pw[manhattan(from[i], V2{ k % W, k / W })])
						ok[k] = true;
				const int fi = idx(from[i]);
				for (int k = 0; k < g_grid.near[fi][mr]; k++) {
					const V2 t = g_grid.order[fi][k];
					if (!in[idx(t)])
						in[idx(t)] = true, order[no++] = t;
				}
			}
			for (int i = 0; i < no; i++) {
				const V2 t = order[i];
				if (!ok[idx(t)] || occ[idx(t)] || is_goal(t))   // 공 없는 이동이면 킥오프 차례 아님·공 임자 아님 (carry 가 거짓)
					continue;
				out.push_back({ carry ? A_DRIBBLE : A_MOVE, u, t });
			}
			if (home && (ok[idx(goal_tile(team, 0))] || ok[idx(goal_tile(team, 1))]))
				out.push_back({ A_MOVE, u, goal_tile(team, 0) });
		}
		if (carry) {   // 패스 (땅볼 → 5칸부터 공중볼) · 슛
			const int kr = act_range(s, q, C_KICK);
			V2 aim[PLAYERS + GOAL_N];
			int na = 0;
			V2 qo[2];
			const int nq = origins(q, qo);   // 골대 안 선수 = 두 칸 어느 쪽에서든
			for (const Player &m : s.players)
				if (m.placed() && m.team == team && pass_dist(q, m.pos) < LONG_PASS_MIN && pass_dest_ok(s, q, m.pos))
					na += ends_of(q, m.pos, aim + na);   // 골대 칸 동료 = 두 칸 어느 쪽이든 (수는 대표 칸 하나)
			bool pk[NT] = {};
			for (int oi = 0; oi < nq && na; oi++) {
				int need[NT];
				need_map(Foe{ &s, true, u, 0, U_PASS }, qo[oi], kr, power(s, q, U_PASS, 1), team, aim, na, need);
				for (int a = 0; a < na; a++) {
					const V2 t = aim[a];
					const int d = manhattan(qo[oi], t);
					const V2 to = spot(t);
					if (!pk[idx(to)] && need[idx(t)] <= power(s, q, U_PASS, d))
						pk[idx(to)] = true, out.push_back({ A_PASS, u, to });
				}
			}
			Reach air;
			if (kr >= LONG_PASS_MIN) {
				bool open[NT] = {};
				reach(q.pos, kr + 1, open, UNSET, air);   // +1 = 골대 두 칸 가운데 먼 칸에서 잰 몫
				for (int i = 0; i < air.n; i++) {
					const V2 t = air.order[i];
					V2 at;
					const int d = pass_dist(q, t, &at);
					if (d < LONG_PASS_MIN || d > kr || spot(t) != t || !pass_dest_ok(s, q, t))
						continue;
					const Foe f{ &s, true, u, power(s, q, U_PASS, d) };
					if (!path_key(&f, { at }).lose)   // 떨어지는 칸 존에 지는 공중볼 = 수 아님
						out.push_back({ A_PASS, u, t });
				}
			}
			V2 gt[GOAL_N];   // 슛 — 골대 두 칸 가운데 이기는 길로 닿는 칸이 있으면 수 하나 (dest = 대표 칸 · 실제 칸은 do_shot 이 고른다) · 킥오프 첫 수도
			if (shot_tiles(s, q, gt))
				out.push_back({ A_SHOT, u, opponent_goal(team) });
		}
		if (can_unstance(s, q) || can_stance(s, q))   // 태세 = 제자리 · 켠 태세에 한 번 더 = 끄기
			out.push_back({ A_STANCE, u, q.pos });
	}
}

// ---------- 왜 못 두나 (화면 표시 — 셈은 열거·apply 와 같은 함수 그대로) ----------
static bool in_enum(const State &s, const Action &a) {
	static thread_local State last;   // 같은 판을 여러 칸 물으면 (화면이 칸마다) 열거는 한 번
	static thread_local std::vector<Action> v;
	static thread_local bool have = false;
	if (!have || std::memcmp(&last, &s, sizeof(State)) != 0)
		last = s, have = true, enumerate_actions(s, v);
	for (const Action &b : v)
		if (b.t == a.t && b.uid == a.uid && b.strong == a.strong && b.card == a.card && (a.t == A_SHOT || b.dest == a.dest))
			return true;
	return false;
}
// 길 하나 셈: need · have · 처음 지는 칸 · 겨룬 칸 · 처음 지는 칸의 상대 · 그 칸이 존인지 몸인지
struct WhyRun {
	int need = 0, have = 0;
	V2 at{ -1, -1 };
	bool body = false;
	std::vector<V2> block;
	std::vector<int> by;
};
static WhyRun why_run(const Foe &f, const Tiles &T, const std::vector<V2> &p) {
	WhyRun w;
	w.have = fval(f, int(p.size()));
	Run r;
	for (size_t i = 0; i < p.size(); i++) {
		const bool last = i + 1 == p.size();
		const Run before = r;
		Tiles Z = T;   // 존만 (몸 빼고) — 처음 지는 것이 존인지 몸인지
		Z.body[idx(p[i])] = -1;
		Run z = before;
		run_tile(Z, p[i], last, z);
		run_tile(T, p[i], last, r);
		if (r.met != before.met)
			w.block.push_back(p[i]);
		if (w.at.x < 0 && r.need > w.have) {
			w.at = p[i];
			w.body = z.need <= w.have;
			for (int u = 0; u < PLAYERS; u++)
				if ((r.met >> u & 1u) && !(before.met >> u & 1u))
					w.by.push_back(u);
		}
	}
	w.need = r.need;
	return w;
}

WhyNot why_not(const State &s, int t, int uid, V2 dest, const std::vector<V2> *given, int strong) {
	WhyNot w;
	const int cardv = s.cards ? strong : 0;   // 카드 모드: strong 칸 = 카드 숫자 1~3
	if (s.cards)
		strong = 0;
	if (uid < 0 || uid >= PLAYERS || t < A_MOVE || t > A_STANCE || (strong && !strong_kind(t))) {
		w.reason = "차례";
		return w;
	}
	const Player &p = s.players[uid];
	Action a{ t, uid, dest, strong ? 1 : 0 };
	a.card = cardv;
	if (t == A_STANCE)
		a.dest = p.pos;
	if (t == A_SHOT)
		a.dest = opponent_goal(p.team);
	if (t == A_MOVE && is_goal_of(p.team, dest))
		a.dest = goal_tile(p.team, 0);   // 골대 = 대표 칸
	if (t == A_PASS)
		a.dest = spot(dest);
	const bool drawn = given && !given->empty();
	bool lose_body = false;
	if (drawn) {
		State u = s;
		std::vector<Event> *ev = g_events;
		const std::vector<V2> *gp = g_path;
		g_events = nullptr, g_path = given;
		w.ok = apply_action(u, a);
		g_events = ev, g_path = gp;
	} else
		w.ok = in_enum(s, a);
	const StrongGuard sg(a.strong ? uid : -1);   // 강하게 = 아래 힘·범위 셈도 +1 (열거·apply 는 위에서 끝)
	const CardMod cm(uid, cardv, t);
	// 기준 길 (힘 셈) — 열거와 같은 Foe · 출발 칸(골대 안 = 두 칸) · 범위
	auto pick = [&]() -> bool {   // 길 셈을 했으면 true (w.need·have·path·at·block·by 채움)
		if (t == A_STANCE)
			return false;
		const bool carry = t != A_MOVE;
		const int use = t == A_MOVE ? U_MOVE : t == A_DRIBBLE ? U_DRIBBLE : t == A_PASS ? U_PASS : U_SHOT;
		const int rng = act_range(s, p, t == A_MOVE || t == A_DRIBBLE ? C_MOVE : C_KICK);
		std::vector<std::pair<std::vector<V2>, Foe>> cand;
		V2 o[2];
		const int no = origins(p, o);
		std::vector<V2> ends;
		V2 gdest = UNSET;
		if (t == A_SHOT) {
			for (int k = 0; k < GOAL_N; k++)
				ends.push_back(goal_tile(opponent(p.team), k));
		} else if ((t == A_MOVE || t == A_PASS) && is_goal_of(p.team, a.dest)) {
			for (int k = 0; k < GOAL_N; k++)
				ends.push_back(goal_tile(p.team, k));
		} else
			ends.push_back(dest);
		for (const V2 &e : ends) {
			const bool goal_end = is_goal(e);
			const int d = t == A_SHOT ? manhattan(p.pos, e) : from_dist(p, e);
			if (t == A_PASS ? pass_dist(p, e) >= LONG_PASS_MIN : t == A_SHOT && d >= LONG_PASS_MIN) {   // 공중볼 = 떨어지는 칸 하나 (힘 = 직선 거리)
				if (d <= rng)
					cand.push_back({ { e }, Foe{ &s, true, uid, act_power(s, p, t == A_SHOT ? U_SHOT : U_PASS, d) } });
				continue;
			}
			gdest = goal_end ? e : UNSET;
			const Foe f{ &s, carry, uid, 0, use };
			if (drawn) {
				for (int i = 0; i < no; i++)
					if (path_ok(o[i], *given, e, rng, gdest))
						cand.push_back({ *given, f });
				continue;
			}
			for (int i = 0; i < (t == A_SHOT ? 1 : no); i++) {
				const V2 from = t == A_SHOT ? p.pos : o[i];
				walk_paths(from, e, rng, gdest, [&](const std::vector<V2> &cur) { cand.push_back({ cur, f }); }, [](int) { return false; });
			}
		}
		if (cand.empty())
			return false;
		Tiles T[2];
		make_tiles(s, p, false, T[0], t != A_SHOT, t == A_SHOT);
		make_tiles(s, p, true, T[1], t != A_SHOT, t == A_SHOT);
		int best = -1, bm = 0;
		WhyRun br;
		for (size_t i = 0; i < cand.size(); i++) {
			const WhyRun r = why_run(cand[i].second, T[cand[i].second.zone ? 1 : 0], cand[i].first);
			const int m = r.need - r.have;
			if (best < 0 || m < bm || (m == bm && cand[i].first.size() < cand[size_t(best)].first.size()))
				best = int(i), bm = m, br = r;
		}
		w.need = br.need, w.have = br.have, w.path = cand[size_t(best)].first, w.block = br.block;
		if (bm > 0)
			w.at = br.at, w.by = br.by, lose_body = br.body;
		return true;
	};
	const bool counted = pick();
	if (w.ok)
		return w;
	auto why = [&](const char *r) { w.reason = r; return w; };
	if (s.phase != PLAY || !p.placed() || p.team != s.turn_team)
		return why("차례");
	if (t == A_STANCE && can_unstance(s, p))
		return why("기타");   // 끄기는 늘 됨 (여기 안 옴)
	if (keeper_locked(s, p) && uid != s.ball_owner)
		return why("키퍼");
	if (p.acted >= ACT_MAX)
		return why("두 번 움직임");
	if (cant_act(p) || !strong_ok(s, a))
		return why("체력");   // 강하게 = 체력 1 더 (12-15)
	if (s.pts < std::max(1, act_cost(s, p)))
		return why("포인트");
	switch (t) {
		case A_MOVE:
			if (s.ball_owner == uid)
				return why("공 임자");
			if (kickoff_turn(s))
				return why("킥오프");
			if (!move_dest_ok(s, p, a.dest))
				return why(is_goal(dest) ? "골대 칸" : "자리");
			break;
		case A_DRIBBLE:
		case A_SHOT:
			if (!may_carry(s, p))
				return why("공 없음");
			if (t == A_DRIBBLE && !stand_ok(s, dest))
				return why(is_goal(dest) ? "골대 칸" : "자리");
			break;
		case A_PASS: {
			if (!may_carry(s, p))
				return why("공 없음");
			if (is_goal(dest) && !is_goal_of(p.team, dest))
				return why("골대 칸");
			const Player *r = in_bounds(dest) ? player_at(s, spot(dest)) : nullptr;
			if (r && r->team == p.team && r->uid != uid && r->uid == s.pass_from)
				return why("되돌림");
			if (!pass_dest_ok(s, p, dest))
				return why("받을 사람");
			break;
		}
		case A_STANCE:
			if (s.ball_team() == p.team)
				return why("공 가진 팀");
			if (kickoff_turn(s))
				return why("킥오프");
			break;
	}
	if (t != A_STANCE) {
		if (drawn && !counted)
			return why("길");
		if (!counted)
			return why("범위");
		if (w.need > w.have)   // 가장 덜 지는 길도 짐 — 처음 지는 칸이 존인지 몸인지
			return why(lose_body ? "body" : "zone");
	}
	{   // 규칙 거름 (성 · 골대 곁) — 이기는 길로 둬 봄
		State u = s;
		std::vector<Event> *ev = g_events;
		const std::vector<V2> *gp = g_path;
		g_events = nullptr, g_path = w.path.empty() ? nullptr : &w.path;
		g_trial++;
		const bool done = apply_action(u, a);
		g_trial--;
		g_events = ev, g_path = gp;
		if (done && breaks_rule(u, s.turn_team))
			return why(goal_ring(u, s.turn_team) >= 4 ? "골대 곁" : "성");
	}
	return why("기타");
}

// ---------- 손평가 (망 입력 d[13] · 망 없는 탐색 가치) ----------

double heuristic(const State &s, int team) {
	int opp = opponent(team);
	double h = (s.goals[team] - s.goals[opp]) * 3.0;
	if (s.phase == PLAY) {
		int bt = s.ball_team();
		h += bt == team ? 0.4 : -0.4;
		V2 b = s.ball_owner != -1 ? s.players[s.ball_owner].pos : (s.keeper >= 0 ? goal_of(s.keeper) : V2{ W / 2, H / 2 });
		double prog = (bt == HOME ? b.x : W - 1 - b.x) / double(W - 1);
		h += (bt == team ? 1.0 : -1.0) * 0.6 * prog;
		h += (s.turn_team == team ? 0.1 : -0.1) * s.pts;   // 이번 차례 남은 포인트
		for (const Player &q : s.players) {   // 수비 태세 존이 공 쪽으로 붙어 있나 (공 임자·키퍼 공이 있을 때만 — 킥오프 가운데 칸은 위아래 대칭이 아니다)
			if (s.ball_owner < 0 && s.keeper < 0)
				break;
			V2 z[4];
			const int nz = zone_tiles(s, q, z);
			if (!nz)
				continue;
			bool face = false;
			for (int k = 0; k < nz; k++)
				face = face || manhattan(z[k], b) < manhattan(q.pos, b);
			h += face ? (q.team == team ? 0.05 : -0.05) : 0.0;
		}
		if (s.ball_owner >= 0) {   // 공 임자가 패스 범위로 골대에 닿는다 (골 직전 국면)
			const Player &o = s.players[s.ball_owner];
			if (goal_dist(opponent(o.team), o.pos) <= act_range(s, o, C_KICK))
				h += (o.team == team ? 1.0 : -1.0) * 0.8;
		}
	}
	return h;
}

} // namespace card
} // namespace cf
