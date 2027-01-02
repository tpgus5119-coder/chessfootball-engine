#include "card_native.h"

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/vector2i.hpp>

#include <cmath>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <type_traits>

#include "card_hash.h"
#include "card_tactic.h"

using namespace godot;
namespace ck = cf::card;

static ck::az::Net g_card_net;   // 프로세스에 망 하나
// 화면과 주고받는 수: [종류, uid, x, y] 4칸
static void put_action(PackedInt32Array &out, const ck::Action &a) {
	out.push_back(a.t);
	out.push_back(a.uid);
	out.push_back(a.dest.x);
	out.push_back(a.dest.y);
}

void CardNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("new_match", "first"), &CardNative::new_match);
	ClassDB::bind_method(D_METHOD("set_lineup", "team", "positions", "bonus"), &CardNative::set_lineup);
	ClassDB::bind_method(D_METHOD("set_trial", "team_n"), &CardNative::set_trial);
	ClassDB::bind_method(D_METHOD("set_stamina", "team", "stam"), &CardNative::set_stamina);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("stat_info", "position", "bonus"), &CardNative::stat_info);
	ClassDB::bind_method(D_METHOD("dev_stam", "uid", "stam"), &CardNative::dev_stam);
	ClassDB::bind_method(D_METHOD("get_state"), &CardNative::get_state);
	ClassDB::bind_method(D_METHOD("actions"), &CardNative::actions);
	ClassDB::bind_method(D_METHOD("apply", "t", "uid", "dx", "dy", "path"), &CardNative::apply, DEFVAL(Array()));
	ClassDB::bind_method(D_METHOD("events"), &CardNative::events);
	ClassDB::bind_method(D_METHOD("preview", "t", "uid", "dx", "dy", "path"), &CardNative::preview, DEFVAL(Array()));
	ClassDB::bind_method(D_METHOD("path_check", "t", "uid", "dx", "dy", "path"), &CardNative::path_check);
	ClassDB::bind_method(D_METHOD("shot_tiles", "uid"), &CardNative::shot_tiles);
	ClassDB::bind_method(D_METHOD("force_end_turn"), &CardNative::force_end_turn);
	ClassDB::bind_method(D_METHOD("dev_set", "uid", "x", "y", "_unused"), &CardNative::dev_set, DEFVAL(0));   // 넷째 = 옛 태세 자리 (안 씀 — 시험들이 4칸으로 부름)
	ClassDB::bind_method(D_METHOD("dev_ball", "owner", "x", "y", "turn_team"), &CardNative::dev_ball);
	ClassDB::bind_method(D_METHOD("dev_pos", "uid", "position"), &CardNative::dev_pos);
	ClassDB::bind_method(D_METHOD("dev_lv", "uid", "lv"), &CardNative::dev_lv);
	ClassDB::bind_method(D_METHOD("dev_ghp", "team", "hp"), &CardNative::dev_ghp);
	ClassDB::bind_method(D_METHOD("dev_hold", "hold", "wear"), &CardNative::dev_hold);
	ClassDB::bind_method(D_METHOD("act_range", "uid", "want"), &CardNative::act_range);
	ClassDB::bind_method(D_METHOD("power", "uid", "use"), &CardNative::power);
	ClassDB::bind_method(D_METHOD("ai_load", "bytes"), &CardNative::ai_load);
	ClassDB::bind_method(D_METHOD("ai_ready"), &CardNative::ai_ready);
	ClassDB::bind_method(D_METHOD("ai_pick", "sims", "seed", "exclude_uid", "only_uid"), &CardNative::ai_pick, DEFVAL(-1), DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("order_pick", "user", "kind"), &CardNative::order_pick);
	ClassDB::bind_method(D_METHOD("ai_order", "sims", "seed"), &CardNative::ai_order);
	ClassDB::bind_method(D_METHOD("ai_value_after", "t", "uid", "dx", "dy"), &CardNative::ai_value_after);
	ClassDB::bind_method(D_METHOD("ai_feed", "rank"), &CardNative::ai_feed);
	ClassDB::bind_method(D_METHOD("ai_feed_shot", "on"), &CardNative::ai_feed_shot);
	ClassDB::bind_method(D_METHOD("ai_tactic", "team", "tac"), &CardNative::ai_tactic);
	ClassDB::bind_method(D_METHOD("duels", "t", "uid", "dx", "dy", "path"), &CardNative::duels, DEFVAL(Array()));
	ClassDB::bind_method(D_METHOD("spots", "uid"), &CardNative::spots);
	ClassDB::bind_method(D_METHOD("why_not", "t", "uid", "dx", "dy", "path"), &CardNative::why_not, DEFVAL(Array()));
	ClassDB::bind_method(D_METHOD("formation", "team"), &CardNative::formation);
	ClassDB::bind_method(D_METHOD("board_info"), &CardNative::board_info);
	ClassDB::bind_method(D_METHOD("slots_near", "team"), &CardNative::slots_near);
	ClassDB::bind_method(D_METHOD("pick_lineup", "cands", "tac"), &CardNative::pick_lineup);
	ClassDB::bind_method(D_METHOD("slot_info", "tac"), &CardNative::slot_info);
	ClassDB::bind_method(D_METHOD("job_fit", "tac", "slot", "job"), &CardNative::job_fit);
	ClassDB::bind_method(D_METHOD("set_pref", "uid", "group"), &CardNative::set_pref);
	ClassDB::bind_method(D_METHOD("fix_slot", "uid", "slot"), &CardNative::fix_slot);
	ClassDB::bind_method(D_METHOD("get_pref", "uid"), &CardNative::get_pref);
	ClassDB::bind_method(D_METHOD("state_hash"), &CardNative::state_hash);
	ClassDB::bind_method(D_METHOD("set_combo", "uid", "n"), &CardNative::set_combo);
	ClassDB::bind_method(D_METHOD("save_state"), &CardNative::save_state);
	ClassDB::bind_method(D_METHOD("load_state", "bytes"), &CardNative::load_state);
}


void CardNative::note() {
	if (state.phase != cf::PLAY)
		return;
	const int g = state.goals[0] + state.goals[1];
	if (g != goal_sum)
		goal_sum = g, goal_mark = state.turn_count;
	seen.push_back(ck::az::pos_key(state));
}

void CardNative::new_match(int first) {
	ck::new_match(state, first);
	tac_of[0] = tac_of[1] = -1;
	ck::az::clear_slots();   // 포메이션 자리 = 경기마다 (formation 이 다시 정함)
	ck::az::clear_fixes();   // 정해 준 자리도 (화면이 set_lineup 뒤 fix_slot 으로 다시 넣는다)
	ck::az::clear_prefs();   // 선호 포지션도 경기마다 (화면이 new_match 뒤 set_pref 로 다시 넣는다 · 12-12)
	state.golden = 1;   // 게임은 무승부 없음 — 골든골 (자가학습은 ck 를 바로 써서 0)
	last_events.clear();
	seen.clear();
	goal_mark = 0, goal_sum = 0;
	fed_from = fed_to = -1;
}

// 시험판 (혼자하기): 팀 필드 인원 — new_match 바로 뒤
void CardNative::set_trial(int team_n) { ck::set_trial(state, team_n); }

void CardNative::set_lineup(int team, PackedInt32Array positions, PackedInt32Array bonus) {
	if (team < 0 || team > 1 || positions.size() < 1)
		return;
	int pos[cf::PER_TEAM], b[cf::PER_TEAM][ck::GROW_W] = {};
	const int n = std::max<int>(1, int(positions.size()));
	ERR_FAIL_COND_MSG(!bonus.is_empty() && bonus.size() != n * ck::GROW_W, vformat(String::utf8("set_lineup: 성장 = 한 선수 %d칸 [킥·무브·디펜스·체력·홀드·직업 단계] (%d명 · %d칸 받음)"), ck::GROW_W, n, bonus.size()));
	const int w = bonus.is_empty() ? 0 : ck::GROW_W;   // 비면 성장 없음 (직업이면 1단계)
	for (int i = 0; i < cf::PER_TEAM; i++) {
		pos[i] = i < positions.size() ? int(positions[i]) : int(cf::PROSPECT);   // 모자라면 직업 없음
		for (int k = 0; k < w; k++)
			b[i][k] = i < positions.size() && i * w + k < bonus.size() ? int(bonus[i * w + k]) : 0;
	}
	ck::set_lineup(state, team, pos, b);
}

void CardNative::set_stamina(int team, PackedInt32Array stam) {
	if (team < 0 || team > 1)
		return;
	int st[cf::PER_TEAM];
	for (int i = 0; i < cf::PER_TEAM; i++)
		st[i] = i < stam.size() ? int(stam[i]) : 99;   // 모자라면 가득
	ck::set_stamina(state, team, st);
}

PackedInt32Array CardNative::stat_info(int position, PackedInt32Array bonus) {
	ck::Player p;
	p.position = position;
	for (int k = 0; k < ck::GROW_K && k < bonus.size(); k++)
		p.bonus[k] = bonus[k];
	p.lv = bonus.size() > ck::GW_LV ? int(bonus[ck::GW_LV]) : 0;   // 여섯째 칸 = 직업 단계
	return PackedInt32Array({ ck::stam_max(p), ck::rest_gain(position), ck::hold_stat(p) });
}

void CardNative::dev_stam(int uid, int stam) {
	if (uid >= 0 && uid < cf::PLAYERS) {
		ck::Player &p = state.players[uid];
		p.fat = ck::stam_max(p) - std::max(0, std::min(ck::stam_max(p), stam));
	}
}

static Array to_events(const std::vector<ck::Event> &ev) {
	Array out;
	for (const ck::Event &e : ev) {
		Dictionary d;
		d["kind"] = e.kind;
		d["a"] = e.a;
		d["b"] = e.b;
		d["at"] = Vector2i(e.at.x, e.at.y);
		d["va"] = e.va;
		d["vb"] = e.vb;
		d["win"] = e.win;
		d["combo"] = e.combo;
		Array p;
		for (const cf::V2 &t : e.path)
			p.push_back(Vector2i(t.x, t.y));
		d["path"] = p;
		out.push_back(d);
	}
	return out;
}

// 화면이 넘긴 길 (Vector2i 배열) → 칸 목록
static std::vector<cf::V2> to_path(const Array &path) {
	std::vector<cf::V2> out;
	for (int i = 0; i < path.size(); i++) {
		const Vector2i v = path[i];
		out.push_back({ v.x, v.y });
	}
	return out;
}

// 판 값 한 벌 (화면 core/board.gd 상수가 엔진과 같은지 시험이 대조)
Dictionary CardNative::board_info() const {
	Dictionary d;
	d["w"] = cf::W, d["h"] = cf::H, d["per_team"] = cf::PER_TEAM;
	d["goal_y0"] = cf::GOAL_Y0, d["goal_n"] = cf::GOAL_N, d["long_pass_min"] = cf::LONG_PASS_MIN;
	d["base_kick"] = ck::BASE_KICK, d["base_move"] = ck::BASE_MOVE, d["base_def"] = ck::BASE_DEF, d["base_stam"] = ck::BASE_STAM;
	return d;
}

Dictionary CardNative::get_state() const {
	const ck::State &s = state;
	Dictionary d;
	d["phase"] = s.phase;
	d["first_team"] = s.first_team;
	d["placement_index"] = s.placement_index;
	d["team_n"] = s.team_n;
	d["turn_team"] = s.turn_team;
	d["ball_owner"] = s.ball_owner;
	d["turn_count"] = s.turn_count;
	d["used"] = s.used;   // 이번 차례에 쓴 행동 (1 공 없는 행동 | 2 공 행동)
	d["half_turn"] = s.turn_count;   // 경기 차례 수 (turn_count 와 같은 값)
	d["winner"] = s.winner;
	d["half"] = 1;   // 늘 1
	d["hold"] = ck::hold_now(s);   // 홀드 (체력 0 = 0 — 발밑 H 가 경합에 쓰는 값과 같게)
	d["redeploy"] = s.redeploy;
	d["opener"] = s.opener;
	d["ball_team"] = s.ball_team();
	d["goals"] = Array::make(s.goals[0], s.goals[1]);
	// 골대 (골대 칸에 선 선수 = 그 순간의 골키퍼): gk = 그 선수 uid (−1 = 빔) · ghp = 슛 판정 골대 체력 (그 선수의 지금 디펜스 · 비면 0) · ghp_max = 안 깎였을 때 디펜스 (비면 0)
	Array gk, ghp, gmax;
	for (int t = 0; t < 2; t++) {
		const int g = s.goalie(t);
		gk.push_back(g);
		ghp.push_back(ck::goal_hp(s, t));
		gmax.push_back(g < 0 ? 0 : ck::goal_hp(s, t) + s.players[g].dmg);
	}
	d["gk"] = gk;
	d["ghp"] = ghp;
	d["ghp_max"] = gmax;
	d["combo_uid"] = s.combo_uid(), d["combo"] = s.combo_n(), d["combo_full"] = ck::COMBO_FULL;   // 콤보 (선수 모드 내 선수 · −1 = 없음)
	d["pass_from"] = s.pass_from;   // 공 임자가 되돌려 줄 수 없는 선수 uid (바로 주고받기 금지 칸 표시 · −1 = 없음)
	d["keeper"] = s.keeper;   // 슛을 막은 골대 칸 선수가 공을 쥔 팀 (−1 = 없음)
	Array ps;
	for (const ck::Player &p : s.players) {
		Dictionary q;
		q["uid"] = p.uid;
		q["team"] = p.team;
		q["position"] = p.position;
		q["zone_on"] = ck::zone_on(s, p);   // 존이 켜짐 (공 없는 팀 · 체력 1 이상)
		q["bonus"] = Array::make(p.bonus[0], p.bonus[1], p.bonus[2], p.bonus[3], p.bonus[4]);   // 성장 킥·무브·디펜스·체력·홀드
		q["lv"] = ck::spec_lv(p);   // 직업 능력 단계 0 직업 없음 · 1 · 2 · 3
		q["wear"] = p.wear;   // 홀드 닳음 (spec 5.6)
		q["stam"] = ck::stam(p);   // 남은 체력
		q["stam_max"] = ck::stam_max(p);
		q["acted"] = p.acted;   // 1 = 팀의 이번(지난) 차례에 행동함 — 다음 우리 차례 시작에 회복 없음 (2단계 엔진 곁이면 있음)
		q["pos"] = Vector2i(p.pos.x, p.pos.y);
		q["placed_order"] = p.placed_order;
		q["dmg"] = p.dmg;   // 깎인 디펜스 (골대에서 슛을 막아 — def 는 이미 뺀 값)
		q["def"] = ck::def_now(p);   // 지금 디펜스 (화면 D — 존·몸 통과가 겨루는 값)
		cf::V2 z[ck::ZONE_N];
		const int nz = ck::zone_tiles(s, p, z);
		Array za;
		for (int k = 0; k < nz; k++)
			za.push_back(Vector2i(z[k].x, z[k].y));
		q["zone"] = za;   // 존 칸 (곁 네 칸 · 스크린 칸 빠짐)
		Array r;
		for (int k = 0; k < ck::REP_N; k++)
			r.push_back(s.rep[p.uid][k]);
		q["rep"] = r;
		q["hold_stat"] = ck::hold_stat(p);   // 홀드 스탯 (닳음 안 뺌 — 지금 홀드는 공 임자의 st.hold)
		q["move_stat"] = ck::move_stat(p);   // 무브 수치
		q["marked"] = ck::marked(s, p);
		q["mark_to"] = ck::mark_target(s, p);   // 이 마커가 지금 잡는 적 uid (−1 = 없음 · 마커 아님)
		q["mark_lv"] = ck::mark_lv(s, p);   // 잡혀서 깎인 범위 (0·1·2)
		q["mark_pow"] = ck::mark_pow(s, p);   // 잡혀서 깎인 힘 (0·1·2)
		ps.push_back(q);
	}
	d["players"] = ps;
	Array zo;   // 존 임자: 팀마다 {칸: 먼저 겨루는 수비수 uid} (스크린 칸 빠짐 · 골대 두 칸은 한 자리라 둘 다 같은 값)
	for (int t = 0; t < 2; t++) {
		Dictionary m;
		for (int k = 0; k < cf::NT; k++) {
			const cf::V2 c{ k % cf::W, k / cf::W };
			const int u = ck::zone_first(s, t, c);
			if (u >= 0)
				m[Vector2i(c.x, c.y)] = u;
		}
		zo.push_back(m);
	}
	d["zone_own"] = zo;
	return d;
}

PackedInt32Array CardNative::actions() const {
	std::vector<ck::Action> acts;
	ck::enumerate_actions(state, acts);
	PackedInt32Array out;
	for (const ck::Action &a : acts)
		put_action(out, a);
	return out;
}

// 수 하나를 s 에 둔다 (apply·preview 공용): 그린 길 그대로, 안 그린 길(AI 수·탭)은 결과가 다른 길 후보 중 망 가치가 가장 높은 길 (망이 없으면 엔진 기본 길).
static bool run_action(ck::State &s, int t, int uid, int dx, int dy, const Array &path, std::vector<ck::Event> &ev) {
	std::vector<cf::V2> drawn = to_path(path);
	const ck::Action a{ t, uid, { dx, dy } };
	if (drawn.empty() && g_card_net.loaded())
		ck::value_path(s, a, ck::az::state_value, &g_card_net, drawn);
	ck::g_events = &ev;
	ck::g_path = drawn.empty() ? nullptr : &drawn;
	const bool ok = ck::apply_action(s, a);
	ck::g_path = nullptr;
	ck::g_events = nullptr;
	return ok;
}

bool CardNative::apply(int t, int uid, int dx, int dy, const Array &path) {
	std::vector<ck::Event> ev;
	const bool ok = run_action(state, t, uid, dx, dy, path, ev);
	last_events = to_events(ev);
	if (ok) {
		note();
		const int own = state.ball_owner;
		if (t == ck::A_PASS && own >= 0 && own != uid && state.players[own].team == state.players[uid].team)
			fed_from = uid, fed_to = own, fed_at = state.players[uid].pos;
		else if (uid == fed_to || own != fed_to)
			fed_from = fed_to = -1;
	}
	return ok;
}

Array CardNative::preview(int t, int uid, int dx, int dy, const Array &path) const {
	ck::State c = state;
	std::vector<ck::Event> ev;
	run_action(c, t, uid, dx, dy, path, ev);   // apply 와 같다 — 경합 미리보기가 실제와 같게
	return to_events(ev);
}

int CardNative::path_check(int t, int uid, int dx, int dy, const Array &path) const {
	const std::vector<cf::V2> drawn = to_path(path);
	if (drawn.empty())
		return 0;
	ck::State c = state;
	ck::g_path = &drawn;
	const bool ok = ck::apply_action(c, ck::Action{ t, uid, { dx, dy } });
	ck::g_path = nullptr;
	return ok ? 2 : ck::path_can_continue(state, t, uid, drawn) ? 1 : 0;
}

Array CardNative::shot_tiles(int uid) const {
	Array out;
	if (uid < 0 || uid >= cf::PLAYERS)
		return out;
	cf::V2 g[cf::GOAL_N];
	const int n = ck::shot_tiles(state, state.players[uid], g);
	for (int i = 0; i < n; i++)
		out.push_back(Vector2i(g[i].x, g[i].y));
	return out;
}

void CardNative::force_end_turn() {
	ck::end_turn(state);
	note();
}

// 그 선수의 범위 (want 0 패스 · 1 이동 · 3 슛 — 엔진이 거르는 범위와 같다)
int CardNative::act_range(int uid, int want) const {
	if (uid < 0 || uid >= cf::PLAYERS)
		return 0;
	return ck::act_range(state, state.players[uid], want == 0 ? ck::C_KICK : want == 3 ? ck::C_SHOT : ck::C_MOVE);
}

// 그 선수의 판정 힘 (use = card.h Use: 0 패스 · 1 슛 · 2 이동 · 3 드리블 · 4 디펜스)
int CardNative::power(int uid, int use) const {
	if (uid < 0 || uid >= cf::PLAYERS)
		return 0;
	return ck::act_power(state, state.players[uid], use);
}

bool CardNative::ai_load(const PackedByteArray &bytes) { return g_card_net.load_mem(bytes.ptr(), size_t(bytes.size())); }

bool CardNative::ai_ready() const { return g_card_net.loaded(); }

// 드래프트 AI 고르기 (겹쳐도 되지만 상대를 완전히 따라 고르지는 않게) — 규칙은 그대로, AI 고르는 법만:
// 탐색 1등만 집으면 판마다 같은 선수단이라 탐색 확률대로 뽑아 섞고, 상대가 고른 직업과는 둘까지만 겹친다
static ck::Action draft_vary(const ck::State &s, const ck::az::Result &r, unsigned long long seed) {
	int team = s.turn_team;
	int overlap = 0;
	constexpr int NJ = cf::SCREENER + 1;   // 직업 번호 칸 수
	bool opp_has[NJ] = {}, mine[NJ] = {};
	for (const auto &q : s.players)
		if (q.position >= 0 && q.position < NJ)
			(q.team == team ? mine : opp_has)[q.position] = true;
	for (int k = 0; k < NJ; k++)
		overlap += (mine[k] && opp_has[k]) ? 1 : 0;
	auto pos_of = [](int slot) { return slot >= 0 && slot < ck::CARD_POOL_N ? ck::DRAFT_POOL[slot] : -1; };
	std::vector<int> ok;
	double tot = 0.0;
	for (size_t i = 0; i < r.acts.size(); i++) {
		const ck::Action &a = r.acts[i];
		if (a.t != ck::A_PLACE)
			continue;
		int ps = pos_of(a.uid);
		if (ps >= 0 && opp_has[ps] && overlap >= 2)
			continue;
		ok.push_back(int(i));
		tot += std::sqrt(double(r.policy[i])) + 0.03;   // 1등에 몰린 확률을 펴서 판마다 다르게
	}
	if (ok.empty())
		return r.action;
	unsigned long long x = seed + 0x9E3779B97F4A7C15ULL;   // splitmix64 — 붙은 씨앗도 고르게 흩는다
	x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
	x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
	x ^= x >> 31;
	double u = double((x >> 11) & ((1ULL << 53) - 1)) / double(1ULL << 53) * tot;
	for (int i : ok) {
		u -= std::sqrt(double(r.policy[i])) + 0.03;
		if (u <= 0.0)
			return r.acts[i];
	}
	return r.acts[ok.back()];
}

void CardNative::ai_tactic(int team, int tac) {   // 전술 대본 (card_tactic.cpp): tac 0 게겐 · 1 티키 · 2 카테 · −1 끔 — 그 팀에만 (두 팀 따로 둔다)
	if (team == 0 || team == 1)
		tac_of[team] = tac >= 0 && tac < ck::az::TAC_N ? tac : -1;
}

ck::az::Style CardNative::team_style(int team) const {
	ck::az::Style st;
	st.tac = team == 0 || team == 1 ? tac_of[team] : -1;
	return st;
}




// 왜 못 두나 (12-12 사용자 「지는 수는 지금처럼 못 둔다. 다만 왜 못 하는지를 화면에 표시한다」) — 엔진 why_not 그대로 (ok = 열거 · 길 주면 그 길로 apply)
Dictionary CardNative::duels(int t, int uid, int dx, int dy, const Array &path) const {
	const cf::V2 dest{ dx, dy };
	std::vector<cf::V2> way = to_path(path);
	ck::Duels d = ck::duels(state, t, uid, dest, way.empty() ? nullptr : &way);
	if (way.empty() && d.why.ok && t <= ck::A_SHOT && g_card_net.loaded()) {   // 안 그린 길 = 실제로 둘 때와 같은 길 (run_action)
		if (ck::value_path(state, ck::Action{ t, uid, dest }, ck::az::state_value, &g_card_net, way) && !way.empty())
			d = ck::duels(state, t, uid, dest, &way);
	}
	Dictionary r;
	r["ok"] = d.why.ok;
	r["reason"] = String::utf8(d.why.reason);
	r["go"] = d.go;
	Array p, l;
	for (const cf::V2 &c : d.path)
		p.push_back(Vector2i(c.x, c.y));
	for (const ck::Duel &x : d.list) {
		Dictionary e;
		e["at"] = Vector2i(x.at.x, x.at.y), e["foe"] = x.foe, e["kind"] = x.kind, e["mine"] = x.mine, e["his"] = x.his, e["win"] = x.win;
		l.push_back(e);
	}
	r["path"] = p;
	r["list"] = l;
	return r;
}

Array CardNative::spots(int uid) const {
	Array out;
	for (const ck::Spot &x : ck::spots(state, uid)) {
		Dictionary e;
		e["at"] = Vector2i(x.at.x, x.at.y), e["t"] = x.t, e["mine"] = x.mine, e["his"] = x.his, e["win"] = x.win;
		out.push_back(e);
	}
	return out;
}

Dictionary CardNative::why_not(int t, int uid, int dx, int dy, const Array &path) const {
	const std::vector<cf::V2> drawn = to_path(path);
	const ck::WhyNot w = ck::why_not(state, t, uid, cf::V2{ dx, dy }, drawn.empty() ? nullptr : &drawn);
	auto arr = [](const std::vector<cf::V2> &v) {
		Array a;
		for (const cf::V2 &p : v)
			a.append(Vector2i(p.x, p.y));
		return a;
	};
	Dictionary d;
	d["ok"] = w.ok;
	d["reason"] = String::utf8(w.reason);
	d["need"] = w.need;
	d["have"] = w.have;
	d["at"] = Vector2i(w.at.x, w.at.y);
	d["block"] = arr(w.block);
	Array by;
	for (int u : w.by)
		by.append(u);
	d["by"] = by;
	d["path"] = arr(w.path);
	return d;
}





void CardNative::set_pref(int uid, int group) { ck::az::set_pos_pref(uid, group); }
void CardNative::fix_slot(int uid, int slot) { ck::az::fix_slot(uid, slot); }
int CardNative::get_pref(int uid) const { return ck::az::pos_pref(uid); }

Array CardNative::formation(int team) {
	Array out;
	if (team < 0 || team > 1)
		return out;
	int so[cf::PER_TEAM];
	ck::az::assign_slots(state, team, tac_of[team], so);
	ck::az::Slot f[cf::PER_TEAM];
	ck::az::formation_of(tac_of[team], f);
	for (int i = 0; i < cf::PER_TEAM; i++) {
		const int uid = team * cf::PER_TEAM + i;
		ck::az::set_slot(uid, so[i]);
		const ck::az::Slot &sl = f[so[i]];
		out.append(Array::make(uid, team == cf::HOME ? sl.t.x : cf::W - 1 - sl.t.x, sl.t.y, sl.group, so[i]));
	}
	return out;
}

int CardNative::pick_lineup(Array cands, int tac) const {
	if (!g_card_net.loaded() || cands.size() < 2)
		return 0;
	auto put = [](ck::State &s, int team, const Array &c) {
		const PackedInt32Array pos = c[0], bon = c[1];
		int p[cf::PER_TEAM], b[cf::PER_TEAM][ck::GROW_W] = {};
		for (int i = 0; i < cf::PER_TEAM; i++) {
			p[i] = i < pos.size() ? int(pos[i]) : int(cf::PROSPECT);
			for (int k = 0; k < ck::GROW_W; k++)
				b[i][k] = i * ck::GROW_W + k < bon.size() ? int(bon[i * ck::GROW_W + k]) : 0;
		}
		ck::set_lineup(s, team, p, b);
	};
	const int keep[2] = { ck::az::g_team_tac[0], ck::az::g_team_tac[1] };
	ck::az::g_team_tac[cf::HOME] = tac, ck::az::g_team_tac[cf::AWAY] = tac;
	int best = 0;
	float bv = -9.0f;
	for (int k = 0; k < int(cands.size()); k++) {
		ck::State s;
		ck::new_match(s, cf::AWAY);
		put(s, cf::HOME, cands[k]);
		put(s, cf::AWAY, cands[0]);
		const float v = ck::az::lineup_value(g_card_net, s, cf::HOME);
		if (v > bv)
			bv = v, best = k;
	}
	ck::az::g_team_tac[0] = keep[0], ck::az::g_team_tac[1] = keep[1];
	return best;
}

Array CardNative::slots_near(int team) {
	Array out;
	if (team < 0 || team > 1)
		return out;
	ck::az::Slot f[cf::PER_TEAM];
	ck::az::formation_of(tac_of[team], f);
	int perm[cf::PER_TEAM], best[cf::PER_TEAM];
	for (int i = 0; i < cf::PER_TEAM; i++)
		perm[i] = best[i] = i;
	int bd = 1 << 30;
	do {   // 선수 i → 자리 perm[i] · 거리 합 최소 (같으면 앞 순열 = 결정론) · 골대 칸 선수는 키퍼 자리(0)만
		int d = 0;
		for (int i = 0; i < cf::PER_TEAM && d < bd; i++) {
			const cf::V2 at = state.players[team * cf::PER_TEAM + i].pos;
			const cf::V2 h{ team == cf::HOME ? at.x : cf::W - 1 - at.x, at.y };
			const bool in_goal = cf::is_goal(at);
			if (in_goal != (perm[i] == 0))
				d += 1000;
			d += std::abs(h.x - f[perm[i]].t.x) + std::abs(h.y - f[perm[i]].t.y);
		}
		if (d < bd)
			bd = d, std::copy(perm, perm + cf::PER_TEAM, best);
	} while (std::next_permutation(perm, perm + cf::PER_TEAM));
	for (int i = 0; i < cf::PER_TEAM; i++) {
		const int uid = team * cf::PER_TEAM + i;
		ck::az::set_slot(uid, best[i]);
		const ck::az::Slot &sl = f[best[i]];
		const cf::V2 at = state.players[uid].pos;
		out.append(Array::make(uid, at.x, at.y, sl.group, best[i]));
	}
	return out;
}

int CardNative::job_fit(int tac, int slot, int job) const {
	return ck::az::job_fit(tac, slot, job);
}

Array CardNative::slot_info(int tac) const {
	Array out;
	ck::az::Slot f[cf::PER_TEAM];
	ck::az::formation_of(tac, f);
	for (const ck::az::Slot &sl : f)
		out.append(Array::make(sl.group, sl.t.x, sl.t.y));
	return out;
}



// exclude_uid >= 0 (선수 모드 동료): 그 선수(유저)의 수는 두지 않는다 —
// 뿌리 후보에서 그 선수 수를 빼고 탐색한다 · only_uid >= 0 (유저가 동료 하나를 짚음): 그 선수의 수만 (az::Params uid_mask — 같은 탐색 · 같은 망)
// 막힘 문턱: 골 없이 이만큼 차례(두 팀 합)가 지나면 AI 탐색에 Gumbel 무작위 — 되풀이 피하기만으로는 600차례 넘게 골 없는 판이 남는다
static constexpr int STALL_TURNS = 120;

// 선수 모드 동료가 유저(user)에게 주는 패스:
// ① 유저가 방금 준 공을 받은 선수는 곧바로 되돌려주지 않는다 (같은 자리 왔다 갔다) — 다른 수가 있으면 그 가운데 개선 정책이 가장 높은 수
// ② 그 밖에는 유저에게 가는 패스가 동료 수 가운데 개선 정책 feed 등 안이면 그 패스 (최선이 아니어도 차선이면 준다 — 늘 주지는 않는다)
static bool pass_to(ck::State u, int user) {   // 이 판에서 공 임자가 user 에게 이기는 패스를 줄 수 있나 (행동이 새로 찬 것으로 봄)
	u.turn_team = u.players[user].team, u.used = 0;
	for (ck::Player &q : u.players)
		q.acted = 0;
	std::vector<ck::Action> v;
	ck::enumerate_actions(u, v);
	return std::any_of(v.begin(), v.end(), [&](const ck::Action &b) { return b.t == ck::A_PASS && b.uid == u.ball_owner && b.dest == u.players[user].pos; });
}
void CardNative::feed_user(ck::az::Result &r, int user) const {
	if (feed_shot && r.action.t == ck::A_SHOT)
		return;
	const int own = state.ball_owner;
	if (own < 0 || own == user || state.players[own].team != state.players[user].team)
		return;
	int to_user = -1, picked = -1, other = -1;
	for (size_t i = 0; i < r.acts.size() && i < r.policy.size(); i++) {
		const ck::Action &a = r.acts[i];
		if (a.t == ck::A_PASS && a.uid == own && a.dest == state.players[user].pos)
			to_user = int(i);
		else if (a.uid != user && (other < 0 || r.policy[i] > r.policy[size_t(other)]))
			other = int(i);
		if (a.t == r.action.t && a.uid == r.action.uid && a.dest == r.action.dest)
			picked = int(i);
	}
	if (picked < 0)
		return;
	if (to_user < 0) {   // ③ 유저에게 줄 길이 막힘 = feed 등 안의 수 가운데 두면 그 길이 열리는 첫 수 (12-31 대표님 「추천대로」 — 공 임자가 비켜서거나 동료가 스크린·이동으로 엶)
		if (feed <= 0 || r.action.t == ck::A_SHOT || ck::az::goal_path(state, r.action))
			return;
		std::vector<int> ord;
		for (size_t i = 0; i < r.acts.size() && i < r.policy.size(); i++)
			if (r.acts[i].uid != user && r.acts[i].t != ck::A_END)
				ord.push_back(int(i));
		std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) { return r.policy[size_t(a)] > r.policy[size_t(b)]; });
		for (int k = 0; k < int(ord.size()) && k < feed; k++) {
			const ck::Action &a = r.acts[size_t(ord[size_t(k)])];
			ck::State u = state;
			if (!ck::apply_action(u, a) || u.phase != cf::PLAY || u.ball_owner < 0 || u.ball_owner == user || u.players[u.ball_owner].team != state.players[user].team)
				continue;
			if (pass_to(u, user) && ck::az::fresh_action(state, a, seen, &g_card_net)) {
				r.action = a;
				return;
			}
		}
		return;
	}
	if (fed_from == user && fed_to == own && state.players[user].pos == fed_at) {
		if (picked == to_user && other >= 0)
			r.action = r.acts[size_t(other)];
	} else if (picked != to_user && feed > 0) {
		int better = 0;   // 유저에게 가는 패스보다 개선 정책이 높은 동료 수
		for (size_t i = 0; i < r.acts.size() && i < r.policy.size(); i++)
			better += r.acts[i].uid != user && r.policy[i] > r.policy[size_t(to_user)];
		if (better < feed && ck::az::fresh_action(state, r.acts[size_t(to_user)], seen, &g_card_net))
			r.action = r.acts[size_t(to_user)];
	}
}

// 선수 모드 동료 몫에서 「그만」 대신 둘 수 (12-27): 탐색 뿌리의 개선 정책이 가장 높은 동료 수 (유저 수·그만 빼고) · 뿌리에 없으면 수 목록 첫 동료 수 · 동료 수가 하나도 없으면 그대로 (그만)
static void mate_best(ck::az::Result &r, int user, uint32_t mask) {
	int best = -1;
	for (size_t i = 0; i < r.acts.size() && i < r.policy.size(); i++)
		if (r.acts[i].t != ck::A_END && r.acts[i].uid != user && r.acts[i].uid >= 0 && (mask == 0 || (mask >> r.acts[i].uid & 1u)) && (best < 0 || r.policy[i] > r.policy[size_t(best)]))
			best = int(i);
	if (best >= 0)
		r.action = r.acts[size_t(best)];
}

PackedInt32Array CardNative::ai_pick(int sims, int seed, int exclude_uid, int only_uid) const {
	ck::az::Params p;
	p.sims = sims;
	p.seed = (unsigned long long)seed;
	p.root_all = sims >= 64;   // 자가학습과 같은 탐색 (합법 수를 모두 한 번 본 뒤 후보를 고름) · 시험의 얕은 탐색은 빠르게
	p.max_ms = ck::az::SEARCH_MS;
	const ck::az::MoveClock clock(ck::az::MOVE_MS);   // 대표님 「1초까지」 — 다시 찾기·의미 있는 수 고르기까지 한 수 전체
	p.gumbel = state.turn_count - goal_mark >= STALL_TURNS;   // 골 없이 오래(막힘) = Gumbel 탐색 (시드로 결정 — 온라인도 같은 결과)
	if (!g_card_net.loaded())
		p.top_m = 1 << 20;   // 망 없음(손평가): 수 점수가 모두 0 이라 상위 16 = 목록 앞 16개뿐 — 뿌리 수를 모두 본다
	p.style_team = state.turn_team;   // 두는 팀의 전술 (두 팀 따로)
	p.style = team_style(state.turn_team);
	ck::az::g_team_tac[0] = tac_of[0];   // 망 입력의 전술 칸 = 두 팀 각자
	ck::az::g_team_tac[1] = tac_of[1];
	p.uid_mask = only_uid >= 0 ? 1u << only_uid : exclude_uid >= 0 ? ~(1u << exclude_uid) : 0u;
	PackedInt32Array out;
	ck::az::Result r = ck::az::search(state, g_card_net, p);
	if (!r.found)
		return out;
	if (state.phase == cf::PLACEMENT && !state.redeploy && r.action.t == ck::A_PLACE)
		r.action = draft_vary(state, r, (unsigned long long)seed);
	ck::az::post_pick(state, g_card_net, p, r, &seen);   // 뒤처리 순서는 card_tactic post_pick 한 곳 (도구들과 같음)
	if (exclude_uid >= 0 && only_uid < 0 && state.phase == cf::PLAY)
		feed_user(r, exclude_uid);
	if (exclude_uid >= 0 && state.phase == cf::PLAY && r.action.t == ck::A_END)   // 동료 몫에 「그만」은 없다 (12-27 대표님 「공 없는 우리 팀 동료가 1회 액션을 아무나 해야지」) — 둘 수가 있으면 동료가 꼭 한 번 둔다 (Shift·A·S·D 모두)
		mate_best(r, exclude_uid, p.uid_mask);
	put_action(out, r.action);
	return out;
}

PackedInt32Array CardNative::order_pick(int user, int kind) const {
	PackedInt32Array out;
	ck::Action a;
	ck::az::g_team_tac[0] = tac_of[0], ck::az::g_team_tac[1] = tac_of[1];
	if (ck::az::order_pick(state, g_card_net.loaded() ? &g_card_net : nullptr, user, kind, a))
		put_action(out, a);
	return out;
}

double CardNative::ai_value_after(int t, int uid, int dx, int dy) const {
	ck::State a = state;
	const int team = state.turn_team;
	if (!ck::apply_action(a, ck::Action{ t, uid, { dx, dy } }))
		return -9.0;
	if (a.goals[team] > state.goals[team])
		return 2.0 + a.goals[team];   // 넣는 수는 늘 위
	return ck::az::state_value(a, team, g_card_net.loaded() ? &g_card_net : nullptr);
}

// **AI 우선 차례** (12-26 대표님 「Tab = 감독 모드 선수 전환 · AI 우선순위」): ai_pick 과 같은 탐색을 한 번 돌려 뿌리 수의 개선 정책 π' 를
// 선수(uid)마다 더해 큰 순으로 — 규칙·판·탐색 결과를 바꾸지 않고 읽기만 (고르기 덧칠 fresh·crisis·meaning·feed 는 안 거침)
static constexpr double ORDER_MS = 200.0;
PackedInt32Array CardNative::ai_order(int sims, int seed) const {
	ck::az::Params p;
	p.sims = sims;
	p.seed = (unsigned long long)seed;
	p.root_all = sims >= 64;
	p.max_ms = ORDER_MS;   // 누를 때 화면이 오래 멎지 않게 (한 수 탐색 SEARCH_MS 보다 짧게)
	const ck::az::MoveClock clock(ORDER_MS);
	if (!g_card_net.loaded())
		p.top_m = 1 << 20;
	p.style_team = state.turn_team;
	p.style = team_style(state.turn_team);
	ck::az::g_team_tac[0] = tac_of[0];
	ck::az::g_team_tac[1] = tac_of[1];
	PackedInt32Array out;
	if (state.phase != cf::PLAY)
		return out;
	const ck::az::Result r = ck::az::search(state, g_card_net, p);
	if (!r.found)
		return out;
	std::vector<std::pair<float, int>> sum;
	for (size_t i = 0; i < r.acts.size() && i < r.policy.size(); i++) {
		const int u = r.acts[i].uid;
		if (u < 0 || r.acts[i].t == ck::A_END)
			continue;
		size_t k = 0;
		while (k < sum.size() && sum[k].second != u)
			k++;
		if (k == sum.size())
			sum.push_back({0.0f, u});
		sum[k].first += r.policy[i];
	}
	std::stable_sort(sum.begin(), sum.end(), [](const std::pair<float, int> &a, const std::pair<float, int> &b) { return a.first > b.first; });
	for (const auto &e : sum)
		out.push_back(e.second);
	return out;
}

static_assert(std::is_trivially_copyable<ck::State>::value, "자동 저장은 State 를 바이트로 옮긴다");
static_assert(std::has_unique_object_representations_v<ck::State>, "State 에 채움 바이트가 없어야 한다 (탐색이 바이트로 견준다)");
static constexpr uint32_t SAVE_MAGIC = 0x53564334u;   // "4CVS" (12-27 공 없는 행동 1 + 공 행동 1 · 홀드 닳음 — 옛 판은 규칙이 달라 안 연다) — State 꼴이 바뀌면 크기로 걸러진다

PackedByteArray CardNative::save_state() const {
	PackedByteArray b;
	b.resize(int64_t(8 + sizeof(ck::State)));
	const uint32_t head[2] = { SAVE_MAGIC, uint32_t(sizeof(ck::State)) };
	memcpy(b.ptrw(), head, 8);
	memcpy(b.ptrw() + 8, &state, sizeof(ck::State));
	return b;
}

bool CardNative::load_state(const PackedByteArray &b) {
	if (b.size() < 8)
		return false;
	uint32_t head[2];
	memcpy(head, b.ptr(), 8);
	if (head[0] != SAVE_MAGIC || head[1] != sizeof(ck::State) || b.size() != int64_t(8 + head[1]))
		return false;
	state = ck::State();
	memcpy(&state, b.ptr() + 8, head[1]);
	state.used &= ck::USED_FREE | ck::USED_BALL;   // 옛 저장의 「한 번 더」 표시는 버린다
	last_events.clear();
	seen.clear();   // 불러온 판부터 다시 센다
	goal_mark = state.turn_count, goal_sum = state.goals[0] + state.goals[1];
	fed_from = fed_to = -1;
	note();
	return true;
}

int CardNative::state_hash() const {
	return int(ck::state_hash(state));
}

// 개발·시험용 판 짜기 (촬영·tests). 규칙 판단은 하지 않는다 — 놓기만 한다
void CardNative::dev_set(int uid, int x, int y, int) {
	ck::State &s = state;
	ERR_FAIL_COND_MSG(uid < 0 || uid >= cf::PLAYERS || x < 0 || x >= cf::W || y < 0 || y >= cf::H, vformat("dev_set: 없는 선수·판 밖 (%d · %d,%d)", uid, x, y));   // 판 밖 칸은 칸 표를 넘겨 써 게임이 꺼진다
	s.players[uid].pos = cf::V2{ x, y };
	if (s.players[uid].placed_order < 0)
		s.players[uid].placed_order = uid;
	s.players[uid].wear = 0;
}

void CardNative::dev_ball(int owner, int x, int y, int turn_team) {
	ERR_FAIL_COND_MSG(owner >= cf::PLAYERS, vformat("dev_ball: 없는 선수 (%d)", owner));
	ck::State &s = state;
	s.phase = cf::PLAY;
	s.turn_team = turn_team;
	s.used = 0;
	for (ck::Player &q : s.players)
		q.acted = 0;   // 판을 새로 짬 = 새 차례
	(void)x, (void)y;   // 화면이 넘기는 칸 자리 — 안 씀
	s.ball_owner = owner;
	s.keeper = -1;   // 판을 새로 짜면 키퍼가 쥔 공도 비운다
	const int bt = s.ball_team();
	for (int t = 0; t < 2; t++)
		s.role[t] = t == bt ? ck::R_ATK : ck::R_DEF;
	s.hold = owner >= 0 ? ck::own_hold(s.players[owner]) : 0;
}

void CardNative::dev_hold(int hold, int wear) {   // 연습·시험용 — 공 임자의 홀드 · 홀드 닳음 놓기
	if (state.ball_owner >= 0)
		state.hold = std::max(0, hold), state.players[state.ball_owner].wear = std::max(0, wear);
}

void CardNative::dev_ghp(int team, int hp) {   // 개발·시험용 — 골대 체력 놓기 = 깎인 양을 맞춘다 (디펜스보다 크면 디펜스 성장 · 골대가 비면 아무 일 없음)
	if (team != 0 && team != 1)
		return;
	const int g = state.goalie(team);
	if (g < 0)
		return;
	ck::Player &k = state.players[g];
	k.dmg = 0;
	const int fat = std::exchange(k.fat, 0);   // 체력 0 이면 스탯이 0 으로 보이니 잠깐 채워 놓고 센다
	const int def = ck::act_power(k, ck::U_DEF);
	if (hp > def)
		k.bonus[ck::ST_DEF] += hp - def;
	k.dmg = std::max(0, ck::act_power(k, ck::U_DEF) - hp);
	k.fat = fat;
}

void CardNative::dev_pos(int uid, int position) {
	if (uid >= 0 && uid < cf::PLAYERS)
		state.players[uid].position = position;
}

void CardNative::dev_lv(int uid, int lv) {   // 개발·시험용 — 직업 단계 (1 · 2 · 3)
	if (uid >= 0 && uid < cf::PLAYERS)
		state.players[uid].lv = std::max(0, std::min(3, lv));
}
