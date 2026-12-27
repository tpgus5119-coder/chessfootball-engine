#pragma once
// 알파제로 (감독·선수 모드 AI) — Gumbel 탐색 · 망 입력 · 수 번호 (card.h 규칙 위).
// 학습기 = tools/az/train.py — 아래 칸 수가 train.py와 같아야 한다.
#include <cstdint>
#include <vector>

#include "card.h"

namespace cf {
namespace card {
namespace az {

// xorshift* 난수 — 탐색 잡음·경기 전 무작위·기보 공장(gen3)이 같이 쓴다
inline unsigned long long xs(unsigned long long &r) {
	r ^= r >> 12;
	r ^= r << 25;
	r ^= r >> 27;
	return r * 0x2545F4914F6CDD1Dull;
}

// ---------- 입력 (평가하는 팀이 늘 +x로 공격하게 뒤집는다) — 판 10×6 · 4명 · 직업 12 · 성장 5단계 · 입력 11834 · 수 22186 (12-27) ----------
// 칸 번호: 판 전체 NF = NT = 96칸 (골대 칸 포함 — 골대 안 선수는 골대 두 칸 모두에 입력 = 위아래 거울 그대로) · 배치는 자기 진영 NPL = 47자리 (골대 두 칸 = 한 자리)
constexpr int NET_JOBS = 12, NPOS = NET_JOBS + 1;      // 직업 12 + 신입생 칸 (망 번호 — 엔진 POOL_N 이 늘어도 그대로)
constexpr int NET_SLOTS = NPOS + 1;                    // + 열셋째 직업 (비워 둔 자리 — 번호 13 · 직업이 생기면 POOL_N 만 13 으로)
static_assert(POOL_N <= NET_JOBS, "직업이 12 를 넘으면 망 형식을 다시 늘린다");
constexpr int net_slot(int slot) { return slot < 0 || slot == POOL_N ? NET_JOBS : slot < NET_JOBS ? slot : NPOS; }   // 드래프트 슬롯 → 망 번호 (신입생 12 · 열셋째 13)
constexpr int NF = NT;                                  // 96
constexpr int NPL = (W / 2) * H - (GOAL_N - 1);         // 47 — 자기 진영(x 0~W/2−1) · 골대 한 자리
constexpr int OFF_PIECE = 0;                           // (rel·NPOS + slot)·NF + 칸
constexpr int OFF_STANCE = OFF_PIECE + 2 * NPOS * NF;  // (rel·4 + 존 힘 1·2·3·4+)·NF + 칸
constexpr int OFF_BALL = OFF_STANCE + 2 * 4 * NF;      // 공 임자: rel·NF + 칸
constexpr int OFF_UNPLACED = OFF_BALL + 2 * NF;        // 안 놓인 선수: rel·NPOS + slot
constexpr int OFF_BENCH = OFF_UNPLACED + 2 * NPOS;     // 드래프트에 남은 직업: rel·POOL_N + slot
constexpr int OFF_MARKED = OFF_BENCH + 2 * NET_JOBS;     // 마커에게 붙은 선수
constexpr int NET_ST = 4;                              // 망이 보는 성장 스탯 = 킥·무브·디펜스·체력 (홀드 ST_HOLD 는 아직 안 봄 — 망 형식 그대로 · 12-27)
constexpr int PST_N = 3;                               // 스탯 성장 눈금 — +1 이상 · +2 이상 · +3 이상 (12-27 사다리는 한 스탯 최대 +1 — 둘째·셋째 눈금은 늘 0 · 망 형식 그대로)
// 홀드 성장 (12-27 새 규칙): 스탯업이 한 스탯 +1 까지라 성장 눈금 +2·+3 자리는 늘 0 → 무브 +3 자리 하나를 「홀드 +1」로 쓴다 (형식 그대로 · 옛 망은 train.py --hold-graft 로 그 무게 0)
constexpr int HOLD_K = 1, HOLD_EYE = 2;                 // 무브 · +3 눈금
constexpr int OFF_PSTAT = OFF_MARKED + 2 * NF;         // 성장: ((rel·NET_ST + 스탯)·PST_N + 눈금)·NF + 칸 (킥·무브·디펜스·체력)
constexpr int OFF_PLV = OFF_PSTAT + 2 * NET_ST * PST_N * NF;   // 직업 능력 2단계: rel·NF + 칸 (1단계는 직업 칸 OFF_PIECE 가 이미 말함)
constexpr int OFF_PBACK = OFF_PLV + 2 * NF;            // 공 임자가 되돌려 줄 수 없는 선수 (바로 주고받기 금지 — State.pass_from): rel·NF + 칸
constexpr int OFF_TAI = OFF_PBACK + 2 * NF;            // 존이 켜진 선수: rel·NF + 칸
constexpr int OFF_ZONE = OFF_TAI + 2 * NF;              // 존 칸: rel·NF + 칸
constexpr int OFF_STAM = OFF_ZONE + 2 * NF;              // 남은 체력: (rel·4 + min(체력, 3))·NF + 칸
constexpr int OFF_AUT = OFF_STAM + 2 * 4 * NF;         // 공 없는 행동을 쓰고 공 행동이 남은 공 임자 (State.used — 이 선수만 둘 수 있음 · 12-27, 옛 묶임 자리): rel·NF + 칸
// 힌트 (자가학습 쉽게): 엔진이 열거로 이미 아는 「이기는 길로 닿는 칸」 — 팀마다 (두는 팀 = 지금 수 · 다른 팀 = 그 팀 차례였다면)
constexpr int OFF_HREACH = OFF_AUT + 2 * NF;     // 이동·드리블로 닿는 칸: rel·NF + 칸 (팀 안 아무 선수나 — 골대로 들어감 = 골대 두 칸)
constexpr int OFF_HPASS = OFF_HREACH + 2 * NF;         // 이기는 패스를 받을 동료 칸: rel·NF + 칸 (골대 칸 동료 = 두 칸)
constexpr int OFF_HSHOT = OFF_HPASS + 2 * NF;          // 슛이 닿는 상대 골대: rel·NF + 골대 두 칸
// 옛 막힌 면 수 자리 (12-27 포위·성 규칙을 다 지워 늘 0 — 망 형식 그대로 두려고 자리만 남김)
constexpr bool CAGE_HINT = true;
constexpr int OFF_BLOCK = OFF_HSHOT + 2 * NF;          // (rel·5 + 막힌 면 수)·NF + 칸 (골대 칸 선수 = 두 칸 모두) · 끄면 0칸
// 깎인 디펜스 (12-16): 성장 칸은 +로만 보여 기본 4 밑으로 깎인 선수가 망에 안 보였다 — 기본보다 1·2·3·4 이상 낮음 (rel·5 + 0~3) · 깎인 양이 있음 = 그 팀이 먹히면 돌아옴 (rel·5 + 4)
//   같이 넣은 것: 뺏기 덤 선수(지금 공짜 한 번 · 다음 차례에 받을 선수 — rel) · 체력 3 이상인데 가득은 아님 (rel — 강하게 두 번째까지 되는지)
constexpr int OFF_DCUT = OFF_BLOCK + (CAGE_HINT ? 2 * 5 * NF : 0);   // 임무 판 28장은 12-27 임무 삭제로 뺌 (옛 망 = 망 수술)
constexpr int OFF_STEAL = OFF_DCUT + 2 * 5 * NF;               // 직업 능력 2단계 ② 선수 (12-25 — 옛 뺏기 덤 칸): rel·NF + 칸 (2단계 둘 다 = OFF_PLV)
constexpr int OFF_STAM3 = OFF_STEAL + 2 * NF;
// 12-16 둘째 (CFZF): 망에 안 보이던 상태 + 열셋째 직업 자리 — 모두 맨 뒤 (옛 번호 그대로 → 망·기보를 0 으로 늘려 잇는다)
constexpr int MORE_N = 3;
constexpr int OFF_STANCE5 = OFF_STAM3 + 2 * NF;                 // 존 힘(디펜스) 5·6·7 이상: (rel·3 + 눈금)·NF + 칸 (앞 칸은 4+ 를 한데 묶었다)
constexpr int OFF_STAM4 = OFF_STANCE5 + 2 * MORE_N * NF;        // 남은 체력 4·5·6 이상 (앞 칸은 가득 아닌 3 과 4 가 같았다)
constexpr int OFF_HALF = OFF_STAM4 + 2 * MORE_N * NF;           // 골 뒤 돌아갈 자리: (rel·NET_SLOTS + 망 번호)·NF + 칸
constexpr int OFF_JOB13 = OFF_HALF + 2 * NET_SLOTS * NF;        // 열셋째 직업 선수: rel·NF + 칸
constexpr int OFF_GLOB2 = OFF_JOB13 + 2 * NF;                   // 칸 없는 입력 여섯: 안 놓인 열셋째(rel) · 드래프트에 남은 열셋째(rel) · 그 팀 첫 차례 전 = 다음 차례에 회복 없음(rel)
constexpr int PREV_SPARSE = OFF_STANCE5;                        // 앞 형식 CFZD 의 입력 수
constexpr int MID_SPARSE = OFF_GLOB2 + 6;                       // 앞 형식 CFZF 의 입력 수
constexpr int OFF_ACTED = MID_SPARSE;                           // 팀의 지난 차례에 행동한 선수 (눈금 0 — 다음 우리 차례 회복 없음 · 눈금 1 = 옛 2번째 행동, 늘 0 — 12-27): (rel·2 + 눈금)·NF + 칸
constexpr int COMBO_N = 5;                                      // 콤보 눈금 1·2·3·4·5 이상 (5 = 강하게 열림 COMBO_STRONG)
constexpr int OFF_COMBO = OFF_ACTED + 4 * NF;                   // 팀 콤보 (칸 없는 입력): rel·COMBO_N + 눈금
constexpr int G_SPARSE = OFF_COMBO + 2 * COMBO_N;                // 앞 형식 CFZG 의 입력 수
// 12-26 (CFZH): 안 놓인 선수의 성장 — 칸 없는 입력 (rel·NPOS + 망 번호)·UPL_F + 눈금: 스탯 눈금 NET_ST×PST_N · 능력 2단계 · 2단계 ② (배치·성장·갈래 고르기 때 망에 안 보이던 것)
constexpr int UPL_F = NET_ST * PST_N + 2;
constexpr int OFF_UPL = G_SPARSE;
constexpr int UPL_N = 2 * NPOS * UPL_F;                          // 364
constexpr int H_SPARSE = OFF_UPL + UPL_N;                       // 앞 형식 CFZH 의 입력 수
// 12-27 (CFZI · 한 차례 행동 하나 규칙): 선수마다 버팀 닳음(Player.wear) 눈금 1·2·3 이상 — 공 임자만이 아니라 모든 선수 (공을 다시 받으면 그 닳음이 버티는 힘에서 빠진다): (rel·WEAR_N + 눈금)·NF + 칸
constexpr int WEAR_N = 3;
constexpr int OFF_WEAR = H_SPARSE;
constexpr int I_SPARSE = OFF_WEAR + 2 * WEAR_N * NF;            // 앞 형식 CFZI 의 입력 수
// 12-27 (CFZJ · 두 행동 규칙 — 공 없는 행동 하나 + 공 행동 하나): 두는 팀의 이번 차례에 쓴 행동 (State.used) — 칸 없는 입력 넷: 공 없는 행동 씀 · 공 행동 씀 · (비워 둠 둘 — 늘 0)
constexpr int USED_N = 4;
constexpr int OFF_USED = I_SPARSE;
constexpr int SPARSE = OFF_USED + USED_N;
constexpr int DENSE = 26;   // 숫자 입력 (card_az.cpp net_input d[0]~d[25] — 기보 Rec 크기 그대로 · 빈 칸은 0)
constexpr int MAX_ACTIVE = 384;   // 넘치면 거울이 어긋남 · 시험이 최대를 본다

struct NetInput {
	uint16_t idx[MAX_ACTIVE];
	int n = 0;
	float dense[DENSE];
};
// acts = s 의 두는 팀 열거 결과(이미 있으면 — 탐색 마디) · nullptr 이면 여기서 센다 (결과는 같다)
void net_input(const State &s, int team, NetInput &in, const std::vector<Action> *acts = nullptr);

// ---------- 수 번호 = 무엇을 · **선 칸** · 도착 칸 (AlphaZero 체스의 from·to) ----------
// 선수 번호(uid)는 어디에도 없다 (12-16): 옛 번호는 「몇 번 선수」였는데 망 입력엔 그 번호가 없어, 공 없는 이동·제자리 수의 확률이 누구 것인지 구별되지 않았다.
// 칸 = 공격 +x 로 뒤집은 판 칸 · 골대 두 칸은 대표 칸 하나. 이동·드리블·패스 = ((종류 + 3·강하게)·NT + 선 칸)·NT + 도착 칸
constexpr int KIND_N = 9;                                     // 종류: 이동·드리블·패스 · 강하게 셋 · 슛 · 강하게 슛 · 제자리 태클 (번호는 옛 태세 그대로)
constexpr int OFF_TILE = 0;
constexpr int OFF_SHOT = OFF_TILE + 6 * NT * NT;              // 슛: 강하게·NT + 선 칸
constexpr int OFF_STANCE_A = OFF_SHOT + 2 * NT;               // 제자리 태클: 선 칸
constexpr int OFF_PLACE = OFF_STANCE_A + NT;                  // 배치: slot·NPL + 자기 진영 칸 (자가학습은 무작위 대형 — 칸만 남겨 둠)
constexpr int NA = OFF_PLACE + NET_SLOTS * NPL;   // 맨 뒤 47칸 = 열셋째 직업 배치
int action_index(const State &s, const Action &a);

// 점수 줄: 수 칸마다 (종류, 얼마나 = 상대 칸) 하나 — 선 칸이 달라도 같은 줄을 나눠 쓴다
// 상대 칸 = (dx, dy) 맨해튼 RREL 안 마름모 (가운데 뺌). 골대 안 선수는 골대 가운데(y GOAL_Y0 + 0.5) 기준 dy (아래 1·2… · 위 −1·−2…) · 골대로 = 칸 하나(NREL)
constexpr int RREL = 10;                                      // 12-15 강하게로 9 → 10
constexpr int NREL = 2 * RREL * (RREL + 1);                   // 220
constexpr int ROW_SHOT = 6 * (NREL + 1);                      // 슛 · 강하게 슛
constexpr int ROW_STANCE = ROW_SHOT + 2;
constexpr int ROW_PLACE = ROW_STANCE + 1;
constexpr int PREV_ROWS = ROW_PLACE + NPOS * NPL;             // 1940 — 앞 형식 CFZD
constexpr int ROWS = ROW_PLACE + NET_SLOTS * NPL;             // 1987
struct ActRow {
	int16_t row, kind, src, dst;   // 줄 · 종류 · 선 칸 · 도착 칸 (배치 = 종류 −1 · 둘 수 없는 짝 = 줄 −1)
};
const std::vector<ActRow> &act_rows();

// ---------- 위아래 거울 (y → H − 1 − y) — 학습 증강 (train.py) · 시험 ----------
// in[f] = 거울 입력 칸 · act[a] = 거울 수 칸. 숫자 입력(dense)은 위아래와 무관 (heuristic 포함)
struct Mirror {
	std::vector<uint16_t> in, act;
	std::vector<int16_t> plane, tile, glob;   // ResNet 판 입력: 칸 입력이면 (판 번호, 칸 0~NT−1) · 아니면 glob 번호 (−1 = 해당 없음)
	int planes = 0, globs = 0;
};
const Mirror &mirror();
// 거울이 규칙상 정확한 국면인가 — 골대 안 선수가 공을 다루면 대표 칸(위 칸 y GOAL_Y0)에서 차고 몰아 위아래가 어긋난다 (규칙 그대로 · 증강에서만 뺌)
bool mirror_exact(const State &s);

// ---------- 망 — 머리표 MAGIC = 망 형식 판 · fp32 · ResNet 만 (다른 망은 거절 → 망 없음 = 탐색+손평가) ----------
// "CFZ5" 10×6·4대4 (옛) · "CFZ6"·"CFZ7" 12×8·5대5 (포위 힌트 끔·켬 — 12-11) · "CFZ8" + 성장 5단계 (스탯 눈금 3 · 직업 2단계 · 수 범위 9) · "CFZ9" + 되돌림 패스 금지 칸 (12-12)
// · "CFZB" + 임무 판 42장 (12-13) · "CFZD" 수 번호 = 선 칸·도착 칸 + 깎인 디펜스 판 · 임무 판 28장 (12-16 — CFZB 망은 train.py --grow 로 옮기거나 legacy 로 그대로 둔다) — 입력·수 칸 수가 바뀌면 올린다
// KataGo 꼴 작은 판: 칸 입력 판 P장(W×H) 3×3 줄기 + 칸 없는 입력 → 채널 덤 · 잔차 블록 B개(3×3 두 번 · 가운데 전역 평균 덤)
//   → 평균·최대 모음 + 1×1 칸 머리 4장 → h2 → 가치 머리 · 정책 = 줄(종류·상대 칸) 무게 × (h2, 선 칸 특징) + 선 칸 특징 × 도착 칸 특징 (파일의 보조 머리는 학습 목표용 — 건너뜀)
constexpr int PREV_MAGIC = 0x445A4643;   // "CFZD" — 읽을 때 0 으로 늘린다 (두는 수 그대로)
constexpr int MID_MAGIC = 0x465A4643;   // "CFZF" = CFZD + 안 보이던 상태 · 열셋째 직업 자리 · 개성 값 머리 (12-16 둘째) — 읽을 때 새 판 무게 0
constexpr int G_MAGIC = 0x475A4643;   // "CFZG" = CFZF + 이번 차례 행동 수 판 4장 (한 선수 한 차례 최대 2번) + 팀 콤보 칸 10 (12-23)
constexpr int H_MAGIC = 0x485A4643;   // "CFZH" = CFZG + 안 놓인 선수 성장 칸 364 (12-26)
constexpr int I_MAGIC = 0x495A4643;   // "CFZI" — 읽을 때 쓴 행동 칸 넷 무게 0
constexpr int J_MAGIC = 0x4A5A4643;   // "CFZJ" = CFZI + 쓴 행동 칸 넷 (12-27 두 행동 규칙) — 12×8 마지막 형식
constexpr int MAGIC = 0x4B5A4643;   // "CFZK" = 10×6·4대4 · 임무 판 뺌 (12-27 대표님 작은 판 묶음) — 옛 형식(12×8)은 칸 수가 달라 읽지 않는다: tools/az/train.py --shrink 로 옮긴다
// (옛 CFZI 주석:)   // "CFZI" = CFZH + 버팀 닳음 판 6장 (12-27 한 행동 규칙) — CFZH 망은 새 판 0 · 묶임 자리(OFF_AUT = 이제 한 번 더) 무게 0 · 막힌 면 수 판(늘 0)은 직업 판에 접어 넣어 읽음
constexpr int RES_HEAD = 4;        // 칸 머리 채널
// 개성 값 (확률의 logit) — 앞으로 STYLE_TURNS 차례 안에 그 일이 일어나나: 0 앞에서 뺏음 · 1 잃고 4차례 안 되찾음 · 2 끌어들인 뒤 역습 골 | 우리 셋 · 상대 셋.
//   학습만 한다. 탐색은 안 쓴다 (전술 색을 값으로 고를지는 옆 시험 뒤에)
constexpr int STYLE_K = 3, STYLE_N = 2 * STYLE_K, STYLE_TURNS = 8;
constexpr uint32_t STYLE_NONE = 0x80000000u;   // 라벨 없는 줄 (앞 형식에서 옮긴 기보)
struct Net {
	bool ok = false;
	int h2 = 0, na = 0, blocks = 0, ch = 0;
	// ws [planes·9·ch] · wg [globs·ch] · bs [ch] · 블록마다 c1 [9·ch·ch] cb1 · q [ch·ch] · c2 cb2 · wh [ch·4] bh [4] · wf [(2ch + 4·NT)·h2] bf
	std::vector<float> ws, wg, bs, wh, bh, wf, bf, wv, wp, bp;   // wp [ROWS·(h2 + ch)] = 줄마다 (몸통 h2, 선 칸 특징 ch) 무게 · bp [ROWS]
	std::vector<float> wy, by;   // 개성 값 머리 [STYLE_N·h2] · [STYLE_N] (없으면 빈 것 — 앞 형식)
	std::vector<float> wm, wd;   // 정책 짝: wm [KIND_N·ch·ch] 선 칸 특징 × 도착 칸 특징 · wd [KIND_N·ch] 도착 칸 특징
	bool legacy = false;         // 옛 형식 CFZB (수 번호 = 선수 번호 — wp [8561·h2]): 고정 상대·사다리 단으로만 둔다
	std::vector<std::vector<float>> c1, cb1, q, c2, cb2;
	float bv = 0.0f;
	bool load(const char *path);
	bool load_mem(const unsigned char *p, size_t n);
	bool loaded() const { return ok; }
};

// 망 한 번 (입력 그대로) — 가치(tanh) · 수 칸 logits (ai 칸들 · 범위 밖 0). 시험·학습기 대조용
float net_eval(const Net &net, const NetInput &in, const int *ai, int n, float *logits, float *style = nullptr);

// 전술 (card_tactic.cpp — 전술마다 두 줄). 규칙(card.cpp)은 안 바꾼다: 뿌리에서 탐색 값 + TAC_W × 전술 점수가 가장 높은 수를 둔다 (이번 차례 골 · 상대 다음 차례 골 막기가 먼저)
constexpr float TAC_W[3] = { 0.08f, 0.02f, 0.16f };   // 전술 덤 세기 (게겐 · 티키 · 카테 — 전술 점수 1점 = 값 얼마) · 0.02 · 0.04 · 0.08 · 0.16 을 훑어 색이 더 안 진해지는 자리 (12-27 · 균형 상대 승률 10 % 아래는 안 씀)
constexpr float TAC_EPS = 0.06f;   // 값 허용 폭 — 시작 대형 고르기 · 의미 없는 수 바꾸기
struct Style {
	int tac = -1;           // 0 게겐프레싱 · 1 티키타카 · 2 카테나치오 · −1 없음
	float eps = TAC_EPS;    // 시작 대형 허용 폭 (시험만 바꾼다)
	float w = -1.0f;        // 덤 세기 (−1 = TAC_W 표 · 시험만 바꾼다)
	float weight() const { return w >= 0.0f ? w : tac >= 0 && tac < 3 ? TAC_W[tac] : 0.0f; }
	bool on() const { return tac >= 0; }
};
extern int g_team_tac[2];   // 팀마다 지금 두는 전술 (−1 없음 · 0 게겐 · 1 티키 · 2 카테) — 망 입력 d[3]·d[20]·d[21] (망이 전술별로 두는 법·값을 따로 배운다 · 경기·기보 도구가 판마다 채움)
extern float (*g_tac_score)(const State &s, const Action &a, const Style &st);   // card_tactic.cpp 가 채운다 (링크 안 하면 대본 없음)
// 시작 대형이 그 전술에 맞는 정도 (card_tactic.cpp — 없으면 대본 없음). f 의 칸 i = team 의 i 번째 선수 자리(공격 +x 좌표)
extern float (*g_tac_form)(const State &tmpl, int team, const V2 tiles[PER_TEAM], const Style &st);

struct Params {
	int style_team = -1;   // 이 팀 뿌리에만 전술 대본 (−1 = 없음)
	Style style;
	int sims = 32, top_m = 16;
	uint32_t uid_mask = 0; // 뿌리에서 둘 수 있는 선수 (비트 = uid · 0 = 모두) — 선수 모드 동료: 유저 선수를 빼거나 한 선수만
	bool may(int uid) const { return uid_mask == 0 || (uid >= 0 && (uid_mask >> uid & 1u)); }
	bool gumbel = true;
	double c_visit = 50.0, c_scale = 1.0;
	bool root_all = false;   // 뿌리 합법 수를 모두 한 번씩 평가하고(탐색 횟수에 안 셈) 그 값까지 넣은 개선 점수로 후보 top_m 을 고른다 — 합법 수 평균 316개라 망 확률만으로 고른 16개는 좋은 수를 놓쳤다 (12-15)
	double max_ms = 0.0;     // 이 탐색의 시간 한도 (0 = 없음 · 게임만) — 넘으면 거기까지 본 것으로 고른다
	unsigned long long seed = 1;
	double dirichlet_eps = 0.0, dirichlet_alpha = 0.3;
};

// 한 수 전체의 시간 한도 (게임 ai_pick 만 켠다 · 자가학습·측정은 끔 = 탐색 횟수 그대로): 탐색 · 키퍼 빼고 다시 찾기 · 의미 있는 수 고르기가 모두 이 안에서 끝난다
extern double (*g_eval)(const State &s, int team);
extern bool g_wall_on;   // 벽시계 상한 WALL_MS 켬 (게임 · 기본) — 측정 도구(puzzle·mastery)는 꺼서 일 양만으로 잰다
struct MoveClock {
	explicit MoveClock(double ms);
	~MoveClock();
	static bool on();
	static bool late(double keep_ms = 0.0);   // 끝까지 keep_ms 도 안 남았는가 (안 켜져 있으면 늘 거짓)
};
constexpr unsigned long long NET_WORK = 59;   // 망 계산 한 번 = 수 놓기 59번 (12-25 실측 회귀 610수: 망 0.0871 · 수 놓기 0.00149 ms)
constexpr double WORK_PER_MS = 673.0;   // 이 맥 한 코어가 1 ms 에 하는 일 (수 놓기 + 망 계산 × NET_WORK · 12-25 회귀 — 전 395 는 수 놓기만) — 한도는 ms 로 적고 일 양(g_work)으로 잰다: 부하·컴퓨터 빠르기와 무관하게 같은 판이면 같은 수
constexpr double MOVE_MS = 1000.0;       // 12-26 대표님 승인 (전 500): 이 맥 한 코어 1초 일 양 — 문제집 294 국면 0.5·1·2·3초 풀이 183·179·186·189 (차이는 우연 폭 안) → 권장 사양 예산 1초 · 느린 PC 는 아래 벽시계 2초에서 끊음
constexpr double SEARCH_MS = 667.0;      // 첫 탐색 (MOVE_MS 의 2/3)
constexpr double AFTER_MS = 120.0;       // 탐색 뒤 고르기(의미 있는 수) 몫 — 다시 찾기는 MOVE_MS − 이것까지
constexpr double WALL_MS = 2000.0;       // 벽시계 상한 (12-26 대표님 「최소 사양 2초」) — 일 양이 다 안 찼어도 이 시간이면 그만 봄 (빠른 컴퓨터는 일 양에서 먼저 끝나 결정론 그대로 · 느린 컴퓨터만 덜 봄)

struct Result {
	bool found = false;
	Action action;
	float root_v = 0.0f;         // 탐색이 본 승패 값 (두는 팀 관점) — 전술 덤(모양)은 안 들어간다 (가치 목표 · 12-15)
	std::vector<Action> acts;
	std::vector<float> policy;   // 개선 정책 π' (acts 순서)
	float surprise = 0.0f;       // KL(π' ‖ 망 정책) — 표본 무게 (KataGo 정책 놀람)
};
Result search(const State &s, const Net &net, const Params &p);
// 이번 차례에 골이 나는 첫 수 (team 차례 · 슛 하나, 또는 수 하나 뒤 슛) — 없으면 −1. acts = 고를 수 목록
int goal_this_turn(const State &s, const std::vector<Action> &acts);
// 상대가 지금부터 자기 차례에 골을 넣을 수 있나 (s = 상대 차례)
bool can_goal(const State &s);
bool lets_goal(const State &s, const Action &a);   // 이 수를 두면 (우리 차례에 남은 행동을 무엇으로 이어도) 상대가 다음 차례에 골
bool must_first(const State &s, const Net *net, const Style &st, Action &a, uint32_t uid_mask);   // 고르기 맨 끝: 넣을 골 → 막을 골이 전술·뒤처리보다 먼저 (바꿨으면 참)
// 그 수가 골이거나, 두면 같은 차례에 바로 넣는 슛이 있다 (12-27 — 넣을 골은 넣는다): 뒤에 수를 바꾸는 함수(crisis_pick·keeper_research·meaning_pick)는 이런 수를 안 건드린다
bool goal_path(const State &s, const Action &a);

// ---------- 기보 ----------
constexpr int PI_K = 32;
constexpr int LEG_K = 512;   // 합법 수 칸 (정책 손실은 합법 수 전체로 나눈다 — 저장 32수 안에서만 세면 나머지 수가 나쁘다는 것을 못 배움 · 실측: 망 확률의 77 %가 저장 안 된 수 · 12-15)
struct Rec {
	uint16_t idx[MAX_ACTIVE];
	float dense[DENSE];
	uint16_t pi_idx[PI_K];
	float pi_p[PI_K];      // 개선 정책 그대로 (합 ≤ 1 — 모자란 몫 = 저장 안 된 합법 수들의 확률 합)
	uint16_t legal[LEG_K];   // 합법 수 칸 (정책 줄만 · 넘치면 개선 정책이 낮은 수부터 버림 · 0xFFFF = 빈 칸)
	float z, q, aux;
	float w;         // 표본 무게 (정책 놀람 — 빠른 탐색 줄은 1)
	uint32_t game;   // 판 번호 · 맨 위 비트 = 위아래 거울이 정확하지 않은 국면 (mirror_exact 거짓 — 증강에서 뺀다)
	float sd;        // 점수 목표: 그 판 최종 골 차(두는 팀 기준) / 2 · −1~1 로 자름
	uint32_t style;  // 개성 값 라벨 비트 STYLE_N · STYLE_NONE = 라벨 없음
};
static_assert(sizeof(State) % 4 == 0, "State 채움 바이트 없음");
static_assert(sizeof(Rec) == 2 * MAX_ACTIVE + 4 * DENSE + 6 * PI_K + 2 * LEG_K + 28 && sizeof(Rec) == 2116, "(12-15 6대6 MAX_ACTIVE 384 · 옛 960) 기록 크기는 train.py(gen3 --tables 끝에 적힘)와 같아야 한다");

// 커리어 경기처럼: 선수단 PER_TEAM 명(신입생 0~전원 · 나머지 서로 다른 직업 · 성장 사다리 0~5단계) · 시작 체력 = 지난 경기 끝 + 1 분포
void random_lineup(State &s, int team, unsigned long long r);
// 두 팀 함께 — 커리어에서 만나는 짝: 60 % 비슷한 성장 (합 0~21 · 차이 0~4) · 20 % 만랩 대 만랩 · 20 % 서로 다른 성장. 같은 직업 둘인 팀 없음
void random_lineups(State &s, unsigned long long r);
// 성장·전직 고르기 (12-23): 설정하면 random_lineups 가 팀마다 같은 성장 단계의 후보 GROW_CAND 벌(0 = 처음 뽑은 것) 가운데 이 함수가 고른 번호를 쓴다
constexpr int GROW_CAND = 6;
extern int (*g_grow_pick)(const std::vector<State> &cand, int team);
extern int g_last_steps[2][PER_TEAM];
// 2단계 갈래 고르기 (12-26 「완전 마스터」): 설정하면 random_lineups 가 팀마다 2단계 선수 한 명씩 차례로 [지금 갈래, 다른 갈래] 두 벌 가운데 이 함수가 고른 번호를 쓴다 (0 = 처음 뽑은 무작위 갈래 그대로)
extern int (*g_branch_pick)(const std::vector<State> &cand, int team);
// 고르기 도우미: 후보 판마다 team 쪽 망 가치 → 가장 높은 번호 (같으면 앞 · 결정론 — 게임 pick_lineup · 자가학습 고르기 · 익힘 표가 같이 쓴다)
int value_best(const Net &net, const std::vector<State> &cand, int team);
float lineup_value(const Net &net, const State &s, int team);   // 선수단 판 → 포메이션으로 놓은 킥오프 판의 가치 (스탯·단계·갈래가 보이게)
// 대형 = PER_TEAM 명 칸 (공격 +x 좌표 — 원정은 x 거울 · 자기 골대 칸 가능) · 선수 uid 순서. 못 놓는 칸이면 그 선수가 설 수 있는 첫 칸 (ui/card_match.gd _auto_place 와 같다)
struct Form {
	V2 t[PER_TEAM];
};
extern const Form CAREER_FORMS[3];   // core/career.gd DEFAULT_FORM · FORM_PRESS · FORM_HOLD
Form random_form(unsigned long long &r);   // 자기 진영 서로 다른 PER_TEAM 칸 (골대 = 대표 칸)
void place_forms(State &s, const Form f[2]);   // 배치 단계를 두 팀 대형으로 끝낸다
// 경기 전 무작위 (자가학습·아레나): 75 % 무작위 선수단(PER_TEAM 명) · 대형 = 75 % 무작위 · 25 % 커리어 셋 중 하나
// one 을 주면 선수단을 그 함수로 (arena3 — 고정 상대 자는 옛 시작 판 그대로)
void random_prematch(State &s, unsigned long long r, void (*one)(State &, int, unsigned long long) = nullptr);

// ---------- 경기 전 결정 (망 가치 머리) ----------
// 배치 탐색: tmpl = 두 팀 선수단이 정해진 배치 전 판. 후보 대형(forms + 무작위 sampled) × 자리 바꿈 PER_TEAM! → 한 명씩 옮기는 언덕 오르기 sweeps 바퀴.
// both = 동전 두 경우 평균. 돌려준 대형의 칸 i = team 의 i 번째 선수 자리 (공격 +x 좌표)
// st = 전술 (전술마다 시작 대형): 값이 최선 − st->eps 안인 배치 가운데 그 전술 대형 점수(g_tac_form)가 가장 높은 것 — 경기 중 전술 대본과 같은 원리
Form search_form(const State &tmpl, int team, const Form &opp_form, const std::vector<Form> &forms, int sampled, int sweeps, bool both,
		unsigned long long seed, const Net &net, float *v_out, int *evals_out, const Style *st = nullptr);
// 길 고르기용 상태 가치 — card::value_path 의 PathValue (ctx = const Net *, 망이 안 읽혔으면 휴리스틱 값). team 에 좋을수록 큼
float state_value(const State &s, int team, const void *ctx);

} // namespace az
} // namespace card
} // namespace cf
