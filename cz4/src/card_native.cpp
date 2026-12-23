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
// 화면과 주고받는 수: [종류, uid, x, y, 다섯째] 5칸 — 다섯째 = 강하게 (0 보통 · 1 강하게 — 12-15 · 옛 스킬 칸)
// 카드 모드(실험실): 다섯째 = 카드 숫자 (AI 수 · 버리기 t 6 = uid 칸·다섯째 숫자) — 화면이 고른 카드(g_pick)는 actions() 가 걸러 다섯째 0 으로 준다
static void put_action(PackedInt32Array &out, const ck::Action &a, bool card = false) {
	out.push_back(a.t);
	out.push_back(a.uid);
	out.push_back(a.dest.x);
	out.push_back(a.dest.y);
	out.push_back(card ? a.card : a.strong);
}
static int card_of(const ck::State &s, int sk, int pick) { return s.cards ? (sk > 0 ? sk : pick) : 0; }   // 카드 모드: sk 칸 = 카드 숫자 · 0 = 화면이 고른 카드 (pick_v)
static ck::Action make_act(const ck::State &s, int t, int uid, int dx, int dy, int sk, int pick) {
	ck::Action a{ t, uid, { dx, dy }, s.cards ? 0 : sk };
	a.card = card_of(s, sk, pick);
	return a;
}

void CardNative::_bind_methods() {
	ClassDB::bind_method(D_METHOD("new_match", "first"), &CardNative::new_match);
	ClassDB::bind_method(D_METHOD("set_lineup", "team", "positions", "bonus"), &CardNative::set_lineup);
	ClassDB::bind_method(D_METHOD("set_trial", "team_n"), &CardNative::set_trial);
	ClassDB::bind_method(D_METHOD("set_stamina", "team", "stam"), &CardNative::set_stamina);
	ClassDB::bind_static_method(get_class_static(), D_METHOD("stat_info", "position", "bonus"), &CardNative::stat_info);
	ClassDB::bind_method(D_METHOD("dev_stam", "uid", "stam"), &CardNative::dev_stam);
	ClassDB::bind_method(D_METHOD("get_state"), &CardNative::get_state);
	ClassDB::bind_method(D_METHOD("set_cards", "on"), &CardNative::set_cards);
	ClassDB::bind_method(D_METHOD("set_combo_unit", "unit"), &CardNative::set_combo_unit);
	ClassDB::bind_method(D_METHOD("combo_mission", "uid", "ok"), &CardNative::combo_mission);
	ClassDB::bind_method(D_METHOD("combo_info"), &CardNative::combo_info);
	ClassDB::bind_method(D_METHOD("dev_combo", "team", "uid", "v"), &CardNative::dev_combo);
	ClassDB::bind_method(D_METHOD("card_pick", "slot", "v"), &CardNative::card_pick);
	ClassDB::bind_method(D_METHOD("card_info"), &CardNative::card_info);
	ClassDB::bind_method(D_METHOD("card_discard", "slot", "v"), &CardNative::card_discard);
	ClassDB::bind_method(D_METHOD("card_any", "uid", "exclude"), &CardNative::card_any);
	ClassDB::bind_method(D_METHOD("actions"), &CardNative::actions);
	ClassDB::bind_method(D_METHOD("apply", "t", "uid", "dx", "dy", "sk", "path"), &CardNative::apply, DEFVAL(Array()));
	ClassDB::bind_method(D_METHOD("events"), &CardNative::events);
	ClassDB::bind_method(D_METHOD("preview", "t", "uid", "dx", "dy", "sk", "path"), &CardNative::preview, DEFVAL(Array()));
	ClassDB::bind_method(D_METHOD("path_check", "t", "uid", "dx", "dy", "path", "sk"), &CardNative::path_check, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("shot_tiles", "uid"), &CardNative::shot_tiles);
	ClassDB::bind_method(D_METHOD("force_end_turn"), &CardNative::force_end_turn);
	ClassDB::bind_method(D_METHOD("dev_set", "uid", "x", "y", "stance"), &CardNative::dev_set);
	ClassDB::bind_method(D_METHOD("dev_ball", "owner", "x", "y", "turn_team"), &CardNative::dev_ball);
	ClassDB::bind_method(D_METHOD("dev_pos", "uid", "position"), &CardNative::dev_pos);
	ClassDB::bind_method(D_METHOD("dev_ghp", "team", "hp"), &CardNative::dev_ghp);
	ClassDB::bind_method(D_METHOD("act_range", "uid", "want", "sk"), &CardNative::act_range, DEFVAL(0));
	ClassDB::bind_method(D_METHOD("act_power", "uid", "use", "dist", "sk"), &CardNative::act_power, DEFVAL(0), DEFVAL(0));
	ClassDB::bind_method(D_METHOD("ai_load", "bytes"), &CardNative::ai_load);
	ClassDB::bind_method(D_METHOD("ai_ready"), &CardNative::ai_ready);
	ClassDB::bind_method(D_METHOD("ai_pick", "sims", "seed", "exclude_uid", "only_uid"), &CardNative::ai_pick, DEFVAL(-1), DEFVAL(-1));
	ClassDB::bind_method(D_METHOD("ai_feed", "rank"), &CardNative::ai_feed);
	ClassDB::bind_method(D_METHOD("ai_tactic", "team", "tac"), &CardNative::ai_tactic);
	ClassDB::bind_method(D_METHOD("tac_slider", "tac", "i"), &CardNative::tac_slider);
	ClassDB::bind_method(D_METHOD("roles", "team", "phase"), &CardNative::roles);
	ClassDB::bind_method(D_METHOD("roles2", "team", "phase"), &CardNative::roles2);
	ClassDB::bind_method(D_METHOD("role_ok", "uid", "role", "t", "x", "y"), &CardNative::role_ok);
	ClassDB::bind_method(D_METHOD("role_hold_ok", "uid", "role"), &CardNative::role_hold_ok);
	ClassDB::bind_method(D_METHOD("keeper_jobs"), &CardNative::keeper_jobs);
	ClassDB::bind_method(D_METHOD("role_able", "uid", "role"), &CardNative::role_able);
	ClassDB::bind_method(D_METHOD("why_not", "t", "uid", "dx", "dy", "path", "sk"), &CardNative::why_not, DEFVAL(Array()), DEFVAL(0));
	ClassDB::bind_method(D_METHOD("keeper_meaning", "uid", "t", "x", "y"), &CardNative::keeper_meaning);
	ClassDB::bind_method(D_METHOD("wall_back", "uid", "x", "y"), &CardNative::wall_back);
	ClassDB::bind_method(D_METHOD("crisis_guard", "uid"), &CardNative::crisis_guard);
	ClassDB::bind_method(D_METHOD("role_info"), &CardNative::role_info);
	ClassDB::bind_method(D_METHOD("formation", "team"), &CardNative::formation);
	ClassDB::bind_method(D_METHOD("slot_info", "tac"), &CardNative::slot_info);
	ClassDB::bind_method(D_METHOD("job_fit", "tac", "slot", "job"), &CardNative::job_fit);
	ClassDB::bind_method(D_METHOD("set_pref", "uid", "group"), &CardNative::set_pref);
	ClassDB::bind_method(D_METHOD("fix_slot", "uid", "slot"), &CardNative::fix_slot);
	ClassDB::bind_method(D_METHOD("get_pref", "uid"), &CardNative::get_pref);
	ClassDB::bind_method(D_METHOD("role_group", "role"), &CardNative::role_group);
	ClassDB::bind_method(D_METHOD("state_hash"), &CardNative::state_hash);
	ClassDB::bind_method(D_METHOD("save_state"), &CardNative::save_state);
	ClassDB::bind_method(D_METHOD("load_state", "bytes"), &CardNative::load_state);
}


void CardNative::note() {
	keeper_tally.see(state);
	if (state.phase != cf::PLAY)
		return;
	const int g = state.goals[0] + state.goals[1];
	if (g != goal_sum)
		goal_sum = g, goal_mark = seen.size();
	seen.push_back(ck::az::pos_key(state));
}

void CardNative::new_match(int first) {
	ck::new_match(state, first);
	keeper_tally = ck::az::KeeperJobs();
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
	const int w = bonus.size() >= n * ck::GROW_W ? ck::GROW_W : ck::GROW_K;   // 한 선수 칸 수 — 5 (킥·무브·디펜스·체력·직업 단계) 또는 4 (단계 없음 = 직업이면 1단계) · 모자라면 0
	for (int i = 0; i < cf::PER_TEAM; i++) {
		pos[i] = i < positions.size() ? int(positions[i]) : int(cf::PROSPECT);   // 모자라면 신입생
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
	p.lv = bonus.size() > ck::GW_LV ? int(bonus[ck::GW_LV]) : 0;   // 5칸째 = 직업 단계
	return PackedInt32Array({ ck::stam_max(p), ck::rest_gain(position) });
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

Dictionary CardNative::get_state() const {
	const ck::State &s = state;
	Dictionary d;
	d["phase"] = s.phase;
	d["first_team"] = s.first_team;
	d["placement_index"] = s.placement_index;
	d["team_n"] = s.team_n;
	d["turn_team"] = s.turn_team;
	d["ball_owner"] = s.ball_owner;
	d["pts"] = s.pts;
	d["role_phase"] = Array::make(ck::az::phase_of(s, cf::HOME), ck::az::phase_of(s, cf::AWAY));   // 팀마다 임무 국면 (0 공격 · 1 수비 · 2 공격 전환 · 3 수비 전환) — 바뀌면 임무가 새로 정해짐 (12-12 「국면 바뀔 때만」)
	d["pts_turn"] = cf::POINTS_PER_TURN;   // 차례마다 포인트 (기본 2 · 실험 ③ 3 — 포인트 동그라미 수)
	d["turn_count"] = s.turn_count;
	d["half_turn"] = s.turn_count;   // 경기 차례 수 (turn_count 와 같은 값)
	d["winner"] = s.winner;
	d["half"] = 1;   // 늘 1
	d["hold"] = ck::hold_now(s);   // 버티는 힘 (체력 0 = 0 — 발밑 H 가 경합에 쓰는 값과 같게)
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
	d["pass_from"] = s.pass_from;   // 공 임자가 되돌려 줄 수 없는 선수 uid (바로 주고받기 금지 칸 표시 · −1 = 없음)
	d["keeper"] = s.keeper;   // 슛을 막은 골대 칸 선수가 공을 쥔 팀 (−1 = 없음) — 그 팀은 그 선수만 (킥·드리블)
	Array ps;
	for (const ck::Player &p : s.players) {
		Dictionary q;
		q["uid"] = p.uid;
		q["team"] = p.team;
		q["position"] = p.position;
		q["tai"] = p.tai;   // 태세 1 = 태세 중 (존)
		q["bonus"] = Array::make(p.bonus[0], p.bonus[1], p.bonus[2], p.bonus[3]);   // 성장 킥·무브·디펜스·체력
		q["lv"] = ck::spec_lv(p);   // 직업 능력 단계 0 신입생 · 1 · 2
		q["stam"] = ck::stam(p);   // 남은 체력
		q["stam_max"] = ck::stam_max(p);
		q["acted"] = p.acted;   // 이번 차례에 행동한 수 (ACT_MAX 면 이 차례 끝)
		q["pos"] = Vector2i(p.pos.x, p.pos.y);
		q["placed_order"] = p.placed_order;
		q["stance"] = p.stance;   // 태세 힘
		q["dmg"] = p.dmg;   // 깎인 디펜스 (골대에서 슛을 막아 — def 는 이미 뺀 값)
		q["def"] = ck::def_now(s, p);   // 지금 디펜스 (화면 D — 존·몸 통과가 겨루는 값)
		cf::V2 z[4];
		const int nz = ck::zone_tiles(s, p, z);
		Array za;
		for (int k = 0; k < nz; k++)
			za.push_back(Vector2i(z[k].x, z[k].y));
		q["zone"] = za;   // 존 칸 (곁 네 칸 · 스크린 칸 빠짐)
		Array r;
		for (int k = 0; k < ck::CARD_POOL_N; k++)
			r.push_back(s.rep[p.uid][k]);
		q["rep"] = r;
		q["move_stat"] = ck::move_stat(p);   // 무브 수치 (거리 전)
		q["marked"] = ck::marked(s, p);
		q["mark_lv"] = ck::mark_lv(s, p);   // 잡기 단계 (범위 −1·−2)
		ps.push_back(q);
	}
	d["players"] = ps;
	return d;
}

PackedInt32Array CardNative::actions() const {
	std::vector<ck::Action> acts;
	ck::enumerate_actions(state, acts);
	PackedInt32Array out;
	for (const ck::Action &a : acts) {
		if (state.cards && state.phase == cf::PLAY && a.t != ck::A_DISCARD && a.card && (a.card != pick_v || ck::card_slot(a.t) != pick_slot))
			continue;   // 카드 모드: 고른 카드로 두는 수만 (태세 끄기 = 카드 없음 · 늘)
		if (state.cards && a.t == ck::A_DISCARD)
			continue;   // 버리기는 card_info().stuck · card_discard
		put_action(out, a);
	}
	return out;
}

void CardNative::set_cards(bool on) {
	state.cards = on ? 1 : 0;
	state.hand[0] = state.hand[1] = 0x3F;
	pick_slot = -1, pick_v = 0;
	note();
}
void CardNative::set_combo_unit(int unit) { state.combo_unit = unit ? 1 : 0; }
void CardNative::dev_combo(int team, int uid, int v) {
	const unsigned char c = (unsigned char)std::clamp(v, 0, ck::COMBO_MAX);
	if (uid >= 0 && uid < cf::PLAYERS)
		state.combo_p[uid] = c;
	else if (team == 0 || team == 1)
		state.combo_t[team] = c;
}
void CardNative::combo_mission(int uid, bool ok) { ck::combo_mission(state, uid, ok); }
Dictionary CardNative::combo_info() const {
	Dictionary d;
	d["unit"] = int(state.combo_unit);
	d["team"] = Array::make(int(state.combo_t[0]), int(state.combo_t[1]));
	Array p;
	for (int u = 0; u < cf::PLAYERS; u++)
		p.push_back(int(state.combo_p[u]));
	d["players"] = p;
	d["need"] = ck::COMBO_STRONG;
	return d;
}
void CardNative::card_pick(int slot, int v) { pick_slot = v > 0 ? slot : -1, pick_v = v > 0 ? v : 0; }
// {on · hand [팀0 비트, 팀1 비트] (칸·3 + 숫자 − 1) · role [팀0, 팀1] (0 공격 = 칸 0 이 킥 · 1 수비 = 디펜스) · pick [칸, 숫자] · stuck = 쓸 카드가 없어 버려야 함}
Dictionary CardNative::card_info() const {
	Dictionary d;
	d["on"] = state.cards != 0;
	Array h, r, pk;
	h.push_back(state.hand[0]), h.push_back(state.hand[1]);
	r.push_back(state.role[0]), r.push_back(state.role[1]);
	pk.push_back(pick_slot), pk.push_back(pick_v);
	d["hand"] = h, d["role"] = r, d["pick"] = pk;
	bool stuck = false;
	if (state.cards && state.phase == cf::PLAY) {
		std::vector<ck::Action> v;
		ck::enumerate_actions(state, v);
		stuck = !v.empty() && v[0].t == ck::A_DISCARD;
	}
	d["stuck"] = stuck;
	return d;
}
// 카드 고르기와 상관없이 그 선수(uid −1 = exclude 말고 아무 우리 선수)가 둘 수 있는 수가 있나 — 선수 모드 동료에게 넘기기
bool CardNative::card_any(int uid, int exclude) const {
	std::vector<ck::Action> v;
	ck::enumerate_actions(state, v);
	for (const ck::Action &a : v)
		if (a.t != ck::A_DISCARD && a.uid >= 0 && (uid >= 0 ? a.uid == uid : a.uid != exclude))
			return true;
	return false;
}
bool CardNative::card_discard(int slot, int v) {
	ck::Action a;
	a.t = ck::A_DISCARD, a.uid = slot, a.card = v;
	const bool ok = state.cards && ck::apply_action(state, a);
	if (ok) {
		pick_slot = -1, pick_v = 0;
		last_events.clear();
		note();
	}
	return ok;
}

// 수 하나를 s 에 둔다 (apply·preview 공용): 그린 길 그대로, 안 그린 길(AI 수·탭)은 결과가 다른 길 후보 중 망 가치가 가장 높은 길 (망이 없으면 엔진 기본 길).
// sk = 강하게 (0 보통 · 1 강하게 · 그 밖 거절)
static bool run_action(ck::State &s, int t, int uid, int dx, int dy, int sk, const Array &path, std::vector<ck::Event> &ev, int pick) {
	if (sk < 0 || sk > (s.cards ? 3 : 1))
		return false;
	std::vector<cf::V2> drawn = to_path(path);
	const ck::Action a = make_act(s, t, uid, dx, dy, sk, pick);
	if (drawn.empty() && g_card_net.loaded())
		ck::value_path(s, a, ck::az::state_value, &g_card_net, drawn);
	ck::g_events = &ev;
	ck::g_path = drawn.empty() ? nullptr : &drawn;
	const bool ok = ck::apply_action(s, a);
	ck::g_path = nullptr;
	ck::g_events = nullptr;
	return ok;
}

bool CardNative::apply(int t, int uid, int dx, int dy, int sk, const Array &path) {
	std::vector<ck::Event> ev;
	keeper_tally.see(state);
	const ck::State before = state;
	const bool ok = run_action(state, t, uid, dx, dy, sk, path, ev, pick_v);
	last_events = to_events(ev);
	if (ok && state.cards)
		pick_slot = -1, pick_v = 0;   // 카드 모드: 낸 카드는 손에서 나감 — 다음 수는 다시 고름
	if (ok) {
		keeper_tally.act(before, ck::Action{ t, uid, { dx, dy } }, state);
		note();
		const int own = state.ball_owner;
		if (t == ck::A_PASS && own >= 0 && own != uid && state.players[own].team == state.players[uid].team)
			fed_from = uid, fed_to = own, fed_at = state.players[uid].pos;
		else if (uid == fed_to || own != fed_to)
			fed_from = fed_to = -1;
	}
	return ok;
}

Array CardNative::preview(int t, int uid, int dx, int dy, int sk, const Array &path) const {
	ck::State c = state;
	std::vector<ck::Event> ev;
	const bool ok = run_action(c, t, uid, dx, dy, sk, path, ev, pick_v);   // apply 와 같다 — 경합 미리보기가 실제와 같게
	// 사건 10 = 길 끝 남은 힘 (화면 미리보기 전용) — a 그 선수 · at 끝 칸 · va 남은 힘.
	// 드리블 = 드리블 뒤 버티는 힘 · 패스 = 받은 선수 버티는 힘 (엔진 hold 그대로) · 이동 = 이동 힘 − 지나간 몸 디펜스 (run_zones 와 같은 셈의 결과 사건)
	// 슛은 골대 칸 사건(2 골 · 9 막힘)이 이미 남은 힘을 준다
	if (ok && t == ck::A_MOVE) {
		int rem = 0;
		for (const ck::Event &e : ev) {
			if (e.kind == 4 && e.a == uid)
				rem = e.va;
			else if (e.kind == 7 && e.a == uid && e.win)
				rem -= e.vb;
		}
		ev.push_back({ 10, uid, -1, c.players[uid].pos, rem, 0, 1, {} });
	} else if (ok && (t == ck::A_DRIBBLE || t == ck::A_PASS) && c.ball_owner >= 0 && c.players[c.ball_owner].team == c.players[uid].team)
		ev.push_back({ 10, c.ball_owner, -1, c.players[c.ball_owner].pos, c.hold, 0, 1, {} });
	return to_events(ev);
}

int CardNative::path_check(int t, int uid, int dx, int dy, const Array &path, int sk) const {
	const std::vector<cf::V2> drawn = to_path(path);
	if (drawn.empty())
		return 0;
	ck::State c = state;
	ck::g_path = &drawn;
	const bool ok = ck::apply_action(c, make_act(state, t, uid, dx, dy, sk ? (state.cards ? sk : 1) : 0, pick_v));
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

// 그 선수의 범위 (want 0 패스 · 1 이동 · 3 슛 — 엔진이 거르는 범위와 같다) · sk = 강하게 (1 = +1)
int CardNative::act_range(int uid, int want, int sk) const {
	if (uid < 0 || uid >= cf::PLAYERS)
		return 0;
	const int ct = want == 1 ? ck::A_MOVE : ck::A_PASS;
	const ck::CardMod cm(uid, sk > 0 || ck::card_slot(ct) == pick_slot ? card_of(state, sk, pick_v) : 0, ct);
	return ck::act_range(state, state.players[uid], want == 0 ? ck::C_KICK : want == 3 ? ck::C_SHOT : ck::C_MOVE, !state.cards && sk == 1);
}

// 그 선수의 판정 힘 (use = card.h Use: 0 패스 · 1 슛 · 2 이동 · 3 드리블 · 4 태세 · dist = 킥 거리) · sk = 강하게 (1 = +1 · 태세 아님)
int CardNative::act_power(int uid, int use, int dist, int sk) const {
	if (uid < 0 || uid >= cf::PLAYERS)
		return 0;
	const int ct = use == ck::U_PASS || use == ck::U_SHOT ? ck::A_PASS : use == ck::U_STANCE ? ck::A_STANCE : ck::A_MOVE;
	const ck::CardMod cm(uid, sk > 0 || ck::card_slot(ct) == pick_slot ? card_of(state, sk, pick_v) : 0, ct);
	return ck::act_power(state, state.players[uid], use, dist, !state.cards && sk == 1);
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

float CardNative::tac_slider(int tac, int i) const { return ck::az::tac_slider(tac, i); }

// 임무 = 그 팀이 지금 AI 대본으로 쓰는 전술(ai_tactic — 아니면 전술 없음)의 막대 그대로
Array CardNative::roles2(int team, int phase) const {
	int r1[cf::PLAYERS], r2[cf::PLAYERS];
	ck::az::roles_of(state, team, team_style(team).tac, phase, r1, r2);
	Array out;
	for (int i = 0; i < cf::PLAYERS; i++) {
		Array p;
		p.append(r1[i]);
		p.append(r2[i]);
		out.append(p);
	}
	return out;
}

bool CardNative::role_ok(int uid, int role, int t, int x, int y) const {
	return uid >= 0 && uid < cf::PLAYERS && ck::az::role_act_ok(state, team_style(state.players[uid].team).tac, role, ck::Action{ t, uid, { x, y } });
}

// 왜 못 두나 (12-12 사용자 「지는 수는 지금처럼 못 둔다. 다만 왜 못 하는지를 화면에 표시한다」) — 엔진 why_not 그대로 (ok = 열거 · 길 주면 그 길로 apply)
Dictionary CardNative::why_not(int t, int uid, int dx, int dy, const Array &path, int sk) const {
	const std::vector<cf::V2> drawn = to_path(path);
	const ck::WhyNot w = ck::why_not(state, t, uid, cf::V2{ dx, dy }, drawn.empty() ? nullptr : &drawn, state.cards ? card_of(state, sk, pick_v) : sk ? 1 : 0);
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

bool CardNative::role_able(int uid, int role) const {
	return uid >= 0 && uid < cf::PLAYERS && ck::az::role_able(role, state.players[uid]);
}
PackedInt32Array CardNative::wall_back(int uid, int x, int y) const {
	std::vector<int> w;
	ck::az::wall_back(state, uid, cf::V2{ x, y }, w);
	PackedInt32Array out;
	for (const int u : w)
		out.push_back(u);
	return out;
}
int CardNative::keeper_meaning(int uid, int t, int x, int y) const {
	return ck::az::keeper_meaning(state, ck::Action{ t, uid, cf::V2{ x, y } });
}

bool CardNative::role_hold_ok(int uid, int role) const {
	if (uid < 0 || uid >= cf::PLAYERS)
		return false;
	return ck::az::role_hold_ok(state, team_style(state.players[uid].team).tac, role, uid);
}

PackedInt32Array CardNative::keeper_jobs() const {
	PackedInt32Array out;
	for (int u = 0; u < cf::PLAYERS; u++)
		out.push_back(keeper_tally.done[u]), out.push_back(keeper_tally.had[u]);
	return out;
}

bool CardNative::crisis_guard(int uid) const { return ck::az::crisis_guard(state, uid); }

void CardNative::set_pref(int uid, int group) { ck::az::set_role_pref(uid, group); }
void CardNative::fix_slot(int uid, int slot) { ck::az::fix_slot(uid, slot); }
int CardNative::get_pref(int uid) const { return ck::az::role_pref(uid); }
int CardNative::role_group(int role) const { return ck::az::role_group(role); }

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
		out.append(Array::make(uid, team == cf::HOME ? sl.t.x : cf::W - 1 - sl.t.x, sl.t.y, sl.group, sl.name_role, so[i]));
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
		out.append(Array::make(sl.name_role, sl.group, sl.r[0], sl.r[1], sl.r[2], sl.r[3], sl.t.x, sl.t.y, sl.r2[0], sl.r2[1], sl.r2[2], sl.r2[3]));   // 8~11 = 국면 둘째 임무 (SLOT_ROLES2)
	return out;
}

Array CardNative::role_info() const {
	Array out;
	for (int r = 0; r < ck::az::RL_N; r++) {
		Array p;
		p.append(String::utf8(ck::az::role_name(r)));
		p.append(String::utf8(ck::az::role_desc(r)));
		out.append(p);
	}
	return out;
}

PackedInt32Array CardNative::roles(int team, int phase) const {
	int r[cf::PLAYERS];
	ck::az::roles_of(state, team, team_style(team).tac, phase, r);
	PackedInt32Array out;
	for (int i = 0; i < cf::PLAYERS; i++)
		out.append(r[i]);
	return out;
}

// exclude_uid >= 0 (선수 모드 동료): 그 선수(유저)의 수는 두지 않는다 —
// 뿌리 후보에서 그 선수 수를 빼고 탐색한다 · only_uid >= 0 (유저가 동료 하나를 짚음): 그 선수의 수만 (az::Params uid_mask — 같은 탐색 · 같은 망)
// 막힘 문턱: 골 없이 이만큼 수(두 팀 합 · 약 60차례)가 지나면 AI 탐색에 Gumbel 무작위 — 되풀이 피하기만으로는 600차례 넘게 골 없는 판이 남는다
static constexpr size_t STALL_PLIES = 120;

// 선수 모드 동료가 유저(user)에게 주는 패스:
// ① 유저가 방금 준 공을 받은 선수는 곧바로 되돌려주지 않는다 (같은 자리 왔다 갔다) — 다른 수가 있으면 그 가운데 개선 정책이 가장 높은 수
// ② 그 밖에는 유저에게 가는 패스가 동료 수 가운데 개선 정책 feed 등 안이면 그 패스 (최선이 아니어도 차선이면 준다 — 늘 주지는 않는다)
void CardNative::feed_user(ck::az::Result &r, int user) const {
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
		if (a.t == r.action.t && a.uid == r.action.uid && a.dest == r.action.dest && a.strong == r.action.strong)
			picked = int(i);
	}
	if (to_user < 0 || picked < 0)
		return;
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

PackedInt32Array CardNative::ai_pick(int sims, int seed, int exclude_uid, int only_uid) const {
	ck::az::Params p;
	p.sims = sims;
	p.seed = (unsigned long long)seed;
	p.root_all = sims >= 64;   // 자가학습과 같은 탐색 (합법 수를 모두 한 번 본 뒤 후보를 고름) · 시험의 얕은 탐색은 빠르게
	p.max_ms = ck::az::SEARCH_MS;
	const ck::az::MoveClock clock(ck::az::MOVE_MS);   // 대표님 「1초까지」 — 다시 찾기·의미 있는 수 고르기까지 한 수 전체
	p.gumbel = seen.size() - goal_mark >= STALL_PLIES;   // 골 없이 오래(막힘) = Gumbel 탐색 (시드로 결정 — 온라인도 같은 결과)
	if (!g_card_net.loaded())
		p.top_m = 1 << 20;   // 망 없음(손평가): 수 점수가 모두 0 이라 상위 16 = 목록 앞 16개뿐 — 뿌리 수를 모두 본다
	p.style_team = state.turn_team;   // 두는 팀의 전술 (두 팀 따로)
	p.style = team_style(state.turn_team);
	ck::az::g_team_tac[0] = tac_of[0];   // 망 입력의 전술 칸 = 두 팀 각자
	ck::az::g_team_tac[1] = tac_of[1];
	p.uid_mask = only_uid >= 0 ? 1u << only_uid : exclude_uid >= 0 ? ~(1u << exclude_uid) : 0u;
	PackedInt32Array out;
	if (state.cards && state.phase == cf::PLAY) {   // 카드 모드: 쓸 카드가 없으면 버리기 — 포인트를 넘지 않는 가장 큰 숫자부터 (없으면 가장 작은 것 · 손 규칙)
		std::vector<ck::Action> v;
		ck::enumerate_actions(state, v);
		if (!v.empty() && v[0].t == ck::A_DISCARD) {
			const ck::Action *best = nullptr;
			for (const ck::Action &a : v) {
				const bool fit = a.card <= state.pts;
				if (!best || (fit && (best->card > state.pts || a.card > best->card)) || (!fit && best->card > state.pts && a.card < best->card))
					best = &a;
			}
			put_action(out, *best, true);
			return out;
		}
	}
	ck::az::Result r = ck::az::search(state, g_card_net, p);
	if (!r.found)
		return out;
	if (state.phase == cf::PLACEMENT && !state.redeploy && r.action.t == ck::A_PLACE)
		r.action = draft_vary(state, r, (unsigned long long)seed);
	if (state.phase == cf::PLAY) {   // 이번 경기에 나온 판으로 돌아가는 수는 다른 수가 있으면 피함 (같은 판을 돌면 안 끝남)
		const int k = ck::az::fresh_pick(state, r, seen, &g_card_net, p.uid_mask);
		if (k >= 0)
			r.action = r.acts[size_t(k)];
	}
	if (state.phase == cf::PLAY && p.style.tac >= 0)   // 실점 위기 막기 (12-12 — 막는 선수 1~2명은 허용 폭 GUARD_EPS · 상한 card_tactic crisis_pick)
		ck::az::crisis_pick(state, g_card_net.loaded() ? &g_card_net : nullptr, r.action, p.uid_mask);
	if (state.phase == cf::PLAY)   // 키퍼는 의미 있는 수만 (12-12 「키퍼가 의미 없이 나가는 게 이상한 거임」 — 두 모드 AI · 유저가 두는 수는 안 거침): 의미 없는 키퍼 수면 키퍼 빼고 다시 탐색
		ck::az::keeper_research(state, g_card_net, p, r.action);
	if (state.phase == cf::PLAY)   // 의미 없이 두지 않기 (12-12 「모든 선수 모든 행동 가능, 그러나 의미 없이 하지 마라」)
		ck::az::meaning_pick(state, g_card_net.loaded() ? &g_card_net : nullptr, r.action, p.uid_mask);
	if (exclude_uid >= 0 && only_uid < 0 && state.phase == cf::PLAY)
		feed_user(r, exclude_uid);
	if (state.cards && state.phase == cf::PLAY && r.action.t >= ck::A_MOVE && r.action.t <= ck::A_STANCE) {   // 뒤처리가 카드 없이 바꾼 수 = 같은 수의 손패 카드 (2 → 1 → 3) · 그 수가 합법이 아니면 탐색 수
		std::vector<ck::Action> v;
		ck::enumerate_actions(state, v);
		const ck::Action *hit = nullptr;
		for (const ck::Action &a : v)
			if (a.t == r.action.t && a.uid == r.action.uid && (a.t == ck::A_SHOT || a.t == ck::A_STANCE || a.dest == r.action.dest)) {
				if (a.card == r.action.card) {
					hit = &a;
					break;
				}
				const int rank[4] = { 0, 2, 3, 1 };
				if (!hit || rank[a.card] > rank[hit->card])
					hit = &a;
			}
		if (hit)
			r.action = *hit;
		else
			for (const ck::Action &a : r.acts)
				if (a.card) {
					r.action = a;
					break;
				}
	}
	put_action(out, r.action, state.cards != 0);
	return out;
}

static_assert(std::is_trivially_copyable<ck::State>::value, "자동 저장은 State 를 바이트로 옮긴다");
static_assert(std::has_unique_object_representations_v<ck::State>, "State 에 채움 바이트가 없어야 한다 (탐색이 바이트로 견준다)");
static constexpr uint32_t SAVE_MAGIC = 0x53564331u;   // "1CVS" — State 꼴이 바뀌면 크기로 걸러진다

PackedByteArray CardNative::save_state() const {
	PackedByteArray b;
	b.resize(int64_t(8 + sizeof(ck::State)));
	const uint32_t head[2] = { SAVE_MAGIC, uint32_t(sizeof(ck::State)) };
	memcpy(b.ptrw(), head, 8);
	memcpy(b.ptrw() + 8, &state, sizeof(ck::State));
	return b;
}

bool CardNative::load_state(const PackedByteArray &b) {
	constexpr uint32_t OLD = uint32_t(offsetof(ck::State, combo_unit));   // 콤보 전 저장 (12-23) — 콤보 0 으로 연다
	if (b.size() < 8)
		return false;
	uint32_t head[2];
	memcpy(head, b.ptr(), 8);
	if (head[0] != SAVE_MAGIC || (head[1] != sizeof(ck::State) && head[1] != OLD) || b.size() != int64_t(8 + head[1]))
		return false;
	state = ck::State();
	memcpy(&state, b.ptr() + 8, head[1]);
	keeper_tally = ck::az::KeeperJobs();
	last_events.clear();
	seen.clear();   // 불러온 판부터 다시 센다
	goal_mark = 0, goal_sum = state.goals[0] + state.goals[1];
	fed_from = fed_to = -1;
	note();
	return true;
}

int CardNative::state_hash() const {
	return int(ck::state_hash(state));
}

// 개발·시험용 판 짜기 (촬영·tests). 규칙 판단은 하지 않는다 — 놓기만 한다
void CardNative::dev_set(int uid, int x, int y, int stance) {
	ck::State &s = state;
	if (uid < 0 || uid >= cf::PLAYERS)
		return;
	keeper_tally.reset();
	s.players[uid].pos = cf::V2{ x, y };
	if (s.players[uid].placed_order < 0)
		s.players[uid].placed_order = uid;
	s.players[uid].stance = stance;
	s.players[uid].tai = stance > 0 ? 1 : 0;   // 태세 수치를 주면 태세 중 (존 = 태세 중인 공 없는 팀 선수)
	s.players[uid].aut = 0;
}

void CardNative::dev_ball(int owner, int x, int y, int turn_team) {
	ck::State &s = state;
	keeper_tally.reset();
	s.phase = cf::PLAY;
	s.turn_team = turn_team;
	s.pts = cf::POINTS_PER_TURN;
	for (ck::Player &q : s.players)
		q.acted = 0;   // 판을 새로 짬 = 새 차례
	(void)x, (void)y;   // 화면이 넘기는 칸 자리 — 안 씀
	s.ball_owner = owner;
	s.keeper = -1;   // 판을 새로 짜면 키퍼가 쥔 공도 비운다
	const int bt = s.ball_team();
	for (int t = 0; t < 2; t++)
		s.role[t] = t == bt ? ck::R_ATK : ck::R_DEF;
	s.hold = owner >= 0 ? ck::move_stat(s.players[owner]) : 0;
}

void CardNative::dev_ghp(int team, int hp) {   // 개발·시험용 — 골대 체력 놓기 = 깎인 양을 맞춘다 (디펜스보다 크면 디펜스 성장 · 골대가 비면 아무 일 없음)
	if (team != 0 && team != 1)
		return;
	const int g = state.goalie(team);
	if (g < 0)
		return;
	ck::Player &k = state.players[g];
	k.dmg = 0;
	const int def = ck::act_power(state, k, ck::U_STANCE);
	if (hp > def)
		k.bonus[ck::ST_DEF] += hp - def;
	k.dmg = std::max(0, ck::act_power(state, k, ck::U_STANCE) - hp);
}

void CardNative::dev_pos(int uid, int position) {
	if (uid >= 0 && uid < cf::PLAYERS)
		state.players[uid].position = position;
}
