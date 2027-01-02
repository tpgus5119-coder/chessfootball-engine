#pragma once
// 감독·선수 모드 규칙 엔진 (docs/spec.md). 규칙은 이 파일과 card.cpp 가 전부다.
// 게임 화면(CardNative 바인딩)과 자가학습(card_az · tools/cz)이 같은 코드를 쓴다 — 규칙이 두 벌이면 언젠가 어긋난다.
//
// 요약: 수 = 선수 고르기 → 행동(이동·드리블·패스·슛·제자리 태클) → 칸. 한 차례 = 팀 전체에 행동 하나 (둘 수 없으면 저절로 넘어간다).
// 판 12×8 · 5대5 · 키퍼 지정 없음 — 자기 골대 칸에 선 선수 = 그 순간의 골키퍼.
// 스탯 = 킥(패스·슛 같은 수치)·무브·디펜스·홀드·체력 모두 4 + 성장(스탯 +1) + 전직 효과(숫자 하나).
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
constexpr int BASE_DEF = 4, BASE_MOVE = 4;             // 킥 · 무브 · 디펜스 · 홀드 모두 4 (2027-01-02 대표님 「기본 스탯 모두 4로 확정」) — 힘과 범위 모두
constexpr int BASE_HOLD = 4;                           // 홀드 = 공을 지키는 힘 (12-27 새 스탯)
constexpr int BASE_STAM = 4;   // 체력 기본 4 (12-30 대표님) — 행동마다 1 · 0 = 행동 불가
// 골키퍼 = 그 순간 자기 골대 칸에 선 선수: 그 선수 디펜스(존 힘과 같은 셈 · 깎인 양 뺀 값) = 골대 체력 · 비면 0 (닿는 슛 = 골) · 골대 칸 = 공·사람이 지나가는 보통 칸, 하나뿐인 예외 = 상대 골대로는 슛만 (12-16)

// 수 종류 — 번호는 화면(ui/card_match.gd)·망 수 번호와 같다
// A_MOVE 의 dest 가 자기 골대 칸이면 골대로 들어감 (공 없는 이동만 · 골대 두 칸 = 한 자리 · dest = 대표 칸 goal_tile k0)
// A_TACKLE = 제자리 태클 (공 없는 팀 · 이미 곁에 붙은 공 임자에게 · 공 없는 행동 하나 · 체력 1). 존은 행동이 아니다 — 공 없는 팀이면 늘 (zone_on)
// 스크린 = 존 칸에 공 없는 상대가 서 있는 동안 그 칸만 존이 아님
// 경합에서 져도 존은 그대로. 이겨서 공을 뺏은 선수의 홀드 = 제 홀드 (own_hold)
// A_END = 그만 (12-27 두 행동): 이번 차례에 하나라도 둔 뒤 남은 행동 없이 차례 끝 — 행동도 체력도 안 씀 · uid = 우리 공 임자, 공이 우리 것이 아니면 놓인 우리 선수 가운데 첫 번호 · dest = 그 선수 칸
enum Act { A_MOVE = 0, A_DRIBBLE, A_PASS, A_SHOT, A_TACKLE, A_PLACE, A_END };
// 한 차례에 쓴 행동 (State.used · spec 3.3): 공 없는 행동(이동·제자리 태클) · 공 행동(드리블·패스·슛)
constexpr int USED_FREE = 1, USED_BALL = 2;
// 대표 행동 기록 칸 (State.rep) — career.gd REP_KEYS 차례와 같다
enum Rep { REP_GET = 0, REP_FWD_DRIBBLE, REP_MOVE3, REP_OWNER_ADJ, REP_DEF_WIN, REP_DEF2, REP_SHOT_OK, REP_N };

struct Player {
	V2 pos = UNPLACED;
	int placed_order = -1;
	int position = -1;     // 직업 (engine.h Pos) — −1 = 아직 없음·후보
	int uid = -1;
	int team = HOME;
	int wear = 0;          // 홀드 닳음 (spec 5.6 · 12-27): 공을 쥐고 못 뺏긴 태클·밀려서 붙은 겨룸마다 +HOLD_WEAR — 이 선수가 새로 얻는 홀드에서 뺀다 · 상대가 공을 가지거나 골이면 0
	int bonus[5] = { 0, 0, 0, 0, 0 };   // 성장 — 킥·무브·디펜스·체력·홀드 (StatKind)
	int lv = 0;            // 직업 능력 단계 — 0·1 = 1단계 · 2 = 2단계 · 3 = 3단계 (위 단계는 아래 단계 능력도 가진다 · spec_lv) · 직업 없으면 늘 0
	int dmg = 0;           // 깎인 디펜스 — 골대에서 슛을 막아 깎인 양. 어디에 서 있든 디펜스에서 빠짐 · 그 팀이 골을 먹히면 0 (12-15 대표님 「필드에서도 깎이게 해」)
	int acted = 0;         // 1 = 팀의 이번(끝났으면 지난) 차례에 행동함 — 다음 우리 차례 시작에 회복 없음 · 2단계 엔진 곁이면 회복 (이동·드리블·패스·슛·제자리 태클 · 패스 받기·밀림·키퍼가 막음은 아님)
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
	int keeper = -1;                    // 슛을 막은 골대 칸 선수가 공을 쥔 팀 (−1 = 없음) — 그 선수가 공을 손에서 떼면(킥·드리블) −1 · 규칙은 안 바꾼다(망 입력·화면이 읽음)
	int role[2] = { R_DEF, R_ATK };
	int hold = 0;                          // 공 임자의 지금 홀드 = 홀드 스탯 − 버틴 횟수 (own_hold · 차례가 바뀌어도 그대로)
	int touch_team = -1, touch_mask = 0;   // 이번 공격에서 공을 만진 아군 (uid 비트) — 가담
	Player players[PLAYERS];
	unsigned char rep[PLAYERS][REP_N] = {};   // 대표 행동 수 (기록 — 커리어 화면이 센다 · 칸 = Rep)
	unsigned char golden = 0;     // 1 = 실제 게임: TURN_CAP 끝에 같으면 골든골(다음 골이 이김) · 0 = 자가학습: 무승부
	unsigned char pad = 0;        // 채움 바이트를 없애는 자리 (늘 0)
	int mk = 0;                   // 마커가 잡고 있는 적 — 선수마다 3비트 (0 = 없음 · 1~5 = 상대 팀 몇째) · 마커 하나 = 한 명만 (mark_target)
	int tturn[2] = { 0, 0 };      // 팀마다 시작한 차례 수 (경기 첫 차례 = 회복 없음)
	int team_n = PER_TEAM;        // 팀당 출전 선수 (시험판은 줄인다)
	// 임무 국면 셈 (12-12 — 화면 player_mode._note_poss 와 같은 기준): 마지막으로 공을 가진 팀 · 그 팀으로 바뀐 수 뒤 turn_count (−100 = 전환 아님 — 경기 시작·골 뒤 킥오프)
	short poss_tc = -100;
	signed char poss_team = -1;
	// **콤보** (spec 5.9 · 선수 모드 내 선수만): 낮은 3비트 = 잇달아 이긴 경합 수 (0~COMBO_FULL) · 위 비트 = 대상 uid + 1 · 0 = 콤보 없는 판 (감독 모드·온라인·자가학습)
	unsigned char combo = 0;
	int combo_uid() const { return (combo >> 3) - 1; }   // 콤보를 세는 선수 (−1 = 없음)
	int combo_n() const { return combo & 7; }

	int ball_team() const;
	int goalie(int team) const;   // 그 팀 골대 칸에 선 선수 uid (−1 = 빔 — 닿는 슛 = 골)
};

struct Action {
	int t = -1;
	int uid = -1;      // 배치는 드래프트 슬롯
	V2 dest{ 0, 0 };
};
constexpr int HOLD_WEAR = 1;     // 버틴 쪽 −1: 못 뺏긴 태클·밀려서 붙은 겨룸 = 홀드 −1 (그 선수 닳음 +1) · 못 넣은 슛 = 막은 선수 디펜스 −1
constexpr int COMBO_FULL = 5;    // 콤보: 잇달아 이만큼 이기면 다음 이동·드리블·패스·슛 하나의 힘과 범위 +1 (쓰거나 지면 0 · 2027-01-02 대표님)
void set_combo(State &s, int uid, int n = 0);      // 콤보를 셀 선수 (−1 = 없음) · 지금 수
int combo_up(const State &s, const Player &p);      // 콤보가 차서 다음 행동이 세지는 선수인가 (0·1)
constexpr int PATH_WEAR = 1;     // 길에서 존·몸을 이길 때마다 그 행동의 남은 힘 −1 — 그 행동 안에서만, 홀드는 안 닳는다 (01-01 대표님)

// 존 = 곁 네 칸 (판 안·자기 골대 아님 · 스크린이 선 칸 빠짐 · 곁에 상대 스크리너 = 없음) — 공 없는 팀 · 체력 1 이상만 · 아니면 0
constexpr int ZONE_N = 4;   // 존 칸 최대
int zone_tiles(const State &s, const Player &p, V2 out[ZONE_N]);
bool zone_on(const State &s, const Player &p);

enum Use { U_PASS, U_SHOT, U_MOVE, U_DRIBBLE, U_DEF };
int act_power(const Player &p, int use);   // 판정 힘 = 수치 + 보정 (거리로 안 줄어듦 · 디펜스는 깎인 만큼 뺌 · 0 이상)
int act_power(const State &s, const Player &p, int use);   // 판 위에서 쓰는 힘 = 위 값 − 마커 곁 (킥·무브만)
int act_range(const State &s, const Player &p, int want);   // 범위 — want = C_KICK(패스)·C_SHOT·C_MOVE
int hold_stat(const Player &p);   // 홀드 스탯 (기본 + 성장 + 타워 — 닳음 안 뺌)
int own_hold(const Player &p);    // 공을 쥐면 가지는 홀드 = hold_stat − wear (0 까지)
int move_stat(const Player &p);   // 무브 수치
int def_now(const Player &p);   // 지금 디펜스 (화면 D · 존·태클·몸 통과가 겨루는 값)
int goal_hp(const State &s, int team);   // 슛 판정 골대 체력 = 지금 골대 칸 선수의 지금 디펜스(헌터 포함 · 깎인 양 Player.dmg 뺌) · 비면 0
int stam_max(const Player &p);   // 체력 최대 = 4 + 성장 (엔진 +1)
int spec_lv(const Player &p);    // 직업 능력 단계: 0 직업 없음 · 1 · 2 (Player.lv ≥ 2)
int family_of(int pos);          // 그 직업의 계열 스탯 (StatKind · −1 = 직업 없음) — 킥 = 캐논 · 홀드 = 타워 · 무브 = 스프린터·타이탄·스크리너 · 디펜스 = 헌터·마커 · 체력 = 엔진
int stam(const Player &p);       // 남은 체력
int hold_now(const State &s);    // 공 임자가 지금 실제로 홀드 (체력 0 = 0 · 쉬고 나면 s.hold 그대로) — 태클·존 경합·발밑 H
int rest_gain(int position);     // 경기 사이 회복 = 1 (누구나) · 경기 안 회복은 REST_TURN
constexpr int HUNTER_GOAL = 2;   // 2단계 헌터가 우리 골대 칸에 선 동안 킥·무브 범위 덤 (2027-01-02 대표님)
constexpr int REST_TURN = 1;     // 경기 안: 내 차례 시작에 우리 팀 선수 체력 +1 (최대까지 · 경기 첫 차례 × · 3단계 헌터만 회복)
void set_stamina(State &s, int team, const int st[PER_TEAM]);   // 경기 시작 체력 (선수단 칸 순서 = uid 순서 · 0~최대로 자름)

// 화면 연출용 기록 (nullptr이면 조용하다 — 탐색 중에는 끈다)
struct Event {
	int kind;   // 0 경합 · 1 밀림 · 2 골 · 4 길(이동·드리블·패스·슛) · 5 스크린(a 우리 선수 · b 곁 수비 · va·vb 0 · win 1) · 6 타이탄 밀기(겨루기 없이 — a 타이탄 · b 밀린 선수 · va·vb 0) · 7 몸 통과(a 지나간 선수 · b 몸 · va 내 힘 · vb 그 몸 디펜스 · win) · 9 키퍼가 막음
	int a, b;
	V2 at;
	int va, vb, win;
	std::vector<V2> path;
	int combo = -1;   // 콤보 대상이 겨룬 경합(0·7) 뒤의 콤보 수 (0 = 져서 끊김 · −1 = 콤보와 상관없는 사건)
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
//   규칙: "되돌림" · "골대 칸" · "범위" · "자리" · "체력" · "쓴 행동"(그 종류를 이번 차례에 이미 씀) · "킥오프" · "차례" · "공 임자"(공 임자는 이동 대신 드리블) · "공 없음" · "받을 사람" · "공 가진 팀"(태세) · "길"(그린 길이 이어지지 않음) · 그린 길이 더 꺾임) · "성"(그 자리에 서면 성이 됨 — 성 금지) · "기타"(시험 0)
//   path = 기준 길 (주어진 길 · 없으면 처음 힘 − need 가 가장 큰 길 = 가장 덜 지는 길)
struct WhyNot {
	bool ok = false;
	const char *reason = "";
	int need = 0, have = 0;
	V2 at{ -1, -1 };
	std::vector<V2> block, path;
	std::vector<int> by;
};
WhyNot why_not(const State &s, int t, int uid, V2 dest, const std::vector<V2> *path = nullptr);
// 겨룸 목록 (화면 · 12-28): 길 차례대로, 지는 겨룸에서 끝. mine = 그때 남은 내 힘 · his = 상대 디펜스(골대 = 골대 체력) · go = 0 못 이음 · 1 더 그을 수 있음 · 2 둘 수 있음.
// 끝 칸까지 안 간 길이면(목적지가 아직 없으면 dest = {−1, −1}) 여기까지의 겨룸 · 이동 도착 뒤의 태클은 안 들어간다
enum { DUEL_ZONE, DUEL_BODY, DUEL_GOAL };
struct Duel {
	V2 at;
	int foe, kind, mine, his;
	bool win;
};
struct Duels {
	WhyNot why;
	int go = 0;
	std::vector<V2> path;
	std::vector<Duel> list;
};
Duels duels(const State &s, int t, int uid, V2 dest, const std::vector<V2> *path = nullptr);
struct Spot {
	V2 at{ -1, -1 };
	int t = -1, mine = 0, his = 0;
	bool win = false;
};
std::vector<Spot> spots(const State &s, int uid);   // 공 임자가 고르는 순간 칸마다 값 하나
int zone_first(const State &s, int team, V2 t);     // 칸 t 에서 먼저 겨루는 team 수비수 (없으면 −1)
typedef float (*PathValue)(const State &s, int team, const void *ctx);
bool value_path(const State &s, const Action &a, PathValue val, const void *ctx, std::vector<V2> &out);
int assist_value(const State &s, int team);
void end_turn(State &s);
int mark_target(const State &s, const Player &m);   // 마커 m 이 지금 잡는 적 uid (−1 = 없음) — 곁의 공 임자 · 없으면 잡던 적 그대로 · 그 밖엔 마커 골대에 가장 가까운 적
bool marked(const State &s, const Player &p);
int mark_lv(const State &s, const Player &p);   // 마커에게 잡혀 깎인 킥·무브 범위 (0 = 안 잡힘 · 1 · 2단계 마커부터 2 · 여러 마커면 가장 큰 것 하나)
int mark_pow(const State &s, const Player &p);  // 마커에게 잡혀 깎인 킥·무브 힘 (0 · 1 · 3단계 마커 2)
int pool_slot(int position);
bool kickoff_turn(const State &s);

void new_match(State &s, int first);
constexpr int SLOT_PROSPECT = CARD_POOL_N;
// 출전 선수 PER_TEAM 명 (uid 순서 · 시험판이면 앞 team_n 명만 판에 선다) — 키퍼 지정 없음
// 성장 사다리 일곱 칸 (모든 직업 같음 · core/career.gd GROW 와 같은 차례 · 2027-01-02 대표님): 킥 +1 → 무브 +1 → 직업 1단계 → 홀드 +1 → 2단계 → 디펜스 +1 → 3단계
//   받은 스탯은 그대로 남는다 · 셋째 칸 앞(0~2칸) = 신입생(직업 없음 · 한 팀에 여럿 됨)
constexpr int GROW_K = 5, STAT_N = 5;   // 성장 스탯 칸 = 킥·무브·디펜스·체력·홀드
constexpr int GROW_W = GROW_K + 1;      // 선수 성장 한 줄 = 스탯 5칸 + 직업 단계 (GW_LV — 0·1 = 1단계(직업 없으면 0) · 2 · 3)
constexpr int GW_LV = GROW_K;
constexpr int GROW_STEPS = 7;           // 사다리 칸 수
constexpr int LV_STEP[4] = { 0, 3, 5, 7 };   // 직업 단계 0(신입생)·1·2·3 을 얻는 칸 수
enum StatKind { ST_KICK = 0, ST_DRIBBLE = 1, ST_DEF = 2, ST_STAM = 3, ST_HOLD = 4 };
void set_lineup(State &s, int team, const int position[PER_TEAM], const int bonus[PER_TEAM][GROW_W]);
// 단계 수만큼 키운 성장 한 줄 — job = 직업 번호(신입생이면 직업 단계는 0) · out[GW_LV] = 직업 단계
void grow_steps(int job, int steps, int out[GROW_W]);
void set_trial(State &s, int team_n);   // 시험판: 팀 인원
double heuristic(const State &s, int team);   // 손평가 (망 입력 d[13] · 망 없는 탐색 가치)

} // namespace card
} // namespace cf
