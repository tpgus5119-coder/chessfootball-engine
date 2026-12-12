#pragma once
// 전술 대본 막대 10개 — 값과 뜻 = card_tactic.cpp 머리
// 막대 표는 여기 한 곳뿐 — 커리어(core/career.gd)는 전술 번호만 넘긴다. 허용 폭 = card_az.h TAC_EPS 하나 (게임·자가학습 같음)
#include <cstdint>
#include <vector>

#include "card_az.h"

namespace cf {
namespace card {
namespace az {

constexpr int TAC_N = 3;    // 0 게겐프레싱 · 1 티키타카 · 2 카테나치오
constexpr int SL_N = 10;    // 막대 수 (번호 1~10 = 칸 0~9)
// 임무(역할) 번호 — 이름은 core/career.gd ROLE_NAMES 같은 순서 · 대본 점수가 임무 맞춤(role_ok)을 더한다 (12-12)
enum Role { RL_NONE, RL_KEEPER, RL_LAST, RL_LIBERO, RL_BLOCK, RL_PRESS1, RL_CAGE, RL_FRONT, RL_COUNTER, RL_PIVOT, RL_LINK, RL_RUN, RL_WIDE, RL_PRESS, RL_N };
// 국면 — 공격 · 수비 · 공격 전환(공 뺏은 뒤 3차례) · 수비 전환(뺏긴 뒤 4차례). 전환 셈은 화면(card_match)이 차례로 잰다
enum Phase { PH_ATK, PH_DEF, PH_ATK_TR, PH_DEF_TR };
// team 선수마다 지금 임무 (out[uid] · 다른 팀 = RL_NONE) — tac = 그 팀 전술(−1 = 없음) · 막대 값(SL)을 그대로 읽는다
void roles_of(const State &s, int team, int tac, int phase, int out[PLAYERS]);
// uid 선수(지금 칸 = s)가 dest 에 서면 임무 role 에 맞나 — 키퍼 = 우리 골대 칸 · 압박 = 공 임자 곁이거나 더 다가감 · 뒤에 남음 = 수비 땐 공과 우리 골대 사이 줄 · 공격 땐 라인(막대 8) 아래
// · 앞에 남음 = 우리 진영 맨 앞 줄 이상 · 폭 = 바깥 두 줄 · 침투 = 상대 마지막 필드 수비와 같은 깊이 이상 · 축·연결 = 공 임자에서 1~2칸 (tac = 그 팀 전술 · −1 = 없음)
bool role_ok(const State &s, int tac, int role, int uid, V2 dest);
constexpr float ROLE_W = 1.0f;   // 대본 점수의 임무 맞춤 무게 — 맞으면 +ROLE_W · 깨면 −ROLE_W (허용 폭 TAC_EPS 안에서만 고르는 것은 그대로)
void set_role_weight(float w);   // 대본의 임무 맞춤 무게 (측정 도구 — 기본 ROLE_W)
float tac_slider(int tac, int i);              // 0~10 (2 = 1~6칸 · 4 = 0~4명 · 6 = 0~6칸 · 10 = 0·1명)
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
