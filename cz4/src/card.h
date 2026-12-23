#pragma once
// 감독·선수 모드 규칙 엔진 (docs/spec.md). 규칙은 이 파일과 card.cpp 가 전부다.
// 게임 화면(CardNative 바인딩)과 자가학습(card_az · tools/cz)이 같은 코드를 쓴다 — 규칙이 두 벌이면 언젠가 어긋난다.
//
// 요약: 수 = 선수 고르기 → 행동(이동·드리블·패스·슛·태세) → 칸. 차례마다 포인트 3 · 차례 끝 수 없음(포인트를 다 쓴다).
// 판 12×8 · 6대6 · 키퍼 지정 없음 — 자기 골대 칸에 선 선수 = 그 순간의 골키퍼.
// 스탯 = 킥 5(패스·슛 같은 수치) · 무브 4 · 디펜스 4 · 체력 3 + 성장(스탯 +1) + 전직 효과(숫자 하나).
// 힘 = 능력치 + 1 − 거리: 땅 위(드리블·땅볼 패스·땅볼 슛·이동)는 지나간 칸 수 · 공중볼은 직선 거리 · 태클·존 = 디펜스 그대로.
// 경합(존·태클·몸 통과·슛 대 골대 체력)은 동점이면 공 쪽이 이긴다 (ball_wins).
#include "engine.h"

#include <cstdint>

namespace cf {
namespace card {

constexpr int WIN_GOALS = 2;          // 먼저 2골이면 승리
constexpr int TURN_CAP = 100;         // 두 팀 합 100차례가 되면 끝 — 골 많은 팀 승 · 같으면 게임은 골든골·자가학습은 무승부 (망 입력엔 남은 차례를 안 넣는다 — 시간 끌기 방지)
enum CardType { C_KICK = 0, C_MOVE = 1, C_SHOT = 3 };   // act_range 의 범위 종류 — C_KICK = 패스 · C_SHOT = 슛 (범위는 같다 · 3 = 화면 번호)
enum Role { R_ATK = 0, R_DEF = 1 };   // 공 가진 팀 = 공격
constexpr int CARD_POOL_N = POOL_N;   // 드래프트 풀 직업 13
// 드래프트 칸 번호 = 망 입력 자리
inline constexpr int DRAFT_POOL[CARD_POOL_N] = { CANNON, TRICKSTER, SPRINTER, MARKER, TITAN, HUNTER, WALL, STRIKER, MULTI, BOOSTER, TOWER, ENGINE, SCREENER };

constexpr int BASE_KICK = 5, BASE_DEF = 4, BASE_MOVE = 4;   // 킥(패스·슛) 5 · 디펜스 4 (12-11 사용자 확정) · 무브(이동·드리블) 4 — 범위도 킥 5 · 무브 4 (6칸부터 킥 = 공중볼 LONG_PASS_MIN · 12-12 — 기본 킥 5 는 공중볼 없음)
constexpr int BASE_STAM = 3;   // 체력 기본 3 — 행동·태세마다 1 · 0 = 행동 불가
// 골키퍼 = 그 순간 자기 골대 칸에 선 선수: 그 선수 디펜스(태세 존 힘과 같은 셈 · 깎인 양 뺀 값) = 골대 체력 · 비면 0 (닿는 슛 = 골) · 골대 칸 = 공·사람이 지나가고 태세도 되는 보통 칸, 하나뿐인 예외 = 상대 골대로는 슛만 (12-16)

// 수 종류 — 번호는 화면(ui/card_match.gd)·망 수 번호와 같다. 6·7·8 = 빈 번호
// A_MOVE 의 dest 가 자기 골대 칸이면 골대로 들어감 (공 없는 이동만 · 골대 두 칸 = 한 자리 · dest = 대표 칸 goal_tile k0)
// A_STANCE = 태세 (공 없는 팀만 · 제자리 · 포인트 1 · 체력 1 · 켠 태세에 한 번 더 = 끄기 — 포인트·체력 안 씀): 존·태클(디펜스).
// 스크린 = 존 칸에 공 없는 상대가 서 있는 동안 그 칸만 존이 아님 (태세는 그대로)
// 풀림: 경합에서 짐 · 드리블·패스·슛 · 공이 상대 팀으로 넘어감(양 팀 모두) · 켠 태세의 체력 0. 이겨서 공을 뺏은 선수 = 버티는 힘이 차이만큼
enum Act { A_MOVE = 0, A_DRIBBLE, A_PASS, A_SHOT, A_STANCE, A_PLACE, A_DISCARD };   // A_DISCARD = 카드 모드 버리기 (uid = 칸 0 킥|디펜스 · 1 무브 · card = 숫자)

struct Player {
	V2 pos = UNPLACED;
	int placed_order = -1;
	int position = -1;     // 직업 (engine.h Pos) — −1 = 아직 없음·후보
	int uid = -1;
	int team = HOME;
	int stance = 0;        // 태세 힘 = 선 순간의 디펜스 (존·태클 · 닳지 않음 — 지면 태세가 풀림) — 공 임자의 힘은 State.hold 하나
	int aut = 0;           // 1 = 상시 태세 (월 존 — 공짜로 저절로 선 것 · 직접 누르면 0)
	int tai = 0;           // 1 = 태세 중 (힘이 아니라 이 칸으로 봄) · 0 = 없음
	int st_ord = 0;        // 태세를 건 순서 (State.st_seq — 존 겹침: 상시 존 먼저 → 먼저 건 선수 → 센 존)
	int bonus[4] = { 0, 0, 0, 0 };   // 성장 — 킥·무브·디펜스·체력 (StatKind)
	int lv = 0;            // 직업 능력 단계 — 2 = 2단계 (사다리 ③) · 그 밖 = 직업이면 1단계 (spec_lv) · 신입생은 늘 0
	int dmg = 0;           // 깎인 디펜스 — 골대에서 슛을 막아 깎인 양. 어디에 서 있든 디펜스에서 빠짐 · 그 팀이 골을 먹히면 0 (12-15 대표님 「필드에서도 깎이게 해」)
	int acted = 0;         // 이번 차례에 행동한 수 (0·1·2 — 한 선수 한 차례 최대 ACT_MAX · 차례 시작·골 뒤 0 · 태세 끄기·패스 받기·밀림은 안 셈, 엔진 공짜 행동은 셈 · 12-16 대표님 「한선수 최대2번」)
	int fat = 0;           // 쓴 체력 (남은 체력 = stam_max − fat · 0 = 가득) — 경기 시작 체력은 set_stamina
	bool placed() const { return placed_order >= 0; }
};

// 값만 든 구조체 — 자동 저장(card_native.cpp)·탐색 재사용이 바이트로 옮기고 견준다 (채움 바이트가 없어야 한다)
struct State {
	int phase = PLACEMENT;
	int first_team = HOME;   // 이번 킥오프에서 공 없이 먼저 두는 팀
	int placement_index = 0;
	int turn_team = -1;
	int ball_owner = -1;
	int pts = 0;
	int turn_count = 0;
	int winner = -1;   // GAME_OVER에서 −1 = 무승부
	int redeploy = 0;  // 1 = 선수단이 정해져 놓기만 (set_lineup) · 0 = 드래프트
	V2 half_pos[PLAYERS];   // 경기 시작 대형 — 골 뒤 돌아간다
	int half_order[PLAYERS] = {};
	int opener = HOME;
	int goals[2] = { 0, 0 };
	int pass_from = -1;                 // 지금 공 임자에게 패스를 준 선수 (−1 = 없음) — 둘 다 칸을 안 옮겼으면 공 임자 → 그 선수 패스 × (바로 주고받기 금지 · 12-12)
	int keeper = -1;                    // 슛을 막은 골대 칸 선수가 공을 쥔 팀 (−1 = 없음) — 그 선수가 공을 손에서 뗄 때까지(킥·드리블) 그 팀은 그 선수만
	int role[2] = { R_DEF, R_ATK };
	int hold = 0;                          // 공 임자의 힘 = 버티는 힘 (드리블·패스 남은 힘 · 뺏은 차이 · 경합에 깎임 · 차례가 바뀌어도 그대로)
	int st_seq = 0;                        // 태세 순서 셈 (Player.st_ord)
	int touch_team = -1, touch_mask = 0;   // 이번 공격에서 공을 만진 아군 (uid 비트) — 가담
	Player players[PLAYERS];
	unsigned char rep[PLAYERS][CARD_POOL_N] = {};   // 대표 행동 수 (기록 — 커리어 화면이 센다)
	unsigned char golden = 0;     // 1 = 실제 게임: TURN_CAP 끝에 같으면 골든골(다음 골이 이김) · 0 = 자가학습: 무승부
	// 카드 모드 (실험실 · 12-22 대표님 카드 안 — 기본 규칙은 cards 0 이라 그대로): 손패 = 팀마다 비트 (칸·3 + 숫자 − 1 · 칸 0 = 킥|디펜스 — 공 가진 팀 킥 · 없는 팀 디펜스 · 칸 1 = 무브)
	unsigned char hand[2] = { 0x3F, 0x3F };
	unsigned char cards = 0;      // 1 = 카드 모드 (rep 8×12 + golden 1 + 3 = 100 — 채움 바이트 없음)
	int tturn[2] = { 0, 0 };      // 팀마다 시작한 차례 수 (월 대표 행동 기록)
	int st_turn[PLAYERS] = {};    // 그 선수가 태세로 끝낸 마지막 차례 (월 대표 행동 기록)
	int team_n = PER_TEAM;        // 팀당 출전 선수 (시험판은 줄인다)
	// 임무 국면 셈 (12-12 — 화면 player_mode._note_poss 와 같은 기준): 마지막으로 공을 가진 팀 · 그 팀으로 바뀐 수 뒤 turn_count (−100 = 전환 아님 — 경기 시작·골 뒤 킥오프)
	short poss_tc = -100;
	signed char poss_team = -1;
	unsigned char spare2 = 0;     // 채움 바이트 없음 (4 배수)
	// 콤보 (12-23 대표님 — spec 5.11): 경합 승리·(선수 모드) 임무 달성 +1 · 경합 패배·임무 못 함·강하게 씀 = 0 · COMBO_STRONG 이상이면 강하게 열림
	// 늘 둘 다 센다(규칙 하나) — 강하게 잠금이 보는 단위만 combo_unit (0 팀 = 감독 모드·자가학습 · 1 선수 = 선수 모드). 옛 저장(이 칸 전 크기) = 모두 0
	unsigned char combo_unit = 0;
	unsigned char combo_t[2] = { 0, 0 };
	unsigned char combo_p[PLAYERS] = {};
	unsigned char spare3 = 0;     // 4 배수

	int ball_team() const;
	int goalie(int team) const;   // 그 팀 골대 칸에 선 선수 uid (−1 = 빔 — 닿는 슛 = 골)
};

struct Action {
	int t = -1;
	int uid = -1;      // 배치는 드래프트 슬롯
	V2 dest{ 0, 0 };
	int strong = 0;    // 강하게 (12-15 대표님 「2체력 소모해서 강하게」) — 이동·드리블·패스·슛만 · 힘·범위 +1 · 체력 +1 (card.cpp strong_ok)
	int card = 0;      // 카드 모드: 쓴 카드 숫자 1~3 (0 = 카드 없음 — 태세 끄기) · 포인트 = 숫자 · 세기·범위 −1·0·+1 (태세는 힘만)
};
constexpr int STRONG_STAM = 1;   // 강하게 = 그 행동 체력 +1 (보통 1 → 2 · 엔진 공짜 2 → 3 · 부스터 곁 −1 그대로 — 12-15)
bool strong_kind(int t);   // 강하게를 고를 수 있는 수 종류 (이동·드리블·패스·슛 — 태세·배치 아님 [임시])
bool strong_ok(const State &s, const Action &a);
constexpr int COMBO_STRONG = 5;   // 콤보 이 값 이상 = 강하게 열림 (12-23)
constexpr int COMBO_MAX = 99;     // 셈 상한 (화면 두 자리)
int combo_of(const State &s, int uid);              // 강하게 잠금이 보는 그 선수의 콤보 (단위 = combo_unit)
void combo_win(State &s, int win_team, int win_uid, int lose_uid);   // 경합 한 번: 이긴 팀·선수 +1 · 진 팀·선수 0 (uid −1 = 그 쪽 선수 없음 — 빈 골대)
void combo_reset(State &s, int uid);                // 그 선수의 단위 콤보 0 (강하게 씀) — 팀 단위면 팀, 선수 단위면 선수
void combo_mission(State &s, int uid, bool ok);     // 선수 모드 임무 판정 (팀 차례 끝 · pm_quest) — 해냄 +1 · 못 함 0 (선수 콤보만)   // 강하게 수를 지금 둘 수 있나 (체력 = 그 수의 강하게 값 이상)

// 수비 태세 존 = 곁 네 칸 (판 안·자기 골대 아님 · 스크린이 선 칸 빠짐 · 곁에 상대 스크리너 = 없음) — 공 없는 팀의 태세 선수만 · 아니면 0
int zone_tiles(const State &s, const Player &p, V2 out[4]);

enum Use { U_PASS, U_SHOT, U_MOVE, U_DRIBBLE, U_STANCE };
int act_power(const State &s, const Player &p, int use, int dist = 0, bool strong = false);   // 판정 힘 (보정 모두 포함 · 늘 1 이상 — 디펜스만 깎이면 0 까지) — dist = 킥·드리블 거리 · strong = 강하게 (+1 · 태세 아님)
int act_range(const State &s, const Player &p, int want, bool strong = false);   // 범위 — want = C_KICK(패스)·C_SHOT·C_MOVE · strong = 강하게 (+1)
int move_stat(const Player &p);   // 무브 수치 (거리 전)
// 성 꼴 판정 — 규칙 아님 (포위 규칙은 12-12 사용자 확정으로 없앰 「포위라는 것을 없앨 거야. 그냥 AI만 스스로 그렇게 안 하면 됨」).
// AI 버릇(card_az 탐색 뿌리 — 우리 공 임자를 주머니에 가두는 수를 안 둠)과 망 힌트만 쓴다. 저장 없이 그 순간 판에서
bool surrounded(const State &s, const Player &p);   // 상하좌우 네 면이 모두 막힘 (판 밖·선수)
bool caged(const State &s, const Player &p);   // 네 면 막힘 · 공 임자 주머니(상대가 곁에 올 빈칸길 없음 = 성 ①)
bool ball_pocketed(const State &s);            // 지금 공 임자가 주머니 = 성 ① (공 임자 팀이 스스로 만들 수 없음 — 규칙 12-12)
int goal_ring(const State &s, int team);       // 그 팀 자기 골대 곁 4칸(위·아래·앞 둘) 가운데 그 팀 선수가 선 칸 수 — 4 = 둘러쌈 (금지 · 12-12)
int cage_sides(const State &s, const Player &p);   // 막힌 면 수 0~4 (caged = 4) — 망 힌트 (card_az.h CAGE_HINT)

int multi_bonus(const Player &p);   // 멀티(7) 보탬 = 체력 가득(이 행동 체력을 쓰기 전 기준)일 때 힘·범위 + 직업 단계 (1·2)
int def_now(const State &s, const Player &p);   // 지금 디펜스 (화면 D · 존·몸 통과가 겨루는 값) — 태세 중 = 태세 힘(선 순간의 디펜스) · 아니면 디펜스
int scr_lv(const Player &p);      // 스크리너 능력 단계 (공 없이 곁에 서면 그 상대의 존 끔 · 2단계 = 태세 해제) · 아니면 0
int goal_hp(const State &s, int team);   // 슛 판정 골대 체력 = 지금 골대 칸 선수의 지금 디펜스(헌터·멀티 포함 · 깎인 양 Player.dmg 뺌) · 비면 0
int stam_max(const Player &p);   // 체력 최대 = 3 + 성장 (엔진 +1)
int spec_lv(const Player &p);    // 직업 능력 단계: 0 신입생 · 1 전직 · 2 2단계 (Player.lv == 2)
int family_of(int pos);          // 그 직업의 계열 스탯 (StatKind · −1 = 신입생) — 킥 = 스나이퍼·캐논·타워 · 무브 = 스프린터·트릭스터·타이탄·스크리너 · 디펜스 = 헌터·월·마커 · 체력 = 멀티·부스터·엔진
int stam(const Player &p);       // 남은 체력
int hold_now(const State &s);    // 공 임자가 지금 실제로 버티는 힘 (체력 0 = 0 · 쉬고 나면 s.hold 그대로) — 태클·존 경합·발밑 H
bool engine_free(const State &s, const Player &p);   // 2단계 엔진이 지금 공짜 행동(포인트 0 · 체력 ENGINE_COST · 강하게 +1 · 부스터 곁 −1)으로 두나 — 드는 체력이 있으면 늘
int rest_gain(int position);     // 경기 사이 회복 = 1 (누구나) · 경기 안 회복은 REST_TURN
// 멀티 = 체력 가득일 때 행동 힘·범위 +단계 · 부스터 = 곁(맨해튼 BOOSTER_RANGE) 아군 행동 체력 −1 (2단계 = 곁 아군 차례 회복 +1 더)
constexpr int BOOSTER_RANGE = 1;
constexpr int REST_TURN = 1;     // 경기 안: 내 차례 시작에 우리 팀 선수 체력 +1 (최대까지 · 경기 첫 차례 × · 켠 태세는 부스터 곁일 때만)
void set_stamina(State &s, int team, const int st[PER_TEAM]);   // 경기 시작 체력 (선수단 칸 순서 = uid 순서 · 0~최대로 자름)

// 화면 연출용 기록 (nullptr이면 조용하다 — 탐색 중에는 끈다)
struct Event {
	int kind;   // 0 경합 · 1 밀림 · 2 골 · 4 길(이동·드리블·패스·슛) · 5 스크린(a 우리 선수 · b 곁 태세 수비 · va·vb 0 · win 1) · 6 타이탄 밀기(겨루기 없이 — a 타이탄 · b 밀린 선수 · va·vb 0) · 7 몸 통과(a 지나간 선수 · b 몸 · va 내 힘 · vb 그 몸 디펜스 · win) · 9 키퍼가 막음 · 12 포위로 날아감(실험 모드 — a 그 선수 · b 이 수를 둔 팀 · at 내린 칸 · path {떠난 칸, 내린 칸})
	int a, b;
	V2 at;
	int va, vb, win;
	std::vector<V2> path;
};
extern thread_local std::vector<Event> *g_events;
extern thread_local const std::vector<V2> *g_path;   // 유저가 그린 길 · 스레드마다 따로 (nullptr = 엔진이 고른다)

void enumerate_actions(const State &s, std::vector<Action> &out);
int shot_tiles(const State &s, const Player &p, V2 out[GOAL_N]);   // 슛이 이기는 길로 닿는 골대 칸 (화면 · 열거)
bool path_can_continue(const State &s, int t, int uid, const std::vector<V2> &p);   // 그리는 중인 길(화면): 이어진 칸 · 범위 안 · 가장 센 힘으로 이어 갈 수 있나
bool apply_action(State &s, const Action &a);
// AI 일 셈 (한 수 생각 한도를 벽시계 대신 이 횟수로 — 부하·컴퓨터 빠르기와 무관하게 같은 수 · 12-23 대표님 「횟수기준」)
extern thread_local unsigned long long g_work;
// 카드 모드 (실험실)
int card_slot(int t);                         // 수 종류 → 손패 칸 (0 킥|디펜스 · 1 무브)
bool card_has(const State &s, int team, int slot, int v);
int card_count(const State &s, int team);
struct CardMod {                              // 이 범위 안에서 그 선수의 그 쓰임 힘·범위에 카드 보정 (card 1~3 · t = 수 종류) — 화면 미리보기
	int sv[3];
	CardMod(int uid, int card, int t);
	~CardMod();
};
void outcome_paths(const State &s, const Action &a, std::vector<std::vector<V2>> &out);
// 왜 못 두나 (12-12 사용자 「지는 수는 지금처럼 못 둔다. 다만 왜 못 하는지를 화면에 표시한다」 — 셈은 열거·apply 와 같은 함수):
//   ok = 그 수가 합법 수인가 (길 없음 = enumerate_actions 에 있음 · 길 있음 = 그 길로 apply 됨) · reason = 처음 걸리는 것 (ok 면 "")
//   힘: "zone"(존 — 이동·드리블·땅볼 길·받는 칸·공중볼 떨어지는 칸) · "body"(몸 통과) — need = 이기려면 있어야 하는 처음 힘 · have = 그 길 처음 힘 · at = 처음 지는 칸 · block = 그 길에서 겨룬 존·몸 칸 · by = 처음 지는 칸에서 겨룬 상대
//   규칙: "성" · "골대 곁" · "되돌림" · "골대 칸" · "범위" · "자리" · "체력" · "포인트" · "키퍼" · "킥오프" · "차례" · "공 임자"(공 임자는 이동 대신 드리블) · "공 없음" · "받을 사람" · "공 가진 팀"(태세) · "길"(그린 길이 이어지지 않음) · "기타"(시험 0)
//   path = 기준 길 (주어진 길 · 없으면 처음 힘 − need 가 가장 큰 길 = 가장 덜 지는 길)
struct WhyNot {
	bool ok = false;
	const char *reason = "";
	int need = 0, have = 0;
	V2 at{ -1, -1 };
	std::vector<V2> block, path;
	std::vector<int> by;
};
WhyNot why_not(const State &s, int t, int uid, V2 dest, const std::vector<V2> *path = nullptr, int strong = 0);   // strong = 강하게 수 (12-15)
typedef float (*PathValue)(const State &s, int team, const void *ctx);
bool value_path(const State &s, const Action &a, PathValue val, const void *ctx, std::vector<V2> &out);
int assist_value(const State &s, int team);
void end_turn(State &s);
bool marked(const State &s, const Player &p);
int mark_lv(const State &s, const Player &p);   // 곁 상대 마커 잡기 단계 (0 = 안 잡힘 · 1·2 = 범위 −1·−2 — 여러 마커면 가장 큰 것 하나)
int pool_slot(int position);
bool kickoff_turn(const State &s);

void new_match(State &s, int first);
constexpr int SLOT_PROSPECT = CARD_POOL_N;
// 출전 선수 PER_TEAM 명 (uid 순서 · 시험판이면 앞 team_n 명만 판에 선다) — 키퍼 지정 없음
// 성장 사다리 5단계 (모든 직업 같음 · core/career.gd 와 같다 · 12-11): ① 계열 스탯 +1 ② 그 계열 직업으로 전직(능력 1단계) ③ 직업 능력 2단계
// ④·⑤ 자유 성장 — 킥·무브·디펜스·체력 중 아무거나 +1 (같은 것 두 번도 됨). 성장하는 선수는 ② 에서 늘 전직 — 신입생은 ① 까지 (단계 ≥ 2 = 늘 직업)
constexpr int GROW_K = 4, STAT_N = 4;   // 성장 스탯 칸 = 킥·무브·디펜스·체력
constexpr int GROW_W = GROW_K + 1;      // 선수 성장 한 줄 = 스탯 4칸 + 직업 단계 (GW_LV — 0·1 = 직업이면 1단계 · 2 = 2단계)
constexpr int GW_LV = GROW_K;
constexpr int GROW_STEPS = 5;           // 사다리 칸 수 (직업 2~5 · 신입생 0~1)
enum StatKind { ST_KICK = 0, ST_DRIBBLE = 1, ST_DEF = 2, ST_STAM = 3 };
void set_lineup(State &s, int team, const int position[PER_TEAM], const int bonus[PER_TEAM][GROW_W]);
// 단계 수만큼 키운 성장 한 줄 — detail = ① 스탯(직업이면 그 계열) · free_k = ④⑤ 자유 +1 · out[GW_LV] = 직업 단계 · 직업 없으면 단계 1 까지
void grow_steps(int pos, int detail, int steps, const int free_k[2], int out[GROW_W]);
void set_trial(State &s, int team_n);   // 시험판: 팀 인원
double heuristic(const State &s, int team);   // 손평가 (망 입력 d[13] · 망 없는 탐색 가치)

} // namespace card
} // namespace cf
