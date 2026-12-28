// 자가학습 기보 공장 — 망(card_az Gumbel 탐색)이 자가대전하고 az::Rec 로 남긴다 (loopf.py 가 부르고 tools/az/train.py 가 배운다)
//   gen3 <출력> <판수> <풀탐색> <빠른탐색> <풀 비율> <시드> <망|-> [상대망 리그비율]
//     - = 망 없음 (손평가 가치 탐색 — 첫 바퀴) · 망 이름 앞 「이름:」 앞머리는 떼고 읽는다 (loopf.py 가 붙임)
//     상대 망 + 리그 비율 = 그 비율의 판은 배우는 쪽(무작위 한 팀)만 이 망, 상대는 상대 망 — 배우는 쪽 수만 남긴다
//   판: 경기 전 무작위 (card_az random_prematch — 99 % 무작위 선수단 6명(random_lineups) · 1 % 드래프트 · 대형 = 75 % 무작위 · 25 % 커리어 셋) — 배치는 기록 안 함
//     CF_PLACE_SEARCH(기본 1 — 12-13 판 중간 시작 빼고 모든 판 · 판당 시간 +6 %) 몫의 판은 배치 단계도 탐색해 기록 · 나머지 판의 CF_GAME_FORM(기본 0.5) 몫 = 게임 대형(전술 포메이션) 킥오프 · CF_TAC(기본 0.3) = 팀마다 전술 대본 확률
//     전술 팀 수는 탐색이 팀 모양(마디 값)·임무 덤(가지 보상)을 더한 개선 정책을 정책 목표로 남긴다 — 망 입력의 전술·임무 칸과 함께 망이 전술·임무를 직접 배운다 (12-13)
//   gen3 --tables <파일> = 거울·판 입력 표를 써 두고 끝 (tools/az/train.py 가 읽는다)
//   점수: 승 +1 · 무 0 · 패 −1 (엔진 규칙 — 2골 먼저 또는 TURN_CAP 차례에 골 많은 팀 · 같으면 골든골 = 실제 게임과 같음 · 단 CF_GOLD_CAP(기본 500) 차례에도 같으면 무승부 — 한 판이 끝없이 길어지지 않게 · CF_GOLD_CAP 0 = 옛 규칙(300차례 같으면 무승부))
//   학습 방법: 위아래 거울은 학습기가 한다(국면마다 정확한지 표시 — game 맨 위 비트) · 표본 무게 = 정책 놀람(풀탐색만) · 판 중간 시작 CF_BRANCH(기본 0.15) · 앞 12수 정책 표본 · 가치 목표 λ 0.7 · 보조 목표(공 얻음·잃음·골)
//   stderr 끝 줄 #gen3 …
#include "../src/card_az.h"
#include "../src/card_tactic.h"
#include "puzzle.h"
static const long long PUZ_CAP = 300000;   // 다 세기 한 번 셈 상한 (넘치면 문제로 안 씀)
static const int SCAN_GOAL = 3, SCAN_THREAT = 1;   // 깊이 = 팀 차례 (12-27 두 행동): 골 = 이번·상대·다음 우리 차례 · 위협 = 상대의 그 차례

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace cf::card;
using cf::AWAY;
using cf::GAME_OVER;
using cf::HOME;
using cf::PER_TEAM;
using cf::PLAYERS;
using cf::V2;
using cf::W;

namespace {

struct Rng {
	unsigned long long s;
	explicit Rng(unsigned long long seed) : s(seed ? seed : 0x9E3779B97F4A7C15ull) {}
	unsigned long long next() { return az::xs(s); }
	double unit() { return double(next() >> 11) * (1.0 / 9007199254740992.0); }
};

double envf(const char *k, double d) { return getenv(k) ? atof(getenv(k)) : d; }

// 한 국면 기록: 망 입력 + 개선 정책 상위 PI_K 수 (풀탐색 국면만 — 빠른 탐색 국면은 가치만)
void fill_rec(az::Rec &rec, const State &s, const std::vector<Action> &acts, const std::vector<float> &pol, bool use_pi) {
	az::NetInput in;
	az::net_input(s, s.turn_team, in);
	for (int i = 0; i < az::MAX_ACTIVE; i++)
		rec.idx[i] = i < in.n ? in.idx[i] : 0xFFFF;
	std::memcpy(rec.dense, in.dense, sizeof(rec.dense));
	std::vector<int> order(acts.size());
	for (size_t i = 0; i < order.size(); i++)
		order[i] = int(i);
	std::sort(order.begin(), order.end(), [&](int a, int b) { return pol[a] > pol[b]; });
	int kk = 0, nl = 0;
	for (int i : order) {
		if (kk >= az::PI_K || !use_pi)
			break;
		const int ai = az::action_index(s, acts[i]);
		if (ai < 0)
			continue;
		rec.pi_idx[kk] = uint16_t(ai), rec.pi_p[kk] = pol[i], kk++;
	}
	for (int i : order) {   // 합법 수 전체 (정책 손실의 나눗수)
		if (nl >= az::LEG_K || !use_pi)
			break;
		const int ai = az::action_index(s, acts[i]);
		if (ai >= 0)
			rec.legal[nl++] = uint16_t(ai);
	}
	for (int i = nl; i < az::LEG_K; i++)
		rec.legal[i] = 0xFFFF;
	for (int i = kk; i < az::PI_K; i++)
		rec.pi_idx[i] = 0xFFFF, rec.pi_p[i] = 0.0f;
}

// 게임의 AI 감독처럼 (core/career.gd goal_rest · TIRED 1): 시작 체력 1 이하인 가장 지친 선수를 골대 자리로 — assign_slots 앞에 부른다
void rest_in_goal(const State &s) {
	az::clear_fixes();
	for (int t = 0; t < 2; t++) {
		int best = -1;
		for (int u = t * PER_TEAM; u < (t + 1) * PER_TEAM; u++)
			if (s.players[u].position >= 0 && stam(s.players[u]) <= 1 && (best < 0 || stam(s.players[u]) < stam(s.players[best])))
				best = u;
		if (best >= 0)
			az::fix_slot(best, 0);
	}
}

} // namespace

// 표 파일: int32 SPARSE · NA · planes · globs · 그다음 uint16 in[SPARSE] · act[NA] · int16 plane[SPARSE] · tile[SPARSE] · glob[SPARSE] · 수 칸마다 {줄, 종류, 선 칸, 도착 칸}[NA] · 끝 int32 W · H · MAX_ACTIVE · LEG_K · MAGIC
static int write_tables(const char *path) {
	const az::Mirror &m = az::mirror();
	FILE *f = fopen(path, "wb");
	if (!f)
		return 1;
	const int32_t h[4] = { az::SPARSE, az::NA, m.planes, m.globs };
	fwrite(h, 4, 4, f);
	fwrite(m.in.data(), 2, m.in.size(), f);
	fwrite(m.act.data(), 2, m.act.size(), f);
	fwrite(m.plane.data(), 2, m.plane.size(), f);
	fwrite(m.tile.data(), 2, m.tile.size(), f);
	fwrite(m.glob.data(), 2, m.glob.size(), f);
	for (const az::ActRow &r : az::act_rows())   // 수 칸마다 점수 줄 · 종류 · 선 칸 · 도착 칸
		fwrite(&r, 2, 4, f);
	const int32_t wh[5] = { cf::W, cf::H, az::MAX_ACTIVE, az::LEG_K, az::MAGIC };   // 판 크기 · 기록 입력 칸 수 · 기록 합법 수 칸 수 · 망 형식 판 (train.py 가 기록 꼴·머리표를 이것으로 안다)
	fwrite(wh, 4, 5, f);
	fclose(f);
	return 0;
}

// 성장·2단계 갈래 고르기 (gen3 CF_GROW_PICK · CF_BR_PICK): 몫만큼 망 가치 최고 · 나머지 0번(탐험)
static double s_pick[2];
static const az::Net *s_pnet;
static unsigned long long s_pr;
static long long s_pick_n[2];
static int s_picked[2];   // 이번 판 성장 고르기를 망이 한 팀 (선수구성 잣대 · 12-28)
template <int K> static int pick_k(const std::vector<State> &cand, int team) {
	if (!s_pnet || double(az::xs(s_pr) % 10000) >= s_pick[K] * 10000.0)
		return 0;
	s_pick_n[K]++;
	if (K == 0)
		s_picked[team] = 1;
	return az::value_best(*s_pnet, cand, team);
}

int main(int argc, char **argv) {
	if (argc == 3 && strcmp(argv[1], "--tables") == 0)
		return write_tables(argv[2]);
	if (argc == 5 && strcmp(argv[1], "--eval") == 0) {   // gen3 --eval <망> <기보> <줄 수> — 줄마다 가치와 정책 칸 logits (train.py 대조)
		az::Net net;
		if (!net.load(argv[2])) {
			fprintf(stderr, "망을 못 읽음\n");
			return 1;
		}
		FILE *f = fopen(argv[3], "rb");
		if (!f)
			return 1;
		az::Rec rec;
		for (int k = 0; k < atoi(argv[4]) && fread(&rec, sizeof(rec), 1, f) == 1; k++) {
			az::NetInput in;
			in.n = 0;
			while (in.n < az::MAX_ACTIVE && rec.idx[in.n] != 0xFFFF)
				in.idx[in.n] = rec.idx[in.n], in.n++;
			std::memcpy(in.dense, rec.dense, sizeof(in.dense));
			int ai[az::PI_K];
			float lg[az::PI_K], sty[az::STYLE_N];
			for (int i = 0; i < az::PI_K; i++)
				ai[i] = rec.pi_idx[i] == 0xFFFF ? -1 : rec.pi_idx[i];
			printf("%.6f", az::net_eval(net, in, ai, az::PI_K, lg, sty));
			for (int i = 0; i < az::PI_K; i++)
				printf(" %.6f", lg[i]);
			for (float x : sty)
				printf(" %.6f", x);
			printf("\n");
		}
		fclose(f);
		return 0;
	}
	if (argc < 8) {
		fprintf(stderr, "gen3 <출력> <판수> <풀탐색> <빠른탐색> <풀비율> <시드> <망|-> [상대망 리그비율]\n");
		return 1;
	}
	const int games = atoi(argv[2]), full_sims = atoi(argv[3]), fast_sims = atoi(argv[4]);
	const double full_frac = atof(argv[5]);
	const unsigned long long seed = strtoull(argv[6], nullptr, 10);
	az::Net fnet, fonet;
	auto load = [](az::Net &n, const char *spec) {
		const char *c = strchr(spec, ':'), *path = c ? c + 1 : spec;
		return strcmp(path, "-") == 0 || n.load(path);
	};
	if (!load(fnet, argv[7])) {
		fprintf(stderr, "망을 못 읽음: %s\n", argv[7]);
		return 1;
	}
	double league_frac = 0.0;
	if (argc >= 10 && strcmp(argv[8], "-") != 0) {
		if (!load(fonet, argv[8])) {
			fprintf(stderr, "상대 망을 못 읽음: %s\n", argv[8]);
			return 1;
		}
		league_frac = atof(argv[9]);
	}
	const bool pick = envf("CF_PICK", 0.0) > 0.0;   // 탐색 뒤 손 규칙 덮어쓰기(위기·키퍼·의미) — 자가학습은 끔: 뿌리에서 모든 수를 평가하면 없이도 강하고, 기보 시간의 54 %를 먹었다 (12-15)
	const double branch_frac = envf("CF_BRANCH", 0.15);
	// 전술 자가학습: 팀마다 CF_TAC 확률로 전술 하나(게겐·티키·카테)를 받아 대본(card_tactic 막대 11개)대로 둔다 — 게임과 같은 허용 폭(TAC_EPS).
	//   망 입력 전술 칸(g_team_tac) 켬 · 리그 상대(지난 망)는 전술 없음. 대본이 링크 안 됐으면 꺼짐
	const double tac_frac = az::g_tac_score ? envf("CF_TAC", 0.3) : 0.0;
	long long tac_games[3] = {}, tac_win[3] = {}, tac_loss[3] = {};
	constexpr double LAMBDA = 0.7, MISS_V = 1.0;   // 가치 목표 λ · 「가치가 크게 틀림」 문턱
	std::vector<az::Rec> fout;
	long long snap_n[5] = {}, br_games = 0, br_kind[5] = {}, place_games = 0;
	const int gold_cap = int(envf("CF_GOLD_CAP", 500));   // 골든골 상한 차례 (12-27 A안 — 0 = 골든골 끔)
	const double place_frac = envf("CF_PLACE_SEARCH", 1.0);   // 배치를 탐색해 배우는 판 몫 (12-13 대표님 「배치도 마스터」 — 모든 판)
	const double gform_frac = envf("CF_GAME_FORM", 0.5);   // 배치 탐색이 아닌 판 가운데 게임 대형(전술 포메이션) 킥오프 몫 (12-14) — 나머지 = random_prematch
	const double tac_pick = fnet.loaded() ? envf("CF_TAC_PICK", 0.0) : 0.0;   // (망 없음 = 손평가 판이면 안 고름 — 빈 망을 읽어 죽던 것 12-27) 전술 켠 팀이 망 가치로 전술을 고르는 몫 (12-23)
	long long tac_picked = 0;
	const double goal_force = envf("CF_GOAL_FORCE", 0.5);   // 넣는 슛이 있는데 탐색이 다른 수를 고르면 이 몫은 골을 넣고 이어 둔다 (12-27 — 망이 골 뒤 판을 낮게 봐 안 넣으면 그 판을 겪지 못해 못 고친다 · 정책 표적은 탐색 결과 그대로)
	long long g_chance = 0, g_forced = 0, pg_n = 0;   // 넣는 슛이 있던 수 · 그 가운데 탐색이 안 넣은 수 · 억지로 넣은 수 · 골 뒤 판 수
	double pg_v = 0.0, pg_z = 0.0;
	long long pf_n = 0;   // 억지로 넣은 골 뒤 판만 (12-27 조율 — 전체 평균은 약점을 가린다)
	double pf_v = 0.0, pf_z = 0.0;   // 골 뒤 판(넣은 팀 차례)의 망 값 합 · 실제 결과 합 (넣은 팀 쪽)
	// 성장·전직 고르기도 배움 (12-23): grow_pick 몫의 팀은 같은 성장 단계 후보 GROW_CAND 벌 가운데 망 가치가 가장 높은 직업·스탯을 고른다 (나머지 = 처음 뽑은 것 · 탐험)
	// 2단계 갈래(CF_BR_PICK · 12-26)도 같은 꼴 — 몫만큼 망 가치 최고 · 나머지 = 탐험(갈래 = 처음 뽑은 무작위)
	s_pick[0] = envf("CF_GROW_PICK", 0.0), s_pick[1] = envf("CF_BR_PICK", 0.0);
	s_pnet = fnet.loaded() ? &fnet : nullptr, s_pr = 0x9E3779B97F4A7C15ull ^ strtoull(argv[6], nullptr, 10);
	if (s_pick[0] > 0.0)
		az::g_grow_pick = pick_k<0>;
	// 12-28 여섯째: 2단계 갈래 고르기 없앰 (단계 3 = 1·2·3단계 능력 모두 — 고를 갈래 없음 · CF_BR_PICK 은 읽기만 남음)
	const double draft_frac = envf("CF_DRAFT", 0.01);   // 배치 탐색 판 가운데 드래프트(선수 고르기 = 조합도 수로) 몫 (12-23 「전부 마스터」)
	long long gform_games = 0;
	long long gold_n = 0, gold_turns = 0, gold_max = 0, gold_cut = 0;   // 골든골 판 수·더 간 차례 합·최대·상한 비김
	long long moves = 0, nodes = 0, goals = 0, shots = 0, capped = 0, lg_games = 0, lg_win = 0, lg_loss = 0, flipped = 0;
	int home = 0, away = 0, draws = 0;
	// 한 팀만 전술 대형 (12-28 main — 게임은 유저 팀 = 전술 대형(formation_of · assign_slots) · 상대 AI = 망 배치): 배치 탐색 판(드래프트 빼고) 가운데 이 몫은 한 팀을 대형으로 놓고 다른 팀만 탐색으로 둔다
	const double mix_frac = envf("CF_MIX_FORM", 0.0);
	long long mix_games = 0, mix_fw = 0, mix_fl = 0, lu_games = 0, lu_pw = 0, lu_pl = 0;   // 대형 팀 승패 (대 망 배치) · 망이 고른 선수단 승패 (대 무작위 · 같은 단계 합)
	// 판 중간 시작 후보 — 0 가치가 크게 틀림 · 1 골 직전 · 2 공 뺏긴 직후 · 3 이번 차례 안 반드시 골(다 셈) · 4 상대 다음 차례 반드시 골 위협(다 셈) (갈래마다 저수지 표본 하나)
	//   3·4 = 수읽기 문제 국면 (12-26 대표님 「완벽하게 마스터」): 차례 시작 CF_PUZ_SCAN 몫을 다 세어 찾는다 · 평가용 문제집(puzzle.cpp gen)과 따로 — 학습 판은 문제집을 안 읽는다
	State pool[5];
	const double puz_scan = envf("CF_PUZ_SCAN", 0.0);
	// 중요한 국면에 탐색을 더 (KataGo 「playout cap randomization」을 국면 따라 — 12-26): 두는 팀이 지금 슛할 수 있거나(골 직전) 문제 국면에서 시작한 판의 처음 두 차례 = CF_CRIT_SIMS 풀탐색
	const int crit_sims = int(envf("CF_CRIT_SIMS", 0.0));
	long long puz_scans = 0, puz_hit[2] = {}, crit_moves = 0, puz_nodes = 0;
	Rng rb(seed ^ 0x5A5A5A5AA5A5A5A5ull);
	for (int g = 0; g < games; g++) {
		Rng rng(seed * 1000003ull + g);
		const bool vs_league = league_frac > 0.0 && rng.unit() < league_frac;
		const int learner = rng.next() % 2 ? AWAY : HOME;
		Rng rt(seed * 7368787ull + g * 31ull + 5);
		int tac[2] = { -1, -1 };
		for (int t = 0; t < 2; t++)
			if (rt.unit() < tac_frac && !(vs_league && t != learner))
				tac[t] = int(rt.next() % 3);
		az::g_team_tac[0] = tac[0], az::g_team_tac[1] = tac[1];
		int bsrc = -1;
		if (branch_frac > 0.0 && rb.unit() < branch_frac) {
			int cand[5], nc = 0;
			for (int k = 0; k < 5; k++)
				if (snap_n[k])
					cand[nc++] = k;
			if (nc)
				bsrc = cand[rb.next() % nc];
		}
		State s;
		new_match(s, rng.next() % 2 ? AWAY : HOME);   // 동전
		// 배치도 탐색으로 배움: CF_PLACE_SEARCH 몫의 판은
		//   선수단만 정하고(99 % 무작위 선수단 · 1 % 드래프트 = 직업도 배치 수로) 배치 단계를 경기 수처럼 탐색해 두고 기록한다 (정책 = 어느 선수를 어느 칸에)
		const bool place_search = bsrc < 0 && rng.unit() < place_frac;
		s_picked[0] = s_picked[1] = 0;
		int mix_team = -1;
		if (place_search) {
			if (!(rng.unit() < draft_frac)) {
				az::random_lineups(s, rng.next());
				if (mix_frac > 0.0 && rng.unit() < mix_frac)
					mix_team = rng.next() % 2 ? AWAY : HOME;
			}
			place_games++;
		} else if (bsrc >= 0) {   // 판 중간 시작 = 바로 아래에서 통째로 덮는다 (배치를 짜지 않음)
		} else if (rng.unit() < gform_frac) {   // 게임 대형 (12-14): 게임은 킥오프를 전술 포메이션 칸(formation_of · assign_slots — card_native formation)에서 시작한다 → 그 킥오프도 배운다
			az::random_lineups(s, rng.next());
			rest_in_goal(s);
			az::Form f[2];
			for (int t = 0; t < 2; t++) {
				int so[PER_TEAM];
				az::Slot sl[PER_TEAM];
				az::assign_slots(s, t, tac[t], so);
				az::formation_of(tac[t], sl);
				for (int i = 0; i < PER_TEAM; i++)
					f[t].t[i] = sl[so[i]].t;
			}
			az::place_forms(s, f);
			gform_games++;
		} else
			az::random_prematch(s, rng.next());
		if (bsrc >= 0) {
			s = pool[bsrc];   // 판 중간 시작
			br_games++, br_kind[bsrc]++;
		}
		s.golden = gold_cap > TURN_CAP;   // 골든골 (판 중간 시작 판도 같은 규칙)
		lg_games += vs_league;
		rest_in_goal(s);
		// 전술 고르기도 배움 (12-23 「전부 마스터」): 전술 켠 팀은 tac_pick 몫만큼 망 가치가 가장 높은 전술을 고른다
		//   (전술은 망 입력 칸 — 고른 전술로 둔 판의 결과가 그 입력의 가치로 돌아와 고르기가 나아진다 · 나머지는 무작위 = 탐험)
		for (int t = 0; t < 2; t++)
			if (tac[t] >= 0 && bsrc < 0 && rt.unit() < tac_pick) {
				const az::Net &tn = (vs_league && t != learner) ? fonet : fnet;
				float best = -9.0f;
				for (int k = 0; k < 3; k++) {
					az::g_team_tac[t] = k;
					az::NetInput in;
					az::net_input(s, t, in);
					const float v = az::net_eval(tn, in, nullptr, 0, nullptr);
					if (v > best)
						best = v, tac[t] = k;
				}
				az::g_team_tac[t] = tac[t];
				tac_picked++;
			}
		az::Form mix_f[2];
		az::clear_slots();   // 포메이션 자리 = 게임과 같음 (12-12 — 두 팀 모두 assign_slots · 자리 × 국면 임무 표 · 대본 role_term 이 씀)
		for (int t = 0; t < 2; t++) {
			int so[PER_TEAM];
			az::assign_slots(s, t, tac[t], so);
			for (int i = 0; i < PER_TEAM; i++)
				az::set_slot(t * PER_TEAM + i, so[i]);
			if (t == mix_team) {
				az::Slot sl[PER_TEAM];
				az::formation_of(tac[t], sl);
				for (int i = 0; i < PER_TEAM; i++)
					mix_f[t].t[i] = sl[so[i]].t;
			}
		}
		mix_games += mix_team >= 0;
		const size_t r0 = fout.size();
		std::vector<int> mover;
		std::vector<float> trk, qv;
		std::vector<size_t> pend;
		std::vector<State> hist;
		int guard = 0, play_ply = 0;
		struct Sev {   // 개성 사건 (card_az.h STYLE_K): 몇 번째 기록 뒤 · 차례 · 팀 · 종류
			size_t at;
			int turn, team, kind;
		};
		std::vector<Sev> sev;
		std::vector<float> pg_val;
		std::vector<int> pg_team;
		std::vector<char> pg_forced;
		int lost[2] = { -99, -99 }, won[2] = { -99, -99 }, lured[2] = {};
		const uint32_t gid = uint32_t(seed * 100003ull + g);
		const int crit_until = bsrc >= 3 ? s.turn_count + 2 : -1;   // 문제 국면 시작 판 = 처음 두 차례는 깊게
		bool went_gold = false;
		int scan_turn = -1, scan_team = -1;   // 다 센 차례 (끝나면 상대 위협도 셈)
		State scan_s;
		while (s.phase != GAME_OVER && guard++ < 4000) {
			if (mix_team >= 0 && s.phase == cf::PLACEMENT && s.turn_team == mix_team) {   // 대형 팀 배치 = 게임 유저 기본 배치 (기록 안 함)
				Action fa;
				if (az::form_action(s, mix_f, fa) && apply_action(s, fa))
					continue;
				mix_team = -1;   // 못 놓으면 그 판은 탐색으로
			}
			went_gold |= s.turn_count >= TURN_CAP;   // 300차례에 같아 골든골로 이어짐 (같지 않으면 그 차례 clock 이 이미 끝냈다)
			if (s.golden && s.turn_count >= gold_cap)
				s.golden = 0;   // 골든골 상한 — 이 차례가 끝나면 엔진 clock 이 비김으로 끝낸다   // 300차례 × (행동 하나 + 한 번 더) 넉넉히   // 경기는 엔진 규칙대로 끝난다 (2골 · TURN_CAP 차례)
			if (scan_turn >= 0 && (s.turn_count != scan_turn || s.phase != cf::PLAY)) {   // 다 센 판의 차례가 끝난 뒤 (12-27 두 행동 — 깊이는 팀 차례): 상대가 그 차례에 반드시 넣으면 막기 문제 = 다 센 판
				puz::Count c;
				c.cap = PUZ_CAP;
				if (s.phase == cf::PLAY && s.turn_team == 1 - scan_team && puz::threat(s, scan_team, SCAN_THREAT, c) && !c.over()) {
					puz_hit[1]++;
					if (rb.next() % (unsigned long long)(++snap_n[4]) == 0)
						pool[4] = scan_s;
				}
				puz_nodes += c.nodes;
				scan_turn = -1;
			}
			if (scan_turn < 0 && puz_scan > 0.0 && s.phase == cf::PLAY && rb.unit() < puz_scan) {   // 판 하나 다 세기: 다음 우리 차례까지(SCAN_GOAL 차례) 강제 골
				puz_scans++;
				scan_turn = s.turn_count, scan_team = s.turn_team, scan_s = s;
				puz::Count c;
				c.cap = PUZ_CAP;
				if (puz::forced_goal(s, s.turn_team, SCAN_GOAL, c)) {
					puz_hit[0]++;
					if (rb.next() % (unsigned long long)(++snap_n[3]) == 0)
						pool[3] = s;
				}
				puz_nodes += c.nodes;
			}
			bool crit = crit_sims > 0 && s.phase == cf::PLAY && s.turn_count < crit_until;
			if (crit_sims > 0 && s.phase == cf::PLAY && !crit) {
				std::vector<Action> la;
				enumerate_actions(s, la);
				for (const Action &x : la)
					if (x.t == A_SHOT) {
						crit = true;
						break;
					}
			}
			const bool full = crit || rng.unit() < full_frac;
			const int sims = crit ? std::max(crit_sims, full_sims) : full ? full_sims : fast_sims;
			crit_moves += crit;
			const bool mine = !vs_league || s.turn_team == learner;
			az::Params p;
			p.sims = sims, p.seed = rng.next(), p.dirichlet_eps = mine ? 0.25 : 0.0, p.top_m = 16, p.root_all = true;
			const int mt = tac[s.turn_team];
			if (mt >= 0 && s.phase == cf::PLAY)   // 전술 대본 (허용 폭 = 게임과 같은 TAC_EPS)
				p.style_team = s.turn_team, p.style.tac = mt;
			az::Result r = az::search(s, mine ? fnet : fonet, p);
			if (!r.found) {
				end_turn(s);
				continue;
			}
			Action a = r.action;
			if (s.phase != cf::PLAY || play_ply < 12) {   // 배치 수는 모두 · 경기 수는 처음 12개를 방문 비율로 뽑음 (여러 배치를 겪게)
				double u = rng.unit();
				for (size_t i = 0; i < r.acts.size(); i++)
					if ((u -= r.policy[i]) <= 0.0) {
						a = r.acts[i];
						break;
					}
			}
			if (pick && mt >= 0 && s.phase == cf::PLAY)   // 실점 위기 막기 (게임 ai_pick 과 같음)
				az::crisis_pick(s, mine ? static_cast<const void *>(&fnet) : static_cast<const void *>(&fonet), a);
			if (pick && s.phase == cf::PLAY)   // 키퍼는 의미 있는 수만 (게임 ai_pick 과 같음 · 자리 있는 판만): 의미 없는 키퍼 수면 키퍼 빼고 다시 탐색
				az::keeper_research(s, mine ? fnet : fonet, p, a);
			if (pick && s.phase == cf::PLAY)   // 의미 없이 두지 않기 (게임 ai_pick 과 같음 · 12-12)
				az::meaning_pick(s, mine ? static_cast<const void *>(&fnet) : static_cast<const void *>(&fonet), a);
			bool forced_now = false;
			if (mine && s.phase == cf::PLAY && goal_force > 0.0) {
				const int t = s.turn_team;
				int gi = -1;
				bool now = false;
				for (size_t i = 0; i < r.acts.size(); i++) {
					if (r.acts[i].t != A_SHOT)
						continue;
					State u = s;
					if (apply_action(u, r.acts[i]) && u.goals[t] > s.goals[t]) {
						gi = gi < 0 ? int(i) : gi;
						now |= r.acts[i].t == a.t && r.acts[i].uid == a.uid && r.acts[i].dest == a.dest;
					}
				}
				if (gi >= 0) {
					g_chance++;
					if (!now && rng.unit() < goal_force)
						a = r.acts[size_t(gi)], g_forced++, forced_now = true;
				}
			}
			if (mine && (s.phase == cf::PLAY || s.phase == cf::PLACEMENT)) {
				const bool exact = az::mirror_exact(s);
				az::Rec frec;
				fill_rec(frec, s, r.acts, r.policy, true);   // 뿌리에서 모든 합법 수를 평가하므로 빠른 탐색 줄도 정책 목표로 쓴다 (12-15)
				frec.q = r.root_v;
				frec.z = frec.aux = frec.sd = 0.0f, frec.style = az::STYLE_NONE, frec.game = (gid & 0x7FFFFFFFu) | (exact ? 0u : 0x80000000u);
				frec.w = r.surprise;
				fout.push_back(frec);
				flipped += !exact;
				mover.push_back(s.turn_team);
				trk.push_back(0.0f);
				qv.push_back(frec.q);
				pend.push_back(mover.size() - 1);
				hist.push_back(s);
			}
			nodes += sims;
			shots += a.t == A_SHOT;
			const int tc0 = s.turn_count;   // 그 수를 둔 차례
			const int b0 = s.phase == cf::PLAY ? s.ball_team() : -1, gh0 = s.goals[HOME], ga0 = s.goals[AWAY];
			play_ply += s.phase == cf::PLAY;
			if (!apply_action(s, a)) {   // 목록에 있는데 못 두는 수 = 엔진 실수 — 같은 국면을 끝없이 적지 않게 판을 접고 알린다
				fprintf(stderr, "#거절 판 %d 종류 %d 선수 %d 칸 %d,%d\n", g, int(a.t), a.uid, a.dest.x, a.dest.y);
				break;
			}
			const bool scored = s.goals[HOME] != gh0 || s.goals[AWAY] != ga0;
			if (scored && s.phase == cf::PLAY && fnet.loaded()) {   // 골 뒤 판의 망 값 (넣은 팀 쪽) — 끝에 실제 결과와 견줌
				const int sc = s.goals[HOME] != gh0 ? HOME : AWAY;
				pg_val.push_back(az::state_value(s, sc, &fnet)), pg_team.push_back(sc), pg_forced.push_back(forced_now);
			}
			int gain = -1;
			float mag = 0.5f;
			if (scored)
				gain = s.goals[HOME] != gh0 ? HOME : AWAY, mag = 1.0f;
			else if (s.phase == cf::PLAY && b0 >= 0 && s.ball_team() >= 0 && s.ball_team() != b0)
				gain = s.ball_team();
			if (gain >= 0) {
				for (size_t q : pend)
					trk[q] = mover[q] == gain ? mag : -mag;
				pend.clear();
			}
			if (scored) {   // 끌어들인 뒤(뺏을 때 상대 셋 이상이 우리 진영) 4차례 안 골
				if (tc0 - won[gain] <= 4 && lured[gain] >= 3)
					sev.push_back({ mover.size(), tc0, gain, 2 });
				lost[0] = lost[1] = won[0] = won[1] = -99;
			} else if (gain >= 0) {
				const int lo = cf::opponent(gain);
				auto dep = [&](V2 p) { return gain == HOME ? p.x : W - 1 - p.x; };
				if (s.ball_owner >= 0 && dep(s.players[s.ball_owner].pos) >= W / 2)
					sev.push_back({ mover.size(), tc0, gain, 0 });
				if (tc0 - lost[gain] <= 4)
					sev.push_back({ mover.size(), tc0, gain, 1 });
				won[gain] = lost[lo] = tc0, lost[gain] = won[lo] = -99, lured[gain] = 0;
				for (const Player &q : s.players)
					lured[gain] += q.placed() && q.team == lo && dep(q.pos) < W / 2;
			}
			auto keep = [&](const State &x, int kind) {
				if (x.phase != cf::PLAY)
					return;
				if (rb.next() % (unsigned long long)(++snap_n[kind]) == 0)
					pool[kind] = x;
			};
			if (scored)
				for (size_t k = hist.size() >= 2 ? hist.size() - 2 : 0; k < hist.size(); k++)
					keep(hist[k], 1);
			if (!scored && gain >= 0 && mag == 0.5f && s.phase == cf::PLAY)
				keep(s, 2);
		}
		const int win = s.phase == GAME_OVER && s.goals[0] != s.goals[1] ? s.winner : -1;   // 상한에 걸려 안 끝난 판은 비김 · 골이 같은 채 끝난 판(12-28 엔진 안전장치 — 골든골이면 엔진은 공 가진 팀 승으로 적음) = 자가학습은 비김 (main 지시)
		for (size_t k = 0; k < pg_val.size(); k++)
		{
			const double zk = win == -1 ? 0.0 : win == pg_team[k] ? 1.0 : -1.0;
			pg_n++, pg_v += pg_val[k], pg_z += zk;
			if (pg_forced[k])
				pf_n++, pf_v += pg_val[k], pf_z += zk;
		}
		if (mix_team >= 0 && !vs_league)
			mix_fw += win == mix_team, mix_fl += win == 1 - mix_team;
		if (s_picked[0] != s_picked[1] && bsrc < 0 && !vs_league) {   // 한 팀만 망이 고른 선수단 · 두 팀 단계 합이 같을 때
			int g0 = 0, g1 = 0;
			for (int i = 0; i < PER_TEAM; i++)
				g0 += az::g_last_steps[0][i], g1 += az::g_last_steps[1][i];
			if (g0 == g1) {
				const int pt = s_picked[0] ? 0 : 1;
				lu_games++, lu_pw += win == pt, lu_pl += win == 1 - pt;
			}
		}
		for (int k = 0; k < 2; k++)
			if (tac[k] >= 0 && tac[1 - k] < 0 && !vs_league)   // 전술 팀 대 전술 없는 팀 (같은 망) 성적
				tac_games[tac[k]]++, tac_win[tac[k]] += win == k, tac_loss[tac[k]] += win == 1 - k;
		capped += s.turn_count >= TURN_CAP;   // TURN_CAP 차례까지 간 판 (골든골 판 포함)
		if (went_gold)
			gold_n++, gold_turns += s.turn_count - TURN_CAP, gold_max = std::max<long long>(gold_max, s.turn_count - TURN_CAP), gold_cut += win == -1;
		(win == HOME ? home : win == AWAY ? away : draws)++;
		if (vs_league)
			lg_win += win == learner, lg_loss += win != -1 && win != learner;
		goals += s.goals[0] + s.goals[1];
		moves += (long long)mover.size();
		for (size_t i = 0; i < mover.size(); i++) {
			const int me = mover[i];
			const double z = win == -1 ? 0.0 : (win == me ? 1.0 : -1.0);
			az::Rec &r = fout[r0 + i];
			r.z = float(LAMBDA * z + (1.0 - LAMBDA) * r.q), r.aux = trk[i];
			r.style = 0;
			for (const Sev &e : sev)
				if (e.at > i && e.turn - hist[i].turn_count <= az::STYLE_TURNS)
					r.style |= 1u << (e.kind + (e.team == me ? 0 : az::STYLE_K));
			r.sd = float(std::max(-1.0, std::min(1.0, (s.goals[me] - s.goals[cf::opponent(me)]) / 2.0)));   // 점수 목표 = 최종 골 차 / 2 (2골이면 끝 — 정규는 ±1·±2)
			if (std::fabs(qv[i] - z) > MISS_V && hist[i].phase == cf::PLAY && rb.next() % (unsigned long long)(++snap_n[0]) == 0)
				pool[0] = hist[i];
		}
	}
	FILE *f = fopen(argv[1], "wb");
	if (!f)
		return 1;
	fwrite(fout.data(), sizeof(az::Rec), fout.size(), f);
	fclose(f);
	fprintf(stderr, "#gen3 games=%d home=%d away=%d draw=%d goals=%lld moves=%lld sims=%lld shots=%lld capped=%lld league=%lld lwin=%lld lloss=%lld "
			"inexact=%lld branch=%lld bmiss=%lld bgoal=%lld bsteal=%lld bpuz=%lld bthreat=%lld pscan=%lld phit=%lld pthreat=%lld crit=%lld tg0=%lld tw0=%lld tl0=%lld tg1=%lld tw1=%lld tl1=%lld tg2=%lld tw2=%lld tl2=%lld place=%lld gform=%lld tpick=%lld gpick=%lld brpick=%lld gold=%lld gturns=%lld gmax=%lld gcut=%lld gchance=%lld gforced=%lld pgn=%lld pgv=%lld pgz=%lld pfn=%lld pfv=%lld pfz=%lld mixg=%lld mixw=%lld mixl=%lld lug=%lld luw=%lld lul=%lld\n",
			games, home, away, draws, goals, moves, nodes, shots, capped, lg_games, lg_win, lg_loss, flipped, br_games, br_kind[0], br_kind[1], br_kind[2], br_kind[3], br_kind[4], puz_scans, puz_hit[0], puz_hit[1], crit_moves,
			tac_games[0], tac_win[0], tac_loss[0], tac_games[1], tac_win[1], tac_loss[1], tac_games[2], tac_win[2], tac_loss[2], place_games, gform_games, tac_picked, s_pick_n[0], s_pick_n[1], gold_n, gold_turns, gold_max, gold_cut, g_chance, g_forced, pg_n, (long long)std::llround(pg_v * 1000.0), (long long)std::llround(pg_z * 1000.0), pf_n, (long long)std::llround(pf_v * 1000.0), (long long)std::llround(pf_z * 1000.0), mix_games, mix_fw, mix_fl, lu_games, lu_pw, lu_pl);
	return 0;
}
