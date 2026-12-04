// 감독·선수 모드 규칙 엔진 — card.h 설명
// 구성: 상태·도우미 → 선수 수치 → 배치 → 시간 → 존·경합 → 길 → 액션 → 열거 → 손평가
#include "card.h"

#include <cstring>

#include <algorithm>
#include <cstdlib>

namespace cf {
namespace card {

std::vector<Event> *g_events = nullptr;
const std::vector<V2> *g_path = nullptr;

static const int DRAFT_POOL[CARD_POOL_N] = { CANNON, TRICKSTER, SPRINTER, MARKER, TITAN, HUNTER, WALL, STRIKER, JOKER, BOOSTER, TOWER, ENGINE };   // 칸 번호 = 망 입력 자리 (12-04 킥 합침 — 마에스트로·매지션 뺌)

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

// ---------- 전문 직업 효과 (12-03 묶음 15 — ② 전직 = 1단계 · ③ 2차 성장 = 같은 효과 +1 = 2단계) ----------
// 캐논 킥 범위 · 포처 킥 힘 (패스·슛 둘 다 — 12-04 킥 합침) · 스프린터 무브 범위 · 트릭스터 무브 힘 · 헌터 디펜스 — 각 +단계
// 월 = 상시 존(디펜스 · 2차 +1) · 타워 = 상시 버티기(피지컬 · 2차 +1) · 타이탄 = 도착 때 곁 적 1칸 밀기(2차 = 지나가는 칸마다)
// 마커 = 곁 적 범위 −1 (2차 = 패스·슛·드리블 힘도 −1) · 조커 = 체력 가득일 때 행동 힘·범위 +단계 · 부스터 = 곁 아군 행동 체력 −1 (2차 = 우리 차례 시작에 곁 아군 체력 +1)
// 엔진 = 체력 2로 포인트 없이 한 번 (2차 = 포인트 2로 체력 없이 한 번 더) · 밀기·잡기는 그 선수가 공을 쥐거나 태세 중이면 꺼지고, 태세 수치는 안 건드린다
int family_of(int pos) {
	switch (pos) {
		case CANNON: case STRIKER: return ST_KICK;
		case SPRINTER: case TRICKSTER: return ST_DRIBBLE;
		case HUNTER: case WALL: return ST_DEF;
		case TITAN: case MARKER: case TOWER: return ST_PHYS;
		case JOKER: case BOOSTER: case ENGINE: return ST_STAM;
		default: return -1;
	}
}
int group_of(int st) { return st == ST_KICK ? 0 : st == ST_DRIBBLE || st == ST_STAM ? 1 : 2; }
int spec_lv(const Player &p) { return family_of(p.position) < 0 ? 0 : 1 + (p.bonus[ST_SPEC] > 0); }
static int lv_if(const Player &p, int job) { return p.position == job ? spec_lv(p) : 0; }
static int lv2(const Player &p, int job) { return p.position == job && spec_lv(p) >= 2 ? 1 : 0; }

// ① 계열 세부 전부 +1 (킥 = 하나) ② 전직 ③ 2차 성장(ST_SPEC) ④⑤ 다른 두 계열 세부 하나씩 +1 — 유망주(직업 없음) = ① 뒤 바로 ④⑤
void grow_steps(int pos, int detail, int steps, const int extra[3], int out[GROW_K]) {
	for (int k = 0; k < GROW_K; k++)
		out[k] = 0;
	const bool job = family_of(pos) >= 0;
	if (job)
		detail = family_of(pos);
	if (detail < 0 || detail >= STAT_N || steps < 1)
		return;
	const int g = group_of(detail);
	for (int k = 0; k < STAT_N; k++)
		out[k] += group_of(k) == g;   // ①
	if (job && steps >= 3)
		out[ST_SPEC] = 1;   // ③
	int n = job ? steps - 3 : steps - 1;   // ④⑤ 수
	int used = 1 << g;
	for (int i = 0; i < 3 && n > 0; i++) {
		const int e = extra[i];
		if (e < 0 || e >= STAT_N || (used >> group_of(e) & 1))
			continue;
		out[e] += 1;
		used |= 1 << group_of(e);
		n--;
	}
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

bool State::gk_in(int team) const { return gk[team] < 0 || is_goal_of(team, players[gk[team]].pos); }

static bool is_gk(const State &s, const Player &p) { return p.uid >= 0 && s.gk[p.team] == p.uid; }
static bool in_goal(const State &s, const Player &p) { return is_gk(s, p) && is_goal_of(p.team, p.pos); }

static const Player *player_at(const State &s, V2 t) {
	for (const Player &q : s.players)
		if (q.placed() && q.pos == t)
			return &q;
	return nullptr;
}

int move_stat(const Player &p) { return std::max(1, BASE_MOVE + p.bonus[ST_DRIBBLE] + lv_if(p, TRICKSTER)); }

// ---------- 피지컬 · 체력 (11-25 규칙 묶음 6) ----------
int phys(const Player &p) { return BASE_PHYS + p.bonus[ST_PHYS]; }
int stam_max(const Player &p) { return BASE_STAM + p.bonus[ST_STAM]; }
int stam(const Player &p) { return std::max(0, stam_max(p) - p.fat); }
int rest_gain(int position) { (void)position; return 1; }

void set_stamina(State &s, int team, const int st[PER_TEAM]) {
	for (int i = 0; i < PER_TEAM; i++) {
		Player &p = s.players[team * PER_TEAM + i];
		const int mx = stam_max(p);
		p.fat = mx - std::max(0, std::min(mx, st[i]));
	}
}

// 체력 쓰기 — 행동·태세마다 1 (부스터 곁 −1) · 쓴 선수는 그 차례 끝에 회복 없음
static bool spent_out(const Player &p) { return MATCH_STAMINA && stam(p) < 1; }   // 체력 0 = 행동 불가 (경기 안 체력이 켜졌을 때만)

// 부스터: 행동을 시작할 때 곁(4방향)에 우리 부스터가 있으면 그 행동 체력 −1 — 공·태세와 상관없이 늘 켜짐
static bool boosted(const State &s, const Player &p) {
	for (const Player &b : s.players)
		if (b.position == BOOSTER && b.team == p.team && b.uid != p.uid && b.placed() && p.placed() &&   // 공·태세와 상관없이 늘 (11-27 묶음 13)
				manhattan(b.pos, p.pos) <= BOOSTER_RANGE)
			return true;
	return false;
}

// 조커 (11-27 묶음 9): 행동을 시작하는 순간(그 행동 체력을 쓰기 전) 체력이 가득이면 그 행동 힘 +1 · 범위 +1 (태세 = 힘만 — 존·버티기·태클).
// pay_point 가 체력을 쓰기 전에 g_joker 에 적어 두어, 체력을 쓴 뒤 같은 행동 안의 힘(이동 끝 태클·태세 존)도 +1
static thread_local int g_joker = -1;
int joker_bonus(const Player &p) { return p.position == JOKER && (p.fat <= 0 || (g_joker >= 0 && g_joker == p.uid)) ? spec_lv(p) : 0; }

static int stam_cost(const State &s, const Player &p, int base) { return std::max(0, base - (boosted(s, p) ? 1 : 0)); }

static void tire(State &s, int uid, int base = 1) {
	if (!MATCH_STAMINA || uid < 0 || uid >= PLAYERS)
		return;
	const int c = stam_cost(s, s.players[uid], base);
	if (c <= 0)
		return;
	s.players[uid].fat += c;
	s.players[uid].spent = 1;
}

// 차례 끝 회복: 그 차례에 체력을 안 쓴 선수 +REST_TURN · 최대까지
static void rest(State &s, int team) {
	if (!MATCH_STAMINA)
		return;
	for (Player &p : s.players)
		if (p.team == team && p.position >= 0 && !p.spent)
			p.fat = std::max(0, p.fat - REST_TURN);
}

static void release(Player &p) { p.tai = 0, p.stance = 0, p.aut = 0; }

static void wall_stand(State &s, int team);

// 태세 수치 (12-03 묶음 15): 존·태클 = 디펜스(헌터 +단계 · 조커 · 월 2차 +1) · 버티기·스크린·대기 = 피지컬(조커 · 타워 2차 +1)
static int zone_stat(const State &s, const Player &p);
static int hold_stat(const Player &p) { return phys(p) + joker_bonus(p) + lv2(p, TOWER); }

// 공이 상대 팀으로 넘어감 = 양 팀 모든 태세 풀림 → 새로 공 없는 팀의 월이 저절로 존 (12-03 묶음 15)
static void flip(State &s, int new_team) {
	for (Player &q : s.players)
		release(q);
	wall_stand(s, opponent(new_team));
}

static void set_owner(State &s, int uid) {
	if (s.keeper >= 0 && uid != s.gk[s.keeper])
		s.keeper = -1;   // 키퍼가 공을 놓았다 (11-26 묶음 7)
	const int old_team = s.ball_team();
	s.ball_owner = uid;
	s.hold = 0;
	if (uid != -1) {
		Player &p = s.players[uid];
		if (p.team != old_team)
			flip(s, p.team);
		s.hold = act_power(s, p, U_DRIBBLE);   // 안전한 기본값 (부르는 쪽이 그 행동의 남은 힘으로 고쳐 쓴다 — get_hold)
		if (s.touch_team != p.team) {
			s.touch_team = p.team;
			s.touch_mask = 0;
			s.poss_turn = s.turn_count;
		}
		s.touch_mask |= 1 << uid;
	}
}

// 공을 받은·뺏은 선수의 힘 (숫자 하나): 들어온 값 · 태세 중이면 그 태세 수치와 큰 쪽 · 타워 = 저절로 버티기(상시 — 박스 밖·체력 있을 때)
static void get_hold(State &s, int uid, int val) {
	Player &p = s.players[uid];
	int v = std::max(0, val);
	release(p);   // 공 임자는 태세가 없다 — 버티는 힘 = 들어온 공의 남은 힘 하나 (12-03 사용자 「버티기 없애」 · 타워만 저절로 버티기)
	if (p.position == TOWER && !is_any_box(p.pos) && !is_goal(p.pos) && stam(p) >= 1) {
		v = std::max(v, hold_stat(p));
		if (!p.tai)
			p.tai = 1, p.aut = 1;
	}
	p.stance = 0;   // 공 임자의 숫자는 s.hold 하나
	s.hold = v;
}

// 경합(태클·존)으로 공을 뺏었다 — 대표 행동 기록 · 버티는 힘 = 이긴 차이 (set_owner 바로 뒤에 부른다)
static void mark_steal(State &s, int val) {
	rep_add(s, s.ball_owner, HUNTER);
	get_hold(s, s.ball_owner, val);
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

// 피지컬 겨룸 (타이탄 밀기·마커 잡기 — 11-27 묶음 13): 큰 쪽 승 · 동점 = 공 가진 팀 쪽 승
static bool phys_beats(const State &s, const Player &a, const Player &b) {
	const int pa = phys(a), pb = phys(b);
	return pa > pb || (pa == pb && s.ball_team() == a.team);
}

static bool grabs(const State &s, const Player &m, const Player &p) {   // 마커 m 이 p 를 잡는다 — 공을 쥐거나 태세 중인 마커는 안 잡음 (12-03 묶음 15)
	return m.team != p.team && m.position == MARKER && m.placed() && p.placed() && s.ball_owner != m.uid && !m.tai && manhattan(m.pos, p.pos) == 1 && phys_beats(s, m, p);
}

static int grab_lv(const State &s, const Player &p) {   // 잡은 마커 가운데 가장 높은 단계 (0 = 안 잡힘 · 겹치지 않음)
	if (!p.placed())
		return 0;
	int lv = 0;
	for (const Player &m : s.players)
		if (grabs(s, m, p))
			lv = std::max(lv, spec_lv(m));
	return lv;
}

bool marked(const State &s, const Player &p) { return grab_lv(s, p) > 0; }   // 곁 상대 마커에게 피지컬 경합에서 짐 — 범위 −1 (2차 = 패스·슛·드리블 힘도 −1)

// ---------- 선수 수치 ----------

// 판정 힘 — 늘 1 이상. 킥·드리블(공)·이동: 힘 = 수치 + 1 − 거리 (거리 0 = 공을 잡고 선 힘 = 수치) · 태클·존(U_STANCE) = 디펜스 그대로 (거리 감쇠 없음)
int act_power(const State &s, const Player &p, int use, int dist) {
	const bool kick = use == U_PASS || use == U_SHOT;
	int v;
	if (kick)
		v = BASE_KICK + p.bonus[ST_KICK] + lv_if(p, STRIKER);   // 패스·슛 같은 힘 (12-04 킥 합침)
	else if (use == U_STANCE)
		v = BASE_DEF + p.bonus[ST_DEF] + lv_if(p, HUNTER);
	else
		v = move_stat(p);
	v += joker_bonus(p);   // 조커 (태세 힘 포함)
	if (kick || use == U_DRIBBLE || use == U_MOVE)
		v += 1 - std::max(1, dist);   // 공 없는 이동도 같은 감쇠 — 몸 통과 피지컬 경합 힘 (12-04)
	if ((kick || use == U_DRIBBLE) && grab_lv(s, p) >= 2)
		v -= 1;   // 마커 2차 성장 = 패스·슛·드리블만 (태세·이동 힘은 안 건드림)
	return std::max(1, v);
}

// 범위 = 기본 + 전문 범위(캐논 킥 — 패스·슛 · 스프린터 무브 — 단계만큼) · 마커 곁 −1
int act_range(const State &s, const Player &p, int want) {
	int r = want == C_MOVE ? MOVE_RANGE + lv_if(p, SPRINTER) : KICK_RANGE + lv_if(p, CANNON);
	r += joker_bonus(p);   // 조커
	if (marked(s, p))
		r -= 1;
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
static int unplaced_extra(const State &s, int team) { return unplaced_with(s, team, PROSPECT); }   // 유망주 칸 = 드래프트 풀 밖 선수(신입생)

static bool slot_open(const State &s, int team, int slot) {
	if (slot == SLOT_PROSPECT)
		return s.redeploy && unplaced_extra(s, team) != -1;
	return s.redeploy ? unplaced_with(s, team, DRAFT_POOL[slot]) != -1 : !is_drafted(s, DRAFT_POOL[slot], team);
}

static bool place_tile_ok(const State &s, int team, V2 t) {
	return is_own_half(team, t) && !player_at(s, t) && !is_goal(t) && !is_any_box(t);
}

static int zone_stat(const State &s, const Player &p) { return act_power(s, p, U_STANCE) + lv2(p, WALL); }

// 상시 존 (월): 공 없는 팀의 월 — 박스·골대 밖 · 체력 있음 · 상대 공 임자 곁 아님. 서 있으면 다시 채움(큰 쪽)
static void wall_stand(State &s, int team) {
	if (s.phase != PLAY || team == s.ball_team())
		return;
	for (Player &p : s.players) {
		if (p.team != team || p.position != WALL || !p.placed() || is_any_box(p.pos) || is_goal(p.pos) || stam(p) < 1)
			continue;
		if (s.ball_owner >= 0 && s.players[s.ball_owner].team != team && manhattan(p.pos, s.players[s.ball_owner].pos) == 1)
			continue;   // 존만 — 공 임자 곁에서는 저절로 안 선다
		const int v = zone_stat(s, p);
		if (!p.tai)
			p.tai = 1, p.aut = 1, p.stance = v, p.st_ord = 0;
		else
			p.stance = std::max(p.stance, v);
	}
}

static void turn_start(State &s, int team) {   // 우리 차례 시작: 포인트 2 · 태세는 안 풀린다 (12-03 묶음 15) · 월·타워 상시 다시 채움 · 부스터 2차 충전 · 엔진 값 새로
	for (Player &p : s.players) {
		p.acted = 0;   // 행동 표시는 그 차례 안에서만
		p.spent = 0;
		p.eused = 0;
	}
	if (MATCH_STAMINA)
		for (const Player &b : s.players)
			if (b.team == team && b.position == BOOSTER && b.placed() && spec_lv(b) >= 2)
				for (Player &q : s.players)
					if (q.team == team && q.uid != b.uid && q.placed() && manhattan(q.pos, b.pos) <= BOOSTER_RANGE)
						q.fat = std::max(0, q.fat - 1);
	wall_stand(s, team);
	if (s.ball_owner >= 0 && s.players[s.ball_owner].team == team && s.players[s.ball_owner].position == TOWER)
		get_hold(s, s.ball_owner, s.hold);   // 타워 상시 버티기 다시 채움
	s.pts = POINTS_PER_TURN;
	s.tturn[team] += 1;
}

static void commit_place(State &s, int uid, int position, V2 t) {
	Player &p = s.players[uid];
	p.position = position;
	p.pos = t;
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

// 골 뒤: 두 팀 모두 경기 시작 대형 · 공·가담·태세를 비우고 실점한 팀이 공을 갖고 먼저 킥오프
static void restart_half(State &s, int scorer) {
	for (Player &p : s.players) {
		p.pos = s.half_pos[p.uid];
		p.placed_order = s.half_order[p.uid];
		p.stance = p.tai = p.aut = p.acted = 0;
	}
	s.ball_owner = -1;
	s.keeper = -1;
	s.hold = 0;
	s.touch_team = -1;
	s.touch_mask = 0;
	s.poss_turn = s.turn_count;
	for (int t = 0; t < 2; t++)
		s.ghp[t] = s.gk_def[t];   // 킥오프마다 골대 체력 다시 참
	s.first_team = scorer;   // first_team = 공 없는 쪽 (kickoff_turn 은 그 상대 차례)
	s.role[scorer] = R_DEF;
	s.role[opponent(scorer)] = R_ATK;
	s.turn_team = opponent(scorer);
	wall_stand(s, scorer);   // 공 없는 팀 월 = 상시 존
	turn_start(s, s.turn_team);
	refresh_if_stuck(s);
}

// 골키퍼 = 판 위 선수: 골대 대표 칸(goal_tile k0 — 두 칸을 한 칸처럼)에 놓고 스탯(디펜스 = 골대 체력 · 패스 = 롱킥)을 그 선수에서 잰다
static void place_gk(State &s, int team, int uid) {
	s.gk[team] = uid;
	if (uid < 0) {
		s.gk_def[team] = GK_DEF0, s.gk_kick[team] = GK_KICK0, s.gk_range[team] = GK_RANGE0;
	} else {
		Player &p = s.players[uid];
		p.pos = goal_tile(team, 0);
		p.placed_order = 2 * FIELD_N + team;   // 필드 선수 배치 순서 뒤 (존 겹침은 필드 선수 먼저)
		int ks[3];
		keeper_stats(p.position, p.bonus, ks);
		s.gk_def[team] = ks[0], s.gk_kick[team] = ks[1], s.gk_range[team] = ks[2];
	}
	if (s.phase != PLAY)
		s.ghp[team] = s.gk_def[team];
}

void new_match(State &s, int first) {
	s = State();
	for (int u = 0; u < PLAYERS; u++) {
		s.players[u].uid = u;
		s.players[u].team = u < PER_TEAM ? HOME : AWAY;
	}
	s.first_team = first;
	s.opener = first;
	for (int t = 0; t < 2; t++) {   // 드래프트 판의 골키퍼 = 신입생 (set_lineup 이 정한 선수단으로 바꾼다)
		s.players[t * PER_TEAM + FIELD_N].position = PROSPECT;
		place_gk(s, t, t * PER_TEAM + FIELD_N);
	}
	s.role[first] = R_DEF;
	s.role[opponent(first)] = R_ATK;
	s.turn_team = placement_team(s);
}

void keeper_stats(int position, const int bonus[GROW_K], int out[3]) {
	State t;   // 판 밖 선수 — 마커·태세 없이 그 선수 맨 값
	Player p;
	p.position = position;
	for (int k = 0; k < GROW_K; k++)
		p.bonus[k] = bonus[k];
	p.fat = 1;   // 맨 값 (조커 키퍼 보탬은 슛 판정 때 goal_hp 가 그때 체력으로 더함)
	out[0] = act_power(t, p, U_STANCE);
	out[1] = act_power(t, p, U_PASS, 1);   // 1칸 힘 = 능력치 (롱킥은 do_keep 이 거리로 깎는다)
	out[2] = act_range(t, p, C_KICK);
}

int default_gk(const int position[PER_TEAM], const int bonus[PER_TEAM][GROW_K]) {
	int best = -1, gk = PER_TEAM - 1, ks[3];
	for (int i = 0; i < PER_TEAM; i++) {
		keeper_stats(position[i], bonus[i], ks);
		if (ks[0] >= best)
			best = ks[0], gk = i;
	}
	return gk;
}

void set_lineup(State &s, int team, const int position[PER_TEAM], const int bonus[PER_TEAM][GROW_K], int gk) {
	if (gk < 0 || gk >= PER_TEAM)
		gk = default_gk(position, bonus);
	for (int i = 0, field = 0; i < PER_TEAM; i++) {
		Player &p = s.players[team * PER_TEAM + i];
		const bool keeper = i == gk;
		p.position = keeper || field++ < s.team_n ? position[i] : -1;   // 출전 인원 밖(후보)은 판에 안 선다
		for (int k = 0; k < GROW_K; k++)
			p.bonus[k] = bonus[i][k];
		p.fat = 0;   // 체력 가득 (경기 시작 체력은 set_stamina)
		p.pos = UNPLACED;
		p.placed_order = -1;
	}
	place_gk(s, team, team * PER_TEAM + gk);
	s.redeploy = 1;   // 놓기만 — 포지션은 정해졌다
}

void set_trial(State &s, int team_n) {
	s.team_n = std::max(1, std::min(FIELD_N, team_n));
	s.turn_team = placement_team(s);
}

// ---------- 시간 ----------

// 승패: 골이 많은 팀 → 같으면 무승부 (녹아웃은 비긴 채 끝나지 않는다 — 연장 골든골)
static void full_time(State &s) {
	s.phase = GAME_OVER;
	s.winner = s.goals[0] != s.goals[1] ? (s.goals[0] > s.goals[1] ? HOME : AWAY) : -1;
}

// 한 판 = 팀당 30차례 · 먼저 3골이면 바로 끝. 녹아웃이 정규 끝에 비기면 연장 — 같은 판을 차례 제한 없이 이어 먼저 넣은 팀 승 (골든골)
static bool clock(State &s) {
	const bool tied = s.goals[HOME] == s.goals[AWAY];
	if (s.goals[HOME] < WIN_GOALS && s.goals[AWAY] < WIN_GOALS && (s.turn_count < CARD_HALF_TURNS || (s.knockout && tied))) {
		if (s.turn_count >= CARD_HALF_TURNS)
			s.ot = 1;   // 비김 · 녹아웃 = 연장 (킥오프 없이 그 자리 그대로 이어 둔다)
		return false;
	}
	full_time(s);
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
	rest(s, s.turn_team);
	s.turn_count += 1;
	if (clock(s))
		return;
	s.turn_team = opponent(s.turn_team);
	turn_start(s, s.turn_team);
	refresh_if_stuck(s);
}

// 둘 수가 하나라도 있나 — 거의 늘 있다(빈 곁 칸으로 한 걸음). 빠른 길 먼저 보고, 애매하면 수 목록을 다 만든다
static bool any_action(const State &s) {
	const bool ko = kickoff_turn(s);
	for (const Player &p : s.players) {
		if (p.team != s.turn_team || !p.placed() || ko || spent_out(p))
			continue;
		for (const V2 &d : DIRS) {
			const V2 t = p.pos + d;
			if (in_bounds(t) && !player_at(s, t) && !is_goal(t) && !is_any_box(t))
				return true;
		}
	}
	std::vector<Action> v;
	enumerate_actions(s, v);
	return !v.empty();
}

// 둘 수가 없으면 그 차례는 저절로 끝 (차례 끝 수는 없다)
static void refresh_if_stuck(State &s) {
	if (s.phase != PLAY || s.pts < 1 || any_action(s))
		return;
	end_turn(s);
}

static void zone_ball(State &s);

static void after_action(State &s, int actor) {
	for (Player &q : s.players)   // 박스·골대 안에는 태세가 없다 (키퍼가 골대로 돌아감 포함) · 공 임자 버티기는 그대로
		if (q.tai && q.placed() && s.ball_owner != q.uid && (is_any_box(q.pos) || is_goal(q.pos)))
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

// 태세 선수의 존 칸 = 곁 네 칸 — 공 없는 팀만 (수치 0 이어도 존). 판 밖·골대·박스 칸은 빠진다 (박스는 골키퍼의 땅)
int zone_tiles(const State &s, const Player &p, V2 out[4]) {
	if (!p.tai || !p.placed() || p.team == s.ball_team())
		return 0;
	int n = 0;
	for (int k = 0; k < 4; k++) {
		const V2 t = p.pos + DIRS[k];
		if (in_bounds(t) && !is_goal(t) && !is_any_box(t))
			out[n++] = t;
	}
	return n;
}

static bool in_zone(const State &s, const Player &p, V2 t) {
	V2 z[4];
	const int n = zone_tiles(s, p, z);
	for (int i = 0; i < n; i++)
		if (z[i] == t)
			return true;
	return false;
}

// 존 겹침: 한 칸에 존이 여럿이면 수비수마다 차례로 겨룬다. 순서 = 월 상시 존 먼저 → 먼저 건 태세 → 같은 때 선 것은 센 존부터 → 먼저 놓인 선수 (12-03 묶음 15).
// 공은 처음 진 수비수가 갖는다
static bool zone_before(const Player &a, const Player &b) {
	if (a.aut != b.aut)
		return a.aut > b.aut;
	if (a.st_ord != b.st_ord)
		return a.st_ord < b.st_ord;
	if (a.stance != b.stance)
		return a.stance > b.stance;
	return a.placed_order < b.placed_order;
}

static int zone_list(const State &s, int team, V2 t, int out[PER_TEAM]) {   // 칸 t 를 존으로 덮는 team 수비수 (겨루는 순서)
	int n = 0;
	for (const Player &q : s.players)
		if (q.team == team && in_zone(s, q, t))
			out[n++] = q.uid;
	std::sort(out, out + n, [&](int a, int b) { return zone_before(s.players[a], s.players[b]); });
	return n;
}

// 스크린 (11-27 묶음 10): 길 위 아군이 선 칸(끝 칸 제외) · 그 아군이 태세 중(존이든 우리 차례 태세든)이면 스크린 선수 —
// 스크린 경합(screen_do — 11-27 묶음 14) 뒤 남은 존과 보통 존 경합. 길 고르기(run_tile)는 같은 셈을 screen_cut 으로 미리 본다
static int screener(const State &s, const Player &p, V2 tile, bool last) {
	if (last)
		return -1;
	const Player *q = player_at(s, tile);
	if (!q || q->team != p.team || q->uid == p.uid || !q->tai)
		return -1;
	return q->uid;
}


// 스크린 경합 뒤 존 힘 (run_tile 미리 셈 — screen_do 와 같은 값): 스크린이 살아 있으면 존과 먼저 겨룬다 — 이기면(동점 포함) 존 꺼짐(0) · 지면 존에 차이가 남고 스크린 끝(−1)
static int screen_cut(int stance, int &sc) {
	if (sc < 0)
		return stance;
	if (sc >= stance) {
		sc -= stance;
		return 0;
	}
	const int dv = stance - sc;
	sc = -1;
	return dv;
}

// 경합: 동점이면 공 쪽이 이긴다 (11-26 묶음 7) — 존(공 힘 ≥ 태세) · 태클(버티는 힘 ≥ 태클 힘이면 지킴) · 슛(남은 힘 ≥ 골대 체력 = 골)
static inline bool ball_wins(int ball, int def) { return ball >= def; }

// 존 경합: 공 든 쪽이 그 칸의 수비수 태세에 건다 (협동 수비 없음) · 진 수비수는 태세가 풀린다 (이긴 수비수는 공을 뺏는다 — 부르는 쪽)
static bool zone_contest(State &s, const Player &atk, int atk_val, int du, V2 tile, int dv) {
	const bool win = ball_wins(atk_val, dv);
	emit({ 0, atk.uid, du, tile, atk_val, dv, win ? 1 : 0, {} });
	if (win)
		release(s.players[du]);
	return win;
}

// 스크린 경합: 스크린 선수 태세 수치(피지컬에서 시작) : 그 칸 존 힘 · 동점 = 공 쪽(스크린). 겹친 존 = zone_list 순서대로.
// 이긴 쪽에 차이가 남는다 (12-03 묶음 15): 스크린이 이기면 그 존 꺼짐 · 스크린은 남은 수치로 태세 그대로 다음 존과 · 지면 스크린 풀림 · 존은 차이만 남음.
// 사건 5 (a 스크린 · b 수비 · va 스크린 힘 · vb 존 힘 · win = 스크린 승)
static void screen_do(State &s, int su, V2 tile, const int *dl, int nd) {
	Player &sp = s.players[su];
	for (int i = 0; i < nd && sp.tai; i++) {
		Player &d = s.players[dl[i]];
		if (!d.tai)
			continue;
		const int sc = sp.stance, dv = d.stance;
		const bool win = sc >= dv;
		emit({ 5, su, d.uid, tile, sc, dv, win ? 1 : 0, {} });
		if (win) {
			sp.stance = sc - dv;
			release(d);
		} else {
			d.stance = dv - sc;
			release(sp);
		}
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

// 길의 경합 셈 (12-04 「몸 통과 · 이기는 길만」) — run_zones·run_bodies 와 같은 판정을 상태를 바꾸지 않고 센다.
// 칸마다 ① 존(공 길만 — 칸의 존 수비수마다 한 번 · 스크린 = 끝 칸 빼고 태세 아군 칸이 존 힘을 깎음) ② 적의 몸(골대 칸 빼고 — 피지컬).
// 경합은 처음 힘과 상관없이 정해지므로(겨룰 상대·상대 값이 길로만 정해짐) 길마다 「이기려면 있어야 하는 처음 힘」(need)과
// 「깎인 힘 합」(spent)만 센다: 처음 힘 ≥ need 면 모두 이김 · 남은 힘 = 처음 힘 − spent.
// 동점 = 공 가진 팀 (존은 늘 공 쪽 · 공 없는 팀 선수가 공 가진 팀 몸을 지나면 더 커야 함)
struct Foe {
	const State *s;
	bool zone;   // true = 공 길(드리블·땅볼 패스·슛 — 존 경합) · false = 공 없는 이동 (몸만)
	int uid, val;   // val = 처음 힘
};

struct Run {
	int need = 0, spent = 0;
	unsigned met = 0;   // 이미 겨룬 수비수 (존은 수비수마다 한 번 · 몸을 지나간 적은 풀려 존도 없다)
};

static bool body_wins(const State &s, int team, int val, int ph) { return val > ph || (val == ph && s.ball_team() == team); }

// 칸 표 (한 번 만들어 길마다 쓴다): 적의 몸(피지컬) · 그 칸 존 수비수(겨루는 순서) · 스크린 힘(태세 아군 — 나 빼고)
struct Tiles {
	signed char body[NT], scr[NT], nz[NT], zl[NT][PER_TEAM];
	int ph[PLAYERS], st[PLAYERS];
	int strict;   // 1 = 공 없는 팀이 지나감 (몸 동점 = 짐)
};

static void make_tiles(const State &s, const Player &me, bool zone, Tiles &T) {
	std::memset(T.body, -1, sizeof(T.body));
	std::memset(T.scr, -1, sizeof(T.scr));
	std::memset(T.nz, 0, sizeof(T.nz));
	T.strict = s.ball_team() == me.team ? 0 : 1;
	int dl[PLAYERS], nd = 0;
	for (const Player &q : s.players) {
		T.ph[q.uid] = phys(q), T.st[q.uid] = q.stance;
		if (!q.placed())
			continue;
		if (q.team != me.team) {
			if (!is_goal(q.pos))
				T.body[idx(q.pos)] = (signed char)q.uid;
			V2 zz[4];
			if (zone && zone_tiles(s, q, zz) > 0)
				dl[nd++] = q.uid;
		} else if (q.uid != me.uid && q.tai) {
			T.scr[idx(q.pos)] = (signed char)q.uid;
		}
	}
	std::sort(dl, dl + nd, [&](int a, int b) { return zone_before(s.players[a], s.players[b]); });
	for (int i = 0; i < nd; i++) {
		V2 z[4];
		const int n = zone_tiles(s, s.players[dl[i]], z);
		for (int k = 0; k < n; k++)
			T.zl[idx(z[k])][T.nz[idx(z[k])]++] = (signed char)dl[i];
	}
}

static void run_tile(const Tiles &T, V2 t, bool last, Run &r) {
	const int i = idx(t);
	if (T.nz[i]) {
		int sc = last || T.scr[i] < 0 ? -1 : T.st[T.scr[i]];   // 스크린 = 끝 칸 빼고 태세 아군 칸 (screener)
		for (int k = 0; k < T.nz[i]; k++) {
			const int du = T.zl[i][k];
			if (r.met >> du & 1u)
				continue;
			r.met |= 1u << du;
			const int dv = screen_cut(T.st[du], sc);
			r.need = std::max(r.need, r.spent + dv);   // 동점 = 공 (ball_wins)
			r.spent += dv;
		}
	}
	const int q = T.body[i];
	if (q >= 0) {
		r.need = std::max(r.need, r.spent + T.ph[q] + T.strict);   // body_wins
		r.spent += T.ph[q];
		r.met |= 1u << q;
	}
}

static Run run_path(const Foe &f, const std::vector<V2> &p) {
	Run r;
	Tiles T;
	make_tiles(*f.s, f.s->players[f.uid], f.zone, T);
	for (size_t i = 0; i < p.size(); i++)
		run_tile(T, p[i], i + 1 == p.size(), r);
	return r;
}

// 엔진 기본 길의 순서 (망이 있으면 화면·AI 는 간 뒤의 상태로 고른다: value_path). 작을수록 좋다:
// (a) 지는 경합 (지는 길은 아예 수가 아니다 — route 가 버린다) (b) 남은 힘이 큰 길 (c) 걸음 (d) 위아래 대칭 동점 깨기
struct PathKey {
	int lose = 0, left = 0, len = 0, mid = 0;   // left = −남은 힘 (남은 힘이 큰 길)
};

static PathKey path_key(const Foe *f, const std::vector<V2> &p) {
	PathKey k;
	k.len = int(p.size());
	for (const V2 &t : p)
		k.mid += std::abs(2 * t.y - (H - 1));   // 가운데 줄에서 먼 만큼 (위아래 대칭)
	if (!f)
		return k;
	const Run r = run_path(*f, p);
	k.lose = r.need > f->val;
	k.left = k.lose ? 0 : -(f->val - r.spent);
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

// 같은 칸 두 번 없는 모든 길을 돈다 (범위 안 · 골대 × — 골대는 goal_dest 끝으로만 · 적의 몸은 지나갈 수 있다 — 경합은 run_tile). at(cur) → 끝에 닿은 길, cut(걸음 하한) → true 면 가지치기
template <class At, class Cut>
static void walk_paths(V2 from, V2 dest, int max_steps, V2 goal_dest, At at_dest, Cut cut) {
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
			if (!in_bounds(t) || used[idx(t)] || (t == goal_dest ? t != dest : is_goal(t)))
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

// 엔진이 고르는 기본 길 (안 그린 길·AI 기본값): 이기는 길 가운데 PathKey 가 가장 작은 길 (지는 길은 버린다 — 12-04). f = 경합 보기 또는 null(경합 없는 행동)
static std::vector<V2> best_path(V2 from, V2 dest, int max_steps, const Foe *f, V2 goal_dest) {
	std::vector<V2> best;
	PathKey bk;
	walk_paths(from, dest, max_steps, goal_dest,
			[&](const std::vector<V2> &cur) {
				PathKey k = path_key(f, cur);
				if (!k.lose && (best.empty() || key_less(k, cur, bk, best)))
					best = cur, bk = k;
			},
			[&](int lb) { return !best.empty() && bk.left == (f ? -f->val : 0) && lb > bk.len; });   // 경합 없는 길이 이미 있다 — 더 긴 길은 볼 것 없다
	return best;
}

// 그린 길이 쓸 만한가: 출발 칸에 붙어 한 칸씩, 같은 칸 두 번 ×, 범위 안, 골대 ×, 끝 = dest (골대는 끝으로만)
static bool path_ok(V2 from, const std::vector<V2> &p, V2 dest, int max_steps, V2 goal_dest) {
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
		if (t == goal_dest ? i + 1 != p.size() : is_goal(t))
			return false;
		prev = t;
	}
	return true;
}

// 그린 길이 있으면 그것(쓸 수 없거나 지는 길이면 빈 길 = 실행 안 함), 없으면 엔진이 고른 길
static std::vector<V2> route(V2 from, V2 dest, int max_steps, const Foe *f, V2 goal_dest) {
	if (g_path)
		return path_ok(from, *g_path, dest, max_steps, goal_dest) && !path_key(f, *g_path).lose ? *g_path : std::vector<V2>();
	return best_path(from, dest, max_steps, f, goal_dest);
}

// 골대만 벽 (넓이 우선 칸 순서용 — 적의 몸은 경합으로 가른다)
static struct GoalWall {
	bool b[NT] = {};
	GoalWall() {
		for (int k = 0; k < GOAL_N; k++)
			b[idx(goal_tile(HOME, k))] = b[idx(goal_tile(AWAY, k))] = true;
	}
} g_goal_wall;
static const bool *const goal_wall = g_goal_wall.b;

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
	auto go = [&](auto &&self, V2 at, int steps, const Run &r) -> void {
		for (const V2 &d : DIRS) {
			const V2 t = at + d;
			if (!in_bounds(t) || used[idx(t)])
				continue;
			const int i = idx(t);
			const bool goal = is_goal(t);
			if (goal && (end_goal < 0 || !is_goal_of(end_goal, t)))
				continue;
			if (!na || want[i]) {
				Run e = r;
				run_tile(T, t, true, e);
				if (e.need <= cap)
					need[i] = std::min(need[i], e.need);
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
			if (c.need > cap)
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
		make_tiles(s, me, f.zone, T);
		for (const V2 &x : *pre)
			used[idx(x)] = true;
		go(go, pre->back(), int(pre->size()), *r0);
		return;
	}
	bool foe = false;   // 경합이 날 수 있나 — 적의 몸(지나는 칸)·존(곁)이 범위 안에 없으면 넓이 우선으로 충분
	for (const Player &q : s.players)
		foe = foe || (q.placed() && q.team != me.team && manhattan(from, q.pos) <= rng + (f.zone ? 1 : 0));
	if (foe) {
		make_tiles(s, me, f.zone, T);
		go(go, from, 0, Run());
		return;
	}
	Reach r;
	reach(from, rng, goal_wall, UNSET, r);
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

// 설 수 있는 칸: 박스·골대 칸 × · 골키퍼는 자기 진영만 (골대로 돌아가기는 move_dest_ok)
static bool stand_ok(const State &s, const Player &p, V2 t) {
	if (is_gk(s, p) && !is_own_half(p.team, t))
		return false;
	return in_bounds(t) && !player_at(s, t) && !is_goal(t) && !is_any_box(t);
}

static bool move_dest_ok(const State &s, const Player &p, V2 t) {
	return stand_ok(s, p, t) || (is_gk(s, p) && is_goal_of(p.team, t) && !in_goal(s, p));   // 키퍼는 골대로 돌아갈 수 있다
}

// 길이 떠나는 칸: 골대 안 키퍼는 골대 두 칸 어느 쪽에서든 (두 칸을 한 칸처럼)
static int origins(const State &s, const Player &p, V2 o[2]) {
	if (!in_goal(s, p))
		return o[0] = p.pos, 1;
	o[0] = goal_tile(p.team, 0), o[1] = goal_tile(p.team, 1);
	return 2;
}

// 타이탄 밀기 (능력 — 태세와 따로 · 12-03 묶음 15): 도착 칸 상하좌우의 적을 1칸 바깥으로 · 2차 성장 = 지나가는 칸마다 (지나는 순서대로 · 적마다 한 번).
// 공을 쥐거나 태세 중인 타이탄은 안 밂 · 타이탄 피지컬 > 그 적 피지컬(동점 = 공 가진 팀 쪽 승) · 밀 칸이 막히면(판 밖·사람·박스·골대 · 키퍼는 상대 진영 · 타이탄이 앞으로 지날 칸) 그 적만 그대로.
// 태세 수치는 안 건드린다. 사건 6 = 피지컬 경합 (a = 이긴 타이탄 · b = 밀린 선수)
static void titan_push(State &s, const Player &p, const std::vector<V2> &path) {
	if (p.position != TITAN || !p.placed() || s.ball_owner == p.uid || p.tai || path.empty())
		return;
	unsigned done = 0;
	const size_t i0 = spec_lv(p) >= 2 ? 0 : path.size() - 1;
	for (size_t i = i0; i < path.size(); i++)
		for (const V2 &d : DIRS) {
			const Player *q = player_at(s, path[i] + d);
			if (!q || q->team == p.team || (done >> q->uid & 1u) || !phys_beats(s, p, *q))
				continue;
			const V2 to = q->pos + d;
			bool ahead = false;
			for (size_t j = i + 1; j < path.size(); j++)
				ahead = ahead || path[j] == to;
			if (ahead || !stand_ok(s, *q, to))
				continue;
			Player &qm = s.players[q->uid];
			done |= 1u << qm.uid;
			emit({ 6, p.uid, qm.uid, qm.pos, phys(p), phys(qm), 1, {} });
			qm.pos = to;
			emit({ 1, qm.uid, -1, qm.pos, 0, 0, 0, {} });
		}
}

// 길의 경합 (run_tile 과 같은 판정 — 12-04 몸 통과): 칸마다 ① 존(공 길만 · 그 칸 존 수비수와 차례로(zone_list) · 수비수마다 한 번 · 스크린 칸은 먼저 스크린 경합(screen_do))
// ② 적의 몸 = 남은 힘 : 그 적 피지컬 (동점 = 공 가진 팀) — 이기면 그만큼 깎이고 지나간다 · 진 쪽(지나가게 둔 적)은 태세가 풀린다.
// 이긴 만큼 힘이 남아 다음과 겨룬다(val). 지는 길은 수가 아니므로(route) 지는 일은 상대 차례 경합뿐이지만, 지면 그 적이 공을 갖고(이긴 차이로 버팀) 끝 — 뺏긴 칸을 돌려준다 (끝까지 가면 UNSET).
// 사건 7 = 몸 통과 (a 지나간 선수 · b 몸 · at 칸 · va 내 힘 · vb 피지컬 · win)
static V2 run_zones(State &s, int uid, int &val, const std::vector<V2> &path, bool zone = true) {
	bool met[PLAYERS] = {};
	const int team = s.players[uid].team, opp = opponent(team);
	for (size_t k = 0; k < path.size(); k++) {
		const V2 t = path[k];
		int dl[PER_TEAM];
		const int nd = zone ? zone_list(s, opp, t, dl) : 0;
		if (nd) {
			const int su = screener(s, s.players[uid], t, k + 1 == path.size());
			if (su >= 0)
				screen_do(s, su, t, dl, nd);   // 스크린 경합 먼저 — 진 존은 꺼지고 이긴 존은 차이만 남음
		}
		for (int i = 0; i < nd; i++) {
			const int du = dl[i];
			if (met[du] || !s.players[du].tai)
				continue;
			met[du] = true;
			const int dv = s.players[du].stance;
			if (!zone_contest(s, s.players[uid], val, du, t, dv)) {
				set_owner(s, du);   // 수비수가 제 칸에서 공을 갖는다
				mark_steal(s, dv - val);
				return t;
			}
			val -= dv;
		}
		const Player *q = is_goal(t) ? nullptr : player_at(s, t);
		if (q && q->team != team) {
			const int qu = q->uid, ph = phys(*q);
			const bool win = body_wins(s, team, val, ph);
			emit({ 7, uid, qu, t, val, ph, win ? 1 : 0, {} });
			if (!win) {
				if (zone) {
					set_owner(s, qu);
					mark_steal(s, ph - val);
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
// 태클 힘 = 그 선수의 태세 남은 수치 (12-03 묶음 15). 힘 > 버티는 힘이면 뺏음(이긴 차이로 버팀) · 아니면 태클한 선수만 풀리고 공 임자는 차이만 남음
static void tackle_do(State &s, int tuid, int tv) {
	const Player &h = s.players[s.ball_owner];
	const int hv = spent_out(h) ? 0 : s.hold;   // 체력 0 인 공 임자 = 버티는 힘 0
	const bool win = !ball_wins(hv, tv) || spent_out(h);
	emit({ 0, tuid, h.uid, h.pos, tv, hv, win ? 1 : 0, {} });
	if (win) {
		set_owner(s, tuid);
		mark_steal(s, tv - hv);
	} else {
		s.hold = hv - tv;
		release(s.players[tuid]);
	}
}

static bool tackle_if_adjacent(State &s, int uid) {   // 곁에 상대 공 임자가 있으면 태클 (박스 칸 ×) · 월 상시 존은 존만 — 곁에 가면 꺼지고 태클 없음
	Player &p = s.players[uid];
	if (!p.tai || s.ball_owner < 0 || s.players[s.ball_owner].team == p.team || manhattan(p.pos, s.players[s.ball_owner].pos) != 1 || is_any_box(p.pos))
		return false;
	if (p.aut) {
		release(p);
		return false;
	}
	tackle_do(s, uid, p.stance);
	return true;
}

// ---------- 액션 ----------

// 키퍼가 공을 쥔 팀 (11-26 묶음 7): 키퍼가 공을 놓을 때까지 키퍼만 (패스·드리블)
static bool keeper_locked(const State &s, const Player &p) { return s.keeper == p.team && s.gk[p.team] >= 0 && s.ball_owner == s.gk[p.team]; }

// 엔진 = 무조건 (12-04 사용자 「엔진 무조건」): 조건이 되면 모든 행동을 체력 2로 포인트 없이 (부스터 곁 1) · 안 되면 보통 행동(포인트 1 · 체력 1)
// 1차 = 체력 가득일 때 / 2차 = 가득 아니어도 · 횟수 제한 없음 · 체력이 그 값보다 모자라면 보통 행동
static bool engine_free(const State &s, const Player &p) {
	return p.position == ENGINE && (spec_lv(p) >= 2 || p.fat <= 0) && stam(p) >= std::max(1, stam_cost(s, p, 2));
}

static bool can_act(const State &s, const Player &p) {
	if (!(s.phase == PLAY && p.placed() && p.team == s.turn_team && s.pts >= 1 && !spent_out(p) && !(keeper_locked(s, p) && p.uid != s.ball_owner)))
		return false;   // 한 선수가 여러 번 행동해도 된다 · 체력 0 = 행동 불가
	return true;
}

static bool may_carry(const State &s, const Player &p) {   // 공 임자 · 킥오프 차례면 킥오프 팀 누구나 (골대 안 키퍼도 — 공을 쥔 키퍼처럼 · 11-27 묶음 12)
	return s.ball_owner == p.uid || (kickoff_turn(s) && p.team == s.turn_team);
}

// 행동 값 = 포인트 1 · 체력 1 (부스터 곁 −1 — 출발 칸에서 잰다) · 엔진 조건이 되면 체력 2 (포인트 없음 — engine_free).
// 드리블·패스·슛은 태세가 풀린다 (keep = 이동·태세)
static void pay_point(State &s, int uid, bool keep = false) {
	Player &p = s.players[uid];
	g_joker = p.position == JOKER && p.fat <= 0 ? uid : -1;   // 조커 판정 = 체력 쓰기 전
	if (engine_free(s, p))
		tire(s, uid, 2), p.eused++;
	else
		s.pts -= 1, tire(s, uid);
	if (!keep)
		release(p);
}

// 도착 스크린: 공 없는 공 가진 팀 태세 선수가 상대 존 칸에 서면(움직여 가든 그 자리에서 켜든) 바로 스크린 경합(screen_do) · 존이 없으면 아무 일 없음
static bool arrive_screen(State &s, int uid) {
	const Player &p = s.players[uid];
	if (!p.tai || s.ball_owner == uid || s.ball_team() != p.team)
		return false;
	int dl[PER_TEAM];
	const int nd = zone_list(s, opponent(p.team), p.pos, dl);
	if (!nd)
		return false;
	screen_do(s, uid, p.pos, dl, nd);   // 스크린 경합 (11-27 묶음 14)
	return true;
}

static bool do_move(State &s, int uid, V2 dest) {
	const Player &p = s.players[uid];
	if (!can_act(s, p) || kickoff_turn(s) || s.ball_owner == uid || !move_dest_ok(s, p, dest))
		return false;
	const int rng = act_range(s, p, C_MOVE);
	V2 from[2], to[2];
	const int nf = origins(s, p, from);
	const bool home = is_goal_of(p.team, dest);   // 키퍼가 골대로 돌아감 — 두 칸 어느 쪽에 닿아도 된다
	const int nt = home ? 2 : 1;
	to[0] = home ? goal_tile(p.team, 0) : dest, to[1] = goal_tile(p.team, 1);
	std::vector<V2> path;
	int pow = 0;
	for (int i = 0; i < nf; i++)
		for (int j = 0; j < nt; j++) {
			const Foe f{ &s, false, uid, act_power(s, p, U_MOVE, manhattan(from[i], to[j])) };   // 몸 통과 힘 = 무브 + 1 − 거리 (12-04)
			std::vector<V2> c = route(from[i], to[j], rng, &f, home ? to[j] : UNSET);
			if (!c.empty() && (path.empty() || c.size() < path.size()))
				path = c, pow = f.val;
		}
	if (path.empty())
		return false;
	if (home)
		dest = goal_tile(p.team, 0);   // 골대 안 = 대표 칸
	const int team = p.team;
	const V2 start = p.pos;
	emit({ 4, uid, -1, dest, pow, 0, 0, path });
	// 태세 중인 선수가 움직여도 태세는 그대로 — 몸 통과(피지컬) · 능력(타이탄 밀기) 먼저, 그 뒤 도착해서 상대 공 임자 곁이면 태클 · 공 가진 팀이 상대 존 칸이면 스크린
	pay_point(s, uid, true);
	run_zones(s, uid, pow, path, false);   // 공 없는 이동 = 존 무시 · 적의 몸만
	s.players[uid].pos = dest;
	titan_push(s, s.players[uid], path);   // 태세 중·공 쥔 타이탄은 안 밂
	if (s.players[uid].tai && (is_any_box(dest) || is_goal(dest)))
		release(s.players[uid]);   // 박스·골대 안 = 태세 없음 (키퍼가 골대로 돌아감 포함)
	else if (s.players[uid].tai && !tackle_if_adjacent(s, uid))
		arrive_screen(s, uid);
	if (path.size() >= 3 && (dest.x - start.x) * forward_dir(team) > 0)
		rep_add(s, uid, SPRINTER);
	after_action(s, team);
	return true;
}

static bool do_dribble(State &s, int uid, V2 dest) {
	const Player &p = s.players[uid];
	if (!can_act(s, p) || !may_carry(s, p) || !stand_ok(s, p, dest))
		return false;   // 공을 쥔 키퍼는 골대에서 드리블해 나와도 된다 (11-26 묶음 7)
	int pow = act_power(s, p, U_DRIBBLE, manhattan(p.pos, dest));   // 드리블 힘 = 가는 거리에 반비례
	const Foe f{ &s, true, uid, pow };
	std::vector<V2> path = route(p.pos, dest, act_range(s, p, C_MOVE), &f, UNSET);
	if (path.empty())
		return false;
	const int team = p.team;
	const V2 from = p.pos;
	emit({ 4, uid, -1, dest, pow, 0, 0, path });
	if (s.ball_owner == -1)
		set_owner(s, uid);   // 킥오프 — 이 선수가 공을 갖고 시작한다
	pay_point(s, uid);
	const V2 cut = run_zones(s, uid, pow, path);
	const V2 end = cut == UNSET ? path.back() : cut;
	s.players[uid].pos = end;
	titan_push(s, s.players[uid], std::vector<V2>{ end });   // 드리블 끝 — 공을 쥔 타이탄은 안 밂 (뺏겼으면 도착 칸 곁만)
	if (s.ball_owner == uid) {
		s.hold = pow;   // 드리블 뒤 버티는 힘 = 그 드리블의 남은 힘
		if ((end.x - from.x) * forward_dir(team) > 0)
			rep_add(s, uid, TRICKSTER);
	}
	after_action(s, team);
	return true;
}

// 패스 받을 칸 = 동료(나 아님) 칸뿐 — 오프사이드·빈 칸 패스 없음 · 골대 안 키퍼는 못 받음
static bool pass_dest_ok(const State &s, const Player &p, V2 t) {
	if (is_any_box(t) || is_goal(t))
		return false;
	const Player *r = player_at(s, t);
	return r && r->team == p.team && r->uid != p.uid;
}

static bool send_ball(State &s, const Player &p, int &val, const std::vector<V2> &path) {   // true = 끊겼다 · val = 남은 힘
	return run_zones(s, p.uid, val, path) != UNSET;
}

// 패스의 공 길: 6칸 이상 = 공중볼(떨어지는 칸만 — 경합 없음), 아니면 땅볼 길. 못 차면 빈 길
static std::vector<V2> kick_path(const State &s, const Player &p, V2 dest, int pow) {
	const int rng = act_range(s, p, C_KICK);
	const int dist = manhattan(p.pos, dest);
	if (dist > rng)
		return {};
	if (dist >= LONG_PASS_MIN)
		return { dest };
	const Foe f{ &s, true, p.uid, pow };
	return route(p.pos, dest, rng, &f, UNSET);
}

static bool do_pass(State &s, int uid, V2 dest) {
	const Player &p = s.players[uid];
	if (!can_act(s, p) || !may_carry(s, p) || !pass_dest_ok(s, p, dest))
		return false;
	const int dist = manhattan(p.pos, dest);
	const bool aerial = dist >= LONG_PASS_MIN;
	int pow = act_power(s, p, U_PASS, dist);
	std::vector<V2> path = kick_path(s, p, dest, pow);
	if (path.empty())
		return false;
	const int team = p.team;
	const int ru = player_at(s, dest)->uid;
	emit({ 4, uid, -1, dest, pow, aerial ? 1 : 0, 0, path });
	if (s.ball_owner == -1)
		set_owner(s, uid);
	pay_point(s, uid);
	if (!send_ball(s, p, pow, path)) {
		set_owner(s, ru);
		get_hold(s, ru, pow);   // 받은 선수 힘 = 그 패스의 남은 힘 · 태세 중이면 그 수치와 큰 쪽 · 타워 = 상시 버티기
	}
	after_action(s, team);
	return true;
}

// 슛할 골대 칸과 길: 범위 안 두 칸 가운데 안 지고 · 남은 힘이 큰 쪽 (path_key). 못 차면 빈 길
static std::vector<V2> shot_route(const State &s, const Player &p, V2 &goal, int &pow) {
	const int rng = act_range(s, p, C_SHOT);
	std::vector<V2> best;
	PathKey bk;
	for (int k = 0; k < GOAL_N; k++) {
		const V2 g = goal_tile(opponent(p.team), k);
		const int pw = act_power(s, p, U_SHOT, manhattan(p.pos, g));
		const Foe f{ &s, true, p.uid, pw };
		const int d = manhattan(p.pos, g);
		std::vector<V2> path = d >= LONG_PASS_MIN ? (d <= rng ? std::vector<V2>{ g } : std::vector<V2>()) : route(p.pos, g, rng, &f, g);   // 6칸부터 공중 슛 = 길 경합 없음 · 키퍼만
		if (path.empty())
			continue;
		const PathKey key = path_key(&f, path);
		if (best.empty() || key.lose < bk.lose || (key.lose == bk.lose && (key.left < bk.left || (key.left == bk.left && path.size() < best.size()))))
			best = path, bk = key, goal = g, pow = pw;
	}
	return best;
}

// 슛을 막는 골대 체력 판정값 = 남은 골대 체력 + 키퍼 조커 보탬 (11-27 묶음 9 — 키퍼도 예외 없음 · 가상 키퍼는 0)
int goal_hp(const State &s, int team) {
	const int g = s.gk[team];
	return s.ghp[team] + (g >= 0 && g < PLAYERS ? joker_bonus(s.players[g]) : 0);
}

static bool do_shot(State &s, int uid) {
	const Player &p = s.players[uid];
	if (!can_act(s, p) || !may_carry(s, p))
		return false;   // 키퍼도 보통 공 임자 — 범위 안이면 슛 (11-27 묶음 13 · 골대 안·막은 뒤 슛 × 없앰)   // 킥오프 차례 첫 수로도 슛 (골대 안 키퍼는 공을 쥔 때처럼 슛 × · 11-27 묶음 12)
	V2 goal = opponent_goal(p.team);
	int pow = 0;
	std::vector<V2> path = shot_route(s, p, goal, pow);
	if (path.empty())
		return false;
	const int team = p.team;
	emit({ 4, uid, -1, goal, pow, 2, 0, path });
	if (s.ball_owner == -1)
		set_owner(s, uid);   // 킥오프 — 이 선수가 공을 갖고 시작한다
	pay_point(s, uid);
	if (send_ball(s, p, pow, path)) {
		after_action(s, team);
		return true;
	}
	// 슛 길의 경합을 뚫고 골대에 닿았다 — 남은 힘 ≥ 골대 체력이면 골 · 아니면 남은 힘만큼 체력을 깎고 막힘
	const int keeper = opponent(team);
	const bool in = s.gk_in(keeper);   // 키퍼가 골대 밖이면 체력 0 (남은 체력은 그대로 두었다가 돌아오면 다시 씀)
	const int ghp = in ? goal_hp(s, keeper) : 0;   // 조커 키퍼 가득 = 골대 체력 판정 +단계
	const bool scored = ball_wins(pow, ghp);
	if (in)
		s.ghp[keeper] = std::min(s.ghp[keeper], std::max(0, ghp - pow));   // 남은 체력 = 판정 체력 − 슛 힘 (조커 보탬도 막는 데 쓰임 · 원래 체력보다 늘지는 않음 — 12-03 고침)
	if (!scored) {   // 막힘 = 키퍼가 공을 쥔다 → 놓을 때까지 그 팀은 키퍼만 (패스·드리블 — 11-26 묶음 7) · 판에 키퍼가 없으면 가상 키퍼 롱킥
		s.keeper = -1;
		set_owner(s, s.gk[keeper]);   // 가상 키퍼(−1) = 공 임자 없음
		if (s.gk[keeper] < 0) {
			s.hold = 0;
			flip(s, keeper);
		}
		s.keeper = keeper;
		emit({ 9, keeper, -1, goal, s.ghp[keeper], pow, 0, {} });   // 사건 9 = 키퍼가 막음 (a = 키퍼 팀 · at = 골대 칸 · va = 남은 체력 · vb = 깎은 힘)
		after_action(s, team);   // 공을 잃었다 — 남은 포인트는 사라지고 상대 차례
		return true;
	}
	s.goals[team] += 1;
	emit({ 2, team, pow, goal, pow, 0, 1, {} });
	rest(s, team);
	s.turn_count += 1;   // 넣은 팀의 차례는 여기서 끝
	if (!clock(s))
		restart_half(s, team);
	return true;
}

// 가상 키퍼(판에 키퍼가 없는 시험판만) 롱킥: 킥 범위(골대 두 칸 중 가까운 칸에서 — goal_dist) 안 아군 발밑으로 (공중볼 · 경합 없음 · 포인트 1).
// 받은 선수 버티는 힘 = 킥 + 1 − 거리. 찰 곳이 없으면 차례가 넘어간다. 판 위 키퍼는 보통 패스·드리블 (11-26 묶음 7)
static bool keep_ok(const State &s, const Player &q) {
	const int team = s.keeper;
	if (team < 0 || s.gk[team] >= 0)
		return false;
	return q.team == team && q.placed() && !is_any_box(q.pos) && !is_goal(q.pos) && goal_dist(team, q.pos) <= s.gk_range[team];
}

static bool do_keep(State &s, int uid, V2 dest) {
	if (s.phase != PLAY || s.keeper != s.turn_team || s.pts < 1)
		return false;
	const int team = s.keeper;
	if (uid < 0 || uid >= PLAYERS || !keep_ok(s, s.players[uid]))
		return false;
	const Player &q = s.players[uid];
	const int pow = std::max(1, s.gk_kick[team] + 1 - goal_dist(team, q.pos));
	emit({ 4, -1, uid, q.pos, pow, 3, 0, { q.pos } });   // 사건 4 · vb 3 = 키퍼 롱킥 (a = −1 · b = 받는 선수 · at = 받는 칸 · va = 힘)
	s.keeper = -1;
	set_owner(s, uid);
	get_hold(s, uid, pow);
	s.pts -= 1;
	after_action(s, team);
	return true;
}

// 태세: 공 없는 선수만 제자리 · 포인트 1 · 체력 1 · 태세 중 다시 = 스탯까지 다시 채움 (12-03 묶음 15). 박스 안(골대 안 키퍼 포함) · 키퍼가 공을 쥔 팀 · 킥오프 차례 = 못 함 · 공 임자 버티기 없음(12-03 사용자 — 타워만 저절로)
static bool can_stance(const State &s, const Player &p) {   // 공 없는 선수만 (12-03 사용자 「버티기 없애」 — 공 임자·킥오프 차례 공 잡기 전 ×)
	return can_act(s, p) && s.ball_owner != p.uid && !kickoff_turn(s) && !is_any_box(p.pos) && !is_goal(p.pos) && s.keeper != p.team;
}

static bool do_stance(State &s, int uid, V2 dest) {
	Player &p = s.players[uid];
	if (!can_stance(s, p) || dest != p.pos)
		return false;
	pay_point(s, uid, true);
	const bool had = p.tai != 0;
	p.tai = 1, p.aut = 0;
	p.st_ord = ++s.st_seq;
	if (s.ball_team() == p.team) {
		p.stance = std::max(had ? p.stance : 0, hold_stat(p));   // 대기 = 피지컬 · 상대 존 칸이면 바로 스크린
		arrive_screen(s, uid);
	} else {
		p.stance = std::max(had ? p.stance : 0, zone_stat(s, p));   // 존 = 디펜스 · 곁에 상대 공 임자 = 바로 태클
		tackle_if_adjacent(s, uid);
	}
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
		const int av = spent_out(h) ? 0 : s.hold;
		if (!zone_contest(s, h, av, du, h.pos, dv) || spent_out(h)) {
			set_owner(s, du);
			mark_steal(s, dv - av);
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
		case A_KEEP: return do_keep(s, a.uid, a.dest);
	}
	return false;   // 차례 끝 수는 없다 — 둘 수가 없을 때만 저절로 끝
}

bool apply_action(State &s, const Action &a) {
	if (s.phase == PLAY && s.keeper == s.turn_team && (s.gk[s.keeper] < 0 ? a.t != A_KEEP : a.t != A_DRIBBLE && a.t != A_PASS))
		return false;   // 키퍼가 공을 쥔 차례: 판 위 키퍼 = 패스·드리블뿐 (키퍼만 — can_act) · 가상 키퍼 = 롱킥뿐
	const bool u = a.uid >= 0 && a.uid < PLAYERS;
	const int team = s.turn_team;
	g_met = 0;
	g_joker = -1;
	const bool ok = apply_one(s, a);
	g_joker = -1;
	if (!ok)
		return false;
	if (u && a.t != A_PLACE && s.players[a.uid].team == team && s.turn_team == team)
		s.players[a.uid].acted = 1;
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
	const V2 dest = a.t == A_SHOT ? (is_goal_of(opponent(p.team), a.dest) ? a.dest : opponent_goal(p.team)) : a.dest;
	if ((kick && manhattan(p.pos, dest) >= LONG_PASS_MIN) || in_goal(s, p) || is_goal_of(p.team, dest))
		return;   // 공중볼 · 골대를 드나드는 키퍼 = 길 하나 (엔진 기본 길)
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
	walk_paths(p.pos, dest, act_range(s, p, a.t == A_SHOT ? C_SHOT : kick ? C_KICK : C_MOVE), a.t == A_SHOT ? dest : UNSET,
			[&](const std::vector<V2> &cur) {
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
			},
			[](int) { return false; });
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



// 슛이 닿는 골대 칸 (이기는 땅볼 길 · 6칸부터 공중 슛 = 범위만) — 열거·화면이 같이 쓴다
int shot_tiles(const State &s, const Player &p, V2 out[GOAL_N]) {
	const int rng = act_range(s, p, C_SHOT);
	V2 gt[GOAL_N];
	for (int k = 0; k < GOAL_N; k++)
		gt[k] = goal_tile(opponent(p.team), k);
	int need[NT];
	need_map(Foe{ &s, true, p.uid, 0 }, p.pos, rng, act_power(s, p, U_SHOT, 1), opponent(p.team), gt, GOAL_N, need);
	int n = 0;
	for (int k = 0; k < GOAL_N; k++) {
		const int d = manhattan(p.pos, gt[k]);
		if (d >= LONG_PASS_MIN ? d <= rng : need[idx(gt[k])] <= act_power(s, p, U_SHOT, d))
			out[n++] = gt[k];
	}
	return n;
}

// 그리는 중인 길 (화면 — 12-04 「지는 길은 안 그려짐」): 출발 칸(골대 안 키퍼 = 두 칸 어느 쪽)에 붙어 한 칸씩 · 같은 칸 두 번 × · 골대 × ·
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
	const int no = origins(s, me, o);
	for (int i = 0; i < no; i++) {
		bool ok = manhattan(o[i], p[0]) == 1;
		for (size_t k = 0; k < p.size() && ok; k++) {
			ok = in_bounds(p[k]) && !is_goal(p[k]) && p[k] != o[i] && (k == 0 || manhattan(p[k - 1], p[k]) == 1);
			for (size_t j = 0; j < k && ok; j++)
				ok = p[j] != p[k];
		}
		if (!ok)
			continue;
		const Foe f{ &s, t != A_MOVE, uid, 0 };
		Tiles T;
		make_tiles(s, me, f.zone, T);
		Run r;
		for (const V2 &x : p)
			run_tile(T, x, false, r);
		const int cap = act_power(s, me, use, 1);
		if (r.need > cap)
			continue;
		const bool home = t == A_MOVE && is_gk(s, me) && !in_goal(s, me);
		int need[NT];
		need_map(f, o[i], rng, cap, t == A_SHOT ? opponent(me.team) : home ? me.team : -1, nullptr, 0, need, &p, &r);
		for (int k = 0; k < NT; k++) {
			const V2 d{ k % W, k / W };
			const int dist = manhattan(o[i], d);
			if (need[k] >= NO_WAY || need[k] > act_power(s, me, use, dist))
				continue;
			const bool dest = t == A_SHOT ? (is_goal_of(opponent(me.team), d) && dist < LONG_PASS_MIN)
					: t == A_PASS ? (dist < LONG_PASS_MIN && pass_dest_ok(s, me, d))
					: t == A_DRIBBLE ? stand_ok(s, me, d)
					: (move_dest_ok(s, me, d) && s.ball_owner != uid);
			if (dest)
				return true;
		}
	}
	return false;
}

// ---------- 열거 ----------

void enumerate_actions(const State &s, std::vector<Action> &out) {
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
					if (place_tile_ok(s, team, t))
						out.push_back({ A_PLACE, slot, t });
				}
		}
		return;
	}
	if (s.phase != PLAY || s.pts < 1)
		return;
	const int team = s.turn_team;
	if (s.keeper == team && s.gk[team] < 0) {   // 가상 키퍼가 공을 쥐고 있다 — 롱킥뿐 (찰 곳이 없으면 차례가 넘어간다)
		for (const Player &q : s.players)
			if (keep_ok(s, q))
				out.push_back({ A_KEEP, q.uid, q.pos });
		return;
	}
	const bool ko = kickoff_turn(s);
	for (const Player &q : s.players) {
		if (q.team != team || !can_act(s, q))
			continue;   // 체력 0 = 행동 불가 (11-25) · 키퍼가 공을 쥐면 키퍼만
		const int u = q.uid;
		const bool carry = may_carry(s, q);
		{   // 이동·드리블 (공을 쥔 키퍼 드리블 = 골대 대표 칸에서) — 이기는 길이 있는 칸만 (12-04 몸 통과)
			const int mr = act_range(s, q, C_MOVE);
			const int use = carry ? U_DRIBBLE : U_MOVE;
			const bool home = !carry && !ko && is_gk(s, q) && !in_goal(s, q);   // 키퍼가 골대로 돌아감 (두 칸 중 한 칸에 닿으면 — dest = 대표 칸)
			V2 from[2];
			const int nf = carry ? (from[0] = q.pos, 1) : origins(s, q, from);
			bool ok[NT] = {};
			Reach r;   // 칸 순서 = 넓이 우선 (골대만 벽)
			for (int i = 0; i < nf; i++) {   // 골대 안 키퍼 = 두 칸 어느 쪽에서든
				int need[NT];
				need_map(Foe{ &s, carry, u, 0 }, from[i], mr, act_power(s, q, use, 1), home ? team : -1, nullptr, 0, need);
				for (int k = 0; k < NT; k++)
					if (need[k] < NO_WAY && need[k] <= act_power(s, q, use, manhattan(from[i], V2{ k % W, k / W })))
						ok[k] = true;
				Reach ri;
				reach(from[i], mr, goal_wall, UNSET, ri);
				for (int k = 0; k < ri.n; k++)
					if (!r.has(ri.order[k]))
						r.step[idx(ri.order[k])] = ri.step[idx(ri.order[k])], r.order[r.n++] = ri.order[k];
			}
			for (int i = 0; i < r.n; i++) {
				const V2 t = r.order[i];
				if (!ok[idx(t)] || (carry ? !stand_ok(s, q, t) : ko || s.ball_owner == u || !stand_ok(s, q, t)))
					continue;
				out.push_back({ carry ? A_DRIBBLE : A_MOVE, u, t });
			}
			if (home && (ok[idx(goal_tile(team, 0))] || ok[idx(goal_tile(team, 1))]))
				out.push_back({ A_MOVE, u, goal_tile(team, 0) });
		}
		if (carry) {   // 패스 (땅볼 → 6칸부터 공중볼) · 슛
			const int kr = act_range(s, q, C_KICK);
			V2 aim[PLAYERS];
			int na = 0;
			for (const Player &m : s.players)
				if (m.placed() && manhattan(q.pos, m.pos) < LONG_PASS_MIN && pass_dest_ok(s, q, m.pos))
					aim[na++] = m.pos;
			int need[NT];
			if (na)
				need_map(Foe{ &s, true, u, 0 }, q.pos, kr, act_power(s, q, U_PASS, 1), -1, aim, na, need);
			Reach g, air;
			reach(q.pos, kr, goal_wall, UNSET, g);
			for (int i = 0; i < g.n; i++) {
				const V2 t = g.order[i];
				const int d = manhattan(q.pos, t);
				if (na && d < LONG_PASS_MIN && pass_dest_ok(s, q, t) && need[idx(t)] <= act_power(s, q, U_PASS, d))
					out.push_back({ A_PASS, u, t });
			}
			if (kr >= LONG_PASS_MIN) {
				bool open[NT] = {};
				reach(q.pos, kr, open, UNSET, air);
				for (int i = 0; i < air.n; i++) {
					const V2 t = air.order[i];
					if (manhattan(q.pos, t) >= LONG_PASS_MIN && pass_dest_ok(s, q, t))
						out.push_back({ A_PASS, u, t });
				}
			}
			V2 gt[GOAL_N];   // 슛 — 골대 두 칸 가운데 이기는 길로 닿는 칸이 있으면 수 하나 (dest = 대표 칸 · 실제 칸은 do_shot 이 고른다) · 킥오프 첫 수도 (11-27 묶음 12)
			if (shot_tiles(s, q, gt))
				out.push_back({ A_SHOT, u, opponent_goal(team) });
		}
		if (can_stance(s, q))   // 태세 = 제자리 (공 없는 선수 · 다시 = 다시 채움)
			out.push_back({ A_STANCE, u, q.pos });
	}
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
