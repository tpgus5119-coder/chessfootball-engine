#pragma once
// 전술 대본 — 전술마다 두 줄 (뺏기면·가지면) = card_tactic.cpp 머리 표
// 커리어(core/career.gd)는 전술 번호만 넘긴다. 허용 폭 = card_az.h TAC_EPS 하나 (게임·자가학습 같음)
#include <cstdint>
#include <vector>

#include "card_az.h"

namespace cf {
namespace card {
namespace az {

constexpr int TAC_N = 3;    // 0 게겐프레싱 · 1 티키타카 · 2 카테나치오
// 자리 묶음 (선호 포지션 — 12-12 사용자 「선호 포지션 그대로 넣어」): 0 공격 · 1 미드 · 2 수비 · −1 = 묶음 없음(키퍼)
enum PosGroup { RG_NONE = -1, RG_ATK = 0, RG_MID = 1, RG_DEF = 2 };
// 선수 모드 내 선수 선호 묶음 (uid 마다 · 기본 −1 = 없음 — 자가학습·감독 모드는 안 씀): assign_slots 가 그 묶음 첫 자리에 먼저 둔다
void set_pos_pref(int uid, int group);
int pos_pref(int uid);
void clear_prefs();   // 선호 모두 지움 — new_match 가 부름 (화면이 경기마다 다시 넣는다 · 12-12)
// ---------- 포메이션 (12-12 사용자 「선호 포지션과 팀 전술에 따라 포메이션과 위치가 다 정해져야」) ----------
// 전술(−1 없음 · 0 게겐 · 1 티키 · 2 카테)마다 자리 PER_TEAM 개 (0 = 키퍼 · 1 = 수비 첫째 = 최후방 · 그 뒤 수비 → 미드 → 공격 순 — 기본 묶음)
// 칸 = card_tactic.cpp SLOTS 표 (홈 = 공격 +x · 원정은 x 거울)
struct Slot {
	int group = RG_NONE;       // 기본 묶음 (선호가 고르는 자리) 0 공격 · 1 미드 · 2 수비 · 키퍼 = −1 — 표 = card_tactic.cpp SLOTS
	V2 t{};                    // 시작·골 뒤 재시작 칸 (홈 좌표)
};
void formation_of(int tac, Slot out[PER_TEAM]);
// 자리 배정 (두 모드 같은 규칙): 팀 선수(uid 순 i = 0..PER_TEAM−1)마다 자리 번호 slot_of[i]. 정해 준 자리(fix_slot)가 먼저 · 내 선수 선호 묶음(set_pos_pref)이 있으면 그 묶음 첫 자리가 먼저 ·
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
// 선수 자리 (uid → 자리 번호 · −1 = 없음 — 자가학습·측정 기본은 없음)
void set_slot(int uid, int slot);
int slot_of(int uid);
void clear_slots();
// 정해 준 자리 (uid → 자리 번호 0 키퍼 ~ PER_TEAM − 1 · −1 = 풀기): assign_slots 가 이 선수를 먼저 그 자리에 두고 나머지를 배정한다
void fix_slot(int uid, int slot);
void clear_fixes();
// 실점 위기 막기 (12-12 「실제 축구처럼」): team 이 수비일 때 위기를 막을 선수 0~2명 (uid · 위기 칸) — 위기 막기 고르기(crisis_pick)가 쓴다
int crisis_guards(const State &s, int team, int uid_out[2], V2 at_out[2]);
// 위기 막기 고르기 (전술 팀 AI 가 탐색 뒤 부름 — 게임·자가학습·측정 같음): 위기인데 고른 수 a 가 막는 수가 아니면, 막는 선수의 막는 수 가운데
//   한 수 뒤 망 값이 a 보다 GUARD_EPS 넘게 낮지 않고 · 그 수로 상대 슛 골이 새로 열리지 않는 것 중 값이 가장 높은 수로 바꾼다 (uid_mask = 둘 수 있는 선수 · 0 모두)
constexpr float GUARD_EPS = 0.15f;
// **동료 지시** (선수 모드 · 2027-01-01 대표님): 유저(user)가 시킨 일(kind)을 하는 수들 — 합법 수 가운데 그 뜻에 맞는 것만. 규칙·난수 없음.
//   뜻에 잘 맞는 순(tier) → 같으면 둔 뒤 망 값 → 다음 상대 차례에 바로 골을 내주는 수는 다른 수가 있으면 뺀다
enum Order { ORD_PASS, ORD_RUN, ORD_NEAR, ORD_WIDE, ORD_PRESS, ORD_BACK, ORD_N };
int order_tier(const State &s, int user, int kind, const Action &a);   // 0 = 그 지시가 아님
bool order_pick(const State &s, const Net *net, int user, int kind, Action &out);
bool crisis_pick(const State &s, const void *net, Action &a, unsigned uid_mask = 0);
// 키퍼는 의미 있는 수만 (12-12 사용자 「키퍼가 의미 없이 나가는 게 이상한 거임. 의미 있이 나가는 건 완전 좋지」 · AI 행동 — 규칙 아님 · 잠그지 않음):
//   keeper_meaning = 키퍼 자리 선수의 수 a 가 −1 키퍼 수 아님 · 0 의미 없음 · 1 공 얻음 · 2 위기 막기(수비 뒤 공간 — 스위퍼) · 3 공 쥐고 패스 · 자기 박스 안에서 슛·박스 밖으로 드리블 · 4 골대로 돌아옴
//   keeper_pick = 고른 수가 0 이면 키퍼 수 아닌 것·의미 있는 키퍼 수 가운데 1수 값(망) 최선으로 바꿈 · 게임 ai_pick · gen3 · 측정 모두 crisis_pick 다음
int keeper_of(const State &s, int team);   // 그 팀 키퍼 자리 선수 uid (자리 없음 = −1)
int keeper_meaning(const State &s, const Action &a);
void set_keeper_rule(bool on);   // 측정 도구만 (기본 켬 — 끄면 키퍼 위기 후보·keeper_pick 모두 끔)
bool keeper_research(const State &s, const Net &net, const Params &p, Action &a);   // 의미 없는 키퍼 수 = 키퍼 빼고 다시 탐색 (게임 ai_pick · gen3 · 측정 — crisis_pick 다음)
bool keeper_pick(const State &s, const void *net, Action &a, unsigned uid_mask = 0);
void set_guard_eps(float e);   // 측정 도구만 (기본 GUARD_EPS)
// 의미 없이 두지 않기 (12-12 사용자 「모든 선수 모든 행동 가능, 그러나 의미 없이 하지 마라」 · AI 행동 — 규칙 아님):
//   act_meaning = 수 a 의 분류 (정의 하나) — 두는 팀 쪽에서 둔 앞뒤 판을 엔진 판정 값(공·슛 길·패스 길·공 깊이·상대 슛 길·위기·압박 거리·
//   상대 패스 길·상대 드리블 칸·상대 홀드·골대)으로 견줌 · 아무것도 안 나아지면 의미 없음
enum { MN_SHOTG, MN_GAIN, MN_LOSE, MN_REAL, MN_NULL };
struct Meaning {
	int cls = MN_NULL;   // MN_*
	int imp = 0, wor = 0;   // 나아진 것 · 나빠진 것 비트 (wor: 1 상대 슛 길 늘림 · 2 위기 늘림 · 4 골대 비움 · 8 공 잃음)
};
struct MFeat {
	int own = 0, shotT = 0, shotO = 0, passT = 0, passO = 0, reachO = 0, crisis = 0, pressD = 99, bdepth = -1, goalie = 0, ohold = 0;
};
MFeat meaning_feat(const State &s, int team);
Meaning judge_meaning(const State &s, const State &u, const Action &a, int team, const MFeat &f0);   // u = a 를 둔 뒤 판
Meaning act_meaning(const State &s, const Action &a);   // 엔진 기본 길로 둬 봄
//   meaning_pick = 게임 ai_pick · 측정 모두 keeper_research 다음 (gen3 은 측정 뒤):
//   A 고른 수가 의미 없음이면 같은 판의 실질 이득 수(슛·공 얻음·실질 이득) 가운데 1수 값(망)이 고른 수 − TAC_EPS 이상인 것 중 값 최선으로 바꿈
//   C 실질 이득 수를 못 찾은 채우기 수가 해로우면(상대 슛 길·위기 늘림·골대 비움) GUARD_EPS 안의 해롭지 않은 수로 (골대 칸 키퍼 = 다른 골대 칸 등)
//   의미 있는 키퍼 수 · 위기 막는 수는 그대로 둠 (keeper_meaning > 0 · crisis block)
bool meaning_pick(const State &s, const void *net, Action &a, unsigned uid_mask = 0);
void set_meaning_rule(int mask);   // 측정 도구만 (기본 5 = A·C · 0 끔)

// 게임 AI 되풀이 피하기 (규칙 아님 — 같은 판을 돌며 차례만 쓰지 않게):
// 판 열쇠 = 선수 칸 · 공 임자 · 차례 팀 · 골 · 골대 공 (차례 수·체력·홀드은 뺌 — 그것만 달라도 같은 판) — 차례 수가 늘 달라 state_hash 로는 되풀이가 안 잡힌다
uint32_t pos_key(const State &s);
// 탐색 결과 r 에서 둘 수를 고른다 — r.action 을 먼저, 아니면 개선 정책 높은 순으로, 둔 뒤 판 열쇠가 seen(이번 경기에 나온 판)에 없는 첫 수.
// 길은 게임과 같게 고른다 (망이 읽혀 있으면 value_path). exclude_uid 선수 수는 뺀다. 모두 되풀이면 r.action (−1 이면 수 없음)
int fresh_pick(const State &s, const Result &r, const std::vector<uint32_t> &seen, const Net *net, uint32_t uid_mask);   // uid_mask = 둘 수 있는 선수 (az::Params 와 같은 꼴 · 0 = 모두)
bool fresh_action(const State &s, const Action &a, const std::vector<uint32_t> &seen, const Net *net);   // 이 수를 두면 처음 나오는 판인가 (길은 게임과 같게)

// **게임 AI 수 고르기 뒤처리 — 순서 한 곳** (12-27): 탐색 결과 r.action 을 다듬는다. 게임 ai_pick · arena3(CF_PICK) · puzzle · gamestat 가 모두 이것만 부른다
//   (gen3 자가학습은 뒤처리 없이 배운다 — 부르지 않음). 경기 중(PLAY)만:
//   되풀이 피하기(fresh_pick — seen 이 있을 때만) → [전술 팀] 실점 위기 막기(crisis_pick) → 키퍼 다시 찾기(keeper_research) → 의미 있는 수(meaning_pick) → 넣을 골·막을 골(must_first — 전술과 상관없이 늘 · 12-28)
//   전술 팀 = p.style.tac ≥ 0 · 둘 수 있는 선수 = p.uid_mask (선수 모드 동료 몫)
void post_pick(const State &s, const Net &net, const Params &p, Result &r, const std::vector<uint32_t> *seen);

} // namespace az
} // namespace card
} // namespace cf
