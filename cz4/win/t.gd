extends SceneTree
# 윈도우 dll 확인: 엔진(CardNative)으로 두 판 끝까지 — L = 합법 수 목록에서 정해진 번호로 (시간 제한 없음), A = AI 탐색 8
# 두 해시를 맥과 견준다 (L 이 같으면 규칙·부동소수 같음)
func _game(ai: bool) -> String:
	var cn = ClassDB.instantiate("CardNative")
	cn.ai_load(PackedByteArray())
	cn.new_match(1)
	cn.set_trial(6)
	var n := 0
	while int(cn.get_state().phase) != 2 and n < 3000:
		var ok := false
		if ai:
			var r: PackedInt32Array = cn.ai_pick(8, n)
			ok = r.size() >= 5 and cn.apply(r[0], r[1], r[2], r[3], r[4])
		else:
			var a: PackedInt32Array = cn.actions()
			var k := a.size() / 5
			if k > 0:
				var i := ((n * 7919 + 13) % k) * 5
				ok = cn.apply(a[i], a[i + 1], a[i + 2], a[i + 3], a[i + 4])
		if not ok:
			cn.force_end_turn()
		n += 1
	var s: Dictionary = cn.get_state()
	return "moves=%d phase=%d goals=%s hash=%d" % [n, int(s.phase), str(s.goals), cn.state_hash()]

func _init():
	if not ClassDB.class_exists("CardNative"):
		print("CFWIN FAIL no CardNative"); quit(1); return
	print("CFWIN L ", _game(false))
	print("CFWIN A ", _game(true))
	print("CFWIN A2 ", _game(true))
	quit(0)
