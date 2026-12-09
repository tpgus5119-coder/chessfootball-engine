#pragma once
// 감독·선수 모드 규칙 엔진 (docs/spec.md 맨 위 「최근 변경」 · docs/현재_게임.md). 규칙은 이 파일과 card.cpp 가 전부다.
// 게임 화면(CardNative 바인딩)과 자가학습(card_az · tools/cz)이 같은 코드를 쓴다 — 규칙이 두 벌이면 언젠가 어긋난다.
//
// 요약: 수 = 선수 고르기 → 행동(이동·드리블·패스·슛·태세) → 칸. 차례마다 포인트 2 · 차례 끝 수 없음(포인트를 다 쓴다).
// 판 10×6 · 4대4 · 박스 없음 · 키퍼 지정 없음 — 자기 골대 칸에 선 선수 = 그 순간의 골키퍼 (12-05).
// 스탯 = 킥 4(패스·슛 같은 수치 — 12-04 킥 합침) · 무브 3 · 디펜스 3 · 체력 3 + 성장(스탯 +1) + 전문 직업 효과(숫자 — spec_lv 1·2). 공(킥·드리블) 힘 = 능력치 + 1 − 거리 · 태클·존 = 디펜스 그대로.
// 경합(존·태클·슛 대 골대 체력)은 동점이면 공 쪽이 이긴다 (11-26 묶음 7 — ball_wins).
#include "engine.h"

#include <cstdint>

namespace cf {
namespace card {

constexpr int WIN_GOALS = 2;          // 먼저 2골이면 승리 (12-05 ⑨)
constexpr int TURN_CAP = 100;         // 두 팀 합 100차례(팀당 50)가 되면 끝 — 골 많은 팀 승 · 같으면 게임은 골든골·자가학습은 무승부 (12-09 사용자 「합 100」 — 옛 200 · 12-05 ⑨ · 망 입력엔 남은 차례를 안 넣는다 — 시간 끌기 방지)
enum CardType { C_KICK = 0, C_MOVE = 1, C_DEF = 2, C_SHOT = 3 };   // act_range 의 범위 종류 — C_KICK = 패스 · C_SHOT = 슛 (12-04 킥 합침 뒤 범위는 같다)
enum Role { R_ATK = 0, R_DEF = 1 };   // 공 가진 팀 = 공격
constexpr int CARD_POOL_N = 12;       // 직업 11 (12-05 ⑭ 엔진 삭제 · 12-04 킥 합침 — 마에스트로·매지션 없앰)

constexpr int BASE_KICK = 4, BASE_DEF = 3, BASE_MOVE = 3;   // 킥(패스·슛) 4 · 디펜스 3 · 무브(이동·드리블) 3 (12-05 ⑥)
constexpr int MOVE_RANGE = BASE_MOVE;
// 체력(행동마다 1 · 태세도 1 · 0 = 행동 불가) 기본 3 — 피지컬은 12-05 ⑪ 에서 없앰
constexpr int BASE_STAM = 3;   // 체력 기본 3 (11-27 묶음 9) · 피지컬 스탯 없음 (12-05 ⑪ — 몸 통과·스크린 = 디펜스)
constexpr int KICK_RANGE = BASE_KICK;   // 5칸부터 킥 = 공중볼 (LONG_PASS_MIN — 패스·슛)
// 골키퍼 = 그 순간 자기 골대 칸에 선 선수 (12-05 ⑤ — 지정 없음): 그 선수 디펜스(태세 존 힘과 같은 셈) − 이번 머묾에 깎인 양 = 골대 체력 · 비면 0 (닿는 슛 = 골) · 골대 칸 태세 없음 · 골대 칸 동료에게 패스 됨

// 수 종류 — 번호는 화면(ui/card_match.gd)·망 수 번호와 같다. 6 = 빈 번호(옛 가상 키퍼 롱킥 — 12-05 삭제) · 7 = 빈 번호(옛 차례 끝) · 8 = 빈 번호(옛 「강하게」)
// A_MOVE 의 dest 가 자기 골대 칸이면 골대로 들어감 (공 없는 이동만 · 골대 두 칸 = 한 자리 · dest = 대표 칸 goal_tile k0)
// A_STANCE = 태세 (공 없는 팀만 — 12-05 ⑫ · 제자리 · 포인트 1 · 체력 1 · 태세 중 다시 = 스탯까지 다시 채움): 존·태클(디펜스). 공 가진 팀은 태세 없음 — 스크린 = 상대 존 칸에 이동해 멈추면 그 수비수들 풀림
// 풀림은 셋뿐 (12-03 묶음 15): 경합에서 짐 · 드리블·패스·슛 · 공이 상대 팀으로 넘어감(양 팀 모두). 이긴 쪽은 차이만큼 남는다(0 도 태세 그대로)
enum Act { A_MOVE = 0, A_DRIBBLE, A_PASS, A_SHOT, A_STANCE, A_PLACE };

struct Player {
	V2 pos = UNPLACED;
	int placed_order = -1;
	int position = -1;     // 직업 (engine.h Pos) — −1 = 아직 없음·후보
	int uid = -1;
	int team = HOME;
	int stance = 0;        // 태세 남은 힘 (공 없는 팀 = 존·태클 · 공 가진 팀 공 없는 선수 = 스크린) — 공 임자의 힘은 State.hold 하나
	int aut = 0;           // 1 = 상시 태세 (월 존 — 공짜로 저절로 선 것 · 직접 누르면 0)
	int acted = 0;         // 이번 차례에 행동함 (망 입력) — 태세는 안 셈
	int tai = 0;           // 1 = 태세 중 (stance 가 0 이어도 — 이긴 차이 0) · 0 = 없음
	int st_ord = 0;        // 태세를 건 순서 (State.st_seq — 존 겹침: 상시 존 먼저 → 먼저 건 선수 → 센 존)
	int bonus[4] = { 0, 0, 0, 0 };   // 성장 — 킥·무브·디펜스·체력 (StatKind) — 12-05 ⑬ (피지컬·2차 성장 없음)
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
	int keeper = -1;                    // 슛을 막은 골대 칸 선수가 공을 쥔 팀 (−1 = 없음) — 그 선수가 공을 손에서 뗄 때까지(킥·드리블) 그 팀은 그 선수만 (12-05 ⑤)
	int gdmg[2] = { 0, 0 };             // 지금 골대 칸 선수가 이번에 골대에 선 동안 슛에 깎인 양 — 나가거나 누가 들어오거나 킥오프면 0 (goal_hp)
	int role[2] = { R_DEF, R_ATK };
	int hold = 0;                          // 공 임자의 힘 = 버티는 힘 (드리블·패스 남은 힘 · 뺏은 차이 · 경합에 깎임 · 차례가 바뀌어도 그대로)
	int st_seq = 0;                        // 태세 순서 셈 (Player.st_ord)
	int touch_team = -1, touch_mask = 0;   // 이번 공격에서 공을 만진 아군 (uid 비트) — 가담
	int poss_turn = 0;                     // 공 임자 팀이 바뀐 때의 turn_count (전술 대본만 — 규칙엔 안 쓴다)
	Player players[PLAYERS];
	unsigned char rep[PLAYERS][CARD_POOL_N] = {};   // 대표 행동 수 (기록 — 커리어 화면이 센다)
	unsigned char golden = 0;     // 1 = 실제 게임: 200차례 끝에 같으면 골든골(다음 골이 이김) · 0 = 자가학습: 무승부 (12-09 사용자 「무승부는 자가학습 때만」)
	unsigned char spare[3] = {};  // 채움 바이트 없음: rep 8×12 + 4 = 100 (4 배수 — 옛 knockout·ot 자리 · 12-05 ⑨ 최종에서 없앰)
	int tturn[2] = { 0, 0 };      // 팀마다 시작한 차례 수 (월 대표 행동 기록)
	int st_turn[PLAYERS] = {};    // 그 선수가 태세로 끝낸 마지막 차례 (월 대표 행동 기록)
	int team_n = PER_TEAM;        // 팀당 출전 선수 (시험판은 줄인다)

	int ball_team() const;
	int goalie(int team) const;   // 그 팀 골대 칸에 선 선수 uid (−1 = 빔 — 닿는 슛 = 골)
};

struct Action {
	int t = -1;
	int uid = -1;      // 배치는 드래프트 슬롯
	V2 dest{ 0, 0 };
};

// 수비 태세 존 = 곁 네 칸 (판 안·골대 아님) — 공 없는 팀의 태세 선수만 · 아니면 0
int zone_tiles(const State &s, const Player &p, V2 out[4]);

enum Use { U_PASS, U_SHOT, U_MOVE, U_DRIBBLE, U_STANCE };
int act_power(const State &s, const Player &p, int use, int dist = 0);   // 판정 힘 (보정 모두 포함 · 늘 1 이상) — dist = 킥·드리블 거리
int act_range(const State &s, const Player &p, int want);                // 범위 — want = C_KICK(패스)·C_SHOT·C_MOVE
int move_stat(const Player &p);   // 무브 수치 (거리 전)

int multi_bonus(const Player &p);   // 멀티(7) 보탬 = 체력 가득(이 행동 체력을 쓰기 전 기준)일 때 힘·범위 +1
int goal_hp(const State &s, int team);   // 슛 판정 골대 체력 = 지금 골대 칸 선수 디펜스(헌터·멀티 포함) − 이번 머묾에 깎인 양 (gdmg) · 비면 0
int stam_max(const Player &p);   // 체력 최대 = 3 + 성장
int spec_lv(const Player &p);    // 전문 직업: 0 신입생 · 1 전직 (2차 성장 없음 — 12-05 ⑬)
int family_of(int pos);          // 그 직업의 세부 스탯 (StatKind · −1 = 신입생) — 킥 = 캐논·포처·타워 · 무브 = 스프린터·트릭스터·타이탄 · 디펜스 = 헌터·월·마커 · 체력 = 멀티·부스터 (12-05 ⑭)
int stam(const Player &p);       // 남은 체력
int rest_gain(int position);     // 경기 사이 회복 = 1 (누구나) · 경기 안 회복은 REST_TURN
// 경기 안 체력 (행동·태세마다 −1 · 쉬면 +1 · 0 = 못 움직임). false = 체력은 줄지 않음
constexpr bool MATCH_STAMINA = true;
// 멀티 = 체력 가득일 때 행동 힘·범위 +1 · 부스터 = 곁(맨해튼 BOOSTER_RANGE) 아군 행동 체력 −1
constexpr int BOOSTER_RANGE = 1;
constexpr int REST_TURN = 1;     // 경기 안: 내 차례 시작에 우리 팀 모든 선수 체력 +1 (최대까지 — 12-05 ⑬)
void set_stamina(State &s, int team, const int st[PER_TEAM]);   // 경기 시작 체력 (선수단 칸 순서 = uid 순서 · 0~최대로 자름)

// 화면 연출용 기록 (nullptr이면 조용하다 — 탐색 중에는 끈다)
struct Event {
	int kind;   // 0 경합 · 1 밀림 · 2 골 · 4 길(이동·드리블·패스·슛) · 5 스크린(a 우리 선수 · b 풀린 수비 · va·vb 0 · win 1) · 6 타이탄 밀기(겨루기 없이 — a 타이탄 · b 밀린 선수 · va·vb 0) · 7 몸 통과(a 지나간 선수 · b 몸 · va 내 힘 · vb 그 몸 디펜스 · win) · 9 키퍼가 막음
	int a, b;
	V2 at;
	int va, vb, win;
	std::vector<V2> path;
};
extern std::vector<Event> *g_events;
extern const std::vector<V2> *g_path;   // 유저가 그린 길 (nullptr = 엔진이 고른다)

void enumerate_actions(const State &s, std::vector<Action> &out);
int shot_tiles(const State &s, const Player &p, V2 out[GOAL_N]);   // 슛이 이기는 길로 닿는 골대 칸 (화면 · 열거)
bool path_can_continue(const State &s, int t, int uid, const std::vector<V2> &p);   // 그리는 중인 길(화면): 이어진 칸 · 범위 안 · 가장 센 힘으로 이어 갈 수 있나
bool apply_action(State &s, const Action &a);
void outcome_paths(const State &s, const Action &a, std::vector<std::vector<V2>> &out);
typedef float (*PathValue)(const State &s, int team, const void *ctx);
bool value_path(const State &s, const Action &a, PathValue val, const void *ctx, std::vector<V2> &out);
int assist_value(const State &s, int team);
void end_turn(State &s);
bool marked(const State &s, const Player &p);
int pool_slot(int position);
bool kickoff_turn(const State &s);

void new_match(State &s, int first);
constexpr int SLOT_PROSPECT = CARD_POOL_N;
// 출전 선수 4명 (uid 순서 · 시험판이면 앞 team_n 명만 판에 선다) — 키퍼 지정 없음 (12-05)
void set_lineup(State &s, int team, const int position[PER_TEAM], const int bonus[PER_TEAM][4]);   // 4 = GROW_K
// 성장 사다리 3단계 (12-05 ⑬ — 모든 직업 같음 · core/career.gd 와 같다): ① 킥·무브·디펜스·체력 중 하나 +1 ② 그 계열 직업으로 전직
// (킥 = 캐논·포처·타워 · 무브 = 스프린터·트릭스터·타이탄 · 디펜스 = 헌터·월·마커 · 체력 = 멀티·부스터 — 12-05 ⑭) ③ 내 계열이 아닌 나머지 셋 중 하나 +1. 유망주 = ①③
constexpr int GROW_K = 4, STAT_N = 4;   // 12-05 ⑬ 성장 칸 = 킥·무브·디펜스·체력 (피지컬·2차 성장 없음)
enum StatKind { ST_KICK = 0, ST_DRIBBLE = 1, ST_DEF = 2, ST_STAM = 3 };
void grow_steps(int pos, int detail, int steps, const int extra[3], int out[GROW_K]);   // 단계 수(직업 0~3 · 유망주 0~2)만큼 키운 bonus — detail = ① 스탯(직업이면 그 계열) · extra = ③ 후보 (첫 번째로 내 계열이 아닌 것)
void set_trial(State &s, int team_n);   // 시험판: 팀 인원
double heuristic(const State &s, int team);   // 손평가 (망 입력 d[13] · 망 없는 탐색 가치)

} // namespace card
} // namespace cf
