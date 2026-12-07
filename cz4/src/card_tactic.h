#pragma once
// 전술 대본 막대 — 값과 뜻 = docs/전술_대본_2026-11-22.md 3절.
// 규칙 지문 밖 파일 (자가학습 gen3 은 링크하지 않는다).
#include <cstdint>
#include <vector>

#include "card_az.h"

namespace cf {
namespace card {
namespace az {

constexpr int TAC_N = 3;    // 0 게겐프레싱 · 1 티키타카 · 2 카테나치오
constexpr int SL_N = 15;    // 막대 수 (문서 번호 1~15 = 칸 0~14 — 역할별 13 + 「강하게」 + 15 골대 지킴(12-05))
float tac_slider(int tac, int i);              // 0~10 (7 = 1~3칸 · 8·9 = 0~2명)
void set_tac_slider(int tac, int i, float v);  // 화면·측정이 고친다 (기본값 = 문서 3절)
constexpr int X_N = 10;      // 실측 후보 막대 (드리블 길이 · 공 있을 때 앞뒤 간격 · 수비 폭 · 슛 거리 · 안전↔모험 · 역압박 인원 · 역습 · 공 없을 때 앞뒤 간격) — 기본값 = 덤 없음
float tac_extra(int tac, int i);
void set_tac_extra(int tac, int i, float v);
float tac_eps(int tac);
// 개인 역할 (12-07): 선수(uid)마다 공 없을 때 깊이 d0~d1(d0 < 0 = 골대 칸) · 우리 공일 때 깊이 a0~a1 · 임무 비트. clear_roles = 직업 기본 역할로
enum : unsigned { DUTY_PRESS = 1, DUTY_MARK = 2, DUTY_RUN = 4, DUTY_FIN = 8, DUTY_CARRY = 16, DUTY_LINK = 32, DUTY_STAY = 128 };   // 압박 · 마크 · 침투 · 마무리 · 운반 · 연결 · 수비 때 앞에 남기
void set_role(int uid, int d0, int d1, int a0, int a1, unsigned duty);
void clear_roles();
void set_job_roles(bool on);   // 측정용 — 끄면 직업 역할표 없이(모두 중원) 막대만                        // 허용 폭 (유저 막대 아님 — 0.06)

// 게임 AI 되풀이 피하기 (12-05 — 규칙 아님 · 차례 제한이 없어 같은 판을 돌면 경기가 안 끝난다):
// 판 열쇠 = 선수 칸 · 공 임자 · 차례 팀·포인트 · 골 · 골대 공 (차례 수·체력·태세·버티는 힘은 뺌 — 그것만 달라도 같은 판) — 차례 수가 늘 달라 state_hash 로는 되풀이가 안 잡힌다
uint32_t pos_key(const State &s);
// 탐색 결과 r 에서 둘 수를 고른다 — r.action 을 먼저, 아니면 개선 정책 높은 순으로, 둔 뒤 판 열쇠가 seen(이번 경기에 나온 판)에 없는 첫 수.
// 길은 게임과 같게 고른다 (망이 읽혀 있으면 value_path). exclude_uid 선수 수는 뺀다. 모두 되풀이면 r.action (−1 이면 수 없음)
int fresh_pick(const State &s, const Result &r, const std::vector<uint32_t> &seen, const Net *net, int exclude_uid);

} // namespace az
} // namespace card
} // namespace cf
