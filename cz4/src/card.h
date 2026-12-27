#pragma once
// 감독·선수 모드 규칙 엔진 (docs/spec.md). 규칙은 이 파일과 card.cpp 가 전부다.
// 게임 화면(CardNative 바인딩)과 자가학습(card_az · tools/cz)이 같은 코드를 쓴다 — 규칙이 두 벌이면 언젠가 어긋난다.
//
// 요약: 수 = 선수 고르기 → 행동(이동·드리블·패스·슛·태세) → 칸. 한 차례 = 팀 전체에 행동 하나 (둘 수 없으면 저절로 넘어간다).
// 판 10×6 · 4대4 · 키퍼 지정 없음 — 자기 골대 칸에 선 선수 = 그 순간의 골키퍼.
// 스탯 = 킥 5(패스·슛 같은 수치) · 무브 4 · 디펜스 4 · 체력 3 + 성장(스탯 +1) + 전직 효과(숫자 하나).
// 힘 = 능력치 그대로 (12-27 대표님 — 거리로 안 줄어든다). 드리블·패스·슛은 겨뤄 이길 때마다 −1 · 공 없는 이동과 디펜스는 안 줄어든다.
// 경합(존·태클·몸 통과·슛 대 골대 체력)은 동점이면 공 쪽이 이긴다 (ball_wins).
#include "engine.h"

#include <cstdint>

namespace cf {
namespace card {

constexpr int WIN_GOALS = 2;          // 먼저 2골이면 승리
constexpr int TURN_CAP = 300;         // 두 팀 합 300차례가 되면 끝 — 골 많은 팀 승 · 같으면 골든골 — 게임·자가학습 같음 (자가학습만 500차례 상한에 무승부 · gen3 CF_GOLD_CAP) (망 입력엔 남은 차례를 안 넣는다 — 시간 끌기 방지)
enum CardType { C_KICK = 0, C_MOVE = 1, C_SHOT = 3 };   // act_range 의 범위 종류 — C_KICK = 패스 · C_SHOT = 슛 (범위는 같다 · 3 = 화면 번호)
enum Role { R_ATK = 0, R_DEF = 1 };   // 공 가진 팀 = 공격
constexpr int CARD_POOL_N = POOL_N;   // 드래프트 풀 직업 8 (12-25)
// 드래프트 칸 번호 = 망 입력 자리
inline constexpr int DRAFT_POOL[CARD_POOL_N] = { STRIKER, SPRINTER, HUNTER, ENGINE, TITAN, MARKER, TOWER, SCREENER };

using cf::BASE_KICK;                                   // engine.h (공중볼 거리가 이 값 + 1)
constexpr int BASE_DEF = 3, BASE_MOVE = 3;             // 킥 · 무브 · 디펜스 모두 3 (12-27 대표님 「333으로」) — 힘과 범위 모두
constexpr int BASE_HOLD = 3;                           // 홀드 = 공을 지키는 힘 (12-27 새 스탯)
constexpr int BASE_STAM = 3;   // 체력 기본 3 — 행동·태세마다 1 · 0 = 행동 불가
// 골키퍼 = 그 순간 자기 골대 칸에 선 선수: 그 선수 디펜스(태세 존 힘과 같은 셈 · 깎인 양 뺀 값) = 골대 체력 · 비면 0 (닿는 슛 = 골) · 골대 칸 = 공·사람이 지나가고 태세도 되는 보통 칸, 하나뿐인 예외 = 상대 골대로는 슛만 (12-16)

// 수 종류 — 번호는 화면(ui/card_match.gd)·망 수 번호와 같다
// A_MOVE 의 dest 가 자기 골대 칸이면 골대로 들어감 (공 없는 이동만 · 골대 두 칸 = 한 자리 · dest = 대표 칸 goal_tile k0)
// A_STANCE = 태세 (공 없는 팀만 · 제자리 · 체력 1 · 켠 태세에 한 번 더 = 끄기 — 행동도 체력도 안 씀): 존·태클(디펜스).
// 스크린 = 존 칸에 공 없는 상대가 서 있는 동안 그 칸만 존이 아님 (태세는 그대로)
// 풀림: 경합에서 짐 · 드리블·패스·슛 · 공이 상대 팀으로 넘어감(양 팀 모두) · 켠 태세의 체력 0. 이겨서 공을 뺏은 선수 = 버티는 힘이 차이만큼
// A_END = 그만 (12-27 두 행동): 이번 차례에 하나라도 둔 뒤 남은 행동 없이 차례 끝 — 행동도 체력도 안 씀 · uid = 우리 공 임자, 공이 우리 것이 아니면 놓인 우리 선수 가운데 첫 번호 · dest = 그 선수 칸
enum Act { A_MOVE = 0, A_DRIBBLE, A_PASS, A_SHOT, A_STANCE, A_PLACE, A_END };
// 한 차례에 쓴 행동 (State.used · spec 3.3): 공 없는 행동(이동·태세) · 공 행동(드리블·패스·슛)
constexpr int USED_FREE = 1, USED_BALL = 2, USED_ENG = 4;   // 4 = 엔진 2차1 이 행동 수 없이 둠
// 대표 행동 기록 칸 (State.rep) — career.gd REP_KEYS 차례와 같다
enum Rep { REP_GET = 0, REP_FWD_DRIBBLE, REP_MOVE3, REP_OWNER_ADJ, REP_DEF_WIN, REP_DEF2, REP_SHOT_OK, REP_N };

struct Player {
	V2 pos = UNPLACED;
	int placed_order = -1;
	int position = -1;     // 직업 (engine.h Pos) — −1 = 아직 없음·후보
	int uid = -1;
	int team = HOME;
	int stance = 0;        // 태세 힘 = 선 순간의 디펜스 (존·태클 · 닳지 않음 — 지면 태세가 풀림) — 공 임자의 힘은 State.hold 하나
	int wear = 0;          // 버팀 닳음 (spec 5.6 · 12-27): 공을 쥐고 견딘 경합(못 뺏긴 태클·이긴 존 경합)마다 +HOLD_WEAR — 이 선수가 새로 얻는 버티는 힘에서 뺀다 · 상대가 공을 가지거나 골이면 0
	int tai = 0;           // 1 = 태세 중 (힘이 아니라 이 칸으로 봄) · 0 = 없음
	int st_ord = 0;        // 태세를 건 순서 (State.st_seq — 존 겹침: 먼저 건 선수 → 센 존)
	int bonus[5] = { 0, 0, 0, 0, 0 };   // 성장 — 킥·무브·디펜스·체력·홀드 (StatKind)
	int lv = 0;            // 직업 능력 단계 — 0·1 = 1단계 · 2 = 2단계 ① · 3 = 2단계 ② (사다리 ②에서 둘 중 하나 · spec_lv·branch_of) · 직업 없으면 늘 0
	int dmg = 0;           // 깎인 디펜스 — 골대에서 슛을 막아 깎인 양. 어디에 서 있든 디펜스에서 빠짐 · 그 팀이 골을 먹히면 0 (12-15 대표님 「필드에서도 깎이게 해」)
	int acted = 0;         // 1 = 팀의 이번(끝났으면 지난) 차례에 행동함 — 다음 우리 차례 시작에 회복 없음 (이동·드리블·패스·슛·태세 켜기 · 태세 끄기·패스 받기·밀림·키퍼가 막음은 아님)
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
	int turn_count = 0;
	int used = 0;          // 이번 차례에 쓴 행동 (USED_FREE | USED_BALL · spec 3.3 · 12-27): 공 가진 팀 = 공 없는 행동 1 + 공 행동 1 (순서 자유) · 차례가 바뀌면 0
	int winner = -1;   // GAME_OVER에서 −1 = 무승부
	int redeploy = 0;  // 1 = 선수단이 정해져 놓기만 (set_lineup) · 0 = 드래프트
	V2 half_pos[PLAYERS];   // 경기 시작 대형 — 골 뒤 돌아간다
	int half_order[PLAYERS] = {};
	int opener = HOME;
	int goals[2] = { 0, 0 };
	int pass_from = -1;                 // 지금 공 임자에게 패스를 준 선수 (−1 = 없음) — 둘 다 칸을 안 옮겼으면 공 임자 → 그 선수 패스 × (바로 주고받기 금지 · 12-12)
	int keeper = -1;                    // 슛을 막은 골대 칸 선수가 공을 쥔 팀 (−1 = 없음) — 그 선수가 공을 손에서 뗄 때까지(킥·드리블) 그 팀은 그 선수만
	int role[2] = { R_DEF, R_ATK };
	int hold = 0;                          // 공 임자의 지금 홀드 = 홀드 스탯 − 버틴 횟수 (own_hold · 차례가 바뀌어도 그대로)
	int st_seq = 0;                        // 태세 순서 셈 (Player.st_ord)
	int touch_team = -1, touch_mask = 0;   // 이번 공격에서 공을 만진 아군 (uid 비트) — 가담
	Player players[PLAYERS];
	unsigned char rep[PLAYERS][REP_N] = {};   // 대표 행동 수 (기록 — 커리어 화면이 센다 · 칸 = Rep)
	unsigned char golden = 0;     // 1 = 실제 게임: TURN_CAP 끝에 같으면 골든골(다음 골이 이김) · 0 = 자가학습: 무승부
	unsigned char pad_[3] = {};   // 채움 (바이트로 견주므로 빈 바이트가 없어야 한다: rep 12×7 + golden 1 + 3 = 88)
	int tturn[2] = { 0, 0 };      // 팀마다 시작한 차례 수 (경기 첫 차례 = 회복 없음)
	int st_turn[PLAYERS] = {};    // 그 선수가 태세로 끝낸 마지막 차례 (대표 행동 기록 — 이어 태세)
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
};
constexpr int HOLD_WEAR = 1;     // 겨뤄서 지킬 때마다 −1 (12-27 대표님 「둘 다 −1로」): 길 위 존 = 남은 힘 −1 · 태클·존 칸에 선 채 = 홀드 −1 · 둘 다 그 선수 닳음 +1 · 못 넣은 슛 = 막은 선수 디펜스 −1 · 공이 태세 안 켠 적 몸을 지남 = 남은 힘 −1 (닳음은 안 셈 · 공 없는 이동은 안 깎임)
constexpr int STRONG_STAM = 1;   // 강하게 = 그 행동 체력 +1 (보통 1 → 2)
bool strong_kind(int t);   // 강하게를 고를 수 있는 수 종류 (이동·드리블·패스·슛 — 태세·배치 아님 [임시])
bool strong_ok(const State &s, const Action &a);
constexpr int COMBO_STRONG = 5;   // 콤보 이 값 이상 = 강하게 열림 (12-23)
constexpr int COMBO_MAX = 99;     // 셈 상한 (화면 두 자리)
int combo_of(const State &s, int uid);              // 강하게 잠금이 보는 그 선수의 콤보 (단위 = combo_unit)
void combo_win(State &s, int win_team, int win_uid, int lose_uid);   // 경합 한 번: 이긴 팀·선수 +1 · 진 팀·선수 0 (uid −1 = 그 쪽 선수 없음 — 빈 골대)
void combo_reset(State &s, int uid);                // 그 선수의 단위 콤보 0 (강하게 씀) — 팀 단위면 팀, 선수 단위면 선수

// 수비 태세 존 = 곁 네 칸 (판 안·자기 골대 아님 · 스크린이 선 칸 빠짐 · 곁에 상대 스크리너 = 없음) — 공 없는 팀의 태세 선수만 · 아니면 0
int zone_tiles(const State &s, const Player &p, V2 out[4]);

enum Use { U_PASS, U_SHOT, U_MOVE, U_DRIBBLE, U_STANCE };
int act_power(const Player &p, int use, bool strong = false);   // 판정 힘 = 수치 + 보정 (거리로 안 줄어듦 · 디펜스는 깎인 만큼 뺌 · 0 이상) · strong = 강하게 (+1 · 태세 아님)
int act_power(const State &s, const Player &p, int use, bool strong = false);   // 판 위에서 쓰는 힘 = 위 값 − 마커 곁 (킥·무브만)
int act_range(const State &s, const Player &p, int want, bool strong = false);   // 범위 — want = C_KICK(패스)·C_SHOT·C_MOVE · strong = 강하게 (+1)
int hold_stat(const Player &p);   // 홀드 스탯 (기본 + 성장 + 타워 — 닳음 안 뺌)
int own_hold(const Player &p);    // 공을 쥐면 가지는 홀드 = hold_stat − wear (0 까지)
int move_stat(const Player &p);   // 무브 수치
int full_bonus(const Player &p);   // 엔진 2단계 ② 보탬 = 체력 가득(이 행동 체력을 쓰기 전 기준)일 때 힘·범위 +1
int def_now(const State &s, const Player &p);   // 지금 디펜스 (화면 D · 존·몸 통과가 겨루는 값) — 태세 중 = 태세 힘(선 순간의 디펜스) · 아니면 디펜스
int scr_lv(const Player &p);      // 스크리너 능력 단계 (공 없이 곁에 서면 그 상대의 존 끔) · 아니면 0 — 2단계 ① = 와서 서면 태세 풀림 · ② = 픽 앤 롤
int goal_hp(const State &s, int team);   // 슛 판정 골대 체력 = 지금 골대 칸 선수의 지금 디펜스(헌터·엔진 ② 포함 · 깎인 양 Player.dmg 뺌) · 비면 0
int stam_max(const Player &p);   // 체력 최대 = 3 + 성장 (엔진 +1 · 2단계 ① +1 더)
int spec_lv(const Player &p);    // 직업 능력 단계: 0 직업 없음 · 1 · 2 (Player.lv ≥ 2)
int branch_of(const Player &p);  // 2단계 갈래: 0 = 아직 1단계 · 1 = ① · 2 = ②
int family_of(int pos);          // 그 직업의 계열 스탯 (StatKind · −1 = 직업 없음) — 킥 = 캐논 · 홀드 = 타워 · 무브 = 스프린터·타이탄·스크리너 · 디펜스 = 헌터·마커 · 체력 = 엔진
int stam(const Player &p);       // 남은 체력
int hold_now(const State &s);    // 공 임자가 지금 실제로 버티는 힘 (체력 0 = 0 · 쉬고 나면 s.hold 그대로) — 태클·존 경합·발밑 H
int rest_gain(int position);     // 경기 사이 회복 = 1 (누구나) · 경기 안 회복은 REST_TURN
bool pinned(const State &s, const Player &p);   // 곁에 2단계 ② 마커가 붙어 이동·드리블을 못 함 (패스·슛은 됨)
constexpr int REST_TURN = 1;     // 경기 안: 내 차례 시작에 우리 팀 선수 체력 +1 (최대까지 · 경기 첫 차례 × · 켠 태세는 회복 없음 — 2단계 ② 헌터만 회복)
void set_stamina(State &s, int team, const int st[PER_TEAM]);   // 경기 시작 체력 (선수단 칸 순서 = uid 순서 · 0~최대로 자름)

// 화면 연출용 기록 (nullptr이면 조용하다 — 탐색 중에는 끈다)
struct Event {
	int kind;   // 0 경합 · 1 밀림 · 2 골 · 4 길(이동·드리블·패스·슛) · 5 스크린(a 우리 선수 · b 곁 태세 수비 · va·vb 0 · win 1) · 6 타이탄 밀기(겨루기 없이 — a 타이탄 · b 밀린 선수 · va·vb 0) · 7 몸 통과(a 지나간 선수 · b 몸 · va 내 힘 · vb 그 몸 디펜스 · win) · 9 키퍼가 막음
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
void outcome_paths(const State &s, const Action &a, std::vector<std::vector<V2>> &out);
// 왜 못 두나 (12-12 사용자 「지는 수는 지금처럼 못 둔다. 다만 왜 못 하는지를 화면에 표시한다」 — 셈은 열거·apply 와 같은 함수):
//   ok = 그 수가 합법 수인가 (길 없음 = enumerate_actions 에 있음 · 길 있음 = 그 길로 apply 됨) · reason = 처음 걸리는 것 (ok 면 "")
//   힘: "zone"(존 — 이동·드리블·땅볼 길·받는 칸·공중볼 떨어지는 칸) · "body"(몸 통과) — need = 이기려면 있어야 하는 처음 힘 · have = 그 길 처음 힘 · at = 처음 지는 칸 · block = 그 길에서 겨룬 존·몸 칸 · by = 처음 지는 칸에서 겨룬 상대
//   규칙: "되돌림" · "골대 칸" · "범위" · "자리" · "체력" · "골키퍼 먼저"(공 임자가 자기 골대 칸 = 그 선수의 공 행동만) · "쓴 행동"(그 종류를 이번 차례에 이미 씀) · "킥오프" · "차례" · "공 임자"(공 임자는 이동 대신 드리블) · "공 없음" · "받을 사람" · "공 가진 팀"(태세) · "길"(그린 길이 이어지지 않음) · 그린 길이 더 꺾임) · "성"(그 자리에 서면 성이 됨 — 성 금지) · "기타"(시험 0)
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
int mark_lv(const State &s, const Player &p);   // 곁 상대 마커 잡기 (0 = 안 잡힘 · 1·2 = 킥·무브 힘과 범위 −1·−2 — 2단계 ① 만 −2 · 여러 마커면 가장 큰 것 하나)
int pool_slot(int position);
bool kickoff_turn(const State &s);

void new_match(State &s, int first);
constexpr int SLOT_PROSPECT = CARD_POOL_N;
// 출전 선수 PER_TEAM 명 (uid 순서 · 시험판이면 앞 team_n 명만 판에 선다) — 키퍼 지정 없음
// 성장 사다리 6단계 (모든 직업 같음 · core/career.gd 와 같다 · 12-27 대표님): 0 = 신입생(직업 없음 · 한 팀에 여럿 됨)
//   ① 1차 = 직업 고르기 (능력 1단계) ② 2차 = 갈래 ①·② 중 하나 ③~⑥ 스탯업 = 메인(직업 계열 family_of) 말고 남은 넷 가운데 하나 +1 — 한 스탯은 한 번만
//   스탯업 = 수치(힘)만 · 범위는 그대로 · 체력 = 최대 체력 +1. 다 크면 메인 아닌 넷이 모두 +1 (고르는 것은 차례)
constexpr int GROW_K = 5, STAT_N = 5;   // 성장 스탯 칸 = 킥·무브·디펜스·체력·홀드
constexpr int GROW_W = GROW_K + 1;      // 선수 성장 한 줄 = 스탯 5칸 + 직업 단계 (GW_LV — 0·1 = 1단계(직업 없으면 0) · 2 = 2단계 ① · 3 = 2단계 ②)
constexpr int GW_LV = GROW_K;
constexpr int GROW_STEPS = 6;           // 사다리 칸 수
constexpr int LV2_STEP = 2;             // 2차(갈래)를 받는 사다리 칸 (②)
enum StatKind { ST_KICK = 0, ST_DRIBBLE = 1, ST_DEF = 2, ST_STAM = 3, ST_HOLD = 4 };
void set_lineup(State &s, int team, const int position[PER_TEAM], const int bonus[PER_TEAM][GROW_W]);
// 단계 수만큼 키운 성장 한 줄 — job = 직업 번호(단계 0 이면 안 봄) · order = 스탯업 차례 다섯 칸(메인·이미 올린 것·범위 밖은 건너뜀) · br = 갈래 1·2 · out[GW_LV] = 직업 단계
void grow_steps(int job, int steps, const int order[STAT_N], int br, int out[GROW_W]);
void set_trial(State &s, int team_n);   // 시험판: 팀 인원
double heuristic(const State &s, int team);   // 손평가 (망 입력 d[13] · 망 없는 탐색 가치)

} // namespace card
} // namespace cf
