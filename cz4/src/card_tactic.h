#pragma once
// 전술 대본 막대 11개 — 값과 뜻 = card_tactic.cpp 머리
// 막대 표는 여기 한 곳뿐 — 커리어(core/career.gd)는 전술 번호만 넘긴다. 허용 폭 = card_az.h TAC_EPS 하나 (게임·자가학습 같음)
#include <cstdint>
#include <vector>

#include "card_az.h"

namespace cf {
namespace card {
namespace az {

constexpr int TAC_N = 3;    // 0 게겐프레싱 · 1 티키타카 · 2 카테나치오
constexpr int SL_N = 11;    // 막대 수 (번호 1~11 = 칸 0~10 · 11 = 키퍼 나가 뺏기)
// 임무(역할) 번호 — 이름·설명 = role_name·role_desc (이 표 한 곳 · 화면은 CardNative.role_info) · 대본 점수가 임무 맞춤(role_act_ok)을 더한다 (12-12)
// 14개 (12-15 대표님 확정 「임무 14개로 합쳐」 — 22개에서 판정이 거의 같던 것을 합침): 공 없는 임무 10 · 공 임자 임무 4 (11~14)
enum Role { RL_NONE, RL_KEEPER, RL_LAST, RL_PRESS, RL_SHIFT, RL_LANE, RL_MARK, RL_COUNTER, RL_LINK, RL_RUN, RL_WIDE,
	RL_SHOOT, RL_ADVANCE, RL_SHORT, RL_LONG, RL_N };
static_assert(RL_N - 1 == ROLE_IN, "망 입력 임무 판 수 (card_az.h ROLE_IN) = 임무 수 — 임무 번호 그대로 들어간다 · 바꾸면 망 형식(MAGIC)도 올린다");
const char *role_name(int role);   // 짧은 이름 (RL_NONE = "")
// 임무 묶음 (선호 포지션 — 12-12 사용자 「선호 포지션 그대로 넣어」): 0 공격 · 1 미드 · 2 수비 · −1 = 묶음 없음(없음·키퍼) — 표·이유 = card_tactic.cpp role_group
enum RoleGroup { RG_NONE = -1, RG_ATK = 0, RG_MID = 1, RG_DEF = 2 };
int role_group(int role);
// 선수 모드 내 선수 선호 묶음 (uid 마다 · 기본 −1 = 없음 — 자가학습·감독 모드는 안 씀): roles_of 가 임무를 나눈 뒤 그 선수 첫째 임무가 선호 묶음이 아니면
// 같은 팀 다른 선수(공 임자·키퍼 빼고) 가운데 선호 묶음 첫째 임무를 가진 가장 가까운 선수와 임무 둘을 함께 맞바꾼다 (그 국면에 없으면 그대로 · 공 임자 임무는 안 바꿈)
void set_role_pref(int uid, int group);
int role_pref(int uid);
void clear_prefs();   // 선호 모두 지움 — new_match 가 부름 (화면이 경기마다 다시 넣는다 · 12-12)
const char *role_desc(int role);   // 쉬운 말 한두 줄
// ---------- 포메이션 (12-12 사용자 「선호 포지션과 임무, 팀 전술에 따라 포메이션과 위치가 다 정해져야」) ----------
// 전술(−1 없음 · 0 게겐 · 1 티키 · 2 카테)마다 자리 PER_TEAM 개 (0 = 키퍼 · 1 = 수비 첫째 = 최후방 · 그 뒤 수비 → 미드 → 공격 순 — 기본 묶음)
// 좌표 = 막대(8 라인 · 3 폭 · 9 간격)에서 식으로 (홈 = 공격 +x · 원정은 x 거울) · 기본 묶음 인원 = 막대 4(뒤에 남는 수) − 1 을 1~2 로 · 공격 1 · 나머지 미드
// 국면마다 몫이 바뀐다 (사용자 12-12 「국면에 따라 미드필더가 공격수가 될 수도」 — 사람은 그대로 · 자리 몫만): 자리 × 국면 4 → 첫째 임무(묶음 = role_group)
// 표·근거 = card_tactic.cpp SLOT_ROLES
struct Slot {
	int name_role = RL_NONE;   // 자리 이름 = 이 임무 이름 (role_name)
	int group = RG_NONE;       // 기본 묶음 (선호가 고르는 자리) 0 공격 · 1 미드 · 2 수비 · 키퍼 = −1
	int r[4] = {};             // 국면(Phase 순 — 공격 · 수비 · 공격 전환 · 수비 전환) 첫째 임무 · 그 국면 몫 = role_group(r[국면])
	int r2[4] = {};            // 국면 둘째 임무 (없음 = 0 — SLOT_ROLES2 · 12-12 「국면마다 임무 1~2개」)
	V2 t{};                    // 시작·골 뒤 재시작 칸 (홈 좌표)
};
void formation_of(int tac, Slot out[PER_TEAM]);
// 자리 배정 (두 모드 같은 규칙): 팀 선수(uid 순 i = 0..PER_TEAM−1)마다 자리 번호 slot_of[i]. 정해 준 자리(fix_slot)가 먼저 · 내 선수 선호 묶음(set_role_pref)이 있으면 그 묶음 첫 자리가 먼저 ·
// 나머지는 자리 맞음(job_fit × 100) + 계열 묶음 = 자리 묶음(+50) + 스탯 점수 합이 가장 큰 배정 (PER_TEAM! 다 보고 · 같으면 앞 순열 = 결정론)
void assign_slots(const State &s, int team, int tac, int slot_of[PER_TEAM]);
int job_fit(int tac, int slot, int position);   // 0 안 맞음 · 1 보통 · 2 잘 맞음 (측정 표 — card_tactic.cpp JOB_FIT)
int family_group(int position);   // 직업 계열 → 묶음: 킥 = 공격 · 디펜스 = 수비 · 무브·체력·신입생 = 미드 (배정 점수 +50 · 화면 선호 첫 값과 같은 규칙)
// 자리 근처 조정 (12-12 「자리 근처 1칸은 판 보고 조정」): base = 팀 선수 i 의 자리 칸(홈 좌표) · 키퍼(골대 칸)는 그대로 · 필드 선수마다 자리에서 radius 칸 안(자기 진영 · 골대 아님 · 안 겹침)을
// 망 킥오프 가치(동전 두 경우 평균 — card_az search_form 과 같은 값)가 오르면 옮긴다 (sweeps 바퀴 · 결정론). radius 0 = base 그대로
Form tune_form(const State &tmpl, int team, const Form &base, const Form &opp, const Net &net, int radius, int sweeps = 2);
// 포메이션 배치 (게임 · 두 모드 — 12-12 「강함 + 특징」): 망이 찾은 최선 배치(card_az search_form · 후보 = 자리 대형 + 커리어 셋 + 무작위 sampled)의 값 − eps 안에서
// 자리 칸(slot_tiles · 선수 i 칸)과 거리 합이 가장 작은 배치 — 경기 중 전술 대본과 같은 원리(허용 폭 안에서 전술다운 쪽). 자리 대형 그대로가 그 안이면 그대로
Form shape_form(const State &tmpl, int team, const Form &slot_tiles, const Form &opp, const Net &net, float eps, int sampled, unsigned long long seed, float *v_out = nullptr);
// 선수 자리 (uid → 자리 번호 · −1 = 없음 — 자가학습·측정 기본은 없음). 팀 필드 선수가 모두 자리를 가지면 roles_of 가 자리 임무로 나눈다
void set_slot(int uid, int slot);
int slot_of(int uid);
void clear_slots();
// 정해 준 자리 (uid → 자리 번호 0 키퍼 ~ PER_TEAM − 1 · −1 = 풀기): assign_slots 가 이 선수를 먼저 그 자리에 두고 나머지를 배정한다
void fix_slot(int uid, int slot);
void clear_fixes();
// 국면 — 공격 · 수비 · 공격 전환(공 뺏은 뒤 3차례) · 수비 전환(뺏긴 뒤 4차례). 전환 셈은 화면(card_match)이 차례로 잰다
enum Phase { PH_ATK, PH_DEF, PH_ATK_TR, PH_DEF_TR };
// team 선수마다 지금 임무 (out[uid] 첫째 · out2[uid] 둘째 — 없으면 RL_NONE · 다른 팀 = RL_NONE) — tac = 그 팀 전술(−1 = 없음) · 막대 값(SL)을 그대로 읽는다.
// 공 임자 포함 모든 선수(선수 모드 내 선수도 — 같은 계산에서 몫을 나눔)에 첫째 임무가 늘 있다 (경기 중 · 공 임자 있을 때)
void roles_of(const State &s, int team, int tac, int phase, int out[PLAYERS], int out2[PLAYERS] = nullptr);
// 능력상 해낼 수 있는 임무만 (12-12 사용자 「감독은 그 선수가 능력상 해낼 수 없는 임무를 주지 않는다」) — roles_of 가 끝에 거른다 (게임·gen3 공통)
//   판정 = 능력값만 (직업·단계·성장 · 마커·체력 같은 판 상황 안 봄 = 결정론) · 못 하면 그 전술의 다음 공 임자 임무 (카테 롱볼 → 전진)
int kick_reach(const Player &p);   // 능력 최대 킥 범위 (멀티 체력 가득 포함 · 마커 없음)
int move_reach(const Player &p);   // 능력 최대 무브 범위
bool role_able(int role, const Player &p);
int able_role(int tac, int role, int other, const Player &p);
// 그 팀 지금 국면 (State.poss_team · poss_tc — 화면 player_mode.phase_of 와 같은 셈 · 대본 role_term 이 씀)
int phase_of(const State &s, int team);
// uid 선수(지금 칸 = s)가 dest 에 서면 임무 role 에 맞나 — 압박 = 공 임자 곁 1칸 안 (12-12 도착만) · 최후방 = 수비 땐 공과 우리 골대 사이 줄 · 공격 땐 라인(막대 8) 아래
// · 역습수 = 상대 진영 · 폭 = 바깥 두 줄 · 침투 = 상대 마지막 필드 수비보다 한 줄 더 깊이 (상대 키퍼 늘 뺌 · 12-12) · 연결 = 공 임자에서 1~2칸 · 패스가 닿음 (tac = 그 팀 전술 · −1 = 없음)
bool role_ok(const State &s, int tac, int role, int uid, V2 dest);
// 수 a 가 임무 role 에 맞나 — 공 임자 임무(슛·전진·짧은 연결·롱볼)는 수 종류로 · 자리 임무는 도착 칸(이동) · 제자리(태세 — 압박 임무는 곁 태세 = 태클)
bool role_act_ok(const State &s, int tac, int role, const Action &a);
// 자리 임무를 지금 칸에서 해내고 있나 (12-12 — 퀘스트는 우리 차례가 끝날 때 이것으로 셈 · 가만히 지킨 것도 1) · 공 임자 임무 = false
bool role_hold_ok(const State &s, int tac, int role, int uid);
// **키퍼 임무 셈** (12-16 대표님 「키퍼 임무는 니 추천대로 해라」 — 모든 전술 같은 판정): 골대 칸 선수가 넷 중 하나를 하면 해냄 —
//   ① 골대에 닿은 슛을 막음 ② 동료에게 받은 공(백패스)을 동료에게 이음 ③ 골대에서 나가 상대 공을 뺏음 ④ 골대 칸에서 공을 쥔 채 상대가 곁(1칸)에 온 뒤 상대 차례를 넘겨 지키거나 패스로 벗어남
//   세는 단위 = 우리 차례 + 다음 상대 차례 (선방은 상대 차례에 나온다) · 네 길 중 할 일이 하나도 없던 바퀴 = 안 셈 (had 그대로)
//   할 일 있음 = 슛이 골대에 닿음 · 백패스를 받음 · 골대에서 공 임자 곁까지 나감 (뺏을 수 있었는데 안 나간 것은 안 셈 — 골대를 지키는 것도 옳은 선택) · 공을 쥐었는데 상대가 곁에 옴
// 쓰는 법 (CardNative): 판이 바뀔 때마다 see · 둔 수마다 act(앞 판, 수, 뒤 판)
struct KeeperJobs {
	int had[PLAYERS] = {}, done[PLAYERS] = {};   // 경기 누적 — 할 일 있던 바퀴 · 해낸 바퀴
	void reset();   // 세던 바퀴만 버림 (판을 새로 짬) · 누적은 그대로
	void see(const State &s);
	void act(const State &s, const Action &a, const State &t);

private:
	struct Man { bool had = false, done = false, fed = false, lure = false, held = false; };   // 이번 바퀴 할 일 · 해냄 · 백패스 받아 쥔 중 · 쥔 동안 상대가 곁에 옴 · 상대 차례에도 곁
	Man man[PLAYERS];
	int out0[2] = { -1, -1 }, tc = -1;   // 우리 차례 시작 때 골대 선수 · 본 차례
	void close(int team);
	void near_ball(const State &s);
};
// 실점 위기 막기 (12-12 「실제 축구처럼」): team 이 수비일 때 위기를 막을 선수 0~2명 (uid · 위기 칸) — 대본은 그 선수만 임무 대신 막기 · 퀘스트는 그 차례 임무 셈에서 뺌
int crisis_guards(const State &s, int team, int uid_out[2], V2 at_out[2]);
bool crisis_guard(const State &s, int uid);
// 위기 막기 고르기 (전술 팀 AI 가 탐색 뒤 부름 — 게임·자가학습·측정 같음): 위기인데 고른 수 a 가 막는 수가 아니면, 막는 선수의 막는 수 가운데
//   한 수 뒤 망 값이 a 보다 GUARD_EPS 넘게 낮지 않고 · 그 수로 상대 슛 골이 새로 열리지 않는 것 중 값이 가장 높은 수로 바꾼다 (uid_mask = 둘 수 있는 선수 · 0 모두)
constexpr float GUARD_EPS = 0.15f;
bool crisis_pick(const State &s, const void *net, Action &a, unsigned uid_mask = 0);
// 키퍼는 의미 있는 수만 (12-12 사용자 「키퍼가 의미 없이 나가는 게 이상한 거임. 의미 있이 나가는 건 완전 좋지」 · AI 행동 — 규칙 아님 · 잠그지 않음):
//   keeper_meaning = 키퍼 자리 선수의 수 a 가 −1 키퍼 수 아님 · 0 의미 없음 · 1 공 얻음 · 2 위기 막기(수비 뒤 공간 — 스위퍼) · 3 공 쥐고 패스 · 4 골대로 돌아옴 · 5 나가 뺏기 (keeper_out)
//   keeper_pick = 고른 수가 0 이면 키퍼 수 아닌 것·의미 있는 키퍼 수 가운데 1수 값(망) 최선으로 바꿈 · 게임 ai_pick · gen3 · 측정 모두 crisis_pick 다음
int keeper_of(const State &s, int team);   // 그 팀 키퍼 자리 선수 uid (자리 없음 = −1)
// 키퍼 전진 = 나가 뺏기 (12-15 대표님 · 전술 막대 11 = 공 깊이 한도 · 0 = 안 나감): 키퍼 자리 선수 uid 가 칸 d 로 나가는 것이 뜻 있는 자리인가 — 조건·근거 = card_tactic.cpp
//   keeper_meaning 5 · 대본 임무 덤(role_term 키퍼) 도 이 함수 · 게임 AI·자가학습·측정 같음
bool keeper_out(const State &s, int uid, V2 d, bool strong = false);
void set_keeper_out(bool on);   // 측정 도구만 (기본 켬)
int keeper_meaning(const State &s, const Action &a);
void set_keeper_rule(bool on);   // 측정 도구만 (기본 켬 — 끄면 키퍼 위기 후보·keeper_pick 모두 끔)
bool keeper_research(const State &s, const Net &net, const Params &p, Action &a);   // 의미 없는 키퍼 수 = 키퍼 빼고 다시 탐색 (게임 ai_pick · gen3 · 측정 — crisis_pick 다음)
bool keeper_pick(const State &s, const void *net, Action &a, unsigned uid_mask = 0);
void set_guard_eps(float e);   // 측정 도구만 (기본 GUARD_EPS)
// 의미 없이 두지 않기 (12-12 사용자 「모든 선수 모든 행동 가능, 그러나 의미 없이 하지 마라」 · AI 행동 — 규칙 아님):
//   act_meaning = 수 a 의 분류 (정의 하나) — 두는 팀 쪽에서 둔 앞뒤 판을 엔진 판정 값(공·슛 길·패스 길·공 깊이·상대 슛 길·위기·압박 거리·
//   상대 패스 길·상대 드리블 칸·상대 버티는 힘·골대)으로 견줌 · 아무것도 안 나아지면 임무(roles_of)가 새로 맞는지
enum { MN_SHOTG, MN_GAIN, MN_LOSE, MN_REAL, MN_ROLE, MN_NULL };
struct Meaning {
	int cls = MN_NULL;   // MN_*
	int imp = 0, wor = 0;   // 나아진 것 · 나빠진 것 비트 (wor: 1 상대 슛 길 늘림 · 2 위기 늘림 · 4 골대 비움 · 8 공 잃음)
	bool role = false;   // 임무가 새로 맞음
};
struct MFeat {
	int own = 0, shotT = 0, shotO = 0, passT = 0, passO = 0, reachO = 0, crisis = 0, pressD = 99, bdepth = -1, goalie = 0, ohold = 0;
};
MFeat meaning_feat(const State &s, int team);
Meaning judge_meaning(const State &s, const State &u, const Action &a, int team, const MFeat &f0);   // u = a 를 둔 뒤 판
Meaning act_meaning(const State &s, const Action &a);   // 엔진 기본 길로 둬 봄
//   meaning_pick = 게임 ai_pick · 측정 모두 keeper_research 다음 (gen3 은 측정 뒤):
//   A 고른 수가 의미 없음이면 같은 판의 실질 이득 수(슛·공 얻음·실질 이득) 가운데 1수 값(망)이 고른 수 − TAC_EPS 이상인 것 중 값 최선으로 바꿈
//   B 이 수를 두면 남은 포인트로 둘 수 있는 수가 「의미 없는 키퍼 수」뿐인 수(차례 끝에 키퍼만 남음)는 피함 (GUARD_EPS 안 다른 수)
//   C 실질 이득 수를 못 찾은 채우기 수가 해로우면(상대 슛 길·위기 늘림·골대 비움) GUARD_EPS 안의 해롭지 않은 수로 (골대 칸 키퍼 = 다른 골대 칸 · 태세 등)
//   의미 있는 키퍼 수 · 위기 막는 수는 그대로 둠 (keeper_meaning > 0 · crisis block)
bool meaning_pick(const State &s, const void *net, Action &a, unsigned uid_mask = 0);
void set_meaning_rule(int mask);   // 측정 도구만 (기본 7 = A·B·C 모두 · 0 끔)
// 월 곁 주의 (12-12 사용자 확정 — 꺼진 상시 존 월 곁에 멈추는 수는 둘 수 있음 · 화면은 주의 표시만): uid 의 상대 팀 월 가운데 능력 2단계 · 상시 존이 지금 꺼짐 ·
//   다음 상대 차례 시작에 다시 서는 월(엔진 turn_start 를 판 사본에 그대로 돌려 봄 — 골대 칸·체력 0·회복 포함) 중 t 가 곁(1칸)인 월 uid
void wall_back(const State &s, int uid, V2 t, std::vector<int> &out);
constexpr float ROLE_W = 1.0f;   // 대본 점수의 임무 맞춤 무게 — 맞으면 +ROLE_W · 깨면 −ROLE_W (허용 폭 TAC_EPS 안에서만 고르는 것은 그대로)
void set_role_weight(float w);   // 대본의 임무 맞춤 무게 (측정 도구 — 기본 ROLE_W)
// 탐색 임무 덤 (12-13 대표님 「망이 임무도 직접 배우게」 · card_az g_tac_role): 전술 팀 수마다 대본 임무 맞춤(임무 하나 ±ROLE_W) × 이 값을 가지 보상으로.
//   임무 둘을 다 따르는 수 = 2 × 0.03 = 0.06 = TAC_EPS — 대본이 「값이 최선 − 허용 폭 안이면 임무 쪽」으로 고르던 폭과 같은 크기를 탐색 값에 준다 (팀 모양 덤과 같은 꼴 · 정책 목표로 배어듦)
constexpr float ROLE_SEARCH_W = TAC_EPS / 2.0f;
void set_role_search(float w);   // 측정 도구만 (0 = 임무 덤 끔)
float tac_slider(int tac, int i);              // 0~10 (2 = 1~6칸 · 4 = 0~4명 · 6 = 0~6칸 · 10 = 0·1명 · 11 = 0~6칸 · 12 = 0~2칸)
void set_tac_slider(int tac, int i, float v);  // 측정 도구가 고친다

// 게임 AI 되풀이 피하기 (규칙 아님 — 같은 판을 돌며 차례만 쓰지 않게):
// 판 열쇠 = 선수 칸 · 공 임자 · 차례 팀·포인트 · 골 · 골대 공 (차례 수·체력·태세·버티는 힘은 뺌 — 그것만 달라도 같은 판) — 차례 수가 늘 달라 state_hash 로는 되풀이가 안 잡힌다
uint32_t pos_key(const State &s);
// 탐색 결과 r 에서 둘 수를 고른다 — r.action 을 먼저, 아니면 개선 정책 높은 순으로, 둔 뒤 판 열쇠가 seen(이번 경기에 나온 판)에 없는 첫 수.
// 길은 게임과 같게 고른다 (망이 읽혀 있으면 value_path). exclude_uid 선수 수는 뺀다. 모두 되풀이면 r.action (−1 이면 수 없음)
int fresh_pick(const State &s, const Result &r, const std::vector<uint32_t> &seen, const Net *net, uint32_t uid_mask);   // uid_mask = 둘 수 있는 선수 (az::Params 와 같은 꼴 · 0 = 모두)
bool fresh_action(const State &s, const Action &a, const std::vector<uint32_t> &seen, const Net *net);   // 이 수를 두면 처음 나오는 판인가 (길은 게임과 같게)

} // namespace az
} // namespace card
} // namespace cf
