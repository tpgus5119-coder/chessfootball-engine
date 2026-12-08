// 감독 모드 자가학습 기보 공장 — 망(card_az Gumbel 탐색)이 자가대전하고 az::Rec 로 남긴다 (tools/az/train.py CF_MODE=card · loopf.py 가 부른다)
//   gen3 <출력> <판수> <풀탐색> <빠른탐색> <풀 비율> <시드> <flat:망|flat:-> [flat:상대망 리그비율]
//     flat:- = 망 없음 (손평가 가치 탐색 — 첫 바퀴)
//     상대 망 + 리그 비율 = 그 비율의 판은 배우는 쪽(무작위 한 팀)만 이 망, 상대는 상대 망 — 배우는 쪽 수만 남긴다
//   판: 경기 전 무작위 (card_az random_prematch — 75 % 선수단 6명 중 선발 5·키퍼 아무나 · 25 % 드래프트 · 대형 = 팀마다 40 % 망이 찾은 배치(search_form — 12-07) · 나머지 75 % 무작위 · 25 % 커리어 셋) — 배치는 기록 안 함
//   gen3 --tables <파일> = 거울·판 입력 표를 써 두고 끝 (tools/az/train.py 가 읽는다)
//   점수: 승 +1 · 무 0 · 패 −1 (엔진 규칙 — 2골 먼저 또는 TURN_CAP 차례에 골 많은 팀 · 같으면 무승부)
//   학습 방법: 위아래 거울은 학습기가 한다(국면마다 정확한지 표시 — game 맨 위 비트) · 표본 무게 = 정책 놀람(풀탐색만) · 판 중간 시작 CF_BRANCH(기본 0.15) · 앞 12수 정책 표본 · 가치 목표 λ 0.7 · 보조 목표(공 얻음·잃음·골)
//   stderr 끝 줄 #gen3 …
#include "../src/card_az.h"
#include "../src/card_tactic.h"
#include "scen.h"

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
	unsigned long long next() {
		s ^= s >> 12;
		s ^= s << 25;
		s ^= s >> 27;
		return s * 0x2545F4914F6CDD1Dull;
	}
	double unit() { return double(next() >> 11) * (1.0 / 9007199254740992.0); }
};

double envf(const char *k, double d) { return getenv(k) ? atof(getenv(k)) : d; }

// 한 국면 기록: 망 입력 + 개선 정책 상위 PI_K 수 (풀탐색 국면만 — 빠른 탐색 국면은 가치만)
void fill_flat(az::Rec &rec, const State &s, const std::vector<Action> &acts, const std::vector<float> &pol, bool use_pi) {
	az::NetInput in;
	az::net_input(s, s.turn_team, in);
	for (int i = 0; i < az::MAX_ACTIVE; i++)
		rec.idx[i] = i < in.n ? in.idx[i] : 0xFFFF;
	std::memcpy(rec.dense, in.dense, sizeof(rec.dense));
	std::vector<int> order(acts.size());
	for (size_t i = 0; i < order.size(); i++)
		order[i] = int(i);
	std::sort(order.begin(), order.end(), [&](int a, int b) { return pol[a] > pol[b]; });
	float mass = 0.0f;
	int kk = 0;
	for (int i : order) {
		if (kk >= az::PI_K || !use_pi)
			break;
		const int ai = az::action_index(s, acts[i]);
		if (ai < 0)
			continue;
		rec.pi_idx[kk] = uint16_t(ai), rec.pi_p[kk] = pol[i], mass += pol[i], kk++;
	}
	for (int i = 0; i < kk; i++)
		rec.pi_p[i] /= std::max(mass, 1e-6f);
	for (int i = kk; i < az::PI_K; i++)
		rec.pi_idx[i] = 0xFFFF, rec.pi_p[i] = 0.0f;
}

struct Snap {
	State s;
	int kind;   // 0 가치가 크게 틀림 · 1 골 직전 · 2 공 뺏긴 직후
};

} // namespace

// 표 파일: int32 SPARSE · NA · planes · globs · 그다음 uint16 in[SPARSE] · act[NA] · int16 plane[SPARSE] · tile[SPARSE] · glob[SPARSE]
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
	const int32_t wh[4] = { cf::W, cf::H, az::MAX_ACTIVE, 1 };   // 판 크기 · 기록 입력 칸 수 · 점수 목표 있음 (판 15 — train.py 가 기록 꼴을 이것으로 안다 · 없으면 옛 12×8 · 160 · 점수 없음)
	fwrite(wh, 4, 4, f);
	fclose(f);
	return 0;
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
			float lg[az::PI_K];
			for (int i = 0; i < az::PI_K; i++)
				ai[i] = rec.pi_idx[i] == 0xFFFF ? -1 : rec.pi_idx[i];
			printf("%.6f", az::net_eval(net, in, ai, az::PI_K, lg));
			for (int i = 0; i < az::PI_K; i++)
				printf(" %.6f", lg[i]);
			printf("\n");
		}
		fclose(f);
		return 0;
	}
	if (argc < 8 || strncmp(argv[7], "flat:", 5) != 0) {
		fprintf(stderr, "gen3 <출력> <판수> <풀탐색> <빠른탐색> <풀비율> <시드> <flat:망|flat:-> [flat:상대망 리그비율]\n");
		return 1;
	}
	const int games = atoi(argv[2]), full_sims = atoi(argv[3]), fast_sims = atoi(argv[4]);
	const double full_frac = atof(argv[5]);
	const unsigned long long seed = strtoull(argv[6], nullptr, 10);
	az::Net fnet, fonet;
	auto load = [](az::Net &n, const char *spec) { return strcmp(spec + 5, "-") == 0 || n.load(spec + 5); };
	if (!load(fnet, argv[7])) {
		fprintf(stderr, "망을 못 읽음: %s\n", argv[7]);
		return 1;
	}
	double league_frac = 0.0;
	if (argc >= 10 && strcmp(argv[8], "-") != 0) {
		if (strncmp(argv[8], "flat:", 5) != 0 || !load(fonet, argv[8])) {
			fprintf(stderr, "상대 망을 못 읽음: %s\n", argv[8]);
			return 1;
		}
		league_frac = atof(argv[9]);
	}
	const double branch_frac = envf("CF_BRANCH", 0.15);   // CF_KO 는 옛것 (토너먼트·연장 없음 — 12-05 ⑨ 최종)
	// 전술 자가학습 (12-07 사용자 「각 전술로 자가학습 — 지금 망을 바탕으로」): 팀마다 CF_TAC 확률로 전술 하나(게겐·티키·카테)를 받아 대본(card_tactic — 직업 역할표 끔)대로 둔다.
	//   망 입력 전술 칸(g_team_tac) 켬 · 허용 폭 CF_TAC_EPS · 정책 목표 = 개선 정책과 실제 둔 수를 CF_TAC_PI 로 섞음 · 리그 상대(옛 단)는 전술 없음. 대본이 링크 안 됐으면 꺼짐
	const double tac_frac = az::g_tac_score ? envf("CF_TAC", 0.3) : 0.0, tac_eps = envf("CF_TAC_EPS", 0.15), tac_pi = envf("CF_TAC_PI", 0.5);
	// 전술 상황판 (12-07 사용자 「며칠 기다리지 말고 임의로 그 상황이 되게 세팅」): 전술 팀이 있는 판의 CF_SCEN 은 그 전술이 드러나는 자리(scen.h)에서 시작
	const double scen_frac = envf("CF_SCEN", 0.5);
	// 공 가진 차례의 허용 폭은 따로 좁게 (12-07 온 경기 실측 240판: 공격도 0.15 면 뺏김 1.10 → 1.95 · 승률 게겐 38 % — 공격 0.06 이면 47 %)
	const double tac_eps_atk = envf("CF_TAC_EPS_ATK", 0.06);
	az::set_job_roles(false);
	long long tac_games[3] = {}, tac_win[3] = {}, tac_loss[3] = {};
	constexpr double LAMBDA = 0.7, MISS_V = 1.0;   // 가치 목표 λ · 「가치가 크게 틀림」 문턱
	std::vector<az::Rec> fout;
	long long snap_n[3] = {}, br_games = 0, br_kind[3] = {}, place_games = 0;
	const double place_frac = envf("CF_PLACE_SEARCH", 0.0);   // 배치를 탐색해 배우는 판 몫 (12-08)
	// 전술 목표 보상 무게 CF_TAC_GOAL (12-08) — 판 끝 가치 목표에 전술 목표 점수를 더한다 (대본·막대는 기본틀로 그대로)
	const double style_w = envf("CF_TAC_GOAL", 0.0);
	FILE *style_dump = getenv("CF_STYLE_DUMP") ? fopen(getenv("CF_STYLE_DUMP"), "a") : nullptr;
	double sty_sum[3] = {}, sty_n[3] = {};
	// 정규화 [평균, 폭] — 전술 없는 판 실측 (CF_STYLE_DUMP · 12-08): 상대 진영 뺏음 · 빨리 되찾음 비율 · 점유 · 패스 이어짐 · 실점 · 평균 깊이 · 뺏고 바로 슛
	static const double SN[11][2] = { { 0.41, 0.83 }, { 0.21, 0.38 }, { 0.47, 0.26 }, { 1.15, 1.72 }, { 1.31, 0.77 }, { 3.11, 0.70 }, { 0.09, 0.30 }, { 2.09, 0.86 }, { 3.53, 0.74 }, { 0.053, 0.234 }, { 0.016, 0.126 } };   // + 7 패스 거리 · 8 선수끼리 거리 (666 팀·판) · 9 높이 뺏고 슛 · 10 낮게 뺏고 슛 (436 팀·판)   // 688 팀·판 (망 12-08 13시)
	long long moves = 0, nodes = 0, goals = 0, shots = 0, capped = 0, lg_games = 0, lg_win = 0, lg_loss = 0, flipped = 0;
	int home = 0, away = 0, draws = 0;
	Snap pool[3][1];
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
			int cand[3], nc = 0;
			for (int k = 0; k < 3; k++)
				if (snap_n[k])
					cand[nc++] = k;
			if (nc)
				bsrc = cand[rb.next() % nc];
		}
		State s;
		new_match(s, rng.next() % 2 ? AWAY : HOME);   // 동전
		// 배치도 탐색으로 배움 (12-08 사용자 「어떤 선수를 어디에 누구와 — AI 가 스스로 마스터」): CF_PLACE_SEARCH 몫의 판은
		//   선수단만 정하고(75 % 무작위 선수단 · 25 % 드래프트 = 직업도 배치 수로) 배치 단계를 경기 수처럼 탐색해 두고 기록한다 (정책 = 어느 선수를 어느 칸에)
		const bool place_search = bsrc < 0 && rng.unit() < place_frac;
		if (place_search) {
			if (rng.next() % 4 != 0)
				for (int t = 0; t < 2; t++)
					az::random_lineup(s, t, rng.next());
			place_games++;
		} else
			az::random_prematch(s, rng.next(), &fnet);   // 팀마다 40 % 는 지금 망이 찾은 배치 (12-07)
		if (bsrc >= 0) {
			s = pool[bsrc][0].s;   // 판 중간 시작
			br_games++, br_kind[bsrc]++;
		}
		bool scen_game = false;   // 상황판에서 시작한 판 — 전술 팀 승패 셈에서 뺀다 (유리·불리하게 시작)
		if (bsrc < 0 && !place_search && (tac[0] >= 0 || tac[1] >= 0) && rt.unit() < scen_frac) {
			scen_game = true;
			const int st = tac[0] >= 0 && tac[1] >= 0 ? int(rt.next() % 2) : tac[0] >= 0 ? 0 : 1;
			unsigned long long sr = rt.next() | 1;
			scen::setup(s, st, scen::tactic_kind(tac[st], sr), sr);
		}
		lg_games += vs_league;
		const size_t r0 = fout.size();
		std::vector<int> mover;
		std::vector<float> trk, qv;
		std::vector<size_t> pend;
		std::vector<State> hist;
		int guard = 0, ply = 0, play_ply = 0;
		// 전술 목표 통계 (12-08 사용자 「전술마다 해야 할 일만 정해 주면 AI 가 스스로」 — AlphaStar 식 조건 보상): 팀마다
		//   [0 우리 차례 시작 수 · 1 공 가진 차례 · 2 상대 진영에서 뺏음 · 3 잃음 · 4 잃고 4차례 안에 되찾음 · 5 패스 이어짐 · 6 진영 깊이 합(×4명) · 7 뺏고 4차례 안 슛 · 8 뺏음]
		double stt[2][15] = {};   // + 13 공 없을 때 깊이 합 · 14 공 없는 차례 수   // + 9 이어진 패스 거리 합 · 10 우리 선수끼리 평균 거리 합 (차례 시작마다)
		int lost_at[2] = { -100, -100 }, won_at[2] = { -100, -100 }, won_hi_at[2] = { -100, -100 }, last_tc2 = -1;   // + 11 뺏고 4차례 안 긴 패스(5칸+) · 12 상대 진영에서 뺏고 4차례 안 슛
		const uint32_t gid = uint32_t(seed * 100003ull + g);
		while (s.phase != GAME_OVER && guard++ < 8000) {   // 경기는 엔진 규칙대로 끝난다 (2골 · TURN_CAP 차례)
			const bool full = rng.unit() < full_frac;
			const int sims = full ? full_sims : fast_sims;
			const bool mine = !vs_league || s.turn_team == learner;
			az::Params p;
			p.sims = sims, p.seed = rng.next(), p.dirichlet_eps = mine ? 0.25 : 0.0, p.top_m = 16;
			const int mt = tac[s.turn_team];
			if (mt >= 0 && s.phase == cf::PLAY)   // 전술 막대·대본 = 기본틀 (사용자 12-08 「그래도 막대라는 기본틀이 있는 게 맞다」) — 목표 보상과 함께
				p.style_team = s.turn_team, p.style.tac = mt, p.style.eps = float(s.ball_team() == s.turn_team ? tac_eps_atk : tac_eps);
			az::Result r = az::search(s, mine ? fnet : fonet, p);
			if (!r.found) {
				end_turn(s);
				continue;
			}
			Action a = r.action;
			if (mt >= 0 && s.phase == cf::PLAY && tac_pi > 0.0)   // 전술 팀의 정책 목표 = 개선 정책 × (1 − tac_pi) + 대본이 고른 수 × tac_pi
				for (size_t i = 0; i < r.acts.size(); i++)
					r.policy[i] = float(r.policy[i] * (1.0 - tac_pi) + (r.acts[i].t == a.t && r.acts[i].uid == a.uid && r.acts[i].dest == a.dest ? tac_pi : 0.0));
			if (s.phase != cf::PLAY || play_ply < 12) {   // 배치 수는 모두 · 경기 수는 처음 12개를 방문 비율로 뽑음 (여러 배치를 겪게)
				double u = rng.unit();
				for (size_t i = 0; i < r.acts.size(); i++)
					if ((u -= r.policy[i]) <= 0.0) {
						a = r.acts[i];
						break;
					}
			}
			if (mine && (s.phase == cf::PLAY || s.phase == cf::PLACEMENT)) {
				const bool exact = az::mirror_exact(s);
				az::Rec frec;
				fill_flat(frec, s, r.acts, r.policy, full);
				frec.q = r.root_v;
				frec.z = frec.aux = frec.sd = 0.0f, frec.game = (gid & 0x7FFFFFFFu) | (exact ? 0u : 0x80000000u);
				frec.w = full ? r.surprise : -1.0f;   // −1 = 빠른 탐색 (정책 목표 없음 — 학습기가 무게 1)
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
			const int b0 = s.phase == cf::PLAY ? s.ball_team() : -1, gh0 = s.goals[HOME], ga0 = s.goals[AWAY];
			play_ply += s.phase == cf::PLAY;
			if (s.phase == cf::PLAY && s.turn_count != last_tc2) {   // 차례 시작
				last_tc2 = s.turn_count;
				const int tm = s.turn_team;
				stt[tm][0]++, stt[tm][1] += s.ball_team() == tm;
				for (int i = 0; i < PER_TEAM; i++) {
					const Player &q = s.players[tm * PER_TEAM + i];
					if (q.placed())
						stt[tm][6] += tm == HOME ? q.pos.x : W - 1 - q.pos.x;
					if (q.placed() && s.ball_team() != tm)
						stt[tm][13] += tm == HOME ? q.pos.x : W - 1 - q.pos.x;
				}
				stt[tm][14] += s.ball_team() != tm;
				double ds = 0.0;
				int dn = 0;
				for (int i = 0; i < PER_TEAM; i++)
					for (int j = i + 1; j < PER_TEAM; j++) {
						const Player &u = s.players[tm * PER_TEAM + i], &v = s.players[tm * PER_TEAM + j];
						if (u.placed() && v.placed())
							ds += std::abs(u.pos.x - v.pos.x) + std::abs(u.pos.y - v.pos.y), dn++;
					}
				stt[tm][10] += dn ? ds / dn : 0.0;
			}
			const int puid = a.uid, pteam = a.uid >= 0 && a.uid < PLAYERS ? s.players[a.uid].team : -1;
			const V2 pfrom = pteam >= 0 ? s.players[a.uid].pos : V2{ 0, 0 };
			apply_action(s, a);
			ply++;
			const bool scored = s.goals[HOME] != gh0 || s.goals[AWAY] != ga0;
			int gain = -1;
			float mag = 0.5f;
			if (scored)
				gain = s.goals[HOME] != gh0 ? HOME : AWAY, mag = 1.0f;
			else if (s.phase == cf::PLAY && b0 >= 0 && s.ball_team() >= 0 && s.ball_team() != b0)
				gain = s.ball_team();
			if (s.phase == cf::PLAY) {
				if (!scored && gain >= 0) {   // 뺏음 (골 아님)
					const int lo = 1 - gain;
					const V2 bp = s.players[s.ball_owner].pos;
					const bool hi_win = (gain == HOME ? bp.x : W - 1 - bp.x) >= W / 2;
					stt[gain][8]++, stt[gain][2] += hi_win;
					if (hi_win)
						won_hi_at[gain] = s.turn_count;
					stt[gain][4] += s.turn_count - lost_at[gain] <= 4;
					stt[lo][3]++, lost_at[lo] = s.turn_count, won_at[gain] = s.turn_count;
				}
				if (a.t == A_PASS && pteam >= 0 && s.ball_owner >= 0 && s.ball_owner != puid && s.players[s.ball_owner].team == pteam)
					stt[pteam][5]++, stt[pteam][9] += std::abs(a.dest.x - pfrom.x) + std::abs(a.dest.y - pfrom.y);
				if (a.t == A_PASS && pteam >= 0 && std::abs(a.dest.x - pfrom.x) + std::abs(a.dest.y - pfrom.y) >= 5 && s.turn_count - won_at[pteam] <= 4)
					stt[pteam][11]++;
				if (a.t == A_SHOT && pteam >= 0 && s.turn_count - won_at[pteam] <= 4)
					stt[pteam][7]++;
				if (a.t == A_SHOT && pteam >= 0 && s.turn_count - won_hi_at[pteam] <= 4)
					stt[pteam][12]++;
			}
			if (gain >= 0) {
				for (size_t q : pend)
					trk[q] = mover[q] == gain ? mag : -mag;
				pend.clear();
			}
			auto keep = [&](const State &x, int kind) {
				if (x.phase != cf::PLAY)
					return;
				if (rb.next() % (unsigned long long)(++snap_n[kind]) == 0)
					pool[kind][0] = Snap{ x, kind };
			};
			if (scored)
				for (size_t k = hist.size() >= 2 ? hist.size() - 2 : 0; k < hist.size(); k++)
					keep(hist[k], 1);
			if (!scored && gain >= 0 && mag == 0.5f && s.phase == cf::PLAY)
				keep(s, 2);
		}
		const int win = s.phase == GAME_OVER ? s.winner : -1;   // 상한에 걸려 안 끝난 판은 비김
		for (int k = 0; k < 2; k++)
			if (tac[k] >= 0 && tac[1 - k] < 0 && !vs_league && !scen_game)   // 전술 팀 대 전술 없는 팀 (같은 망) 성적
				tac_games[tac[k]]++, tac_win[tac[k]] += win == k, tac_loss[tac[k]] += win == 1 - k;
		capped += s.turn_count >= TURN_CAP;   // 차례 상한으로 끝난 판
		(win == HOME ? home : win == AWAY ? away : draws)++;
		if (vs_league)
			lg_win += win == learner, lg_loss += win != -1 && win != learner;
		goals += s.goals[0] + s.goals[1];
		moves += (long long)mover.size();
		double sty[2] = { 0.0, 0.0 };   // 전술 목표 점수 −1~1 (전술 없는 팀 = 0)
		for (int k = 0; k < 2; k++) {
			if (tac[k] < 0 || style_w <= 0.0 || bsrc >= 0)
				continue;
			const double n = std::max(1.0, stt[k][0]), cn = s.goals[1 - k];
			auto sq = [](double x, double mu, double sd) { return std::tanh((x - mu) / sd); };
			const double poss = stt[k][1] / n, hi = stt[k][2], fast = stt[k][4] / std::max(1.0, stt[k][3]), pas = stt[k][5], dep = stt[k][6] / (n * PER_TEAM), ctr = stt[k][7];
			// 세 전술이 겹치지 않게 (사용자 12-08 「바로 뺏기가 게겐과 같잖아 — 분명하게 달라야」): 어디서 막나 · 어떻게 뺏나 · 어떻게 치나가 서로 다름
			if (tac[k] == 0)   // 게겐 (클롭): 높은 라인 · 상대 진영에서 뺏음 · 높이 뺏고 바로 슛
				sty[k] = (sq(hi, SN[0][0], SN[0][1]) + sq(stt[k][12], SN[9][0], SN[9][1]) + sq(dep, SN[5][0], SN[5][1])) / 3.0;
			else if (tac[k] == 1) {   // 티키 (사용자 12-08 「공 오래 · 짧은 패스로 안전하게 옆뒤로 · 서로 가까이」 + 수비 = 잃으면 바로 되찾기 — 과르디올라 바르사 6초 규칙): 점유 · 패스 이어짐 · 짧은 패스 · 가까이 · 빨리 되찾음
				const double plen = stt[k][5] > 0 ? stt[k][9] / stt[k][5] : SN[7][0], spread = stt[k][10] / n;
				sty[k] = (sq(poss, SN[2][0], SN[2][1]) + sq(pas, SN[3][0], SN[3][1]) + sq(-plen, -SN[7][0], SN[7][1]) + sq(-spread, -SN[8][0], SN[8][1])) / 4.0;   // 수비는 공을 오래 가져 막음 (크루이프 「공이 우리에게 있으면 상대는 못 넣는다」) — 되찾기는 게겐 몫
			}
			else   // 카테 (에레라 인테르): 실점 적게 · 내려섬 · 우리 진영에서 뺏고 바로 슛(역습)
				sty[k] = (sq(-cn, -SN[4][0], SN[4][1]) + sq(-dep, -SN[5][0], SN[5][1]) + sq(stt[k][7] - stt[k][12], SN[10][0], SN[10][1])) / 3.0;
			sty_sum[tac[k]] += sty[k], sty_n[tac[k]]++;
		}
		if (style_dump && bsrc < 0)
			for (int k = 0; k < 2; k++)
				fprintf(style_dump, "%d %d %d %.4f %.0f %.4f %.0f %.4f %.0f %d %d %.3f %.3f %.0f %.0f %.0f %.3f\n", tac[k], tac[1 - k], scen_game ? 1 : 0, stt[k][1] / std::max(1.0, stt[k][0]), stt[k][2],
						stt[k][4] / std::max(1.0, stt[k][3]), stt[k][5], stt[k][6] / (std::max(1.0, stt[k][0]) * PER_TEAM), stt[k][7], s.goals[1 - k], win == k ? 1 : win == -1 ? 0 : -1,
						stt[k][5] > 0 ? stt[k][9] / stt[k][5] : -1.0, stt[k][10] / std::max(1.0, stt[k][0]), stt[k][8], stt[k][11], stt[k][12], stt[k][13] / (std::max(1.0, stt[k][14]) * PER_TEAM));
		for (size_t i = 0; i < mover.size(); i++) {
			const int me = mover[i];
			double z = win == -1 ? 0.0 : (win == me ? 1.0 : -1.0);
			z = std::max(-1.0, std::min(1.0, z + style_w * (sty[me] - sty[cf::opponent(me)])));   // 영합: 상대 몫은 우리 목표의 반대
			az::Rec &r = fout[r0 + i];
			r.z = float(LAMBDA * z + (1.0 - LAMBDA) * r.q), r.aux = trk[i];
			r.sd = float(std::max(-1.0, std::min(1.0, (s.goals[me] - s.goals[cf::opponent(me)]) / 2.0)));   // 점수 목표 = 최종 골 차 / 2 (2골이면 끝 — 정규는 ±1·±2)
			if (std::fabs(qv[i] - z) > MISS_V && hist[i].phase == cf::PLAY && rb.next() % (unsigned long long)(++snap_n[0]) == 0)
				pool[0][0] = Snap{ hist[i], 0 };
		}
	}
	FILE *f = fopen(argv[1], "wb");
	if (!f)
		return 1;
	fwrite(fout.data(), sizeof(az::Rec), fout.size(), f);
	fclose(f);
	fprintf(stderr, "#gen3 games=%d home=%d away=%d draw=%d goals=%lld moves=%lld sims=%lld shots=%lld capped=%lld league=%lld lwin=%lld lloss=%lld "
			"inexact=%lld branch=%lld bmiss=%lld bgoal=%lld bsteal=%lld tg0=%lld tw0=%lld tl0=%lld tg1=%lld tw1=%lld tl1=%lld tg2=%lld tw2=%lld tl2=%lld place=%lld sty0=%.3f sty1=%.3f sty2=%.3f\n",
			games, home, away, draws, goals, moves, nodes, shots, capped, lg_games, lg_win, lg_loss, flipped, br_games, br_kind[0], br_kind[1], br_kind[2],
			tac_games[0], tac_win[0], tac_loss[0], tac_games[1], tac_win[1], tac_loss[1], tac_games[2], tac_win[2], tac_loss[2], place_games, sty_sum[0] / std::max(1.0, sty_n[0]), sty_sum[1] / std::max(1.0, sty_n[1]), sty_sum[2] / std::max(1.0, sty_n[2]));
	if (style_dump)
		fclose(style_dump);
	return 0;
}
