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

static thread_local int g_owner0 = -1;   // 이 수 앞의 공 임자와 그 칸 (zone_ball — 밀려 들어옴 판정)
static thread_local V2 g_pos0{ -1, -1 };
static thread_local unsigned g_met = 0;   // 이 수에서 이미 겨룬 선수(uid 비트) — 존에 놓인 공 경합이 같은 수에서 두 번 겨루지 않게

static void emit(const Event &e) {
	if (e.kind == 0 && e.a >= 0 && e.b >= 0)
		g_met |= (1u << e.a) | (1u << e.b);
	if (g_events)
		g_events->push_back(e);
}

// ---------- 직업 능력 (12-25 대표님 재편 — 직업 8 · 1단계 = 처음부터 · 2단계 = 사다리 ③ 에서 ①·② 하나 · spec 2.3 표) ----------
// 캐논(STRIKER) 킥 힘·범위 +1 → 2단계 힘 +1 · 3단계 범위 +1 | 스프린터 무브 힘·범위 +1 → 2단계 힘 +1 · 3단계 범위 +1
// 헌터 디펜스 +1 → 2단계 디펜스 +1 · 3단계 존·태클 8방 (대각까지) | 엔진 체력 최대 +1 → 2단계 곁에서 시작하는 동료 행동은 체력이 안 듦 · 3단계 한 번 더 (체력 2 · 행동 수 그대로 · 한 차례 한 번)
// 타이탄 밀기 → 2단계 지나가는 길에서도 밂 · 3단계 연쇄 밀기 + 2칸 | 마커 잡은 적 한 명 킥·무브 힘·범위 −1 → 2단계 범위 −1 더 · 3단계 힘 −1 더
// 타워 공을 쥐면 홀드 +1 → 2단계 +2 · 3단계 타워에게 주는 패스 범위 +1 | 스크리너 곁 상대 존 끔 → 2단계 곁의 적은 몸으로도 못 막음 (공 길이 겨룸 없이 지나감) · 3단계 픽 앤 롤(곁을 지나는 우리 선수 힘 +1)
// 밀기·잡기는 그 선수가 공을 쥐면 꺼진다
int family_of(int pos) {
	switch (pos) {
		case STRIKER: return ST_KICK;
		case TOWER: return ST_HOLD;
		case SPRINTER: case TITAN: case SCREENER: return ST_DRIBBLE;
		case HUNTER: case MARKER: return ST_DEF;
		case ENGINE: return ST_STAM;
		default: return -1;
	}
}
int spec_lv(const Player &p) { return family_of(p.position) < 0 ? 0 : std::max(1, std::min(3, p.lv)); }
static int job_lv(const Player &p, int job) { return p.position == job ? spec_lv(p) : 0; }
int stam_max(const Player &p) { return BASE_STAM + p.bonus[ST_STAM] + (job_lv(p, ENGINE) ? 1 : 0); }   // 엔진 = +1 (체력 0 이어도 그대로 — 최대값은 능력이 아니라 그릇)
int stam(const Player &p) { return std::max(0, stam_max(p) - p.fat); }
// 체력 0 = 능력이 없는 선수 (12-30 대표님): 네 스탯이 0 이고 직업 능력·존·스크린이 꺼진다 · 몸은 칸에 그대로 · 1 이 되면 돌아온다.
// 마지막 체력으로 하는 행동은 그 행동이 끝날 때까지 제 능력으로 한다 (g_act = 값을 낸 뒤 행동이 안 끝난 선수 — pay 에서 켜고 after_action 에서 끔)
static thread_local int g_act = -1;
static bool spent_out(const Player &p) { return stam(p) < 1 && p.uid != g_act; }
static int lv_if(const Player &p, int job, int lv) { return job_lv(p, job) >= lv && !spent_out(p) ? 1 : 0; }   // 그 직업 lv 단계 능력이 있나 (3단계 = 2단계 능력도 그대로)
static int has_job(const Player &p, int job) { return lv_if(p, job, 1); }   // 그 직업 (1단계부터)

// 성장 사다리 3단계 (card.h): 직업 1·2·3단계 — 스탯은 안 오른다
void grow_steps(int job, int steps, int out[GROW_W]) {
	std::fill(out, out + GROW_W, 0);
	if (family_of(job) >= 0)
		out[GW_LV] = std::max(0, std::min(steps, GROW_STEPS));   // 0 = 신입생
}

static void rep_add(State &s, int uid, int k) {
	if (uid >= 0 && uid < PLAYERS && k >= 0 && k < REP_N && s.rep[uid][k] < 255)
		s.rep[uid][k] += 1;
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

using Bits = unsigned __int128;   // 판 칸 비트 (NT ≤ 128)
static_assert(NT <= 128, "판 칸 비트");
static int move_base(const Player &p) { return BASE_MOVE + p.bonus[ST_DRIBBLE] + has_job(p, SPRINTER) + lv_if(p, SPRINTER, 2); }
int move_stat(const Player &p) { return std::max(1, move_base(p)); }

// ---------- 체력 ----------
int rest_gain(int position) { (void)position; return 1; }

void set_stamina(State &s, int team, const int st[PER_TEAM]) {
	for (int i = 0; i < PER_TEAM; i++) {
		Player &p = s.players[team * PER_TEAM + i];
		const int mx = stam_max(p);
		p.fat = mx - std::max(0, std::min(mx, st[i]));
	}
}

// 체력 쓰기 — 행동마다 1
int hold_now(const State &s) { return s.ball_owner < 0 || spent_out(s.players[s.ball_owner]) ? 0 : s.hold; }

// 스크리너 (대표님 확정 12-16): 공 없이 상대 곁에 서 있으면 그 상대의 존이 네 칸 모두 꺼지고 태클도 못 한다 (떠나면 바로 돌아옴) · 2단계 = 그동안 그 상대는 몸으로도 못 막음 (ghost) · 3단계 = 픽 앤 롤 (pick_tiles).
// 골대 칸도 보통 칸 — 골대 칸 선수 곁·골대 칸에 선 스크리너 모두 같다 (두 칸 = 한 자리)
static bool next_to(const Player &a, const Player &b);
static thread_local int g_kick = -1;   // 킥오프 길 셈 중의 차는 선수 — 아직 공 임자가 없어도 공을 쥔 것으로 (스크리너가 차면 그 순간부터 스크린이 아니다)
static const Player *scr_by(const State &s, const Player &p) {   // 곁에 선 상대 스크리너 (공 없음)
	for (const Player &q : s.players)
		if (has_job(q, SCREENER) && q.team != p.team && q.placed() && q.uid != s.ball_owner && q.uid != g_kick && next_to(q, p))
			return &q;
	return nullptr;
}
// 스크리너 2단계 (12-27 대표님): 곁에 상대 2단계 스크리너(공 없음)가 선 선수는 몸으로도 못 막는다 — 공 길(킥·드리블)이 그 몸 칸을 겨룸·−1 없이 지난다. 골대에서 슛을 막는 것은 그대로
static bool ghost(const State &s, const Player &e) {
	for (const Player &q : s.players)
		if (q.team != e.team && lv_if(q, SCREENER, 2) && q.placed() && q.uid != s.ball_owner && q.uid != g_kick && next_to(q, e))
			return true;
	return false;
}

static int power(const Player &p, int use);

// 공이 상대 팀으로 넘어감 = 홀드 닳음 0
static void flip(State &s) {
	for (Player &q : s.players)
		q.wear = 0;
}

// **홀드 = 스탯** (12-27 대표님): 기본 3 + 성장 + 타워 +1 · 2단계 +1 더. 공을 쥔 선수의 지금 홀드(State.hold) = 이 값 − 이번 공격에서 버틴 횟수(wear · 0 까지) —
// 패스 받음 · 드리블 뒤 · 뺏음 · 슛 막아 쥠 모두 이 식 하나 (들어온 공의 남은 힘은 안 본다)
// 홀드 스탯은 체력 0 이어도 제 값으로 적어 둔다 (쉬어서 1 이 되면 그대로 돌아오게) — 겨룰 때 쓰는 값은 hold_now 가 0 으로 본다
int hold_stat(const Player &p) { return std::max(0, BASE_HOLD + p.bonus[ST_HOLD] + (job_lv(p, TOWER) ? 1 : 0) + (job_lv(p, TOWER) >= 2 ? 1 : 0)); }
int own_hold(const Player &p) { return std::max(0, hold_stat(p) - p.wear); }

static void set_owner(State &s, int uid) {
	s.keeper = -1;   // 공이 다른 선수에게 갔다 = 키퍼가 쥔 공 끝 (막은 순간은 do_shot 이 이 뒤에 다시 켠다)
	const int old_team = s.ball_team();
	s.ball_owner = uid;
	s.pass_from = -1;   // 공 임자가 바뀜 = 주고받기 셈 끝 (패스로 받으면 do_pass 가 이 뒤에 다시 적음)
	s.hold = 0;
	if (uid != -1) {
		Player &p = s.players[uid];
		if (p.team != old_team)
			flip(s);
		s.hold = own_hold(p);
		if (s.touch_team != p.team) {
			s.touch_team = p.team;
			s.touch_mask = 0;
		}
		s.touch_mask |= 1 << uid;
	}
}

// 상대 공을 가져온다 (태클·존·몸 통과로 뺏음 · 골대 칸 선수가 슛을 막아 쥠 — 모든 길이 여기)
// steal = 경합으로 뺏음 (대표 행동 기록) · 키퍼가 슛을 막아 쥔 공(steal = false)은 뺏기가 아님 · 홀드 = own_hold (set_owner)
static void take_ball(State &s, int uid, bool steal = true) {
	set_owner(s, uid);
	if (steal)
		rep_add(s, uid, REP_DEF_WIN);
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

static bool can_grab(const State &s, const Player &m, const Player &p) {   // 마커 m 이 잡을 수 있는 곁 적 — 겨루기 없이 무조건 · 공을 쥔 마커는 안 잡음 · 골대 칸 선수는 안 잡힘 (12-29 대표님)
	return m.team != p.team && has_job(m, MARKER) && m.placed() && p.placed() && s.ball_owner != m.uid && !is_goal(p.pos) && next_to(m, p);
}
// 마커 하나 = 한 명만 (모든 단계): 공 임자 → 잡던 적이 곁에 있으면 계속 → 마커의 골대에 가장 가까운 적 (12-31 대표님 「공 가진 적 먼저」)
//   같은 거리 = 마커 골대 줄에 가까운 쪽 → 공에 가까운 쪽 (모든 칸 경우에서 늘 한 명 · 판을 좌우·위아래로 뒤집어도 같은 선수)
static bool grab_before(const State &s, const Player &m, const Player &a, const Player &b) {
	if ((a.uid == s.ball_owner) != (b.uid == s.ball_owner))
		return a.uid == s.ball_owner;
	const int g = goal_dist(m.team, a.pos) - goal_dist(m.team, b.pos), x = std::abs(a.pos.x - goal_of(m.team).x) - std::abs(b.pos.x - goal_of(m.team).x);
	if (g || x)
		return g ? g < 0 : x < 0;
	if (s.ball_owner < 0)
		return false;
	const V2 o = s.players[s.ball_owner].pos;
	return manhattan(a.pos, o) < manhattan(b.pos, o);
}
int mark_target(const State &s, const Player &m) {
	if (!has_job(m, MARKER) || !m.placed() || s.ball_owner == m.uid)
		return -1;
	const int bits = (s.mk[0] | s.mk[1] << 8 | s.mk[2] << 16) >> (3 * m.uid) & 7;
	const int foe = opponent(m.team) * PER_TEAM;
	if (s.ball_owner >= 0 && can_grab(s, m, s.players[s.ball_owner]))
		return s.ball_owner;
	if (bits && can_grab(s, m, s.players[foe + bits - 1]))
		return foe + bits - 1;
	const Player *best = nullptr;
	for (int i = 0; i < PER_TEAM; i++) {
		const Player &q = s.players[foe + i];
		if (can_grab(s, m, q) && (!best || grab_before(s, m, q, *best)))
			best = &q;
	}
	return best ? best->uid : -1;
}
static void sync_marks(State &s) {   // 행동 하나가 끝난 판의 잡은 적을 적어 둔다 — 다음 수에서 공 없는 다른 적이 붙어도 잡던 적 그대로
	int v = 0;
	for (const Player &m : s.players) {
		const int u = mark_target(s, m);
		if (u >= 0)
			v |= (u % PER_TEAM + 1) << (3 * m.uid);
	}
	s.mk[0] = (unsigned char)v, s.mk[1] = (unsigned char)(v >> 8), s.mk[2] = (unsigned char)(v >> 16);
}
static_assert(PLAYERS * 3 <= 24 && PER_TEAM <= 7, "mk 비트");
static bool grabs(const State &s, const Player &m, const Player &p) { return can_grab(s, m, p) && mark_target(s, m) == p.uid; }

// 상대 마커에게 잡힘 (겨루기 없음 · 12-29 대표님): 킥·무브 힘 −1·범위 −1 → 2단계 범위 −1 더 → 3단계 힘 −1 더 (여러 마커여도 가장 큰 것 하나)
static int mark_cut(const State &s, const Player &p, int lv) {   // 1 + lv 단계부터 1 더
	int cut = 0;
	if (p.placed())
		for (const Player &m : s.players)
			if (grabs(s, m, p))
				cut = std::max(cut, 1 + lv_if(m, MARKER, lv));
	return cut;
}
int mark_lv(const State &s, const Player &p) { return mark_cut(s, p, 2); }
int mark_pow(const State &s, const Player &p) { return mark_cut(s, p, 3); }
bool marked(const State &s, const Player &p) { return mark_lv(s, p) > 0; }

// ---------- 선수 수치 ----------

// 판정 힘 = 수치 그대로 — 거리로 줄지 않는다 (12-27 대표님 「거리 반비례 없애라」: 킥·무브는 겨룰 때마다 −1 이 쌓이고, 디펜스는 안 쌓인다). 디펜스는 골대에서 깎인 양 dmg 를 뺀다 (0 까지)
static int power(const Player &p, int use) {
	const bool kick = use == U_PASS || use == U_SHOT;
	int v;
	if (kick)
		v = BASE_KICK + p.bonus[ST_KICK] + has_job(p, STRIKER) + lv_if(p, STRIKER, 2);   // 패스·슛 같은 힘
	else if (use == U_DEF)
		v = BASE_DEF + p.bonus[ST_DEF] + has_job(p, HUNTER) + lv_if(p, HUNTER, 2) - p.dmg;
	else
		v = move_base(p);
	return spent_out(p) ? 0 : std::max(0, v);   // 체력 0 = 스탯 0
}
int act_power(const Player &p, int use) { return power(p, use); }
// 판 위에서 쓰는 힘 = 수치 − 마커 잡기 (킥·무브 −1 · 3단계 −2 · 디펜스와 이미 쥔 홀드는 그대로 · 0 까지)
static int power(const State &s, const Player &p, int use) {
	const int v = power(p, use);
	return use == U_DEF ? v : std::max(0, v - mark_pow(s, p));
}
int act_power(const State &s, const Player &p, int use) { return power(s, p, use); }

// 범위 = 기본 + 직업 범위(캐논 킥 — 패스·슛 · 스프린터 무브 — +1 · 3단계 +1 더) − 마커 잡기 (−1 · 2단계부터 −2 · 늘 1 이상)
// 타워 3단계에게 주는 패스 +1 은 받을 사람이 정해진 셈이라 pass_range 가 더한다

int act_range(const State &s, const Player &p, int want) {
	int r = want == C_MOVE ? BASE_MOVE + has_job(p, SPRINTER) + lv_if(p, SPRINTER, 3) : BASE_KICK + has_job(p, STRIKER) + lv_if(p, STRIKER, 3);
	r -= mark_lv(s, p);   // 마커 −1·−2 (하한 1)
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

// 배치 = 자기 진영 어디든 (자기 골대 칸 포함)
static bool place_tile_ok(const State &s, int team, V2 t) {
	return is_own_half(team, t) && spot_free(s, t) && (!is_goal(t) || is_goal_of(team, t));
}

// 지금 디펜스 (화면 D · 헌터 포함) — 존·태클·몸 통과가 모두 이 값으로 겨룬다 (12-15)
int def_now(const Player &p) { return power(p, U_DEF); }

// 존이 켜졌나 (12-27 대표님 · 태세 없음): 공 없는 팀 · 체력 1 이상이면 늘
bool zone_on(const State &s, const Player &p) { return p.placed() && p.team != s.ball_team() && !spent_out(p); }

// 곁(앞뒤좌우)에 2단계 이상 우리 엔진이 섰나 (12-30 대표님) = 그 자리에서 시작하는 행동에 체력이 안 듦 (pay)
// 엔진 자신은 아님 · 엔진 체력이 0 이면 꺼짐 · 골대 칸도 보통 칸 · 엔진이 공을 쥐어도 켜짐
static bool eng_near(const State &s, const Player &p) {
	for (const Player &q : s.players)
		if (q.uid != p.uid && q.team == p.team && lv_if(q, ENGINE, 2) && q.placed() && p.placed() && next_to(q, p))
			return true;
	return false;
}

// 우리 차례 시작: 체력 +1 (spec 3.6) — 지난 우리 차례에 쉰 선수 · 경기 첫 차례는 회복 없음
static void turn_start(State &s, int team) {
	for (Player &p : s.players) {
		if (p.team != team)
			continue;
		if (p.position >= 0 && s.tturn[team] > 0 && !p.acted)
			p.fat = std::max(0, p.fat - REST_TURN);
		p.acted = 0;
	}
	s.tturn[team] += 1;
	g_met = 0;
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
		turn_start(s, s.turn_team);
	} else {
		s.turn_team = placement_team(s);
	}
}

// 성 금지 (12-27 대표님): 어느 선수든 상하좌우가 모두 판 끝이나 자기 팀 선수로 막히게 되는 행동은 못 둔다 (상대가 선 면·빈 면이 하나라도 있으면 성이 아님)
// u 를 to 로 옮겨 놓고 본다 (u −1 = 지금 판 그대로) · 골대 두 칸 = 한 자리
static bool walled(const State &s, const Player &p, int u, V2 to) {
	const V2 at = p.uid == u ? to : p.pos;
	const bool g = is_goal_of(p.team, at);
	for (int k = 0; k < (g ? GOAL_N : 1); k++)
		for (const V2 &d : DIRS) {
			const V2 t = (g ? goal_tile(p.team, k) : at) + d;
			if (!in_bounds(t) || (g && is_goal(t)))
				continue;
			bool own = false;
			for (const Player &q : s.players)
				own = own || (q.team == p.team && q.uid != p.uid && (q.placed() || q.uid == u) && spot(q.uid == u ? to : q.pos) == spot(t));
			if (!own)
				return false;
		}
	return true;
}
static bool any_wall(const State &s, int team, int u = -1, V2 to = V2{}) {
	for (const Player &p : s.players)
		if ((team < 0 || p.team == team) && (p.placed() || p.uid == u) && walled(s, p, u, to))
			return true;
	return false;
}
static int place_uid(const State &s, int team, int slot) {   // 이 자리(slot)로 지금 놓일 선수
	return !s.redeploy ? next_free_uid(s, team) : slot == SLOT_PROSPECT ? unplaced_extra(s, team) : unplaced_with(s, team, slot_pos(slot));
}
static bool do_place(State &s, int slot, V2 t) {
	if (s.phase != PLACEMENT || slot < 0 || slot > SLOT_PROSPECT)
		return false;
	int team = placement_team(s);
	if (team < 0 || !slot_open(s, team, slot) || !place_tile_ok(s, team, t))
		return false;
	const int uid = place_uid(s, team, slot);
	if (uid < 0 || any_wall(s, team, uid, t))
		return false;
	commit_place(s, uid, s.redeploy ? s.players[uid].position : slot_pos(slot), t);
	return true;
}

static void refresh_if_stuck(State &s);
constexpr int STUCK_MAX = 24;   // 두 팀이 잇달아 못 둔 차례 — 이만큼이면 체력은 이미 다 참 (안전장치)

// 골 뒤: 두 팀 모두 경기 시작 대형 · 공·가담을 비우고 경기 시작처럼 — 넣은 팀이 공 없이 먼저, 실점한 팀이 그다음 차례에 킥오프 (먼저 두면 바로 득점)
static void restart_half(State &s, int scorer) {
	for (Player &p : s.players) {
		p.pos = s.half_pos[p.uid];
		p.placed_order = s.half_order[p.uid];
		p.wear = 0;
		if (p.team != scorer)
			p.dmg = 0;   // 골을 먹힌 팀만 깎인 디펜스가 돌아온다 (넣은 팀은 그대로)
	}
	s.ball_owner = -1;
	s.pass_from = -1;
	s.keeper = -1;
	s.hold = 0;
	s.touch_team = -1;
	s.touch_mask = 0;
	s.first_team = scorer;   // first_team = 공 없는 쪽 (kickoff_turn 은 그 상대 차례)
	s.role[scorer] = R_DEF;
	s.role[opponent(scorer)] = R_ATK;
	s.turn_team = scorer;
	s.mk[0] = s.mk[1] = s.mk[2] = 0;
	sync_marks(s);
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
		p.lv = family_of(p.position) >= 0 ? std::max(1, std::min(3, bonus[i][GW_LV])) : 0;   // 직업 단계 (0 으로 주면 1단계 · 2 · 3)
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

// 경기 끝 = 먼저 2골 넣은 팀 승 · 또는 두 팀 합 TURN_CAP 차례가 되면 골 많은 팀 승 · 같으면 골든골(s.golden — 게임·자가학습 같음 · 자가학습은 500차례 상한에 golden 을 꺼 무승부 winner −1 · gen3 CF_GOLD_CAP)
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

static void next_turn(State &s) {
	s.used = 0;
	s.turn_count += 1;
	if (clock(s))
		return;
	s.turn_team = opponent(s.turn_team);
	turn_start(s, s.turn_team);
}
void end_turn(State &s) {
	if (s.phase != PLAY)
		return;
	next_turn(s);
	refresh_if_stuck(s);
}

static void enumerate_raw(const State &s, std::vector<Action> &out, bool any = false, int only = -1);
static bool can_act(const State &s, const Player &p);

// 둘 수가 하나라도 있나 — 거의 늘 있다(빈 곁 칸으로 한 걸음). 빠른 길 먼저 보고, 애매하면 수 목록을 다 만든다
static bool any_action(const State &s) {
	const bool ko = kickoff_turn(s);
	for (const Player &p : s.players) {
		if (s.used & USED_FREE)
			break;
		if (ko || p.uid == s.ball_owner || !can_act(s, p) || has_job(p, TITAN))   // 공 임자의 한 걸음은 존에 질 수 있다 = 수 목록으로 · 골키퍼 먼저면 그 선수만 (그 선수가 못 두면 동료)
			continue;
		for (const V2 &d : DIRS) {
			const V2 t = p.pos + d;
			if (in_bounds(t) && !player_at(s, t) && !is_goal(t) && !any_wall(s, p.team, p.uid, t))
				return true;   // 한 걸음
		}
	}
	std::vector<Action> v;
	enumerate_raw(s, v, true);   // 비어 있나만
	return !v.empty();
}

// 둘 수가 없으면 그 차례는 저절로 끝 (차례 끝 수는 없다)
static void refresh_if_stuck(State &s) {
	for (int empty = 0; s.phase == PLAY && !any_action(s); next_turn(s)) {
		if (s.used) {   // 이미 하나 두고 남은 것이 없음 = 보통 차례 끝
			empty = 0;
			continue;
		}
		if (++empty > STUCK_MAX) {   // 안전장치 — 아무도 못 두는 채로 끝없이 돌지 않게 지금 끝낸다. 골 많은 팀 승 · 같으면 골든골 판(실제 경기 = 무승부 없음)은 공 가진 팀 승 [임시] · 아니면 비김
			s.phase = GAME_OVER;
			s.winner = s.goals[HOME] != s.goals[AWAY] ? (s.goals[HOME] > s.goals[AWAY] ? HOME : AWAY)
					: !s.golden ? -1
					: s.ball_owner >= 0 ? s.ball_team() : opponent(s.first_team);   // 킥오프 전 = 찰 팀
			return;
		}
	}
}

static void zone_ball(State &s);
static thread_local bool g_peek = false;   // 칸만 보는 시늉 (wall_move) — 행동 뒤 차례 넘김을 안 한다 (넘긴 차례의 타이탄이 또 시늉해 끝없이 불어난다)

// 행동 하나 끝: 밀려 들어온 공 임자의 존 경합 · 남은 행동이 없으면 차례 끝 (공 가진 팀 = 공 없는 행동 1 + 공 행동 1 · 공 없는 팀 = 공 없는 행동 1 — spec 3.3)
// 태클로 공을 얻으면 공 행동이 아직 남아 있으니 이어서 둔다 · 공 행동으로 공을 잃어도 공 없는 행동은 남는다
static void after_action(State &s) {
	g_act = -1;
	if (g_peek)
		return;
	zone_ball(s);
	sync_roles(s);
	sync_marks(s);
	refresh_if_stuck(s);
}

// ---------- 존 · 경합 ----------

// 스크린: 존 칸에 공 없는 상대(체력 1 이상)가 서 있는 동안 그 칸만 존이 아니다 — 나머지 존 칸·태클은 그대로 · 그 상대가 떠나거나 공을 받으면 그 칸도 바로 다시 존
static bool screen_tile(const State &s, int team, V2 t) {
	const Player *q = player_at(s, spot(t));
	return q && q->team != team && q->uid != s.ball_owner && !spent_out(*q);
}

// 존 칸 = 곁 네 칸 (헌터 3단계 = 여덟 칸) — 공 없는 팀만 (수치 0 이어도 존). 판 밖·자기 골대 칸은 빠진다 (상대 골대 칸 = 보통 칸 — 거기서 공을 쥐거나 받는 선수도 보통 공 임자 · 대표님 12-15)
static bool own_goal(const Player &p, V2 t) { return is_goal_of(p.team, t); }
// scr = 스크린 칸 뺌 (보통). false = 받는 칸 — 공을 받는 순간 그 선수는 스크린이 아니므로 존이 살아 있다
static bool near8(const Player &a, const Player &b) {   // 대각까지 곁 (골대 = 두 칸 어느 쪽이든)
	for (int i = 0; i < (in_goal(a) ? GOAL_N : 1); i++)
		for (int j = 0; j < (in_goal(b) ? GOAL_N : 1); j++) {
			const V2 x = in_goal(a) ? goal_tile(a.team, i) : a.pos, y = in_goal(b) ? goal_tile(b.team, j) : b.pos;
			if (std::max(std::abs(x.x - y.x), std::abs(x.y - y.y)) == 1)
				return true;
		}
	return false;
}
static bool wide(const Player &p) { return lv_if(p, HUNTER, 3); }   // 헌터 3단계 = 존·태클 8방 (12-27 대표님)
static bool tackle_near(const Player &p, const Player &h) { return wide(p) ? near8(p, h) : next_to(p, h); }
static int zone_tiles_x(const State &s, const Player &p, V2 out[ZONE_N], bool scr) {
	if (!zone_on(s, p))
		return 0;
	int n = 0;
	if (const Player *b = scr_by(s, p)) {   // 네 칸 모두 꺼짐 · 스크리너가 그 자리에서 공을 받는 길 끝만 다시 존
		if (!scr)
			out[n++] = b->pos;   // 곁 = 존 칸 안
		return n;
	}
	static constexpr V2 D8[8] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };   // 앞 넷 = DIRS
	const int nd = wide(p) ? 8 : 4;
	for (int k = 0; k < (in_goal(p) ? GOAL_N * nd : nd); k++) {
		const V2 t = (in_goal(p) ? goal_tile(p.team, k / nd) : p.pos) + D8[k % nd];
		if (std::find(out, out + n, t) != out + n)
			continue;   // 골대 두 칸의 대각이 겹침
		if (in_bounds(t) && !own_goal(p, t) && !(scr && screen_tile(s, p.team, t)))
			out[n++] = t;
	}
	return n;
}
int zone_tiles(const State &s, const Player &p, V2 out[ZONE_N]) { return zone_tiles_x(s, p, out, true); }

static bool in_zone(const State &s, const Player &p, V2 t, bool scr = true) {
	V2 z[ZONE_N];
	const int n = zone_tiles_x(s, p, z, scr);
	for (int i = 0; i < n; i++)
		if (spot(z[i]) == spot(t))   // 골대 두 칸 = 한 자리
			return true;
	return false;
}

// 존 겹침: 한 칸에 존이 여럿이면 수비수마다 차례로 겨룬다. 순서 = 센 존부터 → 먼저 놓인 선수.
// 공은 처음 진 수비수가 갖는다
static bool zone_before(const Player &a, const Player &b) {
	if (def_now(a) != def_now(b))
		return def_now(a) > def_now(b);
	return a.placed_order < b.placed_order;
}

static int zone_list(const State &s, int team, V2 t, int out[PER_TEAM], bool scr = true) {   // 칸 t 를 존으로 덮는 team 수비수 (겨루는 순서)
	int n = 0;
	for (const Player &q : s.players)
		if (q.team == team && in_zone(s, q, t, scr))
			out[n++] = q.uid;
	std::sort(out, out + n, [&](int a, int b) { return zone_before(s.players[a], s.players[b]); });
	return n;
}

// 경합: 동점이면 공 쪽이 이긴다 — 존(공 힘 ≥ 디펜스) · 태클(홀드 ≥ 태클 힘이면 지킴) · 슛(남은 힘 ≥ 골대 체력 = 골)
static inline bool ball_wins(int ball, int def) { return ball >= def; }

// 존 경합: 공 든 쪽이 그 칸의 수비수 디펜스에 건다 (협동 수비 없음) · 진 수비수의 존은 그대로 (이긴 수비수는 공을 뺏는다 — 부르는 쪽)
static bool zone_contest(State &s, const Player &atk, int atk_val, int du, V2 tile, int dv) {
	const bool win = ball_wins(atk_val, dv);
	emit({ 0, atk.uid, du, tile, atk_val, dv, win ? 1 : 0, {} });
	if (win)
		s.players[atk.uid].wear += HOLD_WEAR;
	return win;
}

// 스크린 표시: 공 가진 팀의 공 없는 선수가 이동으로 존이 켜진 상대 곁에 멈추면 사건 5 (a 스크린 선수 · b 곁 수비 · at 칸 · va·vb 0 · win 1) — 수비수마다 하나.
// 풀지 않고 표시만 — 그 칸 존은 서 있는 동안 저절로 빠진다 (zone_tiles)
static void arrive_screen(State &s, int uid) {
	const Player &p = s.players[uid];
	if (s.ball_owner == uid || s.ball_owner < 0 || s.ball_team() != p.team || stam(p) < 1)   // 마지막 체력으로 왔으면 스크린이 아니다
		return;
	for (Player &q : s.players)
		if (q.team != p.team && zone_on(s, q) && next_to(q, p))
			emit({ 5, uid, q.uid, p.pos, 0, 0, 1, {} });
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
// 「깎인 힘 합」(spent)만 센다: 처음 힘 ≥ need 면 모두 이김 · 남은 힘 = 처음 힘 − spent (하한 0). 존 하나 · 몸 하나 = 1 (공 없는 이동의 몸 = 0).
// 동점 = 공 가진 팀 (존은 늘 공 쪽 · 공 없는 팀 선수가 공 가진 팀 몸을 지나면 더 커야 함)
struct Foe {
	const State *s;
	bool zone;   // true = 공 길(드리블·땅볼 패스·슛 — 존 경합) · false = 공 없는 이동 (몸만)
	int uid, val;   // val = 처음 힘
	int use = -1;   // 땅 위 행동 (< 0 = 공중볼)
};

struct Run {
	int need = 0, spent = 0;
	unsigned met = 0;   // 이미 겨룬 수비수 (존은 수비수마다 한 번 · 몸을 지나간 적은 풀려 존도 없다)
	int pk = 0;         // 1 = 픽 앤 롤 칸을 지남 (그 행동 힘 +1 · Tiles.pr)
};

static bool body_wins(const State &s, int team, int val, int ph) { return val > ph || (val == ph && s.ball_team() == team); }

// 칸 표 (한 번 만들어 길마다 쓴다): 적의 몸 · 그 칸 존 수비수(겨루는 순서) · 선수마다 지금 디펜스
struct Tiles {
	signed char body[NT], nz[NT], zl[NT][PER_TEAM];
	signed char nzf[NT], zlf[NT][PER_TEAM];   // 받는 칸(길 끝)용 — 스크린 칸도 존
	int dn[PLAYERS];   // 지금 디펜스 (def_now) — 존·몸 같은 값
	int strict;   // 1 = 공 없는 팀이 지나감 (몸 동점 = 짐)
	int cost;     // 몸 하나를 지날 때 깎이는 힘 (공 길 1 · 이동 0)
	bool pr[NT];  // 픽 앤 롤 칸 (3단계 스크리너 곁 — 이동·드리블만 · pick_tiles)
	int anypr;    // pr 칸이 하나라도 있나 (가지치기: 앞으로 +1 이 붙을 수 있음)
};

// 픽 앤 롤 (스크리너 3단계 · 12-27 대표님): 스크린 중인(곁에 존이 켜진 상대) 우리 스크리너가 선 칸을 지나는 드리블·땅볼 패스·땅볼 슛 = 힘 +1 (그 스크리너가 받는 패스 ×)
static int pick_tiles(const State &s, int uid, int use, bool out[NT]) {
	std::memset(out, 0, NT);
	int n = 0;
	if (use != U_DRIBBLE && use != U_PASS && use != U_SHOT)
		return 0;
	const Player &me = s.players[uid];
	for (const Player &q : s.players) {
		if (q.uid == uid || q.team != me.team || !q.placed() || q.uid == s.ball_owner || !lv_if(q, SCREENER, 3))
			continue;
		for (const Player &e : s.players)
			if (e.team != q.team && zone_on(s, e) && next_to(q, e)) {
				out[idx(q.pos)] = true, n++;
				break;
			}
	}
	return n;
}
static int pick_bonus(const State &s, int uid, int use, const std::vector<V2> &path) {
	bool pr[NT];
	if (!pick_tiles(s, uid, use, pr))
		return 0;
	for (const V2 &t : path)
		if (in_bounds(t) && pr[idx(t)] && t != path.back())
			return 1;
	return 0;
}

// 골대 칸 = 공·사람이 지나가는 보통 칸 · 하나뿐인 예외 = 슛의 길 (상대 골대는 슛의 끝으로만 · 대표님 확정 12-16)
static bool thru_of(const Foe &f) { return f.use >= 0 && f.use != U_SHOT; }
// 슛은 골대 선수와 골대에서 한 번만 겨룬다 — 그 선수의 존에서 막든 골대에서 막든 같은 결과 (디펜스 −1 · 막은 선수만 움직임)
static bool own_goal_save(const Foe &f) { return f.use == U_SHOT; }
static void make_tiles(const State &s, const Player &me, bool zone, Tiles &T, bool thru = false, bool save = false, int use = -1) {
	struct Kick {
		explicit Kick(int u) { g_kick = u; }
		~Kick() { g_kick = -1; }
	} kick(zone && s.ball_owner < 0 ? me.uid : -1);
	T.anypr = pick_tiles(s, me.uid, use, T.pr) > 0;
	std::memset(T.body, -1, sizeof(T.body));
	std::memset(T.nz, 0, sizeof(T.nz));
	std::memset(T.nzf, 0, sizeof(T.nzf));
	T.strict = s.ball_team() == me.team ? 0 : 1;
	T.cost = zone ? HOLD_WEAR : 0;   // 몸 통과 −1 은 공을 가진 힘(드리블·패스·슛)만 — 공 없는 이동은 그냥 지나감 (12-27 대표님)
	int dl[PLAYERS], nd = 0;
	for (const Player &q : s.players) {
		if (q.team == me.team) {   // 겨루는 것은 적뿐
			T.dn[q.uid] = 0;
			continue;
		}
		T.dn[q.uid] = def_now(q);
		if (!q.placed())
			continue;
		if (q.team != me.team) {
			if (zone && ghost(s, q))
				;   // 스크리너 2단계 — 몸도 못 막음
			else if (!is_goal(q.pos))
				T.body[idx(q.pos)] = (signed char)q.uid;
			else if (thru)
				for (int j = 0; j < GOAL_N; j++)
					T.body[idx(goal_tile(q.team, j))] = (signed char)q.uid;
			V2 zz[ZONE_N];
			if (zone && !(save && is_goal(q.pos)) && zone_tiles_x(s, q, zz, false) > 0)
				dl[nd++] = q.uid;
		}
	}
	std::sort(dl, dl + nd, [&](int a, int b) { return zone_before(s.players[a], s.players[b]); });
	for (int i = 0; i < nd; i++) {
		V2 z[ZONE_N];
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
	r.pk |= T.pr[i] && !last ? 1 : 0;   // 새 능력 = 지나가야 (그 스크리너가 받는 패스 ×)
	const int nzi = last ? T.nzf[i] : T.nz[i];   // 길 끝 = 공을 받는 칸 — 그 선수 스크린은 받는 순간 끝
	if (nzi) {
		for (int k = 0; k < nzi; k++) {
			const int du = last ? T.zlf[i][k] : T.zl[i][k];
			if (r.met >> du & 1u)
				continue;
			r.met |= 1u << du;
			const int dv = T.dn[du];
			if (dv > 0)   // 디펜스 0 은 늘 이김 (남은 힘은 0 아래로 안 감)
				r.need = std::max(r.need, r.spent + dv);   // 동점 = 공 (ball_wins)
			r.spent += HOLD_WEAR;
		}
	}
	const int q = T.body[i];
	if (q >= 0 && !(r.met >> q & 1u)) {   // 한 길에서 같은 수비수와는 한 번만 (존에서 이미 만났으면 몸은 그냥 지남)
		if (T.dn[q] + T.strict > 0)
			r.need = std::max(r.need, r.spent + T.dn[q] + T.strict);   // body_wins
		r.spent += T.cost;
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
		make_tiles(*f->s, f->s->players[f->uid], f->zone, own, thru_of(*f), own_goal_save(*f), f->use), T = &own;
	const Run r = run_path(*T, p);
	const int v = f->val + r.pk;
	k.lose = r.need > v;
	k.left = k.lose ? 0 : -std::max(0, v - r.spent);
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

// from → dest 의 땅 위 길 모두 (12-27 대표님 「공과 사람 자유」): 상하좌우 한 칸씩 · 범위 안 · 같은 칸 두 번 × — need_map 과 같은 길들.
// thru = 골대 칸을 지나갈 수 있나 (슛은 끝으로만) · goal_dest = 끝으로만 되는 골대
static void all_paths(V2 from, V2 dest, int max_steps, V2 goal_dest, bool thru, std::vector<std::vector<V2>> &out) {
	out.clear();
	if (from == dest || manhattan(from, dest) > max_steps || (dest != goal_dest && is_goal(dest) && !thru))
		return;
	bool used[NT] = {};
	used[idx(from)] = true;
	std::vector<V2> p;
	auto go = [&](auto &&self, V2 at) -> void {
		for (const V2 &d : DIRS) {
			const V2 t = at + d;
			if (!in_bounds(t) || used[idx(t)] || manhattan(t, dest) > max_steps - int(p.size()) - 1)
				continue;
			if (t != dest && (t == goal_dest || (is_goal(t) && !thru)))
				continue;
			p.push_back(t);
			if (t == dest)
				out.push_back(p);
			else
				used[idx(t)] = true, self(self, t), used[idx(t)] = false;
			p.pop_back();
		}
	};
	go(go, from);
}

// 엔진이 고르는 기본 길 (안 그린 길·AI 기본값): 이기는 길 가운데 PathKey 가 가장 작은 길 (지는 길은 버린다). f = 경합 보기 또는 null(경합 없는 행동)
static std::vector<V2> best_path(V2 from, V2 dest, int max_steps, const Foe *f, V2 goal_dest) {
	std::vector<std::vector<V2>> c;
	all_paths(from, dest, max_steps, goal_dest, f && thru_of(*f), c);
	Tiles T;
	if (f && !c.empty())
		make_tiles(*f->s, f->s->players[f->uid], f->zone, T, thru_of(*f), own_goal_save(*f), f->use);
	int best = -1;
	PathKey bk;
	for (size_t i = 0; i < c.size(); i++) {
		const PathKey k = path_key(f, c[i], f ? &T : nullptr);
		if (!k.lose && (best < 0 || key_less(k, c[i], bk, c[size_t(best)])))
			best = int(i), bk = k;
	}
	return best < 0 ? std::vector<V2>() : c[size_t(best)];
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
		if ((t == goal_dest ? i + 1 != p.size() : is_goal(t) && !thru))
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

static const bool no_wall[NT] = {};

// 벽 없는 넓이 우선 칸 순서 (reach 와 같은 순서 — 먼 칸일수록 뒤라 앞에서부터 n 걸음 안만 쓴다)
static const struct Grid {
	short near[NT][NT];   // near[칸][걸음] = 그 걸음 안 칸 수
	V2 order[NT][NT];
	Grid() {
		for (int i = 0; i < NT; i++) {
			const V2 v{ i % W, i / W };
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

// 이기는 길이 닿는 칸 (열거 — route 와 같은 판정): from 에서 rng 걸음 안 같은 칸 두 번 없는 길마다, 그 칸에서 끝날 때의 need(픽 앤 롤 +1 을 뺀 것) 최솟값 → need[] (못 닿음 = NO_WAY).
// 골대 칸은 end_goal 팀 골대만 끝으로 (슛 · 키퍼 돌아가기) · aim = 끝으로 볼 칸들(없으면 모든 칸 — 남은 걸음으로 못 닿으면 가지치기)
constexpr int NO_WAY = 1 << 20;
// pre = 이미 그린 앞 길 (화면 — 그 뒤로 이어지는 길만 · r0 = 앞 길의 경합 셈)
static void need_map(const Foe &f, V2 from, int rng, int end_goal, const V2 *aim, int na, int need[NT], const std::vector<V2> *pre = nullptr, const Run *r0 = nullptr) {
	const State &s = *f.s;
	const Player &me = s.players[f.uid];
	for (int i = 0; i < NT; i++)
		need[i] = NO_WAY;
	if (rng < 1)
		return;
	bool used[NT] = {}, want[NT] = {};
	for (int k = 0; k < na; k++)
		if (in_bounds(aim[k]))
			want[idx(aim[k])] = true;
	used[idx(from)] = true;
	Tiles T;
	make_tiles(s, me, f.zone, T, thru_of(f), own_goal_save(f), f.use);
	const bool thru = thru_of(f);
	auto go = [&](auto &&self, V2 at, int steps, const Run &r) -> void {
		for (const V2 &d : DIRS) {
			const V2 t = at + d;
			if (!in_bounds(t) || used[idx(t)])
				continue;
			const int i = idx(t);
			const bool ge = is_goal(t) && (end_goal < 0 || !is_goal_of(end_goal, t)), goal = is_goal(t) && !thru;
			if (ge && !thru)
				continue;
			if (!ge && (!na || want[i])) {
				Run e = r;
				run_tile(T, t, true, e);
				if (e.need <= f.val + e.pk)
					need[i] = std::min(need[i], e.need - e.pk);
			}
			if (goal || steps + 1 >= rng)
				continue;
			Run c = r;
			run_tile(T, t, false, c);
			if (c.need > f.val + (c.pk | T.anypr))   // 이미 짐 (픽 앤 롤 +1 은 아직 붙을 수 있음)
				continue;
			used[i] = true;
			self(self, t, steps + 1, c);
			used[i] = false;
		}
	};
	if (pre && !pre->empty()) {
		for (const V2 &x : *pre)
			used[idx(x)] = true;
		go(go, pre->back(), int(pre->size()), *r0);
		return;
	}
	go(go, from, 0, Run());
}

// 설 수 있는 칸 (판 위 빈 칸 · 골대 칸 × — 골대로 들어가기는 goal_ok)
static bool stand_ok(const State &s, V2 t) { return in_bounds(t) && !player_at(s, t) && !is_goal(t); }

// 골대로 들어감: 자기 골대만 · 비었을 때 (두 칸 = 한 자리) · 이미 골대 안이면 ×
static bool goal_ok(const State &s, const Player &p, V2 t) { return is_goal_of(p.team, t) && !in_goal(p) && spot_free(s, t); }

// 이동·드리블이 멈출 칸: 빈 칸(골대 칸 ×)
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

// 타이탄 밀기 (능력): 칸 at 에 선 타이탄이 방향 d 로 곁의 적을 1칸 바깥으로. step = 길의 몇 번째 칸에서 (0 부터).
// 겨루기 없이 무조건 · 밀 칸이 막히면(판 밖·사람·골대 — 그 적이 설 수 없는 칸 · keep 칸) 그 적만 그대로 · 골대 칸 선수는 안 밀림 (12-29)
// 3단계 [임시] = 연쇄 + 2칸: 그 방향으로 줄지어 붙은 적들을 한 칸씩 두 번 함께 민다 (맨 뒤 적 다음 칸이 막히면 거기서 멈춤 · 아군·골대 칸 선수가 뒤에 있으면 막힘)
// done = 이 이동에서 이미 민 적 (적마다 한 번 — 연쇄로 밀린 적도)
// 사건 6 = 밀기 (a = 타이탄 · b = 밀린 선수 · at 밀리기 전 칸 · va = step · vb 0 · win 늘 1) · 사건 1 = 밀린 칸
static void titan_push(State &s, const Player &p, V2 at, V2 d, V2 keep, int step, unsigned &done) {
	const Player *q = player_at(s, at + d);
	const auto can = [&](const Player *x) { return x && x->team != p.team && !is_goal(x->pos) && !(done >> x->uid & 1u); };
	if (!can(q))
		return;
	const bool chain = lv_if(p, TITAN, 3);
	int line[PER_TEAM], n = 0;   // 밀릴 적들 (앞 → 뒤)
	line[n++] = q->uid;
	for (V2 t = at + d + d; chain && in_bounds(t) && n < PER_TEAM; t = t + d) {
		const Player *b = player_at(s, t);
		if (!can(b))
			break;
		line[n++] = b->uid;
	}
	bool moved = false;
	for (int far = 0; far < (chain ? 2 : 1); far++) {
		bool ok = true;
		for (int k = n - 1; k >= 0 && ok; k--) {   // 맨 뒤부터 — 앞 적은 뒤 적이 비울 칸으로
			const Player &m = s.players[line[k]];
			const V2 to = m.pos + d;
			ok = to != keep && in_bounds(to) && !is_goal(to) && (k == n - 1 ? !player_at(s, to) : true);
		}
		if (!ok)
			break;
		if (!moved)
			for (int k = 0; k < n; k++)
				emit({ 6, p.uid, line[k], s.players[line[k]].pos, step, 0, 1, {} });
		for (int k = n - 1; k >= 0; k--)
			s.players[line[k]].pos = s.players[line[k]].pos + d;
		moved = true;
	}
	if (moved)
		for (int k = 0; k < n; k++) {
			done |= 1u << line[k];
			emit({ 1, line[k], -1, s.players[line[k]].pos, 0, 0, 0, {} });
		}
}
// 이동 하나의 밀기 (공을 쥔 타이탄은 안 밂): 1단계 = 도착 칸 곁의 적만 · 2단계부터 = 길 칸(출발 칸 빼고) 곁이던 적도 한 명씩, 적마다 한 번.
// 방향 = 도착 칸 곁의 적이면 도착 칸에서 바깥 · 아니면 마지막으로 곁이었던 길 칸에서 바깥 (12-29 대표님). 도착 칸으로는 밀지 않는다
// stop = false 길에서 미는 몫(2단계부터) · true 멈춘 칸 몫 — 그 사이에 자동 태클이 있다 (do_move) · done = 이 이동에서 이미 민 적
static void titan_walk(State &s, int uid, const std::vector<V2> &path, V2 end, bool stop, unsigned &done) {
	Player &p = s.players[uid];
	if (!has_job(p, TITAN) || s.ball_owner == uid)
		return;
	int n = 0;
	while (n < int(path.size()) && path[size_t(n)] != end)
		n++;
	if (n == int(path.size()))
		n--;   // 골대로 들어감 — 길 끝이 다른 골대 칸
	const auto at = [&](int k) { return k == n ? end : path[size_t(k)]; };
	for (int k = stop ? n : lv_if(p, TITAN, 2) ? 0 : n; k < n + (stop ? 1 : 0); k++) {
		p.pos = at(k);
		for (const V2 &d : DIRS) {
			const Player *q = player_at(s, at(k) + d);
			bool later = false;
			for (int j = k + 1; q && j <= n && !later; j++)
				later = manhattan(at(j), q->pos) == 1;
			if (!later)
				titan_push(s, p, at(k), d, end, k, done);
		}
	}
	p.pos = end;
}

// 길의 경합 (run_tile 과 같은 판정): 칸마다 ① 존(공 길만 · 그 칸 존 수비수와 차례로(zone_list) · 수비수마다 한 번)
// ② 적의 몸 = 남은 힘 : 그 적 지금 디펜스 (동점 = 공 가진 팀) — 이기면 −1 로 지나간다 (디펜스가 얼마든 — 존과 같음 · 공 없는 이동은 안 깎임). 존이 켜진 적은 존 경합 한 번만: 존에서 이미 겨뤘으면 몸은 그냥 지나고, 곁에서 바로 몸으로 들어서면 그 칸에서 존 경합.
// 남은 힘으로 다음과 겨룬다(val). 지는 길은 수가 아니므로(route) 지는 일은 상대 차례 경합뿐이지만, 지면 그 적이 공을 갖고(이긴 차이로 홀드) 끝 — 뺏긴 칸을 돌려준다 (끝까지 가면 UNSET).
// 사건 7 = 몸 통과 (a 지나간 선수 · b 몸 · at 칸 · va 내 힘 · vb 그 적 지금 디펜스 · win)
// part = 길이 아직 안 끝남 (겨룸 목록 duels — 끝 칸도 지나가는 칸): 1 드리블·패스 · 2 슛
static V2 run_zones(State &s, int uid, int &val, const std::vector<V2> &path, bool zone = true, int part = 0) {
	bool met[PLAYERS] = {};
	const int team = s.players[uid].team, opp = opponent(team);
	const bool shot = part ? part == 2 : is_goal_of(opp, path.back());   // 골대에서 끝나는 길 = 슛 (긋는 중의 드리블·패스는 골대 칸을 지나가는 것)
	const int gsave = zone && shot ? s.goalie(opp) : -1;   // 슛 = 골대 선수와는 골대에서만
	for (size_t k = 0; k < path.size(); k++) {
		const V2 t = path[k];
		int dl[PER_TEAM];
		const int nd = zone ? zone_list(s, opp, t, dl, part || k + 1 != path.size()) : 0;   // 길 끝(받는 칸) = 스크린 칸도 존
		for (int i = 0; i < nd; i++) {
			const int du = dl[i];
			if (met[du] || du == gsave)
				continue;
			met[du] = true;   // 이 칸에서 만난 수비수 — 이 길에서 다시 안 겨룸 (run_tile 과 같음)
			const int dv = def_now(s.players[du]);
			if (!zone_contest(s, s.players[uid], val, du, t, dv)) {
				take_ball(s, du);   // 수비수가 제 칸에서 공을 갖는다
				return t;
			}
			val = std::max(0, val - HOLD_WEAR);
		}
		const Player *q = is_goal(t) && shot ? nullptr : player_at(s, spot(t));
		if (q && q->team != team && !met[q->uid] && !(zone && ghost(s, *q))) {   // 한 길에서 같은 수비수와는 한 번만
			const int qu = q->uid, ph = def_now(*q);
			met[qu] = true;
			if (zone && zone_on(s, *q)) {   // 곁에서 바로 몸 칸으로 = 존 경합
				if (!zone_contest(s, s.players[uid], val, qu, t, ph)) {
					take_ball(s, qu);
					return t;
				}
				val = std::max(0, val - HOLD_WEAR);
				continue;
			}
			const bool win = body_wins(s, team, val, ph);
			emit({ 7, uid, qu, t, val, ph, win ? 1 : 0, {} });
			if (!win) {
				if (zone) {
					take_ball(s, qu);
				}
				return t;
			}
			if (zone)   // 공 없는 이동은 안 깎임
				val = std::max(0, val - HOLD_WEAR);
		}
	}
	return UNSET;
}

// ---------- 태클 (12-27·12-29 대표님): 공 없는 선수가 이동을 마쳤을 때 상대 공 임자 곁이면 저절로 · 안 움직이면 제자리 태클(A_TACKLE — 공 없는 행동 하나 · 체력 1) ----------
// 디펜스 > 홀드면 뺏음 · 아니면 공 임자 홀드 −1 (존은 그대로)
static void tackle_do(State &s, int tuid, int tv) {
	const Player &h = s.players[s.ball_owner];
	const int hv = hold_now(s);
	const bool win = !ball_wins(hv, tv) || spent_out(h);
	emit({ 0, tuid, h.uid, h.pos, tv, hv, win ? 1 : 0, {} });
	if (win) {
		take_ball(s, tuid);
	} else {
		s.hold = std::max(0, s.hold - HOLD_WEAR);   // 지킬 때마다 홀드 −1 — 지금 홀드과 다음에 얻는 홀드(wear) 모두 같은 1
		s.players[s.ball_owner].wear += HOLD_WEAR;
	}
}

static bool can_reach_ball(const State &s, const Player &p) {   // 곁(헌터 3단계 = 대각까지)에 상대 공 임자 · 골대 칸 선수는 태클 안 받음 (12-29) · 스크리너에게 막히지 않음
	return s.ball_owner >= 0 && s.players[s.ball_owner].team != p.team && !is_goal(s.players[s.ball_owner].pos) && tackle_near(p, s.players[s.ball_owner]) && !scr_by(s, p);
}

// ---------- 액션 ----------

// 골키퍼 먼저 (11-26 · 12-05 · 12-27 대표님): 공 임자가 자기 골대 칸에 있으면 그 팀은 그 선수의 공 행동(드리블·패스·슛)이 먼저이고 꼭 한다 — 공을 어떻게 얻었든 같다 · 공 행동을 쓴 뒤에는 풀림
// 그 선수가 둘 수 있는 공 행동이 하나도 없는 동안(체력 0 · 길 없음 — 까닭 무관)은 안 막는다: 동료가 공 없는 행동 1번 (12-28 대표님 「키퍼가 액션을 못하는 동안에는」)
static bool keeper_locked(const State &s, const Player &p) {
	if ((s.used & USED_BALL) || s.ball_owner < 0 || s.players[s.ball_owner].team != p.team || !is_goal_of(p.team, s.players[s.ball_owner].pos))
		return false;
	if (s.phase != PLAY || s.turn_team != p.team || !can_act(s, s.players[s.ball_owner]))
		return false;
	std::vector<Action> v;   // 수 목록 그대로 묻는다 (공 임자의 수 = 모두 공 행동) — 공 임자 쪽 셈은 이 함수를 다시 부르지 않는다
	enumerate_raw(s, v, true, s.ball_owner);
	return !v.empty();
}

// 한 선수가 여러 번 행동해도 된다 · 체력이 모자라면 행동 불가
static bool can_act(const State &s, const Player &p) {
	return s.phase == PLAY && p.placed() && p.team == s.turn_team && !spent_out(p) && !(p.uid != s.ball_owner && keeper_locked(s, p));
}

static bool may_carry(const State &s, const Player &p) {   // 공 임자 · 킥오프 차례면 킥오프 팀 누구나 (골대 안 선수도)
	return s.ball_owner == p.uid || (kickoff_turn(s) && p.team == s.turn_team);
}

// 엔진 3단계 「한 번 더」 (12-30 대표님): 하려는 종류의 행동이 아직 남아 있고(동료가 먼저 썼으면 못 함 — 수 자체가 막힌다) 체력이 2 이상이면 그 행동은 체력 2 를 쓰고 행동 수는 안 준다 · 한 차례 한 번 (공 행동·공 없는 행동 합쳐서) · 체력이 모자라면 보통 행동
static bool one_more(const State &s, const Player &p) { return lv_if(p, ENGINE, 3) && stam(p) >= 2 && !(s.used & USED_MORE); }

// 행동 값 = 체력 1 (엔진 한 번 더 = 2 · 2단계 엔진 곁에서 시작 = 0) · 「행동한 선수」 표시(다음 우리 차례 회복 없음 — turn_start). free = 공 없는 행동 (이동·태클)
static void pay(State &s, int uid, bool free = false) {
	Player &p = s.players[uid];
	if (s.keeper == p.team && uid == s.ball_owner)
		s.keeper = -1;   // 공을 쥔 골대 칸 선수가 행동 = 공을 손에서 뗌 (킥·드리블) · 그 선수가 못 둬 동료가 움직인 것은 아님
	const bool more = one_more(s, p);
	s.used |= more ? USED_MORE : free ? USED_FREE : USED_BALL;
	p.acted = 1, g_act = uid;
	if (!eng_near(s, p))   // 시작 자리 — 옮기기 전에 부른다
		p.fat += more ? 2 : 1;
}

// 골대 안 선수 = 두 출발 칸 어느 쪽에서든 — 힘이 많이 남는 길 (key_less)
static std::vector<V2> route_from(const Player &p, V2 dest, int rng, const Foe &f, V2 goal_dest) {
	V2 o[2];
	const int no = origins(p, o);
	std::vector<V2> path;
	for (int i = 0; i < no; i++) {
		std::vector<V2> c = route(o[i], dest, rng, &f, goal_dest);
		if (!c.empty() && (path.empty() || key_less(path_key(&f, c), c, path_key(&f, path), path)))
			path = c;
	}
	return path;
}

static bool do_move(State &s, int uid, V2 dest) {
	const Player &p = s.players[uid];
	if (!can_act(s, p) || (s.used & USED_FREE) || kickoff_turn(s) || s.ball_owner == uid || !move_dest_ok(s, p, dest))
		return false;
	const int rng = act_range(s, p, C_MOVE);
	const bool home = is_goal_of(p.team, dest);   // 골대로 들어감 — 두 칸 어느 쪽에 닿아도 된다 (골대 안 선수는 못 들어가니 출발 칸은 하나)
	const Foe f{ &s, false, uid, power(s, p, U_MOVE), U_MOVE };
	std::vector<V2> path;
	for (int j = 0; j < (home ? GOAL_N : 1); j++) {
		const V2 to = home ? goal_tile(p.team, j) : dest;
		std::vector<V2> c = route_from(p, to, rng, f, home ? to : UNSET);
		if (!c.empty() && (path.empty() || c.size() < path.size()))
			path = c;
	}
	if (path.empty())
		return false;
	int pow = f.val;
	if (home)
		dest = goal_tile(p.team, 0);   // 골대 안 = 대표 칸
	const int team = p.team;
	const V2 start = p.pos;
	emit({ 4, uid, -1, dest, pow, 0, 0, path });
	// 몸 통과(디펜스) 먼저, 이동을 마친 칸이 상대 공 임자 곁이면 늘 태클 (전부터 붙어 있었어도) · 공 가진 팀 선수가 상대 곁이면 스크린 표시
	pay(s, uid, true);
	run_zones(s, uid, pow, path, false);   // 공 없는 이동 = 존 무시 · 적의 몸만
	s.players[uid].pos = dest;
	// 차례 (12-29 대표님 「디펜스가 홀드보다 크면 태클로 뺏고 · 작으면 밀거나 잡고 + 홀드−1」): ① 길에서 밀기(타이탄 2단계) ② 멈춘 칸 곁 공 임자에게 태클 = 뺏거나 홀드 −1
	// ③ 못 뺏었으면 멈춘 칸에서 밀기(뺏은 타이탄은 공을 쥐어 안 밂) · 잡기(mark_target) ④ 밀려 들어간 존과 깎인 홀드로 겨룸(zone_ball)
	unsigned done = 0;
	titan_walk(s, uid, path, dest, false, done);
	s.players[uid].pos = dest;
	if (can_reach_ball(s, s.players[uid]))
		tackle_do(s, uid, def_now(s.players[uid]));
	titan_walk(s, uid, path, dest, true, done);
	arrive_screen(s, uid);
	if (path.size() >= 3 && (dest.x - start.x) * forward_dir(team) > 0)
		rep_add(s, uid, REP_MOVE3);
	after_action(s);
	return true;
}

static bool do_dribble(State &s, int uid, V2 dest) {
	const Player &p = s.players[uid];
	if (!can_act(s, p) || !may_carry(s, p) || !stand_ok(s, dest))
		return false;   // 골대 안 선수는 드리블해 나와도 된다 (드리블로 골대에 들어가지는 않는다)
	const Foe f{ &s, true, uid, power(s, p, U_DRIBBLE), U_DRIBBLE };
	const std::vector<V2> path = route_from(p, dest, act_range(s, p, C_MOVE), f, UNSET);
	if (path.empty())
		return false;
	int pow = f.val + pick_bonus(s, uid, U_DRIBBLE, path);   // 픽 앤 롤 +1
	const int team = p.team;
	const V2 from = p.pos;
	emit({ 4, uid, -1, dest, pow, 0, 0, path });
	if (s.ball_owner == -1)
		set_owner(s, uid);   // 킥오프 — 이 선수가 공을 갖고 시작한다
	pay(s, uid);
	const V2 cut = run_zones(s, uid, pow, path);
	const V2 end = cut == UNSET ? path.back() : cut;
	s.players[uid].pos = end;
	if (s.ball_owner != uid) {   // 드리블 끝 — 공을 쥔 타이탄은 안 밂 (뺏겼으면 멈춘 칸까지의 길)
		std::vector<V2> walked;
		for (const V2 &t : path) {
			walked.push_back(t);
			if (t == end)
				break;
		}
		unsigned done = 0;
		for (bool stop : { false, true })
			titan_walk(s, uid, walked, end, stop, done);
	}
	if (s.ball_owner == uid) {
		s.hold = own_hold(s.players[uid]);   // 이 드리블에서 견딘 경합도 버틴 횟수에 든다
		if ((end.x - from.x) * forward_dir(team) > 0)
			rep_add(s, uid, REP_FWD_DRIBBLE);
	}
	after_action(s);
	return true;
}

// 패스 받을 칸 = 동료(나 아님) 칸뿐 — 오프사이드·빈 칸 패스 없음 · 골대 칸 동료도 보통 동료 (두 칸 어느 쪽이든 · 대표님 12-15)
static bool pass_dest_ok(const State &s, const Player &p, V2 t) {
	const Player *r = player_at(s, spot(t));
	return r && r->team == p.team && r->uid != p.uid
			&& r->uid != s.pass_from;   // 바로 주고받기 × — 나에게 준 선수에게 둘 다 제자리면 되돌려 주지 못함 (pass_from 은 공 임자 것 · 12-12)
}

// 골대(gteam 팀 골대 두 칸)로 차는 길 — 슛만: 범위 안 두 칸 가운데 안 지고 · 남은 힘이 큰 쪽 (path_key). 못 차면 빈 길.
// LONG_PASS_MIN 칸부터 공중볼 = 길 경합 없음 (골대 칸에는 존·몸이 없다)
static std::vector<V2> goal_route(const State &s, const Player &p, int gteam, V2 &goal, int &pow) {
	const int rng = act_range(s, p, C_KICK);
	std::vector<V2> best;
	PathKey bk;
	for (int k = 0; k < GOAL_N; k++) {
		const V2 g = goal_tile(gteam, k);
		if (g_path && !g_path->empty() && g_path->back() != g)
			continue;   // 그린 길(화면·outcome_paths) = 그 끝 골대 칸만
		const int d = manhattan(p.pos, g);
		const bool air = d >= LONG_PASS_MIN;
		const Foe f{ &s, true, p.uid, power(s, p, U_SHOT), air ? -1 : U_SHOT };
		std::vector<V2> path = air ? (d <= rng ? std::vector<V2>{ g } : std::vector<V2>()) : route(p.pos, g, rng, &f, g);
		if (path.empty())
			continue;
		const int pw = f.val + (air ? 0 : pick_bonus(s, p.uid, U_SHOT, path));
		const PathKey key = path_key(&f, path);
		if (best.empty() || key.lose < bk.lose || (key.lose == bk.lose && (key.left < bk.left || (key.left == bk.left && path.size() < best.size()))))
			best = path, bk = key, goal = g, pow = pw;
	}
	return best;
}

// 패스 범위 = 킥 범위 + 받는 동료가 3단계 타워면 +1 (12-25)
static int tower_to(const State &s, const Player &p, V2 t) {
	const Player *r = in_bounds(t) ? player_at(s, spot(t)) : nullptr;
	return r && r->team == p.team && r->uid != p.uid && lv_if(*r, TOWER, 3) ? 1 : 0;
}
static int pass_range(const State &s, const Player &p, V2 t) { return act_range(s, p, C_KICK) + tower_to(s, p, t); }

// 패스의 공 길: LONG_PASS_MIN 칸 이상 = 공중볼(떨어지는 칸만 경합), 아니면 땅볼 길. 못 차면 빈 길 · pow = 그 길의 처음 힘
static std::vector<V2> kick_path(const State &s, const Player &p, V2 dest, int &pow) {
	const int rng = pass_range(s, p, dest);
	V2 at;
	const int dist = pass_dist(p, dest, &at);   // 골대 = 가까운 골대 칸에서 · 가까운 골대 칸으로
	if (dist > rng)
		return {};
	if (dist >= LONG_PASS_MIN) {   // 공중볼 = 떨어지는 칸 존만 — 지면 수가 아니다 (이기는 길만)
		const Foe f{ &s, true, p.uid, power(s, p, U_PASS) };
		pow = f.val;
		return path_key(&f, { at }).lose ? std::vector<V2>() : std::vector<V2>{ at };
	}
	const Foe f{ &s, true, p.uid, power(s, p, U_PASS), U_PASS };
	V2 e[GOAL_N];
	const int ne = ends_of(p, dest, e);
	std::vector<V2> path;
	for (int k = 0; k < ne; k++) {
		std::vector<V2> c = route_from(p, e[k], rng, f, ne > 1 ? e[k] : UNSET);
		if (!c.empty() && (path.empty() || key_less(path_key(&f, c), c, path_key(&f, path), path)))
			path = c;
	}
	pow = path.empty() ? 0 : f.val + pick_bonus(s, p.uid, U_PASS, path);
	return path;
}

static bool do_pass(State &s, int uid, V2 dest) {
	const Player &p = s.players[uid];
	if (!can_act(s, p) || !may_carry(s, p) || !pass_dest_ok(s, p, dest))
		return false;
	dest = spot(dest);   // 골대 = 대표 칸
	const bool aerial = pass_dist(p, dest) >= LONG_PASS_MIN;
	int pow = 0;
	std::vector<V2> path = kick_path(s, p, dest, pow);
	if (path.empty())
		return false;
	const int ru = player_at(s, dest)->uid;
	emit({ 4, uid, -1, dest, pow, aerial ? 1 : 0, 0, path });
	if (s.ball_owner == -1)
		set_owner(s, uid);
	pay(s, uid);
	if (run_zones(s, uid, pow, path) == UNSET) {   // 안 끊김 — pow = 남은 힘
		set_owner(s, ru);
		s.pass_from = uid;      // 받은 선수 → 준 선수 되돌림 패스 × (둘 중 하나가 칸을 옮길 때까지 — apply_action)
	}
	after_action(s);
	return true;
}

// 슛을 막는 골대 체력 판정값 = 지금 골대 칸 선수의 디펜스(헌터 보탬 포함 · 깎인 양 dmg 뺌 — 존·몸과 같은 셈) · 비면 0
int goal_hp(const State &s, int team) {
	const int g = s.goalie(team);
	return g < 0 ? 0 : def_now(s.players[g]);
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
	pay(s, uid);
	if (run_zones(s, uid, pow, path) != UNSET) {   // 슛 길에서 끊김
		after_action(s);
		return true;
	}
	// 슛 길의 경합을 뚫고 골대에 닿았다 — 남은 힘 ≥ 골대 체력이면 골 (골대가 비면 체력 0 = 늘 골) · 아니면 그 선수 디펜스 −1 · 막힘
	const int keeper = opponent(team);
	const int gu = s.goalie(keeper);
	const int ghp = goal_hp(s, keeper);
	const bool scored = ball_wins(pow, ghp) || (gu >= 0 && (g_met >> gu & 1u));   // 이 슛이 이미 존에서 이긴 키퍼와는 다시 안 겨룸
	if (!scored) {   // 막힘 = 골대 칸 선수가 공을 쥔다 → 손에서 뗄 때까지 그 팀은 그 선수만 (킥·드리블)
		if (ghp > 0)   // 하한 0
			s.players[gu].dmg += HOLD_WEAR;
		take_ball(s, gu, false);
		s.keeper = keeper;
		emit({ 9, keeper, gu, goal, goal_hp(s, keeper), pow, 0, {} });
		// 사건 9 = 골대 칸 선수가 막음 (a = 그 팀 · b = 막은 선수 uid · at = 골대 칸 · va = 막은 뒤 남은 골대 체력 · vb = 슛 남은 힘)
		after_action(s);
		return true;
	}
	g_act = -1;
	s.goals[team] += 1;
	emit({ 2, team, pow, goal, pow, 0, 1, {} });
	s.used = 0;
	s.turn_count += 1;   // 넣은 팀의 차례는 여기서 끝
	if (!clock(s))
		restart_half(s, team);
	return true;
}

// 제자리 태클 = 공 없는 팀 · 이미 곁에 붙은 공 임자에게 · 공 없는 행동 하나 · 체력 1 (골대 칸에서도 같음)
static bool can_tackle(const State &s, const Player &p) {
	return can_act(s, p) && !(s.used & USED_FREE) && can_reach_ball(s, p);
}

static bool do_tackle(State &s, int uid, V2 dest) {
	if (dest != s.players[uid].pos || !can_tackle(s, s.players[uid]))
		return false;
	pay(s, uid, true);
	tackle_do(s, uid, def_now(s.players[uid]));
	after_action(s);
	return true;
}

// 존 경합은 공이나 공 임자가 존 칸으로 **들어올 때만** — 드리블·패스 길은 run_zones 가 센다. 여기는 남은 하나: 밀려서 존 칸에 들어온 공 임자 (이 수 앞에도 공 임자였고 칸이 바뀜).
// 공 쪽 힘 = 홀드 · 동점 = 공. 이 수에서 이미 겨룬 선수는 다시 안 겨룸. 이기면 홀드 −1 · 지면 수비수가 공을 갖고 끝 (뺏은 순간은 새 경합 없음)
static void zone_ball(State &s) {
	while (s.phase == PLAY && s.ball_owner >= 0 && s.ball_owner == g_owner0 && s.players[s.ball_owner].pos != g_pos0) {
		const Player &h = s.players[s.ball_owner];
		int dl[PER_TEAM], du = -1;
		const int nd = zone_list(s, opponent(h.team), h.pos, dl);
		for (int i = 0; i < nd && du == -1; i++)
			if (!(g_met >> dl[i] & 1u))
				du = dl[i];
		if (du == -1)
			return;
		if (!zone_contest(s, h, hold_now(s), du, h.pos, def_now(s.players[du])) || spent_out(h)) {
			take_ball(s, du);
			return;
		}
		s.hold = std::max(0, s.hold - HOLD_WEAR);   // 태클과 같음 (닳음은 zone_contest 가 셈)
	}
}

static bool do_end(State &s, int uid);
static bool apply_one(State &s, const Action &a) {
	const bool u = a.uid >= 0 && a.uid < PLAYERS;
	if (s.phase == PLAY && u && (s.used & USED_BALL) && (a.t == A_DRIBBLE || a.t == A_PASS || a.t == A_SHOT))
		return false;   // 공 행동은 한 차례에 하나
	switch (a.t) {
		case A_PLACE: return do_place(s, a.uid, a.dest);
		case A_MOVE: return u && do_move(s, a.uid, a.dest);
		case A_DRIBBLE: return u && do_dribble(s, a.uid, a.dest);
		case A_PASS: return u && do_pass(s, a.uid, a.dest);
		case A_SHOT: return u && do_shot(s, a.uid);
		case A_TACKLE: return u && do_tackle(s, a.uid, a.dest);
		case A_END: return do_end(s, a.uid);
	}
	return false;
}

static bool apply_core(State &s, const Action &a);
thread_local unsigned long long g_work = 0;
bool apply_action(State &s, const Action &a) {
	g_work++;
	if (s.phase != PLAY)
		return apply_core(s, a);
	const int g0 = s.goals[0] + s.goals[1];
	if (!apply_core(s, a))
		return false;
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
	g_met = 0;
	const int pf = s.pass_from, ow = s.ball_owner;   // 주고받기 셈: 준 선수·받은 선수가 이 수에서 칸을 옮기면 끝 (이동·드리블·밀림 모두)
	const V2 pa = pf >= 0 ? s.players[pf].pos : V2{}, pb = ow >= 0 ? s.players[ow].pos : V2{};
	g_owner0 = ow, g_pos0 = pb;
	State bk;
	const bool chk = s.phase == PLAY && (a.t == A_MOVE || a.t == A_DRIBBLE);
	const size_t ne = g_events ? g_events->size() : 0;
	const int gs = s.goals[0] + s.goals[1];
	if (chk)
		std::memcpy(static_cast<void *>(&bk), &s, sizeof(State));
	const bool ok = apply_one(s, a);
	if (!ok)
		return false;
	if (chk && s.goals[0] + s.goals[1] == gs && any_wall(s, -1)) {   // 옮기거나 밀어서 성이 됨 = 둘 수 없는 수
		std::memcpy(static_cast<void *>(&s), &bk, sizeof(State));
		if (g_events)
			g_events->resize(ne);
		return false;
	}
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
	std::vector<std::vector<V2>> ways;
	if (a.t == A_SHOT) {   // 슛 = 골대 두 칸 모두 (한 칸만 보면 망이 있을 때 다른 칸을 못 고른다) · LONG_PASS_MIN 칸부터 = 공중 슛 길 하나
		for (int k = 0; k < GOAL_N; k++) {
			const V2 g = goal_tile(opponent(p.team), k);
			if (manhattan(p.pos, g) >= LONG_PASS_MIN)
				add(std::vector<V2>{ g });
			else {
				all_paths(p.pos, g, rng, g, false, ways);
				for (const std::vector<V2> &w : ways)
					add(w);
			}
		}
	} else {
		V2 e[GOAL_N];
		const int ne = ends_of(p, dest, e);   // 골대 칸 동료에게 패스 = 두 칸 모두
		for (int k = 0; k < ne; k++) {
			all_paths(p.pos, e[k], rng, ne > 1 ? e[k] : UNSET, true, ways);
			for (const std::vector<V2> &w : ways)
				add(w);
		}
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
			const int team = s.players[a.uid].team;
			if (t.goals[team] > s.goals[team]) {   // 넣을 골은 넣는다 — 골이 나는 길이 있으면 망 값과 상관없이 그 길
				bi = i;
				break;
			}
			const float v = val(t, team, ctx);
			if (v > bv)
				bv = v, bi = i;   // 같은 값이면 앞 후보 (기본 길 먼저)
		}
		g_events = ev0;
	}
	out = alt[bi];
	return true;
}

// 슛이 닿는 gteam 골대 칸 (이기는 땅볼 길 · LONG_PASS_MIN 칸부터 공중볼 = 범위만)
static int goal_tiles(const State &s, const Player &p, int gteam, V2 out[GOAL_N]) {
	const int rng = act_range(s, p, C_KICK);
	V2 gt[GOAL_N];
	for (int k = 0; k < GOAL_N; k++)
		gt[k] = goal_tile(gteam, k);
	int need[NT];
	need_map(Foe{ &s, true, p.uid, power(s, p, U_SHOT), U_SHOT }, p.pos, rng, gteam, gt, GOAL_N, need);
	int n = 0;
	for (int k = 0; k < GOAL_N; k++) {
		const int d = manhattan(p.pos, gt[k]);
		if (d >= LONG_PASS_MIN ? d <= rng : need[idx(gt[k])] < NO_WAY)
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
	const int tw = t == A_PASS ? 1 : 0;   // 3단계 타워에게 주는 패스 = 범위 +1 (아래 끝 칸에서 다시 가른다)
	const int rng = act_range(s, me, t == A_SHOT ? C_SHOT : t == A_PASS ? C_KICK : C_MOVE) + tw;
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
		const Foe f{ &s, t != A_MOVE, uid, power(s, me, use), use };
		Tiles T;
		make_tiles(s, me, f.zone, T, thru_of(f), own_goal_save(f), use);
		Run r;
		for (const V2 &x : p)
			run_tile(T, x, false, r);
		if (r.need > f.val + (r.pk | T.anypr))
			continue;
		const bool home = t == A_MOVE && !in_goal(me) && s.ball_owner != uid && goal_ok(s, me, goal_tile(me.team, 0));
		int need[NT];
		need_map(f, o[i], rng, t == A_SHOT ? opponent(me.team) : home || t == A_PASS ? me.team : -1, nullptr, 0, need, &p, &r);
		for (int k = 0; k < NT; k++) {
			const V2 d{ k % W, k / W };
			const int dist = manhattan(o[i], d);
			if (need[k] >= NO_WAY)
				continue;
			const bool dest = t == A_SHOT ? (is_goal_of(opponent(me.team), d) && dist < LONG_PASS_MIN)
					: t == A_PASS ? (pass_dist(me, d) < LONG_PASS_MIN && pass_dest_ok(s, me, d) && (tower_to(s, me, d) || int(p.size()) < rng - 1))
					: t == A_DRIBBLE ? stand_ok(s, d)
					: (move_dest_ok(s, me, d) && s.ball_owner != uid);
			if (dest)
				return true;
		}
	}
	return false;
}

// ---------- 열거 ----------

// 그만 = 하나라도 둔 뒤에만 (아무것도 안 하고 넘기기는 없음) · 골키퍼 먼저인 동안 없음
static bool end_ok(const State &s) {
	return s.phase == PLAY && s.used != 0 && !(s.ball_owner >= 0 && s.players[s.ball_owner].team == s.turn_team && keeper_locked(s, s.players[s.ball_owner]));
}
static int end_uid(const State &s) {
	if (s.ball_owner >= 0 && s.players[s.ball_owner].team == s.turn_team)
		return s.ball_owner;
	for (const Player &p : s.players)
		if (p.team == s.turn_team && p.placed())
			return p.uid;
	return s.turn_team * PER_TEAM;
}
static bool do_end(State &s, int uid) {
	if (!end_ok(s) || uid != end_uid(s))
		return false;
	end_turn(s);
	return true;
}

void enumerate_actions(const State &s, std::vector<Action> &out) {
	enumerate_raw(s, out);
	if (end_ok(s))
		out.push_back({ A_END, end_uid(s), s.players[end_uid(s)].pos });
}

static bool wall_move(const State &s, const Player &q, V2 t, bool carry) {
	if (any_wall(s, q.team, q.uid, t))
		return true;
	if (!has_job(q, TITAN))
		return false;
	State u;   // 타이탄은 밀어서 두 팀 누구든 성으로 만들 수 있다 — 두어 본다
	std::memcpy(static_cast<void *>(&u), &s, sizeof(State));
	std::vector<Event> *ev = g_events;
	const auto met = g_met;
	g_events = nullptr, g_peek = true;
	const bool ok = apply_one(u, Action{ carry ? A_DRIBBLE : A_MOVE, q.uid, t });
	g_events = ev, g_met = met, g_peek = false;
	if (ok && any_wall(u, -1))
		return true;
	return false;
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
					if (place_tile_ok(s, team, t) && spot(t) == t && !any_wall(s, team, place_uid(s, team, slot), t))   // 골대 = 대표 칸 하나 · 성 금지
						out.push_back({ A_PLACE, slot, t });
				}
		}
		return;
	}
	if (s.phase != PLAY)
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
		if (!can_act(s, q)) {   // 체력 모자람 = 행동 불가 · 골키퍼 먼저면 키퍼만
			continue;
		}
		const int u = q.uid;
		const bool carry = may_carry(s, q);
		if (s.used & (carry ? USED_BALL : USED_FREE)) {   // 이번 차례에 쓴 종류
			continue;
		}
		{   // 이동·드리블 — 이기는 길이 있는 칸만
			const int mr = act_range(s, q, C_MOVE);
			const int use = carry ? U_DRIBBLE : U_MOVE;
			const bool home = !carry && goal_ok(s, q, goal_tile(team, 0));   // 골대로 들어감 (두 칸 중 한 칸에 닿으면 — dest = 대표 칸 · 킥오프 차례면 carry)
			V2 from[2];
			const int nf = origins(q, from);   // 골대 안 선수 = 두 칸 어느 쪽에서든 (드리블도)
			bool ok[NT] = {};
			V2 order[NT];   // 칸 순서 = 넓이 우선
			int no = 0;
			bool in[NT] = {};
			for (int i = 0; i < nf; i++) {   // 골대 안 선수 = 두 칸 어느 쪽에서든
				int need[NT];
				need_map(Foe{ &s, carry, u, power(s, q, use), use }, from[i], mr, home ? team : -1, nullptr, 0, need);
				for (int k = 0; k < NT; k++)
					if (need[k] < NO_WAY)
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
				if (wall_move(s, q, t, carry))
					continue;
				out.push_back({ carry ? A_DRIBBLE : A_MOVE, u, t });
			}
			if (home && !wall_move(s, q, goal_tile(team, 0), false) && (ok[idx(goal_tile(team, 0))] || ok[idx(goal_tile(team, 1))]))
				out.push_back({ A_MOVE, u, goal_tile(team, 0) });
		}
		if (carry) {   // 패스 (땅볼 → LONG_PASS_MIN 칸부터 공중볼) · 슛
			const int kr = act_range(s, q, C_KICK);
			V2 aim[PLAYERS + GOAL_N];
			int na = 0;
			V2 qo[2];
			const int nq = origins(q, qo);   // 골대 안 선수 = 두 칸 어느 쪽에서든
			bool pk[NT] = {};
			for (int tw = 0; tw < 2; tw++) {   // 범위 무리 둘 — 보통 동료 · 3단계 타워(범위 +1)
				na = 0;
				for (const Player &m : s.players)
					if (m.placed() && m.team == team && tower_to(s, q, m.pos) == tw && pass_dist(q, m.pos) < LONG_PASS_MIN && pass_dest_ok(s, q, m.pos))
						na += ends_of(q, m.pos, aim + na);   // 골대 칸 동료 = 두 칸 어느 쪽이든 (수는 대표 칸 하나)
				for (int oi = 0; oi < nq && na; oi++) {
					int need[NT];
					need_map(Foe{ &s, true, u, power(s, q, U_PASS), U_PASS }, qo[oi], kr + tw, team, aim, na, need);
					for (int a = 0; a < na; a++) {
						const V2 t = aim[a];
						const V2 to = spot(t);
						if (!pk[idx(to)] && need[idx(t)] < NO_WAY)
							pk[idx(to)] = true, out.push_back({ A_PASS, u, to });
					}
				}
			}
			Reach air;
			if (kr + 1 >= LONG_PASS_MIN) {
				bool open[NT] = {};
				reach(q.pos, kr + 2, open, UNSET, air);   // +1 = 골대 두 칸 가운데 먼 칸에서 잰 몫 · +1 = 타워 3단계
				for (int i = 0; i < air.n; i++) {
					const V2 t = air.order[i];
					V2 at;
					const int d = pass_dist(q, t, &at);
					if (d < LONG_PASS_MIN || d > kr + tower_to(s, q, t) || spot(t) != t || !pass_dest_ok(s, q, t))
						continue;
					const Foe f{ &s, true, u, power(s, q, U_PASS) };
					if (!path_key(&f, { at }).lose)   // 떨어지는 칸 존에 지는 공중볼 = 수 아님
						out.push_back({ A_PASS, u, t });
				}
			}
			V2 gt[GOAL_N];   // 슛 — 골대 두 칸 가운데 이기는 길로 닿는 칸이 있으면 수 하나 (dest = 대표 칸 · 실제 칸은 do_shot 이 고른다) · 킥오프 첫 수도
			if (shot_tiles(s, q, gt))
				out.push_back({ A_SHOT, u, opponent_goal(team) });
		}
		if (can_tackle(s, q))
			out.push_back({ A_TACKLE, u, q.pos });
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
		if (b.t == a.t && b.uid == a.uid && (a.t == A_SHOT || b.dest == a.dest))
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
	w.have = f.val;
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

WhyNot why_not(const State &s, int t, int uid, V2 dest, const std::vector<V2> *given) {
	WhyNot w;
	if (uid < 0 || uid >= PLAYERS || t < A_MOVE || t > A_TACKLE) {
		w.reason = "차례";
		return w;
	}
	const Player &p = s.players[uid];
	Action a{ t, uid, dest };
	if (t == A_TACKLE)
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
	// 기준 길 (힘 셈) — 열거와 같은 Foe · 출발 칸(골대 안 = 두 칸) · 범위
	auto pick = [&]() -> bool {   // 길 셈을 했으면 true (w.need·have·path·at·block·by 채움)
		if (t == A_TACKLE)
			return false;
		const bool carry = t != A_MOVE;
		const int use = t == A_MOVE ? U_MOVE : t == A_DRIBBLE ? U_DRIBBLE : t == A_PASS ? U_PASS : U_SHOT;
		const int rng = t == A_PASS ? pass_range(s, p, dest) : act_range(s, p, t == A_MOVE || t == A_DRIBBLE ? C_MOVE : C_KICK);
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
			if (t == A_PASS ? pass_dist(p, e) >= LONG_PASS_MIN : t == A_SHOT && d >= LONG_PASS_MIN) {   // 공중볼 = 떨어지는 칸 하나
				if (d <= rng)
					cand.push_back({ { e }, Foe{ &s, true, uid, power(s, p, use) } });
				continue;
			}
			gdest = goal_end ? e : UNSET;
			const Foe f{ &s, carry, uid, power(s, p, use), use };
			if (drawn) {
				for (int i = 0; i < no; i++)
					if (path_ok(o[i], *given, e, rng, gdest))
						cand.push_back({ *given, f });
				continue;
			}
			for (int i = 0; i < (t == A_SHOT ? 1 : no); i++) {
				const V2 from = t == A_SHOT ? p.pos : o[i];
				std::vector<std::vector<V2>> ways;
				all_paths(from, e, rng, gdest, t != A_SHOT, ways);
				for (const std::vector<V2> &w : ways)
					cand.push_back({ w, f });
			}
		}
		if (cand.empty())
			return false;
		Tiles T[2];
		make_tiles(s, p, false, T[0], t != A_SHOT, t == A_SHOT, use);
		make_tiles(s, p, true, T[1], t != A_SHOT, t == A_SHOT, use);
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
	if (uid != s.ball_owner && keeper_locked(s, p))
		return why("골키퍼 먼저");
	if (s.used & (t == A_MOVE || t == A_TACKLE ? USED_FREE : USED_BALL))
		return why("쓴 행동");   // 공 없는 행동 · 공 행동은 한 차례에 하나씩
	if (spent_out(p))
		return why("체력");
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
		case A_TACKLE:
			if (s.ball_team() == p.team)
				return why("공 가진 팀");
			if (kickoff_turn(s))
				return why("킥오프");
			if (scr_by(s, p))
				return why("스크리너");
			if (s.ball_owner < 0 || !tackle_near(p, s.players[s.ball_owner]))
				return why("범위");
			if (is_goal(s.players[s.ball_owner].pos))
				return why("골대 칸");
			break;
	}
	if (t != A_TACKLE) {
		if (!counted)
			return why(drawn ? "길" : "범위");
		if (w.need > w.have)   // 가장 덜 지는 길도 짐 — 처음 지는 칸이 존인지 몸인지
			return why(lose_body ? "body" : "zone");
		if ((t == A_MOVE || t == A_DRIBBLE) && wall_move(s, p, a.dest, t == A_DRIBBLE))
			return why("성");   // 성 금지 (12-27)
	}
	return why("기타");
}

// ---------- 겨룸 목록 (화면 — 규칙 셈은 위 run_zones 그대로) ----------

struct QuietEvents {   // 사건을 따로 받고 끝나면 되돌림
	std::vector<Event> *ev = g_events;
	const std::vector<V2> *gp = g_path;
	unsigned met = g_met;
	~QuietEvents() { g_events = ev, g_path = gp, g_met = met; }
};
// 길 하나의 겨룸: 지면 거기서 끝. part = run_zones 와 같음 · air = 공중볼 (떨어지는 칸만). 슛이 골대에 닿으면 골대 겨룸까지
static void path_duels(const State &s, int t, int uid, const std::vector<V2> &path, int part, bool air, std::vector<Duel> &out) {
	out.clear();
	if (path.empty())
		return;
	const QuietEvents keep;
	State u = s;
	std::vector<Event> ev;
	const int use = t == A_MOVE ? U_MOVE : t == A_DRIBBLE ? U_DRIBBLE : t == A_PASS ? U_PASS : U_SHOT, opp = opponent(s.players[uid].team);
	int val = power(s, s.players[uid], use);
	if (!air) {
		std::vector<V2> w = path;
		if (part)
			w.push_back(UNSET);   // 끝 칸도 지나가는 칸 (픽 앤 롤)
		val += pick_bonus(s, uid, use, w);
	}
	if (t != A_MOVE && u.ball_owner == -1)
		set_owner(u, uid);   // 킥오프
	g_met = 0, g_events = &ev;
	const bool through = run_zones(u, uid, val, path, t != A_MOVE, part) == UNSET;
	for (const Event &e : ev)
		if ((e.kind == 0 || e.kind == 7) && e.a == uid)
			out.push_back({ e.at, e.b, e.kind == 7 ? DUEL_BODY : DUEL_ZONE, e.va, e.vb, e.win != 0 });
	const int g = u.goalie(opp);
	if (t == A_SHOT && !part && through)   // 빈 골대 = 상대 −1 · 힘 0 (늘 골)
		out.push_back({ path.back(), g, DUEL_GOAL, val, goal_hp(u, opp), ball_wins(val, goal_hp(u, opp)) });
}

Duels duels(const State &s, int t, int uid, V2 dest, const std::vector<V2> *given) {
	Duels d;
	const bool drawn = given && !given->empty();
	if (t != A_SHOT && !in_bounds(dest))
		d.why.reason = "길";   // 긋는 중 — 아직 목적지 없음
	else
		d.why = why_not(s, t, uid, dest, given);
	d.go = d.why.ok ? 2 : drawn && path_can_continue(s, t, uid, *given) ? 1 : 0;
	if (uid < 0 || uid >= PLAYERS || t < A_MOVE || t > A_SHOT || !s.players[uid].placed())
		return d;
	const Player &p = s.players[uid];
	const int opp = opponent(p.team);
	d.path = drawn ? *given : d.why.path;
	if (d.path.empty())
		return d;
	const V2 e = d.path.back();
	const bool end = t == A_SHOT ? is_goal_of(opp, e) : e == dest || (is_goal(dest) && is_goal(e) && dest.x == e.x);
	bool air = false;
	if (end && t == A_SHOT)
		air = manhattan(p.pos, e) >= LONG_PASS_MIN;
	else if (end && t == A_PASS) {
		V2 at;
		air = pass_dist(p, dest, &at) >= LONG_PASS_MIN;
	}
	if (air)
		d.path = { e };
	path_duels(s, t, uid, d.path, end ? 0 : t == A_SHOT ? 2 : 1, air, d.list);
	return d;
}

// 공 임자가 고르는 순간 칸마다 값 하나 (12-15 대표님): 상대 존 칸·적의 몸 칸 = 드리블로 이기는 값 → 드리블로 안 되면 킥으로 이어지는 값 → 둘 다 지면 더 나은 ✕ ·
// 존 안 동료 = 패스 · 골대 = 슛. 갈 수 있는 칸에는 ✕ 를 안 내고, 하나도 안 겨루고 가는 길이 있으면 뺀다
std::vector<Spot> spots(const State &s, int uid) {
	std::vector<Spot> out;
	if (s.phase != PLAY || uid < 0 || uid >= PLAYERS || s.ball_owner != uid || s.turn_team != s.players[uid].team || (s.used & USED_BALL) || !can_act(s, s.players[uid]))
		return out;
	const Player &p = s.players[uid];
	const int opp = opponent(p.team);
	struct Cell {
		bool on = false, free = false;   // 볼 칸 · 겨룸 없이 갈 수 있음
		Spot w, l;                        // 가장 나은 이김 · 짐
		bool go = false;                  // 갈 수 있음
	} c[NT];
	const auto margin = [](const Spot &x) { return x.mine - x.his; };
	for (int i = 0; i < NT; i++) {
		const V2 t{ i % W, i / W };
		int dl[PER_TEAM];
		const Player *q = player_at(s, spot(t));
		c[i].on = !is_goal_of(opp, t) && !(q && q->team == p.team) && ((q && q->team == opp) || zone_list(s, opp, t, dl) > 0);
	}
	V2 o[2];
	const int no = origins(p, o);
	std::vector<Duel> dl;
	std::vector<V2> path;
	bool in[NT];
	const auto walk = [&](int t, int rng) {
		const auto step = [&](auto &&self, V2 at) -> void {
			for (const V2 &d : DIRS) {
				const V2 n = at + d;
				if (!in_bounds(n) || in[idx(n)])
					continue;
				path.push_back(n), in[idx(n)] = true;
				path_duels(s, t, uid, path, 1, false, dl);
				const bool won = dl.empty() || dl.back().win;
				Cell &x = c[idx(n)];
				if (x.on) {
					const bool here = !dl.empty() && dl.back().at == n;
					const Spot v{ n, t, here ? dl.back().mine : 0, here ? dl.back().his : 0, won };
					if (!won) {
						if (here && (x.l.t < 0 || margin(v) > margin(x.l)))
							x.l = v;
					} else if (!x.go || (dl.empty() && !x.free) || (here && (x.w.t < 0 || margin(v) > margin(x.w)))) {
						bool go;
						if (t == A_DRIBBLE) {
							State u = s;
							const QuietEvents keep;
							g_events = nullptr, g_path = &path;
							go = apply_action(u, Action{ t, uid, n }) || path_can_continue(s, t, uid, path);
						} else
							go = path_can_continue(s, A_PASS, uid, path) || path_can_continue(s, A_SHOT, uid, path);
						if (go) {
							x.go = true, x.free |= dl.empty();
							if (here && (x.w.t < 0 || margin(v) > margin(x.w)))
								x.w = v;
						}
					}
				}
				if (won && int(path.size()) < rng)
					self(self, n);
				path.pop_back(), in[idx(n)] = false;
			}
		};
		for (int k = 0; k < no; k++) {
			std::memset(in, 0, sizeof(in));
			in[idx(o[k])] = true;
			step(step, o[k]);
		}
	};
	walk(A_DRIBBLE, act_range(s, p, C_MOVE));
	// 픽 앤 롤 +1 은 뒤에 지날 칸 덕에 앞 겨룸도 이긴다 → 앞부분만 본 위 셈에서 빠진 칸을 실제로 둘 수 있는 길로 채운다
	const auto by_pick = [&](int t, V2 e) {
		const Duels d = duels(s, t, uid, e);
		if (d.why.ok)
			for (const V2 &n : d.path) {
				Cell &x = c[idx(n)];
				if (!x.on || (x.go && x.w.t >= 0))
					continue;
				x.go = true;
				for (const Duel &y : d.list)
					if (y.at == n)
						x.w = { n, t, y.mine, y.his, true };
			}
	};
	bool pr[NT];
	const bool pick = pick_tiles(s, uid, U_DRIBBLE, pr) > 0;
	if (pick)
		for (int i = 0; i < NT; i++)
			by_pick(A_DRIBBLE, { i % W, i / W });
	for (Cell &x : c)
		x.on = x.on && !x.go;   // 드리블로 가는 칸은 킥을 안 본다
	walk(A_PASS, std::min(act_range(s, p, C_KICK), LONG_PASS_MIN) - 1);
	if (pick) {
		for (const Player &q : s.players)
			if (q.team == p.team && q.uid != uid && q.placed())
				by_pick(A_PASS, q.pos);
		by_pick(A_SHOT, opponent_goal(p.team));
	}
	for (const Cell &x : c)
		if (x.go ? !x.free && x.w.t >= 0 : x.l.t >= 0)
			out.push_back(x.go ? x.w : x.l);
	// 동료(패스) · 골대(슛): 길마다의 끝 칸 겨룸 — 지는 것은 이기는 길이 없을 때만
	const auto ends = [&](int t, V2 e) {
		Cell x;
		const auto take = [&](const Duels &d) {
			const bool here = !d.list.empty() && d.list.back().at == e;
			const Spot v{ e, t, here ? d.list.back().mine : 0, here ? d.list.back().his : 0, here && d.list.back().win };
			if (d.why.ok) {
				x.go = true, x.free |= d.list.empty();
				if (here && (x.w.t < 0 || margin(v) > margin(x.w)))
					x.w = v;
			} else if (here && !v.win && (x.l.t < 0 || margin(v) > margin(x.l)))
				x.l = v;
		};
		take(duels(s, t, uid, e));
		if (t == A_SHOT ? manhattan(p.pos, e) < LONG_PASS_MIN : pass_dist(p, e) < LONG_PASS_MIN)
			for (int k = 0; k < (t == A_SHOT ? 1 : no); k++) {
				std::vector<std::vector<V2>> ways;
				all_paths(t == A_SHOT ? p.pos : o[k], e, t == A_SHOT ? act_range(s, p, C_KICK) : pass_range(s, p, e), is_goal(e) ? e : UNSET, t != A_SHOT, ways);
				for (const std::vector<V2> &y : ways)
					take(duels(s, t, uid, e, &y));
			}
		if (x.go ? !x.free && x.w.t >= 0 : x.l.t >= 0)
			out.push_back(x.go ? x.w : x.l);
	};
	for (const Player &q : s.players)
		if (q.team == p.team && q.uid != uid && q.placed() && pass_dest_ok(s, p, q.pos))
			ends(A_PASS, q.pos);
	V2 g[GOAL_N];
	const int ng = shot_tiles(s, p, g);
	for (int i = 0; i < ng; i++)
		ends(A_SHOT, g[i]);
	return out;
}

int zone_first(const State &s, int team, V2 t) {
	int dl[PER_TEAM];
	return zone_list(s, team, t, dl) > 0 ? dl[0] : -1;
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
		h += s.turn_team == team ? 0.1 : -0.1;   // 둘 차례
		for (const Player &q : s.players) {   // 수비 존이 공 쪽으로 붙어 있나 (공 임자·키퍼 공이 있을 때만 — 킥오프 가운데 칸은 위아래 대칭이 아니다)
			if (s.ball_owner < 0 && s.keeper < 0)
				break;
			V2 z[ZONE_N];
			const int nz = zone_tiles(s, q, z);
			if (!nz)
				continue;
			bool face = false;
			for (int k = 0; k < nz; k++)
				face = face || manhattan(z[k], b) < (in_goal(q) ? goal_dist(q.team, b) : manhattan(q.pos, b));   // 골대 칸 선수 = 두 칸 (위아래 대칭)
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
