extends SceneTree
# 윈도우 dll 확인: 엔진(CardNative)을 만들고 AI 끼리 한 판 끝까지 — 마지막 상태 해시를 맥과 견준다
func _init():
	if not ClassDB.class_exists("CardNative"):
		print("CFWIN FAIL no CardNative"); quit(1); return
	var cn = ClassDB.instantiate("CardNative")
	cn.ai_load(PackedByteArray())
	cn.new_match(1)
	cn.set_trial(6)
	var n := 0
	while int(cn.get_state().phase) != 2 and n < 3000:
		var r: PackedInt32Array = cn.ai_pick(8, n)
		if r.size() < 5 or not cn.apply(r[0], r[1], r[2], r[3], r[4]):
			cn.force_end_turn()
		n += 1
	var s: Dictionary = cn.get_state()
	print("CFWIN moves=", n, " phase=", s.phase, " goals=", s.goals, " hash=", cn.state_hash())
	quit(0 if int(s.phase) == 2 else 1)
