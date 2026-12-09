#pragma once
// 판 공용 상수·좌표 도우미 — 규칙 엔진(card*.cpp)이 쓴다. 규칙은 card.cpp 에 있다.
#include <algorithm>
#include <cstdlib>
#include <vector>

namespace cf {

constexpr int W = 10, H = 6, NT = W * H;          // board.gd — 진영 x 0~4 / 5~9 (12-05 작은 판)
constexpr int GOAL_Y0 = H / 2 - 1, GOAL_N = 2;    // 골대 = 끝줄 가운데 두 칸 (y 2·3) — 자기 골대 칸에 선 선수 = 그 순간의 골키퍼 (두 칸 = 한 자리 한 명)
constexpr int PER_TEAM = 4, PLAYERS = 2 * PER_TEAM;   // 4대4 (12-05 — 키퍼 지정 없음) — uid 홈 0~3 · 원정 4~7 · game_state.gd PLAYERS_PER_TEAM
constexpr int POOL_N = 12;                  // 드래프트 풀 직업 수 (card_az.h 슬롯) — 12-05 ⑭ 엔진 삭제 → 11 (12-04 킥 합침 — 마에스트로·매지션 뺌)
constexpr int POINTS_PER_TURN = 2;   // 차례마다 포인트
constexpr int LONG_PASS_MIN = 5;                   // 이 거리부터 공중볼 — 패스·슛 모두 (12-05 ⑦ · ball_actions.gd)

struct V2 {
	int x = 0, y = 0;
};
inline bool operator==(V2 a, V2 b) { return a.x == b.x && a.y == b.y; }
inline bool operator!=(V2 a, V2 b) { return !(a == b); }
inline V2 operator+(V2 a, V2 b) { return { a.x + b.x, a.y + b.y }; }
inline V2 operator-(V2 a, V2 b) { return { a.x - b.x, a.y - b.y }; }

constexpr V2 UNPLACED{ -1, -1 };
constexpr V2 UNSET{ -99, -99 };
constexpr V2 DIRS[4] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } }; // board.gd 순서 고정

enum Team { HOME = 0, AWAY = 1 };
enum Phase { PLACEMENT = 0, PLAY = 1, GAME_OVER = 2 };
// 직업 번호는 player_state.gd Pos 와 같다. 7 = 멀티(옛 멀티 — 12-05 ⑭ 이름만 바꿈) · 빈 번호 13 은 옛 링커 자리 · 14 = 부스터 · 2 = 타워 · 빈 번호 15 = 옛 엔진(12-05 ⑭ 삭제) — 번호를 당기지 않는다
// 빈 번호 11·12 = 옛 매지션·마에스트로 (12-04 킥 합침 — 옛 저장은 core/career.gd 가 포처·캐논으로 옮긴다)
enum Pos { PROSPECT = 0, CANNON = 1, TOWER = 2, TRICKSTER = 3, TITAN = 4, MARKER = 5,
	HUNTER = 6, MULTI = 7, WALL = 8, STRIKER = 9, SPRINTER = 10, BOOSTER = 14, ENGINE = 15 };   // 15 = 엔진 (12-07 다시 — 늘 체력 ENGINE_COST·포인트 없이)
constexpr int ENGINE_COST = 2;   // 엔진 행동 하나 = 체력 2 · 포인트 0 · 체력 2 미만이면 못 함 (12-09 사용자 「엔진 2소모로 — 3은 너무 쓰레기」 · 12-08 의 3 되돌림)

inline bool in_bounds(V2 t) { return t.x >= 0 && t.x < W && t.y >= 0 && t.y < H; }
inline int idx(V2 t) { return t.y * W + t.x; } // in_bounds 전제
inline int opponent(int team) { return team == HOME ? AWAY : HOME; }
inline V2 goal_tile(int team, int k) { return V2{ team == HOME ? 0 : W - 1, GOAL_Y0 + k }; }   // 골대 칸 k = 0·1
inline V2 goal_of(int team) { return goal_tile(team, 0); }   // 대표 칸 (수 번호·표시용 — 판정은 두 칸 모두)
inline V2 opponent_goal(int team) { return goal_of(opponent(team)); }
inline bool is_goal_of(int team, V2 t) { return t.x == (team == HOME ? 0 : W - 1) && t.y >= GOAL_Y0 && t.y < GOAL_Y0 + GOAL_N; }
inline bool is_goal(V2 t) { return is_goal_of(HOME, t) || is_goal_of(AWAY, t); }
inline int forward_dir(int team) { return team == HOME ? 1 : -1; }
// 박스 없음 (12-05 ②)
// 자기 진영 = 판 절반: HOME x 0~4 / AWAY x 5~9
inline bool is_own_half(int team, V2 t) {
	if (!in_bounds(t))
		return false;
	return team == HOME ? t.x < W / 2 : t.x >= W - W / 2;
}
inline int manhattan(V2 a, V2 b) { return std::abs(a.x - b.x) + std::abs(a.y - b.y); }
inline int goal_dist(int team, V2 t) { return std::min(manhattan(t, goal_tile(team, 0)), manhattan(t, goal_tile(team, 1))); }   // 그 팀 골대까지 (가까운 칸)

} // namespace cf
