#pragma once
// 규칙 엔진(card.h)의 Godot 노출부 — 화면(ui/card_match.gd)이 규칙을 이것으로만 묻고 둔다
#include <godot_cpp/classes/ref_counted.hpp>
#include <godot_cpp/variant/array.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/packed_byte_array.hpp>
#include <godot_cpp/variant/packed_int32_array.hpp>

#include "card_tactic.h"

namespace godot {

class CardNative : public RefCounted {
	GDCLASS(CardNative, RefCounted)

	cf::card::State state;
	Array last_events;
	std::vector<uint32_t> seen;   // 이번 경기에 나온 판 (az::pos_key) — AI 가 같은 판으로 돌아가는 수를 피한다 (fresh_pick)
	int goal_mark = 0;             // 마지막 골이 난 때의 차례 번호 — 골 없이 오래 가면(막힘) AI 탐색에 Gumbel 무작위(시드)를 켠다
	int goal_sum = 0;
	int fed_from = -1, fed_to = -1;   // 방금 패스 준 선수 → 받은 선수 (받은 선수가 공을 쥔 채 아직 아무것도 안 한 동안만)
	cf::V2 fed_at = cf::UNPLACED;   // 준 선수가 패스한 자리 — 그 자리에 그대로면 바로 되돌려주지 않는다 (자리를 옮겼으면 주고 뛰고 받기)
	void note();
	void feed_user(cf::card::az::Result &r, int user) const;

protected:
	static void _bind_methods();

public:
	void new_match(int first);
	void set_lineup(int team, PackedInt32Array positions, PackedInt32Array bonus);   // 출전 4 · 성장 4×4 (킥·무브·디펜스·체력) — 키퍼 지정 없음
	void set_stamina(int team, PackedInt32Array stam);   // 경기 시작 체력 (출전 4칸 순서 · set_lineup 뒤 · 0~최대로 자름 — 안 부르면 가득)
	static PackedInt32Array stat_info(int position, PackedInt32Array bonus);   // [체력 최대, 경기 사이 회복]
	void set_combo(int uid, int n) { cf::card::set_combo(state, uid, n); }   // 선수 모드 내 선수 콤보 (spec 5.9 · set_lineup 뒤 · −1 = 없음 · 처음 값)
	void dev_stam(int uid, int stam);   // 개발·시험용 — 남은 체력 놓기
	void set_trial(int team_n);   // 시험판 (혼자하기 — 팀 필드 인원)
	Dictionary get_state() const;
	godot::Dictionary board_info() const;
	PackedInt32Array actions() const;             // [종류, uid, x, y, 0(스킬 칸)] × n
	// only_uid >= 0 = 선수 모드 내 선수 (그 선수 수만 보고 · 그 수가 모두 성 ①이면 하나도 막지 않음) · −1 = 감독 모드 (차례 팀 모든 수)
	bool apply(int t, int uid, int dx, int dy, const Array &path = Array());   // path = 유저가 그린 길 (Vector2i 배열, 비면 엔진이 고른다)
	Array events() const { return last_events; }
	Array preview(int t, int uid, int dx, int dy, const Array &path = Array()) const;
	int path_check(int t, int uid, int dx, int dy, const Array &path) const;   // 그리는 길 (이기는 길만): 2 = 이 길로 그 수가 됨 · 1 = 더 이어 그릴 수 있음 · 0 = 안 됨
	Array shot_tiles(int uid) const;   // 슛이 이기는 길로 닿는 골대 칸 (Vector2i)
	void force_end_turn();
	void dev_set(int uid, int x, int y, int);
	void dev_ball(int owner, int x, int y, int turn_team);
	void dev_pos(int uid, int position);
	void dev_lv(int uid, int lv);
	void dev_ghp(int team, int hp);
	void dev_hold(int hold, int wear);
	int act_range(int uid, int want) const;
	int power(int uid, int use) const;   // 판정 힘 (거리 없음 — 12-27 · 옛 act_power 는 거리를 받아서 이름을 바꿈)
	bool ai_load(const PackedByteArray &bytes);
	bool ai_ready() const;
	PackedInt32Array ai_pick(int sims, int seed, int exclude_uid = -1, int only_uid = -1) const;
	double ai_value_after(int t, int uid, int dx, int dy) const;   // 그 수를 둔 뒤 판의 망 값 (두는 팀 쪽 · 못 두면 −9) — 선수 모드 Shift 가 동료 몫 후보를 견줄 때 (12-27)
	PackedInt32Array order_pick(int user, int kind) const;   // 그 지시대로 둘 수 [t, uid, x, y] · 없으면 빈 것
	PackedInt32Array ai_order(int sims, int seed) const;   // 두는 팀 선수 uid — AI 탐색 개선 정책(π') 합이 큰 순 (읽기만 · 12-26 감독 모드 Tab)   // exclude_uid = 그 선수 수는 빼고 · only_uid = 그 선수 수만 (선수 모드 동료)
	int feed = FEED;   // 선수 모드 동료: 유저에게 가는 패스가 동료 수 가운데 이 등수 안이면 그 패스를 준다 (2 = 차선이어도 · 0 = 끔 · 측정 도구가 고친다)
	static constexpr int FEED = 2;
	void ai_feed(int rank) { feed = rank; }
	bool feed_shot = false;   // 선수 모드 동료: 동료가 슛을 골랐으면 유저 패스로 안 바꿈 (12-24 · 감독 모드·자가학습은 feed_user 를 안 거침)
	void ai_feed_shot(bool on) { feed_shot = on; }
	void ai_tactic(int team, int tac);                     // 전술 대본 = card_tactic.cpp
	Dictionary duels(int t, int uid, int dx, int dy, const Array &path) const;   // 겨룸 목록 {ok · reason · go 0·1·2 · path · list [{at · foe · kind 0 존·1 몸·2 골대 · mine · his · win}]}
	Array spots(int uid) const;   // 공 임자가 고르는 순간 칸마다 값 하나 [{at · t · mine · his · win}]
	Dictionary why_not(int t, int uid, int dx, int dy, const Array &path) const;   // 왜 못 두나 (12-12 — ok · reason · need · have · at · block · by · path)
	// 포메이션 (12-12): 그 팀 전술(ai_tactic — 먼저 부름) 자리에 선수 배정 + 엔진에 자리 기록 → [[uid, x, y, 묶음, 자리 번호] × PER_TEAM] (판 좌표 · 원정 거울)
	// set_lineup 뒤 배치 단계에서 · 선수 모드 정해 준 자리(fix_slot)·내 선수 선호(set_pref)를 먼저 · new_match 가 자리를 지운다
	Array formation(int team);
	// 망 배치 뒤 자리 매김 (12-23 「게임 = 학습」): team 선수가 이미 놓인 칸에서 자리 대형 칸까지 거리 합이 가장 작은 자리(골대 칸 선수 = 키퍼 자리 0)를 엔진에 기록 · formation 과 같은 꼴로 돌려줌
	Array slots_near(int team);
	// 상대 선수단 고르기 (12-23 「게임 = 학습」 — 자가학습 g_grow_pick 과 같은 원리): cands = [[positions(6), bonus(6×5)] …] 가운데
	// 0번(기준)을 상대로 놓았을 때 망 가치가 가장 높은 번호 (전술 tac · 망 없으면 0 · 결정론)
	int pick_lineup(Array cands, int tac) const;
	// 전술 자리 표 [[기본 묶음, x, y] × PER_TEAM] (홈 좌표 · tac −1 = 없음)
	Array slot_info(int tac) const;
	int job_fit(int tac, int slot, int job) const;   // 직업이 그 전술 자리에 0 안 맞음 · 1 보통 · 2 잘 맞음 (career.gd 전직 고르기)
	// 선수 모드 내 선수 선호 묶음 (12-12 「선호 포지션 그대로 넣어」): group −1 없음 · 0 공격 · 1 미드 · 2 수비 — formation 이 그 묶음 자리에 먼저 둔다 (az::set_pos_pref · 엔진 전역 — 새 경기에도 남으니 화면이 매번 정함)
	void set_pref(int uid, int group);
	int get_pref(int uid) const;
	// 정해 준 자리 (자리 번호 0 키퍼 ~ 5 · −1 = 풀기) — 감독이 바꾼 자리 · 지친 선수를 골대로. 나머지는 formation 이 배정 · new_match 가 지운다 (az::fix_slot)
	void fix_slot(int uid, int slot);
	cf::card::az::Style team_style(int team) const;
	int tac_of[2] = {-1, -1};   // 팀마다 전술 (선수 모드 = 우리 팀도 AI 감독 전술 · 12-12)
	int state_hash() const;                        // 온라인 2인 — 판 지문 (card_hash.h — 기계가 달라도 같은 값)
	PackedByteArray save_state() const;            // 자동 저장 (core/save_slot.gd) — 판 전부 (State 는 값만 든 구조체)
	bool load_state(const PackedByteArray &b);     // 크기·표시가 다르면(다른 엔진 판으로 저장한 것) false
};

} // namespace godot
