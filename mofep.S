/* mofep.S - MoFEP (formerly myfep) Human68k Japanese FEP driver.
 *
 * Single-source form from gas41 (2026-12-22, real-hardware OK):
 * version-numbered copies (myfep_gasNN.S etc.) are retired to
 * archive/; the per-version history that used to fill this header
 * is in GAS_README.md and the archived sources.  Release version
 * is MOFEP_VERSION in mofep.h; the startup banner below spells
 * the same version out (keep the two in sync).
 *
 * Layout: this GAS file is the low-level side (CON chain,
 * _KNJCTRL/_KEYCTRL interception, KEYINP hook, key decoding,
 * empty-input pass-through, system-line drawing, romaji table).
 * Conversion state, candidate list, dictionary loading, key
 * definitions and the libanthy interface are C (mofep_conv.c,
 * mofep_dic.c, mofep_keybind.c, mofep_anthy.c) called on a
 * dedicated 32KB C stack; mofep_shim.c / mofep_runtime.c provide
 * the freestanding runtime.  Shared constants (function ids
 * 0-18, action numbers 0-22, buffer sizes) are defined once in
 * mofep.h; this file uses the same values as literals.
 *
 * Do not casually rewrite the pass-through / dispatch paths:
 * they were stabilised on real hardware through gas24-gas31
 * (see GAS_README.md).  In particular, ND_INPUT must not answer
 * _B_KEYSNS peeks for all keys (input freezes), and function-key
 * display save/restore happens only on user Ctrl+XF1 toggle.
 *
 * Options: /D<path> dictionary, /E<path> key-definition file,
 * /V verbose startup detail (normal startup is the one-line
 * banner plus the dictionary-load stars; failures are always
 * shown), /U /L parsed but unused in 0.1 (future
 * personal/learning dictionary).  Device name stays "CON     "
 * (CON chain).
 */
/* ============================================================================== */
/* Human68k 日本語FEP デバイスドライバ (MoFEP) */
/* ============================================================================== */
	.text
	.balign	2

	.section	.header,"ax"
	.globl	dev_header
dev_header:
	.long	-1
	.word	0x8003
	.long	strategy
	.long	interrupt
	.ascii	"CON     "

	.text
req_ptr:	.long	0
old_con_strat:	.long	0
old_con_intr:	.long	0
old_knjvec:	.long	0
old_ff21:	.long	0
old_ff23:	.long	0
old_ff24:	.long	0
old_keyinp:	.long	0

strategy:
	move.l	%a5,req_ptr.l
	rts

h_ff21:	move.l	old_ff21.l,-(%sp)
	rts
h_ff22:	jra	knjctrl_probe
h_ff23:	move.l	old_ff23.l,-(%sp)
	rts
h_ff24:	/* fall through to keyctrl_handler (HAS bra optimized away) */

/* ---------- _KEYCTRL ($FF24) 横取り: ED.X等キー直接入力アプリ対応 */
/* MD=0 入力 / MD=1 先読み / 他は旧ハンドラへ */
keyctrl_handler:
	move.w	(%a6),%d0
	cmpi.w	#1,%d0
	jhi	L_kc_chain
	tst.w	%d0
	jeq	kc_input
L_kc_md3_peek:	/* 0.2: MD=0 self-handled even OFF */
/* MD=1 先読み (gas18): 旧ハンドラへチェインしない。
   チェインするとXFキー等のascii=0キーが旧CONバッファに
   取り込まれ、drainでも回収できず消えてしまう (ED.Xで
   Shift+XF2等が効かなかった原因)。IOCS _B_KEYSNSで
   消費せずにキーコード (scan<<8|ascii) を返す。
   IOCSにキーが無い場合のみ、旧CONバッファに残った
   asciiバイトをND_INPUT先読みで確認する (消費するキーが
   IOCS側に無いので安全)。

   em.x freeze: em.x appears to
   decide "key waiting" from the ascii byte alone, so an
   ascii=0 head key (CTRL release $F100 left by the ON
   toggle, XF/cursor/toggle keys) never makes it call MD=0
   and blocks the queue head for good.  Hybrid fix:
   (a) modifier press/release events that kc_loop would
       discard anyway (SHIFT/CTRL press $70/$71, releases
       $F0-$F3) are consumed here and the next key is peeked
       again (bounded; on exhaustion answer 0 and let the
       next poll continue, never block in the peek).
       OPT.1/OPT.2 press ($72/$73) is NOT consumed: it can
       be bound to a function (e.g. CONVERT3 = OPT2).
       Modifier state itself stays available via _B_SFTSNS
       / MD=2 / MD=3, so eating the event loses nothing.
   (b) a remaining ascii=0 key is answered with a dummy
       $01 in the low byte (scan kept), the same dummy the
       ND_INPUT defined-key peek already uses, so the app
       proceeds to MD=0 and kc_loop handles the real key.
   ED.X (nonzero word -> MD=0) is unaffected in its decision;
   COMMAND.X does not use this path.

   OFF toggle in the peek: the peek must not answer the
   OFF toggle itself as $0201 (scan $02 + dummy $01),
   or em.x enters its sequence-wait state from the peek
   alone, before any MD=0 return.  So: if
   the queue head matches a TOGGLE_FEP slot (kb_toggle_check,
   exact modifier, same test as h_keyinp), do not answer it
   at all: consume it here with _B_KEYINP and turn OFF,
   answering 0 ("no key") to this peek.  The consume is
   direct, not via get_key (get_key would serve a pending
   byte first, not the queue head), and kc_swallow_no_toggle
   suppresses the hook during the consume so the OFF
   decision made at peek time cannot be lost if CTRL is
   released between the check and the consume; the OFF
   cleanup below then mirrors h_keyinp's user-toggle OFF
   exactly (conv/edit/rom clear + restore_fnkey only;
   kc_toggle_key's extra clear_sysline before restore_fnkey
   is the pre-existing fnkey double-clear and is not
   replicated here).  Non-toggle ascii=0 keys keep the
   dummy $01; modifier consumption above is unchanged.
   Note this advances OFF even if the app never calls MD=0;
   that is the point for em.x, and ED.X only sees OFF one
   poll earlier (its next MD=1 chains to the old handler).
   A toggle queued behind pending output (out_len != 0) is
   still answered after the output drains, as before. */
	jbsr	retq_peek
	jeq	L_kc_peek_out
	tst.b	%d0
	jne	L_kc_peek_retq_done
	move.b	#1,%d0	/* dummy ascii */
L_kc_peek_retq_done:
	andi.w	#0x00ff,%d0
	rts
L_kc_peek_out:
	tst.w	out_len.l
	jeq	L_kc_peek_keysns
	movea.l	out_ptr.l,%a0
	moveq.l	#0,%d0
	move.b	(%a0),%d0
	rts
L_kc_peek_keysns:
	movem.l	%d1-%d2/%a0/%a5,-(%sp)
	moveq.l	#32,%d2	/* modifier-consume bound */
L_kc_peek_loop:
	moveq.l	#1,%d0	/* IOCS _B_KEYSNS */
	trap	#15
	tst.w	%d0
	jeq	L_kc_peek_nd
	move.w	%d0,%d1
	lsr.w	#8,%d1		/* scan */
	cmpi.b	#0x70,%d1	/* SHIFT press */
	jeq	L_kc_peek_mod
	cmpi.b	#0x71,%d1	/* CTRL press */
	jeq	L_kc_peek_mod
	cmpi.b	#0x80,%d1
	jcc	L_kc_peek_mod	/* release event: consume, peek next */
	cmpi.b	#0xf0,%d1	/* SHIFT release */
	jcs	L_kc_peek_key	/* scan < $F0: ordinary key */
	cmpi.b	#0xf3,%d1
	jhi	L_kc_peek_key	/* scan > $F3: ordinary key */
L_kc_peek_mod:			/* $F0-$F3 releases fall through */
	tst.w	%d2
	jeq	L_kc_peek_none	/* bound hit: answer 0, retry next poll */
	subq.w	#1,%d2
	moveq.l	#0,%d0	/* IOCS _B_KEYINP: consume modifier event */
	trap	#15
	jra	L_kc_peek_loop
L_kc_peek_key:
	cmpi.b	#0x37,%d1
	jeq	L_kc_peek_del
	cmpi.b	#0x3b,%d1
	jcs	L_kc_peek_normal
	cmpi.b	#0x3e,%d1
	jhi	L_kc_peek_normal
	jbsr	set_pass_fno_cursor
	jra	L_kc_peek_def
L_kc_peek_del:
	move.w	#24,pass_fno.l
L_kc_peek_def:
	jbsr	query_pass_def
	tst.b	pass_ok.l
	jeq	L_kc_peek_normal
	andi.w	#0x00ff,%d0
	jra	L_kc_peek_done
L_kc_peek_normal:
	tst.l	work_kmode.l
	jne	L_kc_peek_on
	move.w	%d0,%d1	/* OFF: d1=key word for notoggle path */
	jra	L_kc_peek_notoggle
L_kc_peek_on:
	move.w	%d0,%d1		/* save key word (scan in
				   d1 no longer needed);
				   kb_toggle_check preserves d1 */
	jbsr	kb_toggle_check	/* Z=1: TOGGLE_FEP slot match */
	jne	L_kc_peek_notoggle
/* queue head is the OFF toggle.  Consume it here
   and turn OFF; answer 0 to this peek.  Suppress the hook
   toggle during the consume (see comment above) and do
   the h_keyinp OFF cleanup ourselves.  The head key is
   known present (KEYSNS just returned it), so _B_KEYINP
   does not block. */
	move.b	#1,kc_swallow_no_toggle.l
	moveq.l	#0,%d0		/* IOCS _B_KEYINP: consume toggle */
	trap	#15
	clr.b	kc_swallow_no_toggle.l
	clr.l	conv_active.l
	clr.l	work_kmode.l
	clr.w	edit_len.l
	clr.b	edit_buf.l
	clr.w	rom_len.l
	clr.b	rom_buf.l
	jbsr	restore_fnkey	/* user-toggle OFF, as h_keyinp */
	moveq.l	#0,%d0		/* peek answer: no key */
	jra	L_kc_peek_done
L_kc_peek_notoggle:
	move.w	%d1,%d0
	tst.b	%d0		/* ascii */
	jeq	L_kc_peek_dummy
	andi.w	#0x00ff,%d0	/* plain key: ascii only, as MD=0 */
	jra	L_kc_peek_done
L_kc_peek_dummy:
	move.b	#1,%d0		/* dummy ascii for ascii=0 key */
	jra	L_kc_peek_done
L_kc_peek_none:
	moveq.l	#0,%d0
	jra	L_kc_peek_done
/* Stage4: no old-CON ND_INPUT residue check in peek.
   The check itself absorbed definition bytes into old CON
   (stage0 records).  Answer 0 when IOCS has no key. */
L_kc_peek_nd:
	moveq.l	#0,%d0
L_kc_peek_done:
	movem.l	(%sp)+,%d1-%d2/%a0/%a5
	rts
L_kc_chain:
	move.l	old_ff24.l,-(%sp)
	rts

kc_input:
	movem.l	%d1-%d7/%a0-%a5,-(%sp)
	move.l	work_kmode.l,kc_entry_kmode.l
/* gas32: asciiのあるTOGGLEキーは旧ハンドラへ渡さず
   ここで消費してONにし、kc_loopへ入る。 */
	tst.l	work_kmode.l
	jne	kc_loop
	tst.w	out_len.l
	jne	kc_loop
	jbsr	kb_peek_match
	tst.w	%d0
	jne	kc_loop		/* func 0 only; kc_loop chains when OFF */
	tst.b	%d1
	jeq	kc_loop		/* ascii=0 toggle: chain as gas31 */
	jbsr	get_key		/* hook toggles ON, ascii zeroed */
	jra	kc_loop
kc_return:
	andi.l	#0xffff,%d0	/* em.x compares long; clear upper word */
	movem.l	(%sp)+,%d1-%d7/%a0-%a5
	rts
kc_loop:
	jbsr	retq_pop
	jne	kc_return	/* queued word (scan/ascii) */
	tst.w	out_len.l
	jne	kc_out_byte
	tst.l	work_kmode.l
	jeq	kc_chain_input
	bsr.w	draw_sysline
	jbsr	empty_pass_peek
	jne	L_kc_drain
	jbsr	expand_pass_key	/* gas29: self-expand definition */
	jra	kc_loop		/* handled (queued or discarded) */
L_kc_drain:
	tst.b	pending_flag.l
	jne	kc_getkey
	jbsr	empty_pass_wait
	jne	kc_getkey
	jbsr	expand_pass_key
	jra	kc_loop
kc_getkey:
	jbsr	get_key
	tst.w	%d0
	jeq	kc_loop		/* key 0: discard */
	move.w	%d0,%d6		/* key word */
/* drain回収した定義展開の続き (scanなし) は再解釈せず
   アプリへ素通しする。左定義 $1F $28 が旧CONに残り
   drainでpending回収され、$28 '(' がprocess_input_charで
   全角「（」になった。先頭バイト素通し時にarm_pend_defが
   残りバイト数を記録する。scan付き実キーが来たら解除。 */
	tst.b	pend_def_remain.l
	jeq	L_kc_pdr_done
	move.w	%d6,%d1
	lsr.w	#8,%d1
	jne	L_kc_pdr_clear	/* scan付き: 定義列は途切れた */
	tst.l	conv_active.l
	jne	L_kc_pdr_clear
	move.w	edit_len.l,%d1
	add.w	rom_len.l,%d1
	jne	L_kc_pdr_clear	/* 入力あり: 通常処理へ */
	subq.b	#1,pend_def_remain.l
	move.w	%d6,%d0
	jra	kc_return	/* 定義の続きをそのままアプリへ */
L_kc_pdr_clear:
	clr.b	pend_def_remain.l
L_kc_pdr_done:
/* gas32: table-driven dispatch (mofep_keybind.c) */
	jbsr	kb_match_key	/* d0=func / -1 / -2 */
	move.w	%d0,%d7
	tst.w	%d0
	jeq	kc_toggle_key	/* func 0 */
	jbsr	kb_is_ctrl	/* d6=key; Z=1: not CTRL */
	jne	L_kc_dispatch	/* CTRL keys: fixed keys skipped */
	move.w	%d6,%d0		/* fixed handlers expect d0=key */
	cmpi.b	#0x0d,%d6
	jeq	kc_enter	/* fixed ENTER (SHIFT: first seg) */
/* gas34: ESC is CANCEL_CONVERSION (func 18) via the table,
   no fixed branch (so =NULL / redefinition really work) */
	move.w	%d6,%d1
	lsr.w	#8,%d1
	cmpi.b	#0x37,%d1
	jeq	kc_bs		/* fixed DEL */
	cmpi.b	#0x08,%d6
	jeq	kc_bs		/* fixed BS */
	cmpi.b	#0x7f,%d6
	jeq	kc_bs
L_kc_dispatch:
	tst.w	%d7
	jlt	L_kc_nomatch	/* -1 fallback / -2 discard */
	cmpi.w	#1,%d7
	jeq	kc_conv_start	/* CONVERT (d6=key) */
	cmpi.w	#2,%d7
	jeq	kc_act1		/* NEXT_CANDIDATE */
	cmpi.w	#3,%d7
	jeq	kc_act2		/* PREV_CANDIDATE */
	cmpi.w	#4,%d7
	jeq	kc_act3		/* PREV_SEGMENT */
	cmpi.w	#5,%d7
	jeq	kc_act4		/* NEXT_SEGMENT */
	cmpi.w	#6,%d7
	jeq	kc_act5		/* SHRINK_SEGMENT */
	cmpi.w	#7,%d7
	jeq	kc_act6		/* EXTEND_SEGMENT */
	cmpi.w	#8,%d7
	jeq	kc_commit_key	/* COMMIT */
	cmpi.w	#9,%d7
	jeq	kc_act9		/* COMMIT_FIRST_SEGMENT */
	cmpi.w	#10,%d7
	jeq	kc_force10	/* FORCE_HIRAGANA */
	cmpi.w	#11,%d7
	jeq	kc_force11	/* FORCE_KATAKANA */
	cmpi.w	#12,%d7
	jeq	kc_force12	/* FORCE_HALFWIDTH */
	cmpi.w	#13,%d7
	jeq	kc_force13	/* FORCE_ROMAJI */
	cmpi.w	#14,%d7
	jeq	kc_act17	/* LIST_PREV */
	cmpi.w	#15,%d7
	jeq	kc_act19	/* LIST_NEXT */
	cmpi.w	#16,%d7
	jeq	kc_act18	/* LIST_PREV_PAGE */
	cmpi.w	#17,%d7
	jeq	kc_act20	/* LIST_NEXT_PAGE */
	cmpi.w	#18,%d7
	jeq	kc_cancel	/* CANCEL_CONVERSION (gas34) */
	jra	kc_loop
L_kc_nomatch:
	cmpi.w	#-2,%d7
	jne	L_kc_nomatch_esc
	tst.l	conv_active.l
	jne	L_kc_nomatch_m2
	cmpi.b	#0x01,%d6
	jcs	L_kc_nomatch_m2
	cmpi.b	#0x1a,%d6
	jhi	L_kc_nomatch_m2
	jbsr	kb_is_ctrl
	jeq	L_kc_nomatch_m2
	move.w	%d6,%d0
	andi.w	#0x00ff,%d0
	jra	kc_return
L_kc_nomatch_m2:
/* scanなしカーソルascii ($1C-$1F) はkb_matchで
   LIST_* (候補一覧操作) に一致し、入力状態では無効 (-2)
   としてここで捨てられていた。そのためgas27の
   kc_not_cursor (arm_pend_def+素通し) に到達せず、定義
   展開の続き ($28等) だけが残ってprocess_input_charで
   再解釈された (左定義 $1F $28)。
   空入力・非変換中なら定義先頭としてarmして素通しする。
   scan付き実キー・入力あり・変換中は従来通り読み捨て。 */
	move.w	%d6,%d1
	lsr.w	#8,%d1
	jne	kc_loop		/* scan付き: 従来通り読み捨て */
	cmpi.b	#0x1c,%d6
	jcs	kc_loop
	cmpi.b	#0x1f,%d6
	jhi	kc_loop
	tst.l	conv_active.l
	jne	kc_loop
	move.w	edit_len.l,%d1
	add.w	rom_len.l,%d1
	jne	kc_loop		/* 入力あり: 読み捨て */
	move.w	%d6,%d0
	jbsr	arm_pend_def	/* 定義の続きを素通し対象に */
	move.w	%d6,%d0
	jra	kc_return	/* 空: asciiコードのままアプリへ */
L_kc_nomatch_esc:
/* gas34: a real ESC key (scan present) that matched no
   definition (CANCEL_CONVERSION1 = NULL etc.) is an
   ordinary key: pass to the app in input state, discard
   while converting.  Scan-less ESC bytes fall through to
   the pending-expansion-byte handling below. */
	cmpi.b	#0x1b,%d6
	jne	L_kc_nomatch2
	move.w	%d6,%d1
	lsr.w	#8,%d1
	jeq	L_kc_nomatch2	/* scan-less: expansion byte */
	tst.l	conv_active.l
	jne	kc_loop
	move.w	%d6,%d0
	jra	kc_return
L_kc_nomatch2:
	tst.l	conv_active.l
	jne	L_kc_nomatch2_old
	move.w	%d6,%d1
	lsr.w	#8,%d1
	cmpi.b	#0x63,%d1
	jcs	L_kc_ctrl_pass
	cmpi.b	#0x6c,%d1
	jhi	L_kc_ctrl_pass
	jbsr	set_pass_fno_cursor
	jne	kc_loop
	clr.b	pass_ok.l
	jbsr	queue_pass_def
	jeq	kc_loop
	jra	kc_loop	/* empty def: discard */
L_kc_ctrl_pass:
	jbsr	kb_is_ctrl
	jeq	L_kc_nomatch2_old
	move.w	%d6,%d0
	andi.w	#0x00ff,%d0
	jeq	L_kc_nomatch2_old
	jra	kc_return
L_kc_nomatch2_old:
	move.w	%d6,%d0
/* gas21: カーソルキー (scan $3B-$3E) は変換中のみ候補一覧操作
   (action 17-20)。gas24: 空入力時はkc_loop先頭で透過済み。
   入力がある時は従来通り */
	move.w	%d0,%d1
	lsr.w	#8,%d1
	cmpi.b	#0x3b,%d1
	jcs	kc_not_cursor
	cmpi.b	#0x3e,%d1
	jhi	kc_not_cursor
	tst.l	conv_active.l
	jne	kc_loop	/* gas32: list ops via table; else discard */
/* gas25: 変換中でないカーソルキーは入力文字にしない。
   空入力なら透過 (先頭peekを取りこぼした場合の保険)、
   入力がある時は読み捨て (従来はasciiが制御コードだと
   全角スペース$8140としてedit_bufに入っていた) */
	move.w	edit_len.l,%d2
	add.w	rom_len.l,%d2
	jne	kc_loop
/* gas31: 空入力で消費済みのカーソルキーは、生scanコードを
   返してもED.Xに無視される。定義をキューして1バイトずつ返す */
	jbsr	set_pass_fno_cursor	/* d1=scan $3B-$3E */
	move.l	%d0,-(%sp)
	jbsr	queue_pass_def
	jeq	L_kc_cursor_def_ok
	move.l	(%sp)+,%d0
	jra	kc_loop	/* empty definition: discard */
L_kc_cursor_def_ok:
	move.l	(%sp)+,%d0
	jra	kc_loop		/* out_len serves the bytes */
kc_not_cursor:
/* gas27: scanなしのpending asciiカーソル ($1C-$1F)。
   drain/先読みND_INPUTで旧CONバッファへ吸い込まれた
   カーソルキーはscanを失ってpending_byteで戻るため、
   asciiだけでカーソルキーとして振り分ける (従来は
   process_input_charで捨てられていた)。scan付きの
   Ctrl+\等 (ascii $1C-$1F) は対象外 */
	tst.b	%d1
	jne	kc_not_cursor2
	cmpi.b	#0x1c,%d0
	jcs	kc_not_cursor2
	cmpi.b	#0x1f,%d0
	jhi	kc_not_cursor2
	tst.l	conv_active.l
	jne	kc_loop	/* gas32: list ops via table; else discard */
	move.w	edit_len.l,%d1
	add.w	rom_len.l,%d1
	jne	kc_loop	/* 入力あり: 読み捨て */
	jbsr	arm_pend_def	/* 定義の続きを素通し対象に */
	jra	kc_return	/* 空: asciiコードのままアプリへ */
kc_act17:
	moveq.l	#17,%d0
	jra	kc_act
kc_act18:
	moveq.l	#18,%d0
	jra	kc_act
kc_act19:
	moveq.l	#19,%d0
	jra	kc_act
kc_not_cursor2:
	cmpi.b	#0x37,%d1	/* gas22: DELキー (scan $37) */
	jeq	kc_bs
	tst.b	%d0
	jeq	kc_special
	cmpi.b	#0x08,%d0	/* BS */
	jeq	kc_bs
	cmpi.b	#0x7f,%d0	/* DEL (ascii。drain回収バイト用) */
	jeq	kc_bs
/* gas31: drain回収した展開バイト (ESCの次の$18等) は
   既に展開済み。空入力時は再解釈せずアプリへ素通しする。
   従来は制御コードとして捨てられ、ED.XがESC+次のキーと
   解釈して行頭ジャンプ等になっていた */
	tst.b	%d1		/* scanなし (pending) のみ */
	jne	L_kc_not_pendctl
	cmpi.b	#0x20,%d0
	jcc	L_kc_not_pendctl
	tst.l	conv_active.l
	jne	kc_loop		/* 変換中は読み捨て */
	move.w	edit_len.l,%d2
	add.w	rom_len.l,%d2
	jne	kc_loop
	jbsr	arm_pend_def	/* arm definition tail */
	jra	kc_return	/* 空: そのままアプリへ */
L_kc_not_pendctl:
	jbsr	kb_is_ctrl
	jne	kc_loop
	tst.l	conv_active.l
	jeq	L_kc_normal_char
	jbsr	commit_all_queue	/* ASK68K: commit, then next input */
L_kc_normal_char:
	move.w	%d6,%d0
	jbsr	process_input_char
	jra	kc_loop
commit_all_queue: /* converting -> commit all, queue output */
	movem.l	%d0/%a0,-(%sp)
	moveq.l	#8,%d0
	jbsr	call_c_conv
	tst.w	%d0
	jeq	L_caq_done
	move.w	%d0,out_len.l
	lea.l	out_buf.l,%a0
	move.l	%a0,out_ptr.l
	clr.l	conv_active.l
	clr.w	edit_len.l
	clr.b	edit_buf.l
	clr.w	rom_len.l
	clr.b	rom_buf.l
	clr.b	pending_flag.l
	bsr.w	draw_sysline
	jbsr	retq_push_out
L_caq_done:
	movem.l	(%sp)+,%d0/%a0
	rts

kc_toggle_key:
/* gas32: toggle consumed by hook (OFF already) or pending
   ascii toggle: turn OFF here and chain to old handler. */
	tst.l	work_kmode.l
	jeq	kc_loop		/* hook already OFF: loop chains */
	clr.l	conv_active.l
	clr.l	work_kmode.l
	clr.w	edit_len.l
	clr.b	edit_buf.l
	clr.w	rom_len.l
	clr.b	rom_buf.l
	/* 2026-12-22 fnkey修正: clear_syslineを先に呼ぶと保存状態が落ちて
	   restore_fnkeyが黒上書きに化けるため、復元/消去はrestore_fnkeyに一本化 */
	jbsr	restore_fnkey
	jra	kc_loop
kc_act1:
	moveq.l	#1,%d0
	jra	kc_act
kc_act2:
	moveq.l	#2,%d0
	jra	kc_act
kc_act3:
	moveq.l	#3,%d0
	jra	kc_act
kc_act4:
	moveq.l	#4,%d0
	jra	kc_act
kc_act5:
	moveq.l	#5,%d0
	jra	kc_act
kc_act6:
	moveq.l	#6,%d0
	jra	kc_act
kc_act9:
	moveq.l	#9,%d0
	jra	kc_conv_commit
kc_act20:
	moveq.l	#20,%d0
	jra	kc_act
kc_commit_key:	/* COMMIT key: no SHIFT check (fixed ENTER
		   keeps SHIFT=first-segment behaviour) */
	tst.l	conv_active.l
	jne	kc_commit_conv
	move.w	edit_len.l,%d0
	add.w	rom_len.l,%d0
	jeq	kc_loop	/* empty: no-op, no CR */
	jra	kc_commit
kc_commit_conv:
	moveq.l	#8,%d0
	jra	kc_conv_commit
kc_force10:
	tst.l	conv_active.l
	jne	kc_force10_conv
	moveq.l	#14,%d0
	jra	kc_forced_input
kc_force10_conv:
	moveq.l	#10,%d0
	jra	kc_act
kc_force11:
	tst.l	conv_active.l
	jne	kc_force11_conv
	moveq.l	#15,%d0
	jra	kc_forced_input
kc_force11_conv:
	moveq.l	#11,%d0
	jra	kc_act
kc_force12:
	tst.l	conv_active.l
	jne	kc_force12_conv
	moveq.l	#16,%d0
	jra	kc_forced_input
kc_force12_conv:
	moveq.l	#12,%d0
	jra	kc_act
kc_force13:	/* FORCE_ROMAJI (gas32) */
	tst.l	conv_active.l
	jne	kc_force13_conv
	moveq.l	#22,%d0
	jra	kc_forced_input
kc_force13_conv:
	moveq.l	#21,%d0
	jra	kc_act
kc_forced_input:	/* d0=action 14-16/22: edit_bufを直接変換 */
	move.w	%d0,%d6
	jbsr	flush_rom_to_edit	/* 未確定ローマ字を先に確定 */
	move.w	%d6,%d0
	jbsr	call_c_conv
	move.w	%d0,edit_len.l
	clr.w	rom_len.l
	clr.b	rom_buf.l
	jra	kc_loop
kc_act:
	jbsr	call_c_conv
	jra	kc_loop
kc_cancel:	/* CANCEL_CONVERSION (gas34, d6=key) */
	tst.l	conv_active.l
	jne	L_kc_cancel_conv
	cmpi.b	#0x1b,%d6
	jne	kc_loop		/* 入力中CTRL+G等は読み捨て */
	move.w	%d6,%d0
	andi.w	#0x00ff,%d0	/* ESC: ascii only like OFF */
	move.w	%d6,%d1
	lsr.w	#8,%d1
	jne	kc_return	/* 実ESCキー (scan付き) */
	move.w	edit_len.l,%d1
	add.w	rom_len.l,%d1
	jne	kc_return	/* 入力あり: 従来通り */
	jbsr	arm_pend_def	/* scanなしESC=定義先頭の可能性 */
	jra	kc_return	/* 入力中ESCは従来通りアプリへ */
L_kc_cancel_conv:
	moveq.l	#7,%d0	/* 変換キャンセル */
	jbsr	call_c_conv
	move.w	%d0,edit_len.l
	clr.w	rom_len.l
	clr.b	rom_buf.l
	jra	kc_loop
kc_out_byte:
	movea.l	out_ptr.l,%a0
	moveq.l	#0,%d0
	move.b	(%a0)+,%d0
	move.l	%a0,out_ptr.l
	subq.w	#1,out_len.l
	jra	kc_return
kc_chain_input:
/* em.x OFF swallow: the MD=0 call that spanned ON->OFF
   returns the toggle key itself ($0200 = CTRL+1) from the old handler,
   because the toggle key word stays in the IOCS queue while
   kc_loop runs.  em.x takes $0200 as a sequence prefix and
   swallows the next 4 plain keys ("undefined key" on the
   4th).  ASK68k logic never returns the toggle to the app.
   Fix: only when kmode is OFF here (this MD=0 call crossed
   ON->OFF; kc_input is entered with kmode ON, and the
   empty-input delegate paths reach here with kmode ON and
   keep the old tail chain), call the old handler as a
   subroutine and swallow toggle/modifier key words,
   repeating the blocking read until a real key arrives.
   Ordinary OFF-state MD=0 never enters kc_input
   (keyctrl_handler chains directly), so normal input is
   untouched.  Toggle test: scan+ascii exact match against
   the TOGGLE_FEP slots (mod ignored: _B_SFTSNS at return
   time no longer reflects the queued key; plain XF1 $5500
   is indistinguishable from CTRL+XF1 and would be eaten
   once if pressed first after OFF).  Modifier press/release
   ($70/$71/$F0-$F3, ascii=0) is swallowed too, matching
   kc_special; OPT.1/OPT.2 ($72/$73) is not.
   If the user toggles ON again while we wait in the old
   handler, kmode is ON after the swallow and kc_loop
   takes over instead of another old-handler read.

   Swallowing the toggle alone was not enough: $0200
   could still be returned even when the swallow test
   matched.  Mechanism: the old handler reads the queued toggle key through IOCS
   _B_KEYINP, so h_keyinp sees CTRL+1 while CTRL is still
   held and toggles kmode back ON; L_kc_off_swallow then
   sees kmode ON and re-enters kc_loop, which returns
   $0200.  (Without suppression this only worked in cycles where
   CTRL was already released, so the hook toggle test
   failed.)
   Fix: arm kc_swallow_no_toggle for the swallow reads;
   h_keyinp then returns keys as-is without toggling.
   The flag is disarmed as soon as one toggle-slot key
   has been swallowed (modifier swallows keep it armed,
   in case a release event precedes the stale toggle),
   and on every exit from the loop, so a genuine re-ON
   press after the stale toggle is handled normally.
   Only if the stale toggle was already drained elsewhere
   and the user's first key after OFF is a fresh toggle
   press is that press swallowed once; press again.

   The old handler can also consume the toggle
   (KNJCTRL #1 OFF included) and return $0000, and the
   swallow loop's toggle-slot test (scan 0
   matches no slot) classified $0000 as a real key and
   returned 0 to em.x.  A $0000 MD=0 return is not a key:
   swallow it and read again, keeping the hook suppression
   armed (like a modifier swallow) in case the stale
   toggle is still queued behind it.  No spin risk beyond
   the existing toggle/modifier swallows: each iteration
   is one old-handler MD=0 call, which is the blocking
   input read (the tail chain below relies on that), and
   a $0000 return means that call consumed an event
   (toggle / KNJCTRL transition / modifier) instead of
   waiting; the next call blocks until a real key, a
   toggle, or another such event.  If kmode turned ON
   again during that read, L_kc_off_swallow re-enters
   kc_loop as before.

   With uncommitted input, OFF reaches here from kc_loop (empty input takes
   the delegate tail chain instead, so this MD=0 call stays
   open waiting for a real key).  The $0000 swallow above
   kept kc_swallow_no_toggle armed while waiting, so the
   user's next CTRL+1 (fresh re-ON press) was read by the
   old handler with the hook suppressed, matched a toggle
   slot, and was swallowed once; only after a normal key
   ended this MD=0 call could FEP be turned ON again.
   The same applies after a modifier swallow.  Fix: after
   a $0000/modifier swallow, keep the suppression armed
   only while a toggle-slot key is actually at the IOCS
   queue head (the stale toggle still to drain, e.g.
   behind a CTRL press); if the queue is empty or headed
   by anything else, the stale toggle is already drained
   (a release event at the head also proves that: the
   toggle press was queued before its release), so disarm
   before waiting.  A fresh toggle press while waiting
   then toggles ON in h_keyinp, returns a toggle-slot
   word, and L_kc_off_swallow sees kmode ON and re-enters
   kc_loop.  Caveat: a fresh press already queued at the
   peek instant is indistinguishable from the stale one
   and is swallowed once. */
	tst.l	work_kmode.l
	jne	L_kc_chain_tail	/* ON: empty-pass delegate, as before */
	tst.l	kc_entry_kmode.l
	jeq	L_kc_off_read	/* ordinary OFF entry: fresh toggle re-ONs */
	move.b	#1,kc_swallow_no_toggle.l
L_kc_off_read:
	jbsr	get_key	/* 0.2: self read, no old-handler chain */
	tst.w	%d0
	jeq	L_kc_off_swallow_chk /* $0000 is not a key;
				   swallow and read again
				   (suppression re-checked below) */
	move.w	%d0,%d1
	lsr.w	#8,%d1		/* scan */
	tst.b	%d0
	jne	L_kc_off_ascii
	cmpi.b	#0x70,%d1	/* SHIFT press */
	jeq	L_kc_off_swallow_chk
	cmpi.b	#0x71,%d1	/* CTRL press */
	jeq	L_kc_off_swallow_chk
	cmpi.b	#0x80,%d1
	jcc	L_kc_off_swallow_chk /* release event: swallow */
	cmpi.b	#0xf0,%d1
	jcs	L_kc_off_toggle	/* scan < $F0: check toggle slots */
	cmpi.b	#0xf3,%d1
	jhi	L_kc_off_toggle	/* scan > $F3: check toggle slots */
	jra	L_kc_off_swallow_chk /* $F0-$F3 modifier release */
L_kc_off_ascii:
	/* ascii key: swallow only an exact toggle-slot match
	   (e.g. CTRL+BACKSLASH $0E1C); plain keys pass. */
L_kc_off_toggle:
	jbsr	kb_off_toggle_match
	jeq	L_kc_off_swallow_tgl
	clr.b	kc_swallow_no_toggle.l
	move.l	%d0,-(%sp)
	jbsr	set_pass_fno_cursor
	jeq	L_kc_off_def_pop
	move.l	(%sp)+,%d0
	jra	L_kc_off_plain
L_kc_off_def_pop:
	move.l	(%sp)+,%d0
L_kc_off_def:
	move.l	%d0,-(%sp)
	jbsr	queue_pass_def
	jeq	L_kc_off_def_ok	/* Z=1: queued; test before
				   restoring d0 (move sets CCR) */
	move.l	(%sp)+,%d0
	jra	L_kc_off_read	/* empty definition: discard, next key */
L_kc_off_def_ok:
	move.l	(%sp)+,%d0
	jbsr	retq_pop
	jra	kc_return
L_kc_off_plain:
	tst.b	%d0
	jeq	L_kc_off_read	/* Stage3: unknown ascii=0 (XF/OPT)
				   returns nothing in ASK68K _KEYCTRL
				   either; consume and discard */
	andi.w	#0x00ff,%d0	/* plain key: old handler returned
				   ascii only (scan=0), e.g. q=$0071.
				   scan/ascii here breaks ED.X/em.x. */
L_kc_off_push:
	jbsr	retq_push	/* 0.2: return via queue */
	jbsr	retq_pop
	jra	kc_return
L_kc_off_swallow_tgl:
	clr.b	kc_swallow_no_toggle.l	/* stale toggle eaten: re-arm hook */
	jra	L_kc_off_swallow
/* $0000/modifier swallowed.  Keep hook suppression
   armed only if a toggle-slot key is at the queue head
   (stale toggle still to drain); otherwise disarm so a
   fresh re-ON press while waiting toggles ON normally. */
L_kc_off_swallow_chk:
	tst.l	work_kmode.l
	jne	L_kc_off_swallow	/* ON again: handled there */
	move.l	%a6,-(%sp)
	moveq.l	#1,%d0		/* IOCS _B_KEYSNS: queue head */
	trap	#15
	movea.l	(%sp)+,%a6
	tst.w	%d0
	jeq	L_kc_off_disarm	/* queue empty: stale drained */
	move.w	%d0,%d1
	lsr.w	#8,%d1		/* scan */
	jbsr	kb_off_toggle_match
	jeq	L_kc_off_read	/* stale toggle queued: stay armed */
L_kc_off_disarm:
	clr.b	kc_swallow_no_toggle.l
	jra	L_kc_off_read	/* wait; fresh toggle re-ONs via hook */
L_kc_off_swallow:
	tst.l	work_kmode.l
	jeq	L_kc_off_read	/* wait for the next real key */
	clr.b	kc_swallow_no_toggle.l
	jra	kc_loop		/* toggled ON again while waiting */
/* kb_off_toggle_match: d0=key word, d1=scan -> Z=1 if the
   key is a TOGGLE_FEP slot to swallow on the OFF path.
   Preserves d0-d2/a0-a6.
   The slot ascii is the plain-key byte (BACKSLASH $5C), so
   a mod-blind scan+ascii match ate plain backslash in
   ED.X/em.x OFF when TOGGLE_FEP=CTRL+BACKSLASH (dev54).
   Match requires the exact current modifier, or, while
   kc_swallow_no_toggle is armed after an OFF transition,
   the wire ascii of the modified key (CTRL+BACKSLASH
   arrives as $0E1C, plain backslash as $0E5C), so a stale
   toggle queued before CTRL release is still eaten. */
kb_off_toggle_match:
	movem.l	%d0-%d5/%a0-%a1/%a5-%a6,-(%sp)	/* a5/a6: request packet,
					   IOCS trap may clobber */
	move.w	%d0,%d3		/* key word */
	move.b	%d1,%d4		/* scan */
	jbsr	get_sftsns
	moveq.l	#0,%d5		/* mod: 0 none, 1 CTRL, 2 SHIFT */
	btst.l	#1,%d0
	jeq	L_kot_noctrl
	addq.l	#1,%d5
L_kot_noctrl:
	btst.l	#0,%d0
	jeq	L_kot_noshift
	addq.l	#2,%d5
L_kot_noshift:
	lea.l	kb_slots.l,%a1	/* func 0 = TOGGLE_FEP, 3 slots */
	moveq.l	#2,%d2
L_kot_loop:
	tst.b	1(%a1)		/* kind */
	jeq	L_kot_next
	cmp.b	2(%a1),%d4	/* scan */
	jne	L_kot_next
	move.b	3(%a1),%d0	/* expected ascii (plain byte) */
	cmpi.b	#1,(%a1)	/* CTRL slot? */
	jne	L_kot_ascii
	cmpi.b	#0x0e,%d4	/* BACKSLASH: wire ascii is $1C */
	jne	L_kot_ascii
	cmpi.b	#0x5c,%d0
	jne	L_kot_ascii
	moveq.l	#0x1c,%d0
L_kot_ascii:
	cmp.b	%d3,%d0		/* wire ascii */
	jne	L_kot_next
	cmp.b	(%a1),%d5	/* exact current modifier */
	jeq	L_kot_yes
	tst.b	kc_swallow_no_toggle.l
	jne	L_kot_yes	/* stale toggle after OFF transition */
L_kot_next:
	addq.l	#4,%a1
	dbra	%d2,L_kot_loop.l
	move.b	#1,kb_off_result.l
	movem.l	(%sp)+,%d0-%d5/%a0-%a1/%a5-%a6
	tst.b	kb_off_result.l	/* Z=0: no match; d0=key preserved */
	rts
L_kot_yes:
	clr.b	kb_off_result.l
	movem.l	(%sp)+,%d0-%d5/%a0-%a1/%a5-%a6
	tst.b	kb_off_result.l	/* Z=1: swallow; d0=key preserved */
	rts
L_kc_chain_tail:
	movem.l	(%sp)+,%d1-%d7/%a0-%a5
	move.l	old_ff24.l,-(%sp)
	rts
kc_special:
	move.w	%d0,%d1
	lsr.w	#8,%d1
	cmpi.b	#0x70,%d1	/* gas19: SHIFT=$70も読み捨てる (CTRL=$71, OPT.1=$72, OPT.2=$73)。
				   $71閾値ではSHIFT押下がアプリへ返りMD=0が終わって、
				   後続のXFキーが取りこぼされていた (ED.XでShift+XFの
				   1回目が効かない原因)。解放コード$F0等もここで捨てる */
	jcc	kc_loop
	jra	kc_return
kc_bs:	/* BS/DEL: 入力があればFEP内削除、空ならアプリへ透過 (gas22) */
	tst.l	conv_active.l
	jne	kc_loop	/* 変換中は従来通り無視 */
	tst.w	rom_len.l
	jne	kc_bs_rom
	tst.w	edit_len.l
	jne	L_kc_bs_del
/* gas31: 空入力。scan DELは定義をキュー (生scan返却は
   ED.Xに無視される)、BS/DEL asciiはそのまま返す */
	cmpi.b	#0x37,%d1
	jne	L_kc_bs_ascii
	move.w	#24,pass_fno.l
	move.l	%d0,-(%sp)
	jbsr	queue_pass_def
	jeq	L_kc_bs_def_ok
	move.l	(%sp)+,%d0
	jra	kc_return
L_kc_bs_def_ok:
	move.l	(%sp)+,%d0
	jra	kc_loop
L_kc_bs_ascii:	/* BS/DEL ascii素通し: asciiのみ返す
	   (scan付き $0F08 のまま返すとED.Xで効きが不規則) */
	tst.b	%d1
	jeq	L_kc_bs_arm
	andi.w	#0x00ff,%d0
	jra	kc_return
L_kc_bs_arm:
	jbsr	arm_pend_def	/* DEL定義先頭なら続きも素通し */
	jra	kc_return
L_kc_bs_del:
	jbsr	bs_delete_last
	jra	kc_loop
L_kc_del_at:
	jbsr	bs_delete_last
	jra	kc_loop
kc_bs_rom:
	subq.w	#1,rom_len.l
	lea.l	rom_buf.l,%a0
	move.w	rom_len.l,%d0
	clr.b	(%a0,%d0.w)
	jra	kc_loop
kc_conv_start_entry:
	/* CONVERT function (d6=key): input state only,
	   kb_match state table guarantees not converting */
kc_conv_start:
	move.w	edit_len.l,%d0
	add.w	rom_len.l,%d0
	jne	kc_conv_try
	cmpi.b	#0x20,%d6	/* 空でSpaceなら半角スペースを返す */
	jne	kc_loop
	moveq.l	#0x20,%d0
	jra	kc_return
kc_conv_try:
	tst.l	engine_ready.l
	jeq	kc_conv_legacy
	jbsr	flush_rom_to_edit
	moveq.l	#0,%d0	/* 変換開始 */
	jbsr	call_c_conv
	tst.w	%d0
	jne	kc_loop
kc_conv_legacy:	/* 辞書なし/変換失敗: SPACEのみかな確定、
			   他の変換キーは無効 (gas32) */
	cmpi.b	#0x20,%d6
	jne	kc_loop
	jra	kc_commit
kc_enter:
	tst.l	conv_active.l
	jeq	kc_enter_input
	jbsr	get_sftsns
	btst.l	#0,%d0	/* Shift+ENTER=先頭文節確定 (固定) */
	jne	kc_commit_first
	moveq.l	#8,%d0	/* 全文節確定 */
	jra	kc_conv_commit
kc_commit_first:
	moveq.l	#9,%d0
kc_conv_commit:
	jbsr	call_c_conv
	tst.w	%d0
	jeq	kc_loop
	move.w	%d0,out_len.l
	lea.l	out_buf.l,%a0
	move.l	%a0,out_ptr.l
	clr.w	rom_len.l
	clr.b	rom_buf.l
	tst.l	conv_active.l
	jne	kc_partial
	clr.l	conv_active.l	/* gas25: 確定後は確実に空状態へ */
	clr.w	edit_len.l
	clr.b	edit_buf.l
	clr.b	pending_flag.l
	jra	kc_commit_draw
kc_partial:
	move.w	conv_edit_len+2.l,%d0	/* intの下位ワード (gas13は上位=0を読んでいた) */
	move.w	%d0,edit_len.l
kc_commit_draw:
	/* gas17: 確定直後に再描画する。KEYCTRL経路はout_bufを
	   1バイトずつ返し、ED.Xは先読みポーリングで次のMD=0まで
	   来ないため、ここで描かないと変換表示が残留する
	   (CON経路L_ent_outは従来から描画していた) */
	bsr.w	draw_sysline
	jbsr	retq_push_out
	jra	kc_loop
kc_enter_input:
	move.w	edit_len.l,%d0
	add.w	rom_len.l,%d0
	jne	kc_commit
	moveq.l	#0x0d,%d0
	jra	kc_return
kc_commit:
	lea.l	edit_buf.l,%a0
	lea.l	out_buf.l,%a1
	move.w	edit_len.l,%d1
	move.w	%d1,out_len.l
	subq.w	#1,%d1
	jmi	kc_flush
kc_copy:
	move.b	(%a0)+,(%a1)+
	dbra	%d1,kc_copy.l
kc_flush:
	bsr.w	flush_romaji_to_out
	clr.w	edit_len.l
	clr.b	edit_buf.l
	clr.w	rom_len.l	/* gas25: 従来ここだけ未クリアで、
				   ローマ字残留が空判定を妨げていた */
	clr.b	rom_buf.l
	clr.b	pending_flag.l
	lea.l	out_buf.l,%a0
	move.l	%a0,out_ptr.l
	bsr.w	draw_sysline
	jbsr	retq_push_out
	jra	kc_loop


/* 0.2 return queue primitives.
   retq_push: d0.w=scan/ascii -> Z=1 ok, Z=0 full (dropped)
   retq_pop: -> d0.w word, Z=1 empty
   retq_peek: -> d0.w head word, Z=1 empty (no consume)
   retq_clear: empty the queue
   Clobber d1/a0 (push/pop/peek). */
retq_push:
	move.w	retq_tail.l,%d1
	addq.w	#1,%d1
	andi.w	#511,%d1
	cmp.w	retq_head.l,%d1
	jeq	L_retq_full	/* full: do not overwrite head */
	lea.l	retq_buf.l,%a0
	move.w	retq_tail.l,%d1
	add.w	%d1,%d1
	move.w	%d0,(%a0,%d1.w)
	lsr.w	#1,%d1
	addq.w	#1,%d1
	andi.w	#511,%d1
	move.w	%d1,retq_tail.l
	moveq.l	#0,%d1	/* Z=1 */
	rts
L_retq_full:
	moveq.l	#1,%d1	/* Z=0: full, not queued */
	rts
retq_pop:
	move.w	retq_head.l,%d1
	cmp.w	retq_tail.l,%d1
	jeq	L_retq_empty
	lea.l	retq_buf.l,%a0
	add.w	%d1,%d1
	move.w	(%a0,%d1.w),%d0
	lsr.w	#1,%d1
	addq.w	#1,%d1
	andi.w	#511,%d1
	move.w	%d1,retq_head.l
	tst.w	%d0
	jne	L_retq_pop_done
	moveq.l	#1,%d1	/* word 0: keep Z=0 (not empty) */
	rts
L_retq_pop_done:
	rts
L_retq_empty:
	moveq.l	#0,%d0	/* Z=1 */
	rts
retq_peek:
	move.w	retq_head.l,%d1
	cmp.w	retq_tail.l,%d1
	jeq	L_retq_empty
	lea.l	retq_buf.l,%a0
	add.w	%d1,%d1
	move.w	(%a0,%d1.w),%d0
	lsr.w	#1,%d1
	tst.w	%d0
	jne	L_retq_pop_done
	moveq.l	#1,%d1
	rts
retq_clear:
	clr.w	retq_head.l
	clr.w	retq_tail.l
	rts
/* transfer out_buf bytes (scan=0) into retq, clear out_len.
   Preserves d2-d7/a1-a6. */
retq_push_out:
	movem.l	%d2/%a1,-(%sp)
	move.w	out_len.l,%d2
	jeq	L_rpo_done
	movea.l	out_ptr.l,%a1
	subq.w	#1,%d2
L_rpo_loop:
	moveq.l	#0,%d0
	move.b	(%a1)+,%d0
	jbsr	retq_push
	dbra	%d2,L_rpo_loop.l
	clr.w	out_len.l
	lea.l	out_buf.l,%a1
	move.l	%a1,out_ptr.l
L_rpo_done:
	movem.l	(%sp)+,%d2/%a1
	rts

interrupt:
	movem.l	%d1-%d7/%a0-%a6,-(%sp)
	movea.l	req_ptr.l,%a5
	moveq.l	#0,%d0
	move.b	2(%a5),%d0
	jne	L_not_init
	jmp	cmd_init.l	/* .init_textは32KB超先の可能性: PC16分岐不可 */
L_not_init:
	cmpi.b	#4,%d0
	jeq	cmd_input
	cmpi.b	#5,%d0
	jeq	cmd_nd_input
	cmpi.b	#7,%d0
	jne	L_not_flush
	/* INPUT_FLUSH (assumed): discard queued return bytes,
	   then chain so old CON flushes its own buffer */
	jbsr	retq_clear
	clr.w	out_len.l
	clr.b	pending_flag.l
	clr.b	pend_def_remain.l
L_not_flush:
	jbsr	call_orig_con
	movem.l	(%sp)+,%d1-%d7/%a0-%a6
	rts

call_orig_con:
	tst.l	old_con_strat.l
	beq.s	L_coc_none
	movea.l	old_con_strat.l,%a0
	jsr	(%a0)
	movea.l	old_con_intr.l,%a0
	jmp	(%a0)
L_coc_none:
	clr.b	3(%a5)
	move.b	#1,4(%a5)
	rts

intr_exit:
	ori.w	#0x0100,%d0
	move.b	%d0,3(%a5)
	lsr.w	#8,%d0
	move.b	%d0,4(%a5)
	movem.l	(%sp)+,%d1-%d7/%a0-%a6
	rts

return_input_byte:
	movea.l	14(%a5),%a1
	move.b	%d0,(%a1)
	move.l	#1,18(%a5)
	clr.w	%d0
	rts

cmd_nd_input:
/* gas31: 通常キーとascii=0のXF/修飾キーはgas30通り
   旧CONへ委譲する (gas29で全キーを_B_KEYSNS返却に
   したら、XF1の先読み0でINPUTが始まらず旧CONも
   キーを消費できないため入力不能になった)。
   例外は空入力時のカーソル/DEL待機中のみ: 委譲すると
   旧CONがキーを吸い込んで定義展開を始めるのに、その
   打鍵の先読みバイトは0で返るため、COMMAND.Xは次の
   打鍵までINPUTを呼ばない (2回打鍵で1回作用)。
   ここではキーを消費せず定義の先頭バイトを先読み
   バイトとして返し、同じ打鍵でINPUTを開始させる。
   INPUT側のexpand_pass_keyが定義全体をout_bufへ積む。 */
	jbsr	retq_peek
	jeq	L_nd_out
	tst.b	%d0
	jne	L_nd_retq_ans
	move.b	#1,%d0
L_nd_retq_ans:
	move.b	%d0,13(%a5)
	clr.w	%d0
	jra	intr_exit
L_nd_out:
	tst.w	out_len.l
	jeq	L_nd_chk
	movea.l	out_ptr.l,%a0
	move.b	(%a0),13(%a5)
	clr.w	%d0
	jra	intr_exit
L_nd_chk:
	tst.l	work_kmode.l
	jne	L_nd_on
/* gas32: FEP OFFでも、asciiのあるTOGGLEキーが待っていれば
   非zero先読みバイトを答えてINPUTを同じ打鍵で開始させる。
   INPUT側で消費し、旧CONにasciiを返させない。
   ascii=0のトグル (CTRL+XF1既定) は従来通り委譲。 */
	jbsr	kb_peek_match
	tst.w	%d0
	jne	L_nd_orig	/* func 0 only */
	tst.b	%d1		/* ascii */
	jeq	L_nd_orig
	move.b	%d1,13(%a5)
	clr.w	%d0
	jra	intr_exit
L_nd_on:
	jbsr	empty_pass_peek	/* 空入力+カーソル/DEL待機中のみZ=1 */
	jeq	L_nd_cursor_peek
/* gas32: 定義済みキーが待っていれば、キーを消費せず
   非zero先読みバイトを答えてINPUTを同じ打鍵で開始させる
   (gas31カーソル/DEL方式の一般化)。INPUTループがscan付き
   キーを直接消費するので、旧CONの定義展開・先読み吸い込み
   で修飾/scanが失われない。ascii=0トグルと未定義キーは
   従来通り旧CONへ委譲する (gas29凍結の前例に注意)。 */
	jbsr	kb_peek_match
	tst.w	%d0
	jge	L_nd_kb_peek
	cmpi.w	#-2,%d0
	jne	L_nd_orig
L_nd_kb_peek:
	tst.w	%d0
	jne	L_nd_kb_ans
	tst.b	%d1		/* ascii=0 toggle: delegate as gas31 */
	jeq	L_nd_orig
L_nd_kb_ans:
	move.b	%d1,13(%a5)
	tst.b	%d1
	jne	L_nd_kb_done
	move.b	#1,13(%a5)	/* ascii=0 defined key: dummy peek */
L_nd_kb_done:
	clr.w	%d0
	jra	intr_exit
L_nd_cursor_peek:
	jbsr	query_pass_def	/* d0.b=定義先頭バイト */
	tst.b	pass_ok.l
	jeq	L_nd_orig	/* 取得失敗: 従来通り委譲 */
	move.b	%d0,13(%a5)
	clr.w	%d0
	jra	intr_exit
L_nd_orig:
	/* 0.2: ND_INPUT self peek, no old-CON delegate.
	   Delegating absorbs the waiting key into the old
	   CON buffer; the following INPUT self-read then
	   waits for the next key (first key lost/delayed).
	   Answer from _B_KEYSNS without consuming: ascii
	   as-is, cursor/DEL definition first byte, other
	   ascii=0 keys dummy 1 so INPUT starts this press.
	   Modifier/release events are consumed and re-peeked. */
	moveq.l	#8,%d2		/* consume bound */
L_nd_self_loop:
	moveq.l	#1,%d0		/* IOCS _B_KEYSNS */
	trap	#15
	tst.w	%d0
	jeq	L_nd_none
	move.w	%d0,%d1
	lsr.w	#8,%d1		/* scan */
	tst.b	%d0
	jne	L_nd_ascii
	cmpi.b	#0x70,%d1
	jcc	L_nd_consume	/* modifier/release */
	jbsr	set_pass_fno_cursor
	jne	L_nd_dummy
L_nd_def:
	jbsr	query_pass_def
	tst.b	pass_ok.l
	jeq	L_nd_dummy
	move.b	%d0,13(%a5)
	clr.w	%d0
	jra	intr_exit
L_nd_consume:
	tst.w	%d2
	jeq	L_nd_none
	subq.w	#1,%d2
	moveq.l	#0,%d0		/* IOCS _B_KEYINP: consume */
	trap	#15
	jra	L_nd_self_loop
L_nd_ascii:
	move.b	%d0,13(%a5)
	clr.w	%d0
	jra	intr_exit
L_nd_dummy:
	move.b	#1,13(%a5)
	clr.w	%d0
	jra	intr_exit
L_nd_none:
	clr.b	13(%a5)
	clr.w	%d0
	jra	intr_exit

cmd_input:
	jbsr	retq_pop
	jeq	L_in_out
	jbsr	return_input_byte
	clr.w	%d0
	jra	intr_exit
L_in_out:
	tst.w	out_len.l
	jeq	L_in_chk_fep
	movea.l	out_ptr.l,%a0
	move.b	(%a0)+,%d0
	jbsr	return_input_byte
	move.l	%a0,out_ptr.l
	subq.w	#1,out_len.l
	clr.w	%d0
	jra	intr_exit
L_in_chk_fep:
	tst.l	work_kmode.l
	jeq	L_in_off
	jbsr	empty_pass_peek
	jne	fep_input_loop
	jbsr	expand_pass_key
	jra	cmd_input
L_in_off:
/* gas32: FEP OFFでasciiのあるTOGGLEキーが待っていれば
   ここで消費してONにし、同じINPUT呼び出しでFEPループへ
   入る。旧CONへ委譲するとascii (CTRL+O等) がアプリへ
   渡ってしまう。ascii=0トグルは従来通り委譲。 */
L_in_off_self:
	/* 0.2: OFF CON INPUT self-read, no old-CON delegate.
	   Plain ascii returns 1 byte; cursor/DEL queue their
	   definition; toggle enters FEP loop in this call;
	   modifiers/releases are swallowed.  Unknown ascii=0
	   keys still delegate (fn-key definitions etc.). */
	jbsr	kb_peek_match
	tst.w	%d0
	jne	L_in_off_read
	tst.b	%d1
	jeq	L_in_off_read
	jbsr	get_key		/* hook toggles, ascii zeroed */
	tst.l	work_kmode.l
	jeq	L_in_off_self	/* toggled OFF: keep self-reading */
	jra	fep_input_loop
L_in_off_read:
	jbsr	get_key
	tst.l	work_kmode.l
	jne	fep_input_loop	/* toggled ON while waiting */
	tst.b	%d0
	jne	L_in_off_ascii
	move.w	%d0,%d1
	lsr.w	#8,%d1		/* scan */
	cmpi.b	#0x70,%d1
	jcc	L_in_off_self	/* modifier/release: swallow */
	move.l	%d0,-(%sp)
	jbsr	set_pass_fno_cursor
	jeq	L_in_off_def_pop
	move.l	(%sp)+,%d0
	jra	L_in_off_self	/* Stage3: unknown ascii=0 (XF etc.)
				   returns nothing in CON INPUT (fprobe 1);
				   consume and discard, no delegate */
L_in_off_def_pop:
	move.l	(%sp)+,%d0
L_in_off_def:
	jbsr	queue_pass_def
	jeq	cmd_input	/* retq serves definition bytes */
	jra	L_in_off_self	/* query failed: keep waiting */
L_in_off_ascii:
	jbsr	return_input_byte
	clr.w	%d0
	jra	intr_exit
drain_buf:
	.byte	0
	.balign	2

/* gas28: empty-input cursor/DEL passthrough (peek/wait).
   Poll _B_KEYSNS while input is empty (edit_len=0,
   rom_len=0, not converting, no pending byte).  If the
   waiting key is a cursor key (scan $3B-$3E) or DEL
   (scan $37), return Z=1 with pass_fno = _FNCKEY key
   number (DEL=24, UP=25, LEFT=26, RIGHT=27, DOWN=28);
   the caller delegates the unconsumed key to the old
   handler.  ascii $1C-$1F/$7F are also matched in case
   _B_KEYSNS return format differs from _B_KEYINP.
   Other keys: Z=0, handled by get_key as before.
   Clobbers d0/d1. */
/* gas31: d1=scan $3B-$3E -> pass_fno (LEFT=26, UP=25,
   RIGHT=27, DOWN=28).  Clobbers nothing else. */
set_pass_fno_cursor:
	/* scan d1 -> _FNCKEY fno for redefinable keys:
	   HOME36=31 DEL37=24 ROLLUP38=21 ROLLDOWN39=22
	   UNDO3A=32 LEFT3B=26 UP3C=25 RIGHT3D=27 DOWN3E=28
	   CLR3F=29 HELP54=30 INS5E=23 F1-F10 63-6C=1-10
	   (SHIFT+F1-F10 = 11-20, by SFTSNS bit0 at call time).
	   Z=1 mapped, Z=0 not.  Clobbers d0/a0. */
	lea.l	pass_scan_table.l,%a0
L_spfc_loop:
	move.b	(%a0)+,%d0
	jeq	L_spfc_no
	cmp.b	%d1,%d0
	jeq	L_spfc_yes
	addq.l	#1,%a0
	jra	L_spfc_loop
L_spfc_yes:
	moveq.l	#0,%d0
	move.b	(%a0),%d0
	cmpi.b	#10,%d0
	jhi	L_spfc_set	/* not F1-F10: no shift adjust */
	move.w	%d0,-(%sp)
	jbsr	get_sftsns
	move.l	%d0,-(%sp)	/* save SFTSNS: restoring fno
				   with move would overwrite CCR */
	move.w	4(%sp),%d0
	btst.b	#0,3(%sp)	/* SFTSNS low byte; memory btst is byte-only */
	jeq	L_spfc_set_pop
	addq.l	#6,%sp
	addi.w	#10,%d0	/* SHIFT+F1-F10: fno 11-20 */
	jra	L_spfc_set
L_spfc_set_pop:
	addq.l	#6,%sp
	jra	L_spfc_set
	/* (old fallthrough kept unreachable) */
L_spfc_set:
	move.w	%d0,pass_fno.l
	moveq.l	#0,%d0	/* Z=1 */
	rts
L_spfc_no:
	moveq.l	#1,%d0	/* Z=0 */
	rts
pass_scan_table:
	.byte	0x36,31,0x37,24,0x38,21,0x39,22,0x3a,32
	.byte	0x3b,26,0x3c,25,0x3d,27,0x3e,28,0x3f,29
	.byte	0x54,30,0x5e,23
	.byte	0x63,1,0x64,2,0x65,3,0x66,4,0x67,5
	.byte	0x68,6,0x69,7,0x6a,8,0x6b,9,0x6c,10,0
	.balign	2

empty_pass_wait:
	moveq.l	#1,%d1	/* 1 = wait for a key */
	jra	L_epw_common
empty_pass_peek:
	moveq.l	#0,%d1	/* 0 = do not wait (pre-drain check) */
L_epw_common:
	tst.l	conv_active.l
	jne	L_epw_no
	tst.w	edit_len.l
	jne	L_epw_no
	tst.w	rom_len.l
	jne	L_epw_no
	tst.b	pending_flag.l
	jne	L_epw_no
L_epw_poll:
	move.w	%d1,-(%sp)
	move.l	%a5,-(%sp)	/* gas31: ND_INPUT経路でもa5を守る */
	moveq.l	#1,%d0	/* IOCS _B_KEYSNS */
	trap	#15
	movea.l	(%sp)+,%a5
	move.w	(%sp)+,%d1
	tst.w	%d0
	jne	L_epw_classify
	tst.b	%d1
	jne	L_epw_poll	/* no key: wait (wait mode only) */
	jra	L_epw_no
L_epw_classify:
/* gas34: defined-key check before passthrough classification.
   A waiting key that matches a function valid in the current
   state (TOGGLE_FEP=CTRL+BACKSLASH ascii $1C, a user-defined
   cursor-key function, ...) is not a passthrough target.
   Cursor LIST_* keys match only in list state, so in empty
   input they report -2 and still pass through as before. */
	move.w	%d0,%d2		/* key word (kb_match_key keeps d2) */
	jbsr	kb_match_key	/* d0=func / -1 / -2 */
	tst.w	%d0
	jge	L_epw_no	/* defined & valid here: no pass */
	move.w	%d2,%d0
	move.w	%d0,%d1
	lsr.w	#8,%d1	/* scan */
L_epw_map:	/* F1-F10 also pass while ON (ASK68K) */
	jbsr	set_pass_fno_cursor
	jeq	L_epw_yes	/* redefinable key: passthrough */
	move.w	%d2,%d0	/* restore key word for ascii classify */
/* gas34: ascii classification only for scan-less bytes.
   A scan key that is not cursor/DEL must not be classified
   by its ascii byte: CTRL+BACKSLASH is scan $0E ascii $1C
   and was misread as RIGHT (definition expansion queued,
   toggle fired in get_key: double action). */
	tst.b	%d1
	jne	L_epw_no
	cmpi.b	#0x7f,%d0	/* DEL (ascii) */
	jeq	L_epw_del
	cmpi.b	#0x1c,%d0	/* RIGHT (ascii) */
	jeq	L_epw_right
	cmpi.b	#0x1d,%d0	/* LEFT (ascii) */
	jeq	L_epw_left
	cmpi.b	#0x1e,%d0	/* UP (ascii) */
	jeq	L_epw_up
	cmpi.b	#0x1f,%d0	/* DOWN (ascii) */
	jeq	L_epw_down
	jra	L_epw_no
L_epw_del:
	move.w	#24,pass_fno.l
	jra	L_epw_yes
L_epw_up:
	move.w	#25,pass_fno.l
	jra	L_epw_yes
L_epw_left:
	move.w	#26,pass_fno.l
	jra	L_epw_yes
L_epw_right:
	move.w	#27,pass_fno.l
	jra	L_epw_yes
L_epw_down:
	move.w	#28,pass_fno.l
L_epw_yes:
	moveq.l	#0,%d0	/* Z=1: passthrough target (unconsumed) */
	rts
L_epw_no:
	moveq.l	#1,%d0	/* Z=0 */
	rts

/* gas29: expand the cursor/DEL key definition ourselves.
   Query the current definition string via the old
   _FNCKEY handler (MD=0 get; FNO 24-28, 6-byte buffer,
   5 bytes + $00; argument layout (a6)=MODE.w,
   2(a6)=BUFFER.l per doscall.txt), consume the waiting
   scan key with get_key, and queue the definition
   bytes in out_buf/out_len.  Both paths already serve
   out_len one byte per INPUT / MD=0 call and MD=1 peek
   reports out_ptr, so multi-byte definitions (ED.X
   DEL=ESC $18) reach the app intact and in order,
   with no old-CON buffer involvement and no byte
   counting to desync.  All registers preserved across
   the old handler call (a5/a6 included; gas28 did not
   preserve a5).  Returns Z=1 on success (out_len>0),
   Z=0 on failure with the key still unconsumed, so the
   caller can fall back to delegating it (gas26). */
/* scanなし定義先頭バイト (d0.b) を空入力で素通しする際、
   定義の残りバイト数を pend_def_remain に記録する。DEL/カーソル
   定義 (FNO 24-28) のうち先頭バイトが一致するものの最大長-1。
   一致が無く先頭が ESC/カーソルascii ($1B-$1F) なら既定1
   (2バイト定義想定。左定義 $1F $28 がこれ)。
   それ以外 (BS $08等) は記録しない (0)。
   d0-d7/a0-a6 保存 (query_pass_defがpass_fno/fnckey_bufを
   書き換えるが、素通し返却直前で展開処理中ではない)。 */
arm_pend_def:
	movem.l	%d0-%d7/%a0-%a6,-(%sp)
	move.b	%d0,%d7		/* head byte */
	clr.b	pend_def_remain.l
	move.w	#24,%d6		/* FNO 24-28 */
L_apd_loop:
	move.w	%d6,pass_fno.l
	jbsr	query_pass_def
	tst.b	pass_ok.l
	jeq	L_apd_next
	cmp.b	fnckey_buf.l,%d7
	jne	L_apd_next
	move.w	pass_def_len.l,%d0
	subq.w	#1,%d0
	cmp.b	pend_def_remain.l,%d0
	jls	L_apd_next
	move.b	%d0,pend_def_remain.l
L_apd_next:
	addq.w	#1,%d6
	cmpi.w	#28,%d6
	jls	L_apd_loop
	tst.b	pend_def_remain.l
	jne	L_apd_done
	cmpi.b	#0x1b,%d7
	jcs	L_apd_done
	cmpi.b	#0x1f,%d7
	jhi	L_apd_done
	move.b	#1,pend_def_remain.l
L_apd_done:
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
	rts

/* gas31: query the definition for pass_fno via the old
   _FNCKEY handler.  On success pass_ok=1, d0.b = first
   definition byte, pass_def_len = length (1-31; FNO 1-20 definitions
   are up to 31 bytes + $00, FNO 21-32 up to 5 + $00), and
   fnckey_buf holds the bytes.  Preserves d1-d7/a0-a6
   (a5 request packet included).  Does not consume
   any key, so cmd_nd_input can peek with it. */
pack_pass_def:
	moveq.l	#0,%d0
	move.b	fnckey_buf+1.l,%d0
	lsl.w	#8,%d0
	move.b	fnckey_buf.l,%d0
	rts
query_pass_def:
	movem.l	%d1-%d7/%a0-%a6,-(%sp)
	clr.b	pass_ok.l
	clr.w	pass_def_len.l
L_qpd_query:
	/* Query via the CURRENT _FNCKEY vector (DOS trap), not
	   old_ff21: HISTORY.X/em.x installed after MoFEP set
	   their definitions through their own _ff21 hook, and
	   bypassing it reads stale Human defaults (DIR strings). */
	lea.l	fnckey_buf.l,%a1
	moveq.l	#7,%d1	/* clear 32 bytes: FNO 1-20 buffer size */
L_qpd_clr:
	clr.l	(%a1)+
	dbra	%d1,L_qpd_clr.l
	pea.l	fnckey_buf.l	/* BUFFER */
	move.w	pass_fno.l,-(%sp)	/* MODE = MD(0)<<8 | FNO */
	.word	0xff21	/* DOS _FNCKEY via current vector */
	addq.l	#6,%sp
	tst.l	%d0
	jne	L_qpd_done	/* query failed */
	lea.l	fnckey_buf.l,%a1
	moveq.l	#0,%d1	/* definition length */
L_qpd_len:
	cmpi.w	#31,%d1
	jcc	L_qpd_have
	tst.b	(%a1,%d1.w)
	jeq	L_qpd_have
	addq.w	#1,%d1
	jra	L_qpd_len
L_qpd_have:
	tst.w	%d1
	jeq	L_qpd_done	/* empty definition */
	/* $FE-prefixed definition: $FE + 7-byte display label
	   + key data (manual format).  Queue key data only,
	   from offset 8. */
	cmpi.b	#0xfe,fnckey_buf.l
	jne	L_qpd_set
	cmpi.w	#8,%d1
	jls	L_qpd_done
	lea.l	fnckey_buf.l,%a1
	subq.w	#8,%d1
	moveq.l	#0,%d3
L_qpd_mv:
	cmp.w	%d1,%d3
	jcc	L_qpd_set
	move.b	8(%a1,%d3.w),(%a1,%d3.w)
	addq.w	#1,%d3
	jra	L_qpd_mv
L_qpd_set:
	move.w	%d1,pass_def_len.l
	move.b	#1,pass_ok.l
L_qpd_done:
	movem.l	(%sp)+,%d1-%d7/%a0-%a6
	tst.b	pass_ok.l
	jne	L_qpd_yes
	moveq.l	#1,%d0	/* Z=0: failure */
	rts
L_qpd_yes:
	moveq.l	#0,%d0
	move.b	fnckey_buf.l,%d0	/* first byte (nonzero).
	   Success is reported via pass_ok, not Z, because
	   d0.b carries the byte. */
	rts

/* gas31: queue the definition for pass_fno into
   out_buf/out_len without consuming a key (caller
   already consumed the scan key via get_key).
   Returns Z=1 on success.  Preserves d1-d7/a0-a6. */
queue_pass_def:
	tst.b	pass_ok.l
	jne	L_qdef_cached	/* peek query cache: re-query after
				   consuming the key may truncate */
	jbsr	query_pass_def
	tst.b	pass_ok.l
	jeq	L_qdef_no
L_qdef_cached:
	movem.l	%d1-%d2/%a1-%a2,-(%sp)
	move.w	pass_def_len.l,%d1
	lea.l	fnckey_buf.l,%a1
	lea.l	out_buf.l,%a2
	move.w	%d1,%d2
	subq.w	#1,%d2
L_qdef_copy:
	move.b	(%a1)+,(%a2)+
	dbra	%d2,L_qdef_copy.l
	move.w	%d1,out_len.l
	lea.l	out_buf.l,%a2
	move.l	%a2,out_ptr.l
	movem.l	(%sp)+,%d1-%d2/%a1-%a2
	jbsr	retq_push_out
	clr.b	pass_ok.l
	moveq.l	#0,%d0	/* Z=1: queued in retq */
	rts
L_qdef_no:
	moveq.l	#1,%d0	/* Z=0: failure */
	rts

expand_pass_key:
	jbsr	query_pass_def
	tst.b	pass_ok.l
	jne	L_epk_yes
	movem.l	%d1-%d7/%a0-%a6,-(%sp)
	jbsr	get_key
	movem.l	(%sp)+,%d1-%d7/%a0-%a6
	moveq.l	#0,%d0
	rts
L_epk_yes:
/* consume the waiting cursor/DEL key (pending_flag is
   0 here, so get_key is _B_KEYINP; queue FIFO means it
   is the key empty_pass_* classified) */
	movem.l	%d1-%d7/%a0-%a6,-(%sp)
	jbsr	get_key
	movem.l	(%sp)+,%d1-%d7/%a0-%a6
/* fnckey_buf/pass_def_len survive get_key (hook only
   toggles FEP on Ctrl+XF1, which this key is not) */
	jbsr	queue_pass_def
	rts
L_epk_no:
	moveq.l	#1,%d0	/* Z=0: failure, key unconsumed */
	rts
pass_fno:	.word	0
pass_ok:	.byte	0
	.balign	2
pass_def_len:	.word	0
fnckey_buf:	.space	32	/* FNO 1-20: 31 bytes + $00 */
	.balign	2
/* ---------- gas32: keybind table helpers ----------
   Table layout (mofep_keybind.c): kb_slots[func][slot],
   4 bytes each {mod, kind, scan, ascii}; func 0 = TOGGLE_FEP.
   c_kb_match(key, sftsns, state) -> func id / -1 / -2. */

/* call_c_kb_match: d0=key, d1=sftsns, d2=state -> d0=func.
   Preserves d1-d7/a0-a6.  Dedicated C stack, no DOS calls. */
call_c_kb_match:
	movem.l	%d1-%d7/%a0-%a6,-(%sp)
	move.l	%sp,c_call_save_sp.l
	lea.l	c_stack_top.l,%sp
	move.l	%d2,-(%sp)
	move.l	%d1,-(%sp)
	move.l	%d0,-(%sp)
	jsr	c_kb_match.l
	lea.l	12(%sp),%sp
	movea.l	c_call_save_sp.l,%sp
	movem.l	(%sp)+,%d1-%d7/%a0-%a6
	rts

/* kb_match_key: d0=key word -> d0=func id / -1 / -2.
   Preserves d1-d7/a0-a6.  State from conv_active/conv_list.
   Scan-less pending bytes pass sftsns=0 (ascii decides). */
kb_match_key:
	movem.l	%d1-%d2,-(%sp)
	move.w	%d0,%d2
	lsr.w	#8,%d2
	jeq	L_kmk_pending
	move.l	%d0,-(%sp)
	jbsr	get_sftsns
	move.l	%d0,%d1
	move.l	(%sp)+,%d0
	jra	L_kmk_state
L_kmk_pending:
	moveq.l	#0,%d1
L_kmk_state:
	moveq.l	#0,%d2		/* state 0: input */
	tst.l	conv_active.l
	jeq	L_kmk_call
	moveq.l	#1,%d2		/* state 1: converting */
	tst.l	conv_list.l
	jeq	L_kmk_call
	moveq.l	#2,%d2		/* state 2: candidate list */
L_kmk_call:
	jbsr	call_c_kb_match
	movem.l	(%sp)+,%d1-%d2
	rts

/* kb_peek_match: peek waiting key with _B_KEYSNS (no consume).
   -> d0=func id / -1 (no key or no match) / -2, d1=key word.
   Preserves d2-d7/a0-a6 (a5 request packet included). */
kb_peek_match:
	movem.l	%d2-%d7/%a0-%a6,-(%sp)
	moveq.l	#1,%d0		/* IOCS _B_KEYSNS */
	trap	#15
	move.w	%d0,%d1
	jeq	L_kpm_none
	jbsr	kb_match_key	/* d0=key -> d0=func, d1 preserved?
				   kb_match_key preserves d1-d7 */
	jra	L_kpm_done
L_kpm_none:
	moveq.l	#-1,%d0
	moveq.l	#0,%d1
L_kpm_done:
	movem.l	(%sp)+,%d2-%d7/%a0-%a6
	rts

/* kb_toggle_check: d0=key word -> Z=1 if it matches a
   TOGGLE_FEP slot (exact modifier).  For h_keyinp; scans
   the table directly instead of calling C from the hook.
   Preserves d1-d7/a0-a6. */
kb_toggle_check:
	movem.l	%d1-%d3/%a0,-(%sp)
	move.w	%d0,%d3		/* key */
	jbsr	get_sftsns
	moveq.l	#0,%d1		/* mod: 0 none, 1 CTRL, 2 SHIFT */
	btst.l	#1,%d0
	jeq	L_ktc_noctrl
	addq.l	#1,%d1
L_ktc_noctrl:
	btst.l	#0,%d0
	jeq	L_ktc_noshift
	addq.l	#2,%d1
L_ktc_noshift:
	cmpi.l	#3,%d1
	jeq	L_ktc_no	/* CTRL+SHIFT: never matches */
	lea.l	kb_slots.l,%a0
	moveq.l	#2,%d2		/* 3 slots */
L_ktc_loop:
	tst.b	1(%a0)		/* kind */
	jeq	L_ktc_next
	cmp.b	(%a0),%d1	/* mod exact */
	jne	L_ktc_next
	move.w	%d3,%d0
	lsr.w	#8,%d0		/* scan */
	cmp.b	2(%a0),%d0
	jeq	L_ktc_yes
L_ktc_next:
	addq.l	#4,%a0
	dbra	%d2,L_ktc_loop.l
L_ktc_no:
	movem.l	(%sp)+,%d1-%d3/%a0
	moveq.l	#1,%d0		/* Z=0 */
	rts
L_ktc_yes:
	movem.l	(%sp)+,%d1-%d3/%a0
	moveq.l	#0,%d0		/* Z=1 */
	rts

/* kb_is_ctrl: d6=key word -> Z=0 if CTRL held with a scan
   key, Z=1 otherwise (pending bytes count as not-CTRL, so
   fixed ENTER/BS/ESC handling applies to them).
   Preserves d0-d7/a0-a6 except CCR. */
kb_is_ctrl:
	movem.l	%d0-%d1,-(%sp)
	move.w	%d6,%d0
	lsr.w	#8,%d0
	jeq	L_kic_no
	jbsr	get_sftsns
	btst.l	#1,%d0
	jne	L_kic_yes
L_kic_no:
	movem.l	(%sp)+,%d0-%d1
	moveq.l	#0,%d0		/* Z=1: not CTRL */
	rts
L_kic_yes:
	movem.l	(%sp)+,%d0-%d1
	moveq.l	#1,%d0		/* Z=0: CTRL */
	rts

get_key:
L_gk_pending:
	tst.b	pending_flag.l
	jeq	L_gk_keyinp
	clr.b	pending_flag.l
	moveq.l	#0,%d0
	move.b	pending_byte.l,%d0
	rts
L_gk_keyinp:
	moveq.l	#0,%d0	/* IOCS _B_KEYINP (no hook) */
	trap	#15
	/* toggle detection, formerly h_keyinp hook */
	movem.l	%d1-%d2/%a0,-(%sp)
	move.l	%d0,%d2		/* key word */
	tst.b	kc_swallow_no_toggle.l	/* swallow read in
					   kc_chain_input; do not let the
					   stale toggle key re-toggle kmode */
	jne	L_hk_done	/* return key as-is */
	jbsr	kb_toggle_check	/* gas32: table-driven toggle */
	jne	L_hk_done	/* not toggle: return key as-is */
	tst.l	work_kmode.l
	jne	L_hk_off
	move.l	#1,work_kmode.l
	bsr.w	save_fnkey_mode
	bsr.w	draw_sysline
	jra	L_hk_consume
L_hk_off:
	clr.l	conv_active.l
	clr.l	work_kmode.l
	clr.w	edit_len.l
	clr.b	edit_buf.l
	clr.w	rom_len.l
	clr.b	rom_buf.l
	bsr.w	restore_fnkey	/* ユーザー操作OFF時のみCONCTRLで復元 */
L_hk_consume:
/* gas32: toggle key is not passed to the application.
   Zero the ascii byte (CTRL+letter etc.); the scan byte
   remains so our own loops can recognise and consume it.
   Ascii=0 toggle keys (CTRL+XF1 default) are unchanged. */
	move.l	%d2,%d0
	andi.w	#0xff00,%d0
	jra	L_hk_ret
L_hk_done:
	move.l	%d2,%d0
L_hk_ret:
	movem.l	(%sp)+,%d1-%d2/%a0
	rts

check_ctrl:
	moveq.l	#2,%d0	/* IOCS _B_SFTSNS */
	trap	#15
	btst.l	#1,%d0	/* CTRL */
	rts

get_sftsns:
	moveq.l	#2,%d0	/* IOCS _B_SFTSNS: bit0=SHIFT bit1=CTRL bit2=OPT.1 bit3=OPT.2 (実機確認済み) */
	trap	#15
	rts

/* edit_buf末尾の1文字を削除 (gas17)。半角カナ/ASCIIは1バイト、
   全角は2バイト。先頭から走査して最終文字の開始位置を求める
   (SJIS第2バイトが半角カナ範囲と重なるため末尾だけでは判定不可) */
bs_delete_last:
	tst.w	edit_len.l
	jeq	L_bdl_done
	lea.l	edit_buf.l,%a0
	moveq.l	#0,%d0	/* 走査位置 */
	moveq.l	#0,%d1	/* 最終文字の開始位置 */
L_bdl_loop:
	cmp.w	edit_len.l,%d0
	jcc	L_bdl_cut
	move.w	%d0,%d1
	moveq.l	#0,%d2
	move.b	(%a0,%d0.w),%d2
	cmpi.b	#0x81,%d2
	jcs	L_bdl_1
	cmpi.b	#0x9f,%d2
	jls	L_bdl_2
	cmpi.b	#0xe0,%d2
	jcs	L_bdl_1
	cmpi.b	#0xfc,%d2
	jhi	L_bdl_1
L_bdl_2:
	addq.w	#2,%d0
	jra	L_bdl_loop
L_bdl_1:
	addq.w	#1,%d0
	jra	L_bdl_loop
L_bdl_cut:
	move.w	%d1,edit_len.l
	clr.b	(%a0,%d1.w)
L_bdl_done:
	rts

/* C変換アクション呼び出し: d0=action -> d0=結果。d1-d7/a0-a6保存。
   専用Cスタック32KBへ切り替える。DOSコールは発行しない。 */
call_c_conv:
	movem.l	%d1-%d7/%a0-%a6,-(%sp)
	move.l	%sp,c_call_save_sp.l
	lea.l	c_stack_top.l,%sp
	pea.l	out_buf.l
	pea.l	edit_buf.l
	move.l	%d0,-(%sp)
	jsr	c_conv_action.l
	lea.l	12(%sp),%sp
	movea.l	c_call_save_sp.l,%sp
	movem.l	(%sp)+,%d1-%d7/%a0-%a6
	rts
c_call_save_sp:	.long	0

/* 未確定ローマ字をedit_buf末尾へ確定して追記 (変換開始前処理) */
flush_rom_to_edit:
	tst.w	rom_len.l
	jeq	L_frte_done
	cmpi.w	#238,edit_len.l
	jcc	L_frte_done	/* edit_buf溢れ回避 (この場合は変換対象外に残る) */
	lea.l	edit_buf.l,%a1
	move.w	edit_len.l,%d0
	adda.w	%d0,%a1
	clr.w	out_len.l
	bsr.w	flush_romaji_to_out
	move.w	out_len.l,%d0
	add.w	%d0,edit_len.l
	clr.w	out_len.l
	clr.w	rom_len.l
	clr.b	rom_buf.l
L_frte_done:
	rts

/* ---------- キー入力ループ・ローマ字かな変換・キーハンドラ */

fep_input_loop:
	bsr.w	draw_sysline
	tst.b	pending_flag.l
	jne	L_fep_getkey
	jbsr	empty_pass_wait
	jne	L_fep_getkey
	jbsr	expand_pass_key
	jra	cmd_input
L_fep_getkey:
	jbsr	get_key
	tst.w	%d0
	jeq	fep_input_loop	/* key 0: discard */
	move.w	%d0,%d6		/* key word */
/* 定義展開の続き素通し (kc_getkeyと対) */
	tst.b	pend_def_remain.l
	jeq	L_fep_pdr_done
	move.w	%d6,%d1
	lsr.w	#8,%d1
	jne	L_fep_pdr_clear
	tst.l	conv_active.l
	jne	L_fep_pdr_clear
	move.w	edit_len.l,%d1
	add.w	rom_len.l,%d1
	jne	L_fep_pdr_clear
	subq.b	#1,pend_def_remain.l
	move.w	%d6,%d0
	jbsr	return_input_byte
	clr.w	%d0
	jmp	intr_exit.l
L_fep_pdr_clear:
	clr.b	pend_def_remain.l
L_fep_pdr_done:
/* gas32: table-driven dispatch (mofep_keybind.c) */
	jbsr	kb_match_key	/* d0=func / -1 / -2 */
	move.w	%d0,%d7
	tst.w	%d0
	jeq	L_fep_toggle_key	/* func 0 */
	jbsr	kb_is_ctrl	/* d6=key; Z=1: not CTRL */
	jne	L_fep_dispatch	/* CTRL keys: fixed keys skipped */
	move.w	%d6,%d0		/* fixed handlers expect d0=key */
	cmpi.b	#0x0d,%d6
	jeq	on_enter_key	/* fixed ENTER (SHIFT: first seg) */
/* gas34: ESC via CANCEL_CONVERSION table (see KEYCTRL) */
	move.w	%d6,%d1
	lsr.w	#8,%d1
	cmpi.b	#0x37,%d1
	jeq	on_bs_key	/* fixed DEL (d1=scan, d0=key) */
	cmpi.b	#0x08,%d6
	jeq	on_bs_key	/* fixed BS */
	cmpi.b	#0x7f,%d6
	jeq	on_bs_key
L_fep_dispatch:
	tst.w	%d7
	jlt	L_fep_nomatch	/* -1 fallback / -2 discard */
	cmpi.w	#1,%d7
	jeq	L_cnv_start	/* CONVERT (d6=key) */
	cmpi.w	#2,%d7
	jeq	L_fep_act1	/* NEXT_CANDIDATE */
	cmpi.w	#3,%d7
	jeq	L_fep_act2	/* PREV_CANDIDATE */
	cmpi.w	#4,%d7
	jeq	L_fep_act3	/* PREV_SEGMENT */
	cmpi.w	#5,%d7
	jeq	L_fep_act4	/* NEXT_SEGMENT */
	cmpi.w	#6,%d7
	jeq	L_fep_act5	/* SHRINK_SEGMENT */
	cmpi.w	#7,%d7
	jeq	L_fep_act6	/* EXTEND_SEGMENT */
	cmpi.w	#8,%d7
	jeq	L_fep_commit_key	/* COMMIT */
	cmpi.w	#9,%d7
	jeq	L_fep_act9	/* COMMIT_FIRST_SEGMENT */
	cmpi.w	#10,%d7
	jeq	L_fep_force10	/* FORCE_HIRAGANA */
	cmpi.w	#11,%d7
	jeq	L_fep_force11	/* FORCE_KATAKANA */
	cmpi.w	#12,%d7
	jeq	L_fep_force12	/* FORCE_HALFWIDTH */
	cmpi.w	#13,%d7
	jeq	L_fep_force13	/* FORCE_ROMAJI */
	cmpi.w	#14,%d7
	jeq	L_fep_act17	/* LIST_PREV */
	cmpi.w	#15,%d7
	jeq	L_fep_act19	/* LIST_NEXT */
	cmpi.w	#16,%d7
	jeq	L_fep_act18	/* LIST_PREV_PAGE */
	cmpi.w	#17,%d7
	jeq	L_fep_act20	/* LIST_NEXT_PAGE */
	cmpi.w	#18,%d7
	jeq	L_fep_cancel_key /* CANCEL_CONVERSION (gas34) */
	jra	fep_input_loop
L_fep_nomatch:
	cmpi.w	#-2,%d7
	jne	L_fep_nomatch_esc
	tst.l	conv_active.l
	jne	L_fep_nomatch_m2
	cmpi.b	#0x01,%d6
	jcs	L_fep_nomatch_m2
	cmpi.b	#0x1a,%d6
	jhi	L_fep_nomatch_m2
	jbsr	kb_is_ctrl
	jeq	L_fep_nomatch_m2
	move.w	%d6,%d0
	andi.w	#0x00ff,%d0
	jbsr	return_input_byte
	clr.w	%d0
	jmp	intr_exit.l
L_fep_nomatch_m2:
/* scanなしカーソルascii ($1C-$1F) の-2読み捨てで
   定義の続きだけが再解釈される問題 (KEYCTRL経路
   L_kc_nomatchと対)。空入力・非変換中ならarmして素通し。 */
	move.w	%d6,%d1
	lsr.w	#8,%d1
	jne	fep_input_loop	/* scan付き: 従来通り読み捨て */
	cmpi.b	#0x1c,%d6
	jcs	fep_input_loop
	cmpi.b	#0x1f,%d6
	jhi	fep_input_loop
	tst.l	conv_active.l
	jne	fep_input_loop
	move.w	edit_len.l,%d1
	add.w	rom_len.l,%d1
	jne	fep_input_loop	/* 入力あり: 読み捨て */
	move.w	%d6,%d0
	jbsr	arm_pend_def	/* arm definition tail */
	move.w	%d6,%d0
	jbsr	return_input_byte	/* 空: $1C-$1Fをアプリへ */
	clr.w	%d0
	jmp	intr_exit.l
L_fep_nomatch_esc:
/* gas34: unmatched real ESC key = ordinary key (see
   L_kc_nomatch).  Scan-less ESC falls through. */
	cmpi.b	#0x1b,%d6
	jne	L_fep_nomatch2
	move.w	%d6,%d1
	lsr.w	#8,%d1
	jeq	L_fep_nomatch2
	tst.l	conv_active.l
	jne	fep_input_loop
	move.w	%d6,%d0
	jra	L_fep_esc	/* legacy input-state ESC handling */
L_fep_nomatch2:
	tst.l	conv_active.l
	jne	L_fep_nomatch2_old
	move.w	%d6,%d1
	lsr.w	#8,%d1
	cmpi.b	#0x63,%d1
	jcs	L_fep_ctrl_pass
	cmpi.b	#0x6c,%d1
	jhi	L_fep_ctrl_pass
	jbsr	set_pass_fno_cursor
	jne	fep_input_loop
	clr.b	pass_ok.l
	jbsr	queue_pass_def
	jeq	cmd_input
	jra	fep_input_loop
L_fep_ctrl_pass:
	jbsr	kb_is_ctrl
	jeq	L_fep_nomatch2_old
	move.w	%d6,%d0
	andi.w	#0x00ff,%d0
	jeq	L_fep_nomatch2_old
	jbsr	return_input_byte
	clr.w	%d0
	jmp	intr_exit.l
L_fep_nomatch2_old:
	move.w	%d6,%d0
/* gas21: カーソルキー (scan $3B-$3E) は変換中のみ候補一覧操作
   (action 17-20)。gas24: 空入力時はループ先頭で旧CONへ
   委譲済み。入力がある時は従来通り読み捨て/通常処理 */
	move.w	%d0,%d1
	lsr.w	#8,%d1
	cmpi.b	#0x3b,%d1
	jcs	L_fep_not_cursor
	cmpi.b	#0x3e,%d1
	jhi	L_fep_not_cursor
	tst.l	conv_active.l
	jne	fep_input_loop	/* gas32: list ops via table */
/* gas27: 空入力ならasciiバイト ($1C-$1F) をアプリへ返し
   (_GETS等の行編集が解釈する)、入力がある時は読み捨てる
   (入力文字化して全角スペースになるのを防ぐ、gas25) */
	move.w	edit_len.l,%d2
	add.w	rom_len.l,%d2
	jne	fep_input_loop
/* gas31: 空入力で消費済みのカーソルキーは定義をキューして
   返す (asciiが$00の場合は従来$00を返して無反応だった) */
	jbsr	set_pass_fno_cursor	/* d1=scan $3B-$3E */
	move.l	%d0,-(%sp)
	jbsr	queue_pass_def
	jeq	L_fep_cursor_def_ok
	move.l	(%sp)+,%d0
	jra	fep_input_loop	/* empty definition: discard */
L_fep_cursor_def_ok:
	move.l	(%sp)+,%d0
	jra	cmd_input	/* out_len serves the bytes */
L_fep_not_cursor:
/* gas27: scanなしpending asciiカーソル ($1C-$1F) の振り分け
   (KEYCTRL経路kc_not_cursorと対。drainで吸い込まれた
   カーソルキーの回収) */
	tst.b	%d1
	jne	L_fep_not_cursor2
	cmpi.b	#0x1c,%d0
	jcs	L_fep_not_cursor2
	cmpi.b	#0x1f,%d0
	jhi	L_fep_not_cursor2
	tst.l	conv_active.l
	jne	fep_input_loop	/* gas32: list ops via table */
	move.w	edit_len.l,%d1
	add.w	rom_len.l,%d1
	jne	fep_input_loop	/* 入力あり: 読み捨て */
	jbsr	arm_pend_def	/* arm definition tail */
	jbsr	return_input_byte	/* 空: $1C-$1Fをアプリへ */
	clr.w	%d0
	jmp	intr_exit.l
L_fep_act17:
	moveq.l	#17,%d0
	jra	L_fep_act
L_fep_act18:
	moveq.l	#18,%d0
	jra	L_fep_act
L_fep_act19:
	moveq.l	#19,%d0
	jra	L_fep_act
L_fep_not_cursor2:
	cmpi.b	#0x37,%d1	/* gas22: DELキー (scan $37) */
	beq.w	on_bs_key
	tst.b	%d0
	jeq	fep_input_loop	/* asciiなし(修飾キー等)は読み捨て */
	cmpi.b	#0x08,%d0	/* BS */
	beq.w	on_bs_key
	cmpi.b	#0x7f,%d0	/* DEL (ascii。drain回収バイト用) */
	beq.w	on_bs_key
/* gas31: drain回収した展開バイトは空入力時に素通し
   (KEYCTRL経路と対。ESC+$18等の分断防止) */
	tst.b	%d1		/* scanなし (pending) のみ */
	jne	L_fep_not_pendctl
	cmpi.b	#0x20,%d0
	jcc	L_fep_not_pendctl
	tst.l	conv_active.l
	jne	fep_input_loop
	move.w	edit_len.l,%d2
	add.w	rom_len.l,%d2
	jne	fep_input_loop
	jbsr	arm_pend_def	/* arm definition tail */
	jbsr	return_input_byte	/* 空: そのままアプリへ */
	clr.w	%d0
	jmp	intr_exit.l
L_fep_not_pendctl:
	jbsr	kb_is_ctrl
	jne	fep_input_loop
	tst.l	conv_active.l
	jeq	L_fep_normal_char
	jbsr	commit_all_queue
L_fep_normal_char:
	move.w	%d6,%d0
	jbsr	process_input_char
	jra	fep_input_loop
L_fep_cancel_key:	/* CANCEL_CONVERSION (gas34, d6=key) */
	tst.l	conv_active.l
	jne	L_fep_cancel
	cmpi.b	#0x1b,%d6
	jne	fep_input_loop	/* 入力中CTRL+G等は読み捨て */
	move.w	%d6,%d0
	jra	L_fep_esc	/* 入力中ESCは従来動作 */
L_fep_esc:
	tst.l	conv_active.l
	jne	L_fep_cancel
/* gas31: 空入力時のESC (展開先頭バイト含む) はアプリへ
   素通し。入力がある時は従来動作 */
	move.w	edit_len.l,%d2
	add.w	rom_len.l,%d2
	jne	L_fep_esc_input
	move.w	%d6,%d1
	lsr.w	#8,%d1
	jne	L_fep_esc_ret	/* 実ESCキー */
	jbsr	arm_pend_def	/* scanなしESC */
L_fep_esc_ret:
	jbsr	return_input_byte	/* d0.b = ESC */
	clr.w	%d0
	jmp	intr_exit.l
L_fep_esc_input:
	jra	L_fep_esc_ret	/* ASK68K: ESC passes with input too */
L_fep_cancel:
	moveq.l	#7,%d0	/* 変換キャンセル、かなに戻る */
	jbsr	call_c_conv
	move.w	%d0,edit_len.l
	clr.w	rom_len.l
	clr.b	rom_buf.l
	jra	fep_input_loop
L_fep_toggle_key:
/* gas32: toggle consumed by hook (OFF already) or pending
   ascii toggle: L_fep_off clears state and delegates. */
	jra	L_fep_off
L_fep_act1:
	moveq.l	#1,%d0
	jra	L_fep_act
L_fep_act2:
	moveq.l	#2,%d0
	jra	L_fep_act
L_fep_act3:
	moveq.l	#3,%d0
	jra	L_fep_act
L_fep_act4:
	moveq.l	#4,%d0
	jra	L_fep_act
L_fep_act5:
	moveq.l	#5,%d0
	jra	L_fep_act
L_fep_act6:
	moveq.l	#6,%d0
	jra	L_fep_act
L_fep_act9:
	moveq.l	#9,%d0
	jra	L_ent_conv
L_fep_act20:
	moveq.l	#20,%d0
	jra	L_fep_act
L_fep_commit_key:	/* COMMIT key: no SHIFT check */
	tst.l	conv_active.l
	jne	L_fep_commit_conv
	move.w	edit_len.l,%d0
	add.w	rom_len.l,%d0
	jeq	fep_input_loop	/* empty: no-op, no CR */
	jra	on_enter_key
L_fep_commit_conv:
	moveq.l	#8,%d0
	jra	L_ent_conv
L_fep_force10:
	tst.l	conv_active.l
	jne	L_fep_force10_conv
	moveq.l	#14,%d0
	jra	L_fep_forced_input
L_fep_force10_conv:
	moveq.l	#10,%d0
	jra	L_fep_act
L_fep_force11:
	tst.l	conv_active.l
	jne	L_fep_force11_conv
	moveq.l	#15,%d0
	jra	L_fep_forced_input
L_fep_force11_conv:
	moveq.l	#11,%d0
	jra	L_fep_act
L_fep_force12:
	tst.l	conv_active.l
	jne	L_fep_force12_conv
	moveq.l	#16,%d0
	jra	L_fep_forced_input
L_fep_force12_conv:
	moveq.l	#12,%d0
	jra	L_fep_act
L_fep_force13:	/* FORCE_ROMAJI (gas32) */
	tst.l	conv_active.l
	jne	L_fep_force13_conv
	moveq.l	#22,%d0
	jra	L_fep_forced_input
L_fep_force13_conv:
	moveq.l	#21,%d0
	jra	L_fep_act
L_fep_forced_input:	/* d0=action 14-16/22: edit_buf直接変換 */
	move.w	%d0,%d6
	jbsr	flush_rom_to_edit
	move.w	%d6,%d0
	jbsr	call_c_conv
	move.w	%d0,edit_len.l
	clr.w	rom_len.l
	clr.b	rom_buf.l
	jra	fep_input_loop
L_fep_act:
	jbsr	call_c_conv
	jra	fep_input_loop
L_fep_off:
	clr.l	conv_active.l
	clr.l	work_kmode.l
	clr.w	edit_len.l
	clr.b	edit_buf.l
	clr.w	rom_len.l
	clr.b	rom_buf.l
	/* 2026-12-22 fnkey修正: restore_fnkey一本化。状態2(復元/消去済み)では何もしない */
	jbsr	restore_fnkey
	jra	L_in_chk_fep

process_input_char:
	move.l	work_imode.l,%d1
	btst.l	#0,%d1	/* bit0 == 0 ならローマ字OFF(全角英字) */
	jne	L_pic_romaji
	bsr.w	ascii_to_zenkaku
	bsr.w	append_edit_word
	rts

L_pic_romaji:
/* gas25: 制御コード/非ASCIIは入力文字にしない。従来は
   ascii_to_zenkakuの対象外として全角スペース$8140が
   edit_bufに入り、空判定を妨げる空白らしき文字になった
   (ESC・TAB・特殊キーascii・残留バイト等) */
	cmpi.b	#0x20,%d0
	jcs	L_pic_done
	cmpi.b	#0x7e,%d0
	jhi	L_pic_done
	cmpi.w	#7,rom_len.l	/* rom_buf(8バイト)上限チェック */
	jcc	L_pic_done
	lea.l	rom_buf.l,%a0
	move.w	rom_len.l,%d1
	move.b	%d0,(%a0,%d1.w)
	addq.w	#1,%d1
	clr.b	(%a0,%d1.w)
	move.w	%d1,rom_len.l

L_pic_retry:
	bsr.w	lookup_romaji_table	/* d0: 1=確定, 0=途中, -1=不一致 */
	cmpi.w	#1,%d0
	jeq	L_pic_matched
	tst.w	%d0
	jeq	L_pic_done

	cmpi.w	#1,rom_len.l
	jeq	L_pic_reset_last
	lea.l	rom_buf.l,%a0
	move.b	(%a0),%d1
	move.b	%d1,%d2
	cmpi.b	#'A',%d2
	jcs	L_pic_lower1
	cmpi.b	#'Z',%d2
	jhi	L_pic_lower1
	addi.b	#0x20,%d2
L_pic_lower1:
	cmpi.b	#'n',%d2
	jeq	L_pic_emit_n
	move.b	1(%a0),%d3
	cmpi.b	#'A',%d3
	jcs	L_pic_lower2
	cmpi.b	#'Z',%d3
	jhi	L_pic_lower2
	addi.b	#0x20,%d3
L_pic_lower2:
	cmp.b	%d3,%d2	/* 連続子音 (kk, tt 等) */
	jeq	L_pic_emit_sokuon
	move.b	%d1,%d0
	bsr.w	ascii_to_zenkaku
	bsr.w	append_edit_word
	jra	L_pic_shift
L_pic_emit_n:
	move.w	#0x82F1,%d0	/* 「ん」確定 */
	bsr.w	append_edit_word
	jra	L_pic_shift
L_pic_emit_sokuon:
	move.w	#0x82C1,%d0	/* 「っ」確定 */
	bsr.w	append_edit_word
L_pic_shift:
/* 先頭1文字を落として残りを保持したまま左シフトし再評価 */
	lea.l	rom_buf.l,%a0
	move.w	rom_len.l,%d1
	subq.w	#1,%d1
	move.w	%d1,rom_len.l
	lea.l	1(%a0),%a1
	subq.w	#1,%d1
	jmi	L_pic_shift_done
L_pic_shift_loop:
	move.b	(%a1)+,(%a0)+
	dbra	%d1,L_pic_shift_loop.l
L_pic_shift_done:
	clr.b	(%a0)
	jra	L_pic_retry

L_pic_reset_last:
	lea.l	rom_buf.l,%a0
	move.b	(%a0),%d0
	bsr.w	ascii_to_zenkaku
	bsr.w	append_edit_word
	clr.w	rom_len.l
	clr.b	rom_buf.l
	rts

L_pic_matched:
	move.w	%d1,%d0
	bsr.w	append_edit_word
	tst.w	%d2
	jeq	L_pic_clear
	move.w	%d2,%d0
	bsr.w	append_edit_word
L_pic_clear:
	clr.w	rom_len.l
	clr.b	rom_buf.l
L_pic_done:
	rts

on_enter_key:
	tst.l	conv_active.l
	jeq	L_ent_input
	jbsr	get_sftsns
	btst.l	#0,%d0	/* Shift+ENTER=先頭文節確定 (固定) */
	jne	L_ent_first
	moveq.l	#8,%d0	/* 全文節確定 (anthy_commit_segment通知含む) */
	jra	L_ent_conv
L_ent_first:
	moveq.l	#9,%d0
L_ent_conv:
	jbsr	call_c_conv
	tst.w	%d0
	jeq	fep_input_loop
	move.w	%d0,out_len.l
	clr.w	rom_len.l
	clr.b	rom_buf.l
	tst.l	conv_active.l
	jne	L_ent_partial
	clr.l	conv_active.l	/* gas25: 確定後は確実に空状態へ */
	clr.w	edit_len.l
	clr.b	edit_buf.l
	clr.b	pending_flag.l
	jra	L_ent_out
L_ent_partial:
	move.w	conv_edit_len+2.l,%d1	/* intの下位ワード */
	move.w	%d1,edit_len.l
L_ent_out:
	bsr.w	draw_sysline
	jbsr	retq_push_out
	jbsr	retq_pop
	jbsr	return_input_byte
	clr.w	%d0
	jmp	intr_exit.l
L_ent_input:
	move.w	edit_len.l,%d0
	add.w	rom_len.l,%d0
	jne	L_ent_commit
	moveq.l	#0x0d,%d0
	jbsr	return_input_byte
	clr.w	%d0
	jmp	intr_exit.l	/* 常駐部へ戻る: PC16分岐不可 */

L_ent_commit:
	lea.l	edit_buf.l,%a0
	lea.l	out_buf.l,%a1
	move.w	edit_len.l,%d1
	move.w	%d1,out_len.l
	subq.w	#1,%d1
	jmi	L_ent_flush
L_ent_copy:
	move.b	(%a0)+,(%a1)+
	dbra	%d1,L_ent_copy.l

L_ent_flush:
	bsr.w	flush_romaji_to_out
	clr.w	edit_len.l
	clr.b	edit_buf.l
	clr.w	rom_len.l
	clr.b	rom_buf.l
	clr.b	pending_flag.l	/* gas25 */
	bsr.w	draw_sysline
	jbsr	retq_push_out
	jbsr	retq_pop
	jbsr	return_input_byte
	clr.w	%d0
	jmp	intr_exit.l	/* 常駐部へ戻る: PC16分岐不可 */

on_convert_key:
	/* CONVERT function (d6=key): input state only */
L_cnv_start:
	move.w	edit_len.l,%d0
	add.w	rom_len.l,%d0
	jne	L_cnv_try
	cmpi.b	#0x20,%d6	/* 空でSpaceなら半角スペースをアプリへ */
	jne	fep_input_loop
	moveq.l	#0x20,%d0
	jbsr	return_input_byte
	clr.w	%d0
	jmp	intr_exit.l
L_cnv_try:
	tst.l	engine_ready.l
	jeq	L_cnv_legacy
	jbsr	flush_rom_to_edit
	moveq.l	#0,%d0	/* 変換開始 */
	jbsr	call_c_conv
	tst.w	%d0
	jne	fep_input_loop
L_cnv_legacy:	/* 辞書なし/変換失敗: SPACEのみかな確定、
			   他の変換キーは無効 (gas32) */
	cmpi.b	#0x20,%d6
	jne	fep_input_loop
	jra	on_enter_key

on_bs_key:	/* BS/DEL: 入力があればFEP内削除、空ならアプリへ透過 (gas22) */
	tst.l	conv_active.l
	jne	fep_input_loop	/* 変換中は従来通り無視 */
	tst.w	rom_len.l
	jne	L_bs_rom
	tst.w	edit_len.l
	jeq	L_bs_pass	/* 空: アプリへ渡す */
	jbsr	bs_delete_last
	bra.w	fep_input_loop
L_del_at:
	jbsr	bs_delete_last
	bra.w	fep_input_loop
L_bs_rom:
	subq.w	#1,rom_len.l
	lea.l	rom_buf.l,%a0
	move.w	rom_len.l,%d0
	clr.b	(%a0,%d0.w)
	bra.w	fep_input_loop
L_bs_pass:
/* gas31: 空入力のscan DELは定義をキューして返す */
	cmpi.b	#0x37,%d1
	jne	L_bs_pass_ascii
	move.w	#24,pass_fno.l
	move.l	%d0,-(%sp)
	jbsr	queue_pass_def
	jeq	L_bs_def_ok
	move.l	(%sp)+,%d0
	jra	L_bs_pass_ascii
L_bs_def_ok:
	move.l	(%sp)+,%d0
	jra	cmd_input	/* out_len serves the bytes */
L_bs_pass_ascii:
	tst.b	%d0
	jne	L_bs_pass2
	moveq.l	#0x7f,%d0	/* scanのみDEL (ascii=$00) の場合の代替 */
L_bs_pass2:
	tst.b	%d1
	jne	L_bs_pass3	/* scan付きは従来通り */
	jbsr	arm_pend_def	/* DEL定義先頭なら続きも素通し */
L_bs_pass3:
	jbsr	return_input_byte	/* d0.b = BS($08)/DEL($7F) */
	clr.w	%d0
	jmp	intr_exit.l

/* ---------- テーブル検索・補助サブルーチン（実体＆スタブ） */

lookup_romaji_table:
	movem.l	%d3-%d4/%a0-%a2,-(%sp)
	lea.l	romaji_table(%pc),%a0
	moveq.l	#0,%d4

L_rt_loop:
	tst.l	(%a0)
	jeq	L_rt_end_table
	lea.l	rom_buf.l,%a1
	movea.l	%a0,%a2

L_rt_cmp:
	move.b	(%a1)+,%d3
	jeq	L_rt_in_end
	cmpi.b	#'A',%d3
	jcs	L_rt_cmp2
	cmpi.b	#'Z',%d3
	jhi	L_rt_cmp2
	addi.b	#0x20,%d3
L_rt_cmp2:
	cmp.b	(%a2)+,%d3
	jne	L_rt_next
	jra	L_rt_cmp

L_rt_in_end:
	tst.b	(%a2)
	jeq	L_rt_exact
	moveq.l	#1,%d4

L_rt_next:
	addq.l	#8,%a0
	jra	L_rt_loop

L_rt_exact:
	move.w	4(%a0),%d1
	move.w	6(%a0),%d2
	moveq.l	#1,%d0
	jra	L_rt_exit

L_rt_end_table:
	tst.w	%d4
	jeq	L_rt_nomatch
	moveq.l	#0,%d0
	jra	L_rt_exit

L_rt_nomatch:
	moveq.l	#-1,%d0

L_rt_exit:
	movem.l	(%sp)+,%d3-%d4/%a0-%a2
	rts

/* edit_buf へ全角2バイト文字(d0.w)をバイト単位で安全に追記 (奇数アドレス対策) */
append_edit_word:
	lea.l	edit_buf.l,%a0
	move.w	edit_len.l,%d1
	cmpi.w	#252,%d1
	jcc	L_aew_exit
	move.w	%d0,-(%sp)
	move.b	(%sp),(%a0,%d1.w)	/* 上位バイト */
	addq.l	#2,%sp
	addq.w	#1,%d1
	move.b	%d0,(%a0,%d1.w)	/* 下位バイト */
	addq.w	#1,%d1
	clr.b	(%a0,%d1.w)
	move.w	%d1,edit_len.l
L_aew_exit:
	rts

/* 以下は今後の実装用スタブ */
/* ascii_to_zenkaku（半角ASCII → 全角Shift_JIS変換） */
/* ------------------------------------------------------------------------------ */
/* 半角ASCII (d0.b) -> 全角Shift_JIS (d0.w) 変換 */
/* 対象外の文字は全角スペース ($8140) を返す */
/* ------------------------------------------------------------------------------ */
ascii_to_zenkaku:
	andi.w	#0x00ff,%d0
	cmpi.b	#0x20,%d0
	jcs	L_a2z_space
	cmpi.b	#0x7e,%d0
	jhi	L_a2z_space

/* 数字 '0'($30)..'9'($39) -> $824F..$8258 */
	cmpi.b	#'0',%d0
	jcs	L_a2z_sym
	cmpi.b	#'9',%d0
	jhi	L_a2z_chk_upper
	addi.w	#0x821f,%d0	/* $824F - $30 = $821F */
	rts

L_a2z_chk_upper:
/* 英大文字 'A'($41)..'Z'($5A) -> $8260..$8279 */
	cmpi.b	#'A',%d0
	jcs	L_a2z_sym
	cmpi.b	#'Z',%d0
	jhi	L_a2z_chk_lower
	addi.w	#0x821f,%d0	/* $8260 - $41 = $821F */
	rts

L_a2z_chk_lower:
/* 英小文字 'a'($61)..'z'($7A) -> $8281..$829A */
	cmpi.b	#'a',%d0
	jcs	L_a2z_sym
	cmpi.b	#'z',%d0
	jhi	L_a2z_sym
	addi.w	#0x8220,%d0	/* $8281 - $61 = $8220 */
	rts

L_a2z_sym:
/* 記号類 ($20..$7E) はテーブル引き */
	subi.w	#0x20,%d0
	add.w	%d0,%d0
	lea.l	zen_sym_table.l,%a0
	move.w	(%a0,%d0.w),%d0
	rts

L_a2z_space:
	move.w	#0x8140,%d0
	rts

/* ----------flush_romaji_to_out（Enter確定時の未変換ローマ字処理） */

/* ------------------------------------------------------------------------------ */
/* rom_buf に残った半角文字を全角化して out_buf の末尾(a1)へ追記 */
/* 入力: a1 = out_buf の現在の書き込み末尾ポインタ */
/* 更新: out_len (追加したバイト数を加算) */
/* ------------------------------------------------------------------------------ */
flush_romaji_to_out:
	movem.l	%d0-%d2/%a0,-(%sp)
	move.w	rom_len.l,%d2
	jeq	L_fro_exit

	lea.l	rom_buf.l,%a0
/* 単独の 'n'/'N' が残っていた場合は「ん」($82F1)にする */
	cmpi.w	#1,%d2
	jne	L_fro_loop
	cmpi.b	#'n',(%a0)
	jeq	L_fro_emit_n
	cmpi.b	#'N',(%a0)
	jne	L_fro_loop
L_fro_emit_n:
	move.b	#0x82,(%a1)+
	move.b	#0xf1,(%a1)+
	addq.w	#2,out_len.l
	jra	L_fro_exit

L_fro_loop:
	move.b	(%a0)+,%d0
	bsr.w	ascii_to_zenkaku	/* d0.w = 全角SJIS */
	move.w	%d0,%d1
	lsr.w	#8,%d1
	move.b	%d1,(%a1)+	/* 上位バイト */
	move.b	%d0,(%a1)+	/* 下位バイト */
	addq.w	#2,out_len.l
	subq.w	#1,%d2
	jne	L_fro_loop

L_fro_exit:
	clr.b	(%a1)	/* 終端ヌル */
	movem.l	(%sp)+,%d0-%d2/%a0
	rts

/* ---------- draw_sysline / clear_sysline（画面最下行のシステムライン描画） */

/* ------------------------------------------------------------------------------ */
/* システムライン描画 (Y=31行目にモード表示 + edit_buf + rom_buf を表示) */
/* ------------------------------------------------------------------------------ */
draw_sysline:
	tst.l	conv_active.l
	jeq	draw_sysline_input
	move.l	%d0,-(%sp)
	moveq.l	#13,%d0	/* C側で文節表示 (注目文節反転) */
	jbsr	call_c_conv
	move.l	(%sp)+,%d0
	rts
draw_sysline_input:
	movem.l	%d0-%d4/%a0-%a1,-(%sp)
	lea.l	sys_disp_buf.l,%a1
	lea.l	str_mode_hira(%pc),%a0
	jbsr	L_copy_zstr
	lea.l	edit_buf.l,%a0
	jbsr	L_copy_zstr
	lea.l	rom_buf.l,%a0
	jbsr	L_copy_zstr
	tst.l	rk_learn_dic_error.l	/* /L lazy-open failure note */
	jeq	L_draw_no_lderr
	lea.l	str_learn_dic_err(%pc),%a0
	jbsr	L_copy_zstr
L_draw_no_lderr:
	tst.l	rk_user_dic_error.l	/* /U lazy-mount failure note */
	jeq	L_draw_no_uderr
	lea.l	str_user_dic_err(%pc),%a0
	jbsr	L_copy_zstr
L_draw_no_uderr:
	move.l	%a1,%d0
	lea.l	sys_disp_buf.l,%a0
	sub.l	%a0,%d0
L_draw_pad:
	cmpi.w	#96,%d0
	jcc	L_draw_put
	move.b	#' ',(%a1)+
	addq.w	#1,%d0
	jra	L_draw_pad
L_draw_put:
	clr.b	(%a1)
	moveq.l	#0x0b,%d1	/* 属性: 反転($08) + 白($03) */
	moveq.l	#0,%d2	/* X=0 */
	moveq.l	#31,%d3	/* Y=31 */
	moveq.l	#95,%d4	/* 最大幅 96桁-1 */
	lea.l	sys_disp_buf.l,%a1
	moveq.l	#0x2f,%d0	/* IOCS _B_PUTMES */
	trap	#15
	movem.l	(%sp)+,%d0-%d4/%a0-%a1
	rts

/* ファンクションキー行表示の保存/復元 (_CONCTRL MD=14) は、ユーザー操作の
   Ctrl+XF1 ON/OFF (h_keyinp経路) でのみ行う。
   理由: clear_syslineはKNJCTRL #1 OFF経路からも呼ばれ、起動時は周辺が
   KNJCTRL #1 param=0を呼ぶ (実機確認済み)。その文脈 (DOSハンドラ実行中・
   後続ドライバ組み込み前) でDOS _CONCTRLを再入 (gas2) しても、旧ハンドラを
   直接呼んでも (gas3) バスエラーになった。gas3a/3b正常・gas3c異常の切り分けで
   ファンクションキー復元処理が原因と確定 (2026-12-19)。
   KNJCTRL経路のclear_syslineはCONCTRLを呼ばず、IOCS黒上書きにフォールバックする。
   2026-12-22 fnkey修正: fnkey_stateで「未保存」と「復元/消去済み」を区別する。 */
clear_sysline:
	cmpi.b	#1,fnkey_state.l
	jeq	clear_sysline_force	/* 保存済み: KNJCTRL文脈では黒上書き */
	cmpi.b	#3,fnkey_state.l
	jne	L_clr_done	/* 0=未描画/2=処理済み: 消す必要がない */
clear_sysline_force:	/* 黒上書き (ユーザーOFFで未保存の場合等) */
	move.b	#2,fnkey_state.l	/* 処理済み: 二重呼び出しで再上書きしない */
	movem.l	%d0-%d4/%a1,-(%sp)
	lea.l	sys_disp_buf.l,%a1
	moveq.l	#96-1,%d0
L_clr_fill:
	move.b	#' ',(%a1)+
	dbra	%d0,L_clr_fill.l
	clr.b	(%a1)
	moveq.l	#0x03,%d1
	moveq.l	#0,%d2
	moveq.l	#31,%d3
	moveq.l	#95,%d4
	lea.l	sys_disp_buf.l,%a1
	moveq.l	#0x2f,%d0	/* IOCS _B_PUTMES */
	trap	#15
	movem.l	(%sp)+,%d0-%d4/%a1
L_clr_done:
	rts

/* ユーザー操作OFF時: 保存モードへ _CONCTRL MD=14 で復元。
   フック/入力ループどちらから呼ばれても状態2なら何もしない */
restore_fnkey:
	cmpi.b	#2,fnkey_state.l
	jeq	L_rfk_done	/* 復元/消去済み: 黒上書きしない */
	cmpi.b	#1,fnkey_state.l
	jne	clear_sysline_force	/* 未保存 (0/3、KNJCTRLでON等) は黒上書き */
	tst.b	init_done.l
	jeq	clear_sysline_force
	move.b	#2,fnkey_state.l	/* 処理済み */
	movem.l	%d0-%d7/%a0-%a6,-(%sp)
	move.w	fnkey_mode.l,%d0
	move.w	%d0,-(%sp)	/* MOD */
	move.w	#14,-(%sp)	/* MD=14 C_FNKMOD */
	bsr.w	call_old_conctrl
	addq.l	#4,%sp
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
L_rfk_done:
	rts

/* 旧 _CONCTRL ハンドラを直接呼ぶ (a6=引数ブロック先頭, rts戻り)。
   condrvのdos_conctrlも (a6)=MD.w、2(a6)=MOD.w を読み、旧ハンドラへは
   レジスタを保ったまま尾ジャンプする。ここでは引数をスタックに積み
   a6にその先頭を設定する。呼び出し側が後始末 (addq) を行う。
   旧ハンドラが未設定/奇数アドレスなら呼ばず d0=-1 を返す。 */
call_old_conctrl:
	movea.l	old_ff23.l,%a0
	move.l	%a0,%d0
	jeq	L_coc23_bad
	btst.l	#0,%d0
	jne	L_coc23_bad
	lea.l	4(%sp),%a6	/* 戻りアドレスの先が引数ブロック (MD,MOD) */
	move.w	(%a6),%d0	/* 念のためMD/MODもレジスタに載せる */
	ext.l	%d0
	move.w	2(%a6),%d1
	ext.l	%d1
	jmp	(%a0)
L_coc23_bad:
	moveq.l	#-1,%d0
	rts

/* ユーザー操作ON時 (h_keyinp経路のみ): 現在の表示モードを保存 (MD=14, MOD=-1) */
save_fnkey_mode:
	cmpi.b	#1,fnkey_state.l
	jeq	L_sfm_done	/* 保存済み */
	tst.b	init_done.l
	jne	L_sfm_query
	move.b	#3,fnkey_state.l	/* 組み込み完了前は呼ばない。未保存描画済み */
	rts
L_sfm_query:
	movem.l	%d0-%d7/%a0-%a6,-(%sp)
	move.w	#-1,-(%sp)	/* MOD=-1: 現在のモードを調べる */
	move.w	#14,-(%sp)
	bsr.w	call_old_conctrl
	addq.l	#4,%sp
	cmpi.l	#3,%d0
	jhi	L_sfm_bad	/* 異常値なら保存しない(OFF時は黒上書き) */
	move.w	%d0,fnkey_mode.l
	move.b	#1,fnkey_state.l
	jra	L_sfm_skip
L_sfm_bad:
	move.b	#3,fnkey_state.l	/* 未保存描画済み */
L_sfm_skip:
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
L_sfm_done:
	rts

fnkey_mode:	.word	0
/* fnkey_state: 0=未保存・未描画 1=保存済み 2=復元/消去済み
   3=未保存のまま描画済み (KNJCTRLでON等、OFF時は黒上書き) */
fnkey_state:	.byte	0
init_done:	.byte	0	/* cmd_init完了後に1 */
	.balign	2

L_copy_zstr:
	move.b	(%a0)+,%d0
	jeq	L_cz_done
	move.b	%d0,(%a1)+
	jra	L_copy_zstr
L_cz_done:
	rts

engine_convert_first:
	moveq.l	#1,%d0
	rts
apply_converted_text:
	rts
candidate_select_loop:
	rts

/* ---------- FPコールハンドラ (DOS _KNJCTRL) とジャンプテーブル */

knjctrl_probe:
/* DOSハンドラ規約: a6=引数スタック先頭, rtsで戻る (condrv方式) */
	movem.l	%d1-%d7/%a0-%a5,-(%sp)
	move.w	2(%a6),%d6	/* func (下位ワード) */
	move.l	4(%a6),%d7	/* param */
#ifdef MOFEP_FP_TRACE
	/* FP trace (debug build): record entry state/inputs.
	   c_fp_trace_pre(func, args) on the dedicated C stack;
	   all registers preserved, dispatch below unchanged. */
	movem.l	%d0-%d7/%a0-%a6,-(%sp)
	move.l	%sp,c_call_save_sp.l
	lea.l	c_stack_top.l,%sp
	pea.l	4(%a6)
	move.w	%d6,-(%sp)
	clr.w	-(%sp)
	jsr	c_fp_trace_pre.l
	lea.l	8(%sp),%sp
	movea.l	c_call_save_sp.l,%sp
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
#endif
/* 戻り値 (#1-#12はfpcall.txt通り、他は-1) */
	cmpi.w	#1,%d6
	jeq	L_kp_setmode
	cmpi.w	#2,%d6
	jeq	L_kp_getmode
	cmpi.w	#3,%d6
	jeq	L_kp_setflash
	cmpi.w	#4,%d6
	jeq	L_kp_getflash
	cmpi.w	#5,%d6
	jeq	L_kp_setimode
	cmpi.w	#6,%d6
	jeq	L_kp_getimode
	cmpi.w	#7,%d6
	jeq	L_kp_setfixed
	cmpi.w	#8,%d6
	jeq	L_kp_getfixed
	cmpi.w	#9,%d6
	jeq	L_kp_setjis
	cmpi.w	#10,%d6
	jeq	L_kp_getjis
	cmpi.w	#11,%d6
	jeq	L_kp_setlearn
	cmpi.w	#12,%d6
	jeq	L_kp_getlearn
	cmpi.w	#50,%d6
	jeq	L_kp_version
	/* stage 1 FP calls in C (mofep_fp.c): #13-#29, #33-#42,
	   #51, #54-#56, #62/#63 */
	cmpi.w	#13,%d6
	jcs	L_kp_unsupported
	cmpi.w	#29,%d6
	jls	L_kp_call_c
	cmpi.w	#33,%d6
	jcs	L_kp_unsupported
	cmpi.w	#42,%d6
	jls	L_kp_call_c
	cmpi.w	#51,%d6
	jeq	L_kp_call_c
	cmpi.w	#54,%d6
	jcs	L_kp_unsupported
	cmpi.w	#56,%d6
	jls	L_kp_call_c
	cmpi.w	#62,%d6
	jeq	L_kp_call_c
	cmpi.w	#63,%d6
	jeq	L_kp_call_c
L_kp_unsupported:
	moveq.l	#-1,%d0
	jra	L_kp_exit
L_kp_setmode:
	tst.l	%d7
	jeq	L_kp_off
	cmpi.l	#3,%d7
	jhi	L_kp_badmode
	move.l	%d7,knj_mode.l
	move.l	#1,work_kmode.l
	/* KNJCTRL経路ではCONCTRLを呼ばない。保存済みでなければ状態3とし黒上書き対象に */
	cmpi.b	#1,fnkey_state.l
	jeq	L_kp_on_draw
	move.b	#3,fnkey_state.l
L_kp_on_draw:
	bsr.w	draw_sysline
	jra	L_kp_zero
L_kp_off:
	clr.l	conv_active.l
	clr.l	work_kmode.l
	clr.w	edit_len.l	/* gas25: OFF時に入力状態も空へ */
	clr.b	edit_buf.l
	clr.w	rom_len.l
	clr.b	rom_buf.l
	clr.b	pending_flag.l
	bsr.w	clear_sysline
	jra	L_kp_zero
L_kp_getmode:
	move.l	knj_mode.l,%d0	/* OFF時も0は返さない (fpcall.txt #2) */
	jra	L_kp_exit
L_kp_setflash:
	lea.l	knj_flash.l,%a0
	jra	L_kp_set01
L_kp_getflash:
	move.l	knj_flash.l,%d0
	jra	L_kp_exit
L_kp_setimode:
	cmpi.l	#7,%d7
	jhi	L_kp_badmode
	move.l	%d7,work_imode.l
	jra	L_kp_zero
L_kp_getimode:
	move.l	work_imode.l,%d0
	jra	L_kp_exit
L_kp_setfixed:
	tst.l	work_kmode.l
	jne	L_kp_badmode	/* 変換モード中は常に失敗 (fpcall.txt #7) */
	lea.l	knj_fixed.l,%a0
	jra	L_kp_set01
L_kp_getfixed:
	move.l	knj_fixed.l,%d0
	jra	L_kp_exit
L_kp_setjis:
	lea.l	knj_jis.l,%a0
	jra	L_kp_set01
L_kp_getjis:
	move.l	knj_jis.l,%d0
	jra	L_kp_exit
L_kp_setlearn:
	lea.l	knj_learn.l,%a0
	jra	L_kp_set01
L_kp_getlearn:
	move.l	knj_learn.l,%d0
	jra	L_kp_exit
L_kp_set01:
	cmpi.l	#1,%d7
	jhi	L_kp_badmode
	move.l	%d7,(%a0)
L_kp_zero:
	moveq.l	#0,%d0
	jra	L_kp_exit
L_kp_badmode:
	moveq.l	#2,%d0
	jra	L_kp_exit
L_kp_version:
	move.l	#302,%d0	/* ASK68K実測: version 3.02は十進302 */
	jra	L_kp_exit
L_kp_call_c:
	/* c_fp_dispatch(func, args) on the dedicated C stack.
	   a6 = argument stack head; first FP argument is 4(a6).
	   KNJCTRL path must not call CONCTRL; the C layer does
	   not draw.  Preserve a6 and the handler registers. */
	movem.l	%d1-%d7/%a0-%a6,-(%sp)
	move.l	%sp,c_call_save_sp.l
	lea.l	c_stack_top.l,%sp
	pea.l	4(%a6)
	move.w	%d6,-(%sp)
	clr.w	-(%sp)
	jsr	c_fp_dispatch.l
	lea.l	8(%sp),%sp
	movea.l	c_call_save_sp.l,%sp
	movem.l	(%sp)+,%d1-%d7/%a0-%a6
L_kp_exit:
#ifdef MOFEP_FP_TRACE
	/* FP trace (debug build): record return value, output
	   buffers and exit state.  d0 (return value) and all
	   other registers are preserved across the call. */
	movem.l	%d0-%d7/%a0-%a6,-(%sp)
	move.l	%sp,c_call_save_sp.l
	lea.l	c_stack_top.l,%sp
	move.l	%d0,-(%sp)
	jsr	c_fp_trace_post.l
	addq.l	#4,%sp
	movea.l	c_call_save_sp.l,%sp
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
#endif
	movem.l	(%sp)+,%d1-%d7/%a0-%a5
	rts

knj_log_disp:
	movem.l	%d0-%d5/%a0-%a1,-(%sp)
	lea.l	knj_disp_buf.l,%a1
	lea.l	str_knj(%pc),%a0
	jbsr	L_copy_zstr
	move.w	%d6,%d0
	jbsr	knj_hex4
	move.b	#' ',(%a1)+
	move.b	#'P',(%a1)+
	move.b	#'=',(%a1)+
	move.l	%d7,%d0
	move.w	%d0,-(%sp)
	swap	%d0
	jbsr	knj_hex4
	move.w	(%sp)+,%d0
	jbsr	knj_hex4
	move.b	#' ',(%a1)+
	move.b	#'C',(%a1)+
	move.b	#'=',(%a1)+
	move.w	knj_count.l,%d0
	jbsr	knj_hex4
	clr.b	(%a1)
	moveq.l	#0x0b,%d1
	moveq.l	#0,%d2
	moveq.l	#30,%d3
	moveq.l	#47,%d4
	lea.l	knj_disp_buf.l,%a1
	moveq.l	#0x2f,%d0
	trap	#15
	movem.l	(%sp)+,%d0-%d5/%a0-%a1
	rts

knj_hex4:
	moveq.l	#3,%d5
L_kh_loop:
	rol.w	#4,%d0
	move.w	%d0,%d1
	andi.w	#0x000f,%d1
	cmpi.b	#9,%d1
	jhi	L_kh_alpha
	addi.b	#'0',%d1
	jra	L_kh_put
L_kh_alpha:
	addi.b	#'A'-10,%d1
L_kh_put:
	move.b	%d1,(%a1)+
	dbra	%d5,L_kh_loop.l
	rts

str_knj:
	.ascii	"KNJ26 F="
	.byte	0
	.balign	2
knj_count:
	.word	0
#ifdef MOFEP_FP_TRACE
	.globl	knj_mode	/* FP trace state snapshot */
#endif
knj_mode:
	.long	1	/* #2で返す変換モード (1-3、OFF時も保持) */
knj_flash:
	.long	0
	.globl	knj_fixed
knj_fixed:
	.long	1	/* ASK実測: 1=キーボードトグル可・エンジンAPI不可、0=エンジンAPI可 */
knj_jis:
	.long	0
knj_learn:
	.long	0
knj_disp_buf:
	.space	64
knj_log:
	.space	32*6
	.balign	2

knj_log_show:
	movem.l	%d0-%d7/%a0-%a1,-(%sp)
	move.w	knj_count.l,%d7
	moveq.l	#0,%d6
	cmpi.w	#12,%d7
	jls	L_kls_start
	move.w	%d7,%d6
	sub.w	#12,%d6
L_kls_start:
	moveq.l	#19,%d4
L_kls_loop:
	cmp.w	%d7,%d6
	jcc	L_kls_done
	lea.l	knj_disp_buf.l,%a1
	move.w	%d6,%d0
	addq.w	#1,%d0
	jbsr	knj_hex4
	move.b	#' ',(%a1)+
	move.b	#'F',(%a1)+
	move.b	#'=',(%a1)+
	move.w	%d6,%d0
	andi.w	#31,%d0
	mulu.w	#6,%d0
	lea.l	knj_log.l,%a0
	adda.w	%d0,%a0
	move.w	(%a0)+,%d0
	jbsr	knj_hex4
	move.b	#' ',(%a1)+
	move.b	#'P',(%a1)+
	move.b	#'=',(%a1)+
	move.l	(%a0),%d0
	move.w	%d0,-(%sp)
	swap	%d0
	jbsr	knj_hex4
	move.w	(%sp)+,%d0
	jbsr	knj_hex4
	clr.b	(%a1)
	movem.l	%d4/%d6-%d7,-(%sp)
	moveq.l	#0x0b,%d1
	moveq.l	#0,%d2
	move.w	%d4,%d3
	moveq.l	#47,%d4
	lea.l	knj_disp_buf.l,%a1
	moveq.l	#0x2f,%d0
	trap	#15
	movem.l	(%sp)+,%d4/%d6-%d7
	addq.w	#1,%d6
	addq.w	#1,%d4
	jra	L_kls_loop
L_kls_done:
	movem.l	(%sp)+,%d0-%d7/%a0-%a1
	rts

jump_table:
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table
	.word	fn_nop-jump_table

fn_nop:
	moveq.l	#-1,%d0
	rts

/* ---------- 追加データ・ワーク領域定義（ブロック5へ追記） */
str_mode_hira:
	.byte	'[',0x82,0xa0
	.ascii	"] "
	.byte	0	/* "[あ] " */
str_learn_dic_err:
	.ascii	" ["
	.byte	0x8a,0x77,0x8f,0x4b,0x8e,0xab,0x8f,0x91
	.byte	0x83,0x47,0x83,0x89,0x81,0x5b
	.ascii	"]"
	.byte	0	/* " [学習辞書エラー]" */
str_user_dic_err:
	.ascii	" ["
	.byte	0x83,0x86,0x81,0x5b,0x83,0x55,0x8e,0xab,0x8f,0x91
	.byte	0x83,0x47,0x83,0x89,0x81,0x5b
	.ascii	"]"
	.byte	0	/* " [ユーザ辞書エラー]" */

	.balign	2
/* 半角記号 ($20..$7E) -> 全角Shift_JIS 変換テーブル (95ワード) */
zen_sym_table:
	.word	0x8140,0x8149,0x8168,0x8194,0x8190,0x8193,0x8195,0x8166	/* !"#$%&' */
	.word	0x8169,0x816a,0x8196,0x817b,0x8143,0x817c,0x8144,0x815e	/* ()*+,-./ */
	.word	0x824f,0x8250,0x8251,0x8252,0x8253,0x8254,0x8255,0x8256	/* 01234567 */
	.word	0x8257,0x8258,0x8146,0x8147,0x8183,0x8181,0x8184,0x8148	/* 89:;<=>? */
	.word	0x8197,0x8260,0x8261,0x8262,0x8263,0x8264,0x8265,0x8266	/* @ABCDEFG */
	.word	0x8267,0x8268,0x8269,0x826a,0x826b,0x826c,0x826d,0x826e	/* HIJKLMNO */
	.word	0x826f,0x8270,0x8271,0x8272,0x8273,0x8274,0x8275,0x8276	/* PQRSTUVW */
	.word	0x8277,0x8278,0x8279,0x816d,0x818f,0x816e,0x814f,0x8151	/* XYZ[\]^_ */
	.word	0x8165,0x8281,0x8282,0x8283,0x8284,0x8285,0x8286,0x8287	/* `abcdefg */
	.word	0x8288,0x8289,0x828a,0x828b,0x828c,0x828d,0x828e,0x828f	/* hijklmno */
	.word	0x8290,0x8291,0x8292,0x8293,0x8294,0x8295,0x8296,0x8297	/* pqrstuvw */
	.word	0x8298,0x8299,0x829a,0x816f,0x8162,0x8170,0x8160	/* xyz{|}~ */

	.balign	2
sys_disp_buf:
	.space	280	/* システムライン描画用一時バッファ */

/* ---------- テーブル・ワーク領域 と 最後尾の初期化ルーチン (cmd_init) */
/* • サイズ: 全186エントリ × 8バイト = 約1.45 KB に収まっており、常駐サイズを圧迫しません。 */
/* • 撥音「ん」の優先順位: na, ni, nu, ne, no, nya, nyi, nyu, nye, nyo, nn, n' のすべてがテーブルに登録 */
/* されているため、n の次に母音・y・n・' が来れば前方一致または完全一致で正しく処理され、 */
/* それ以外の子音（nk, nt 等）が来た場合のみ process_input_char 側の不一致判定で自動的に */
/* 「ん」へ確定します。 */
/* • ヘボン式促音（cchi 等）への補足: cchi のように c が2連続するケースも、テーブルに c 単体が */
/* ないため不一致判定の L_pic_chk_sokuon（同じ子音2連続）に通り、最初の c が「っ」に確定して */
/* 残った chi が「ち」へ変換されます。 */
/* */
	.balign	2
romaji_table:
/* ア行 */
	.byte	'a',0,0,0
	.word	0x82A0,0x0000	/* あ */
	.byte	'i',0,0,0
	.word	0x82A2,0x0000	/* い */
	.byte	'u',0,0,0
	.word	0x82A4,0x0000	/* う */
	.byte	'e',0,0,0
	.word	0x82A6,0x0000	/* え */
	.byte	'o',0,0,0
	.word	0x82A8,0x0000	/* お */

/* カ行 */
	.ascii	"ka"
	.byte	0,0
	.word	0x82A9,0x0000	/* か */
	.ascii	"ki"
	.byte	0,0
	.word	0x82AB,0x0000	/* き */
	.ascii	"ku"
	.byte	0,0
	.word	0x82AD,0x0000	/* く */
	.ascii	"ke"
	.byte	0,0
	.word	0x82AF,0x0000	/* け */
	.ascii	"ko"
	.byte	0,0
	.word	0x82B1,0x0000	/* こ */
	.ascii	"kya"
	.byte	0
	.word	0x82AB,0x82E1	/* きゃ */
	.ascii	"kyi"
	.byte	0
	.word	0x82AB,0x82A1	/* きぃ (gas40) */
	.ascii	"kyu"
	.byte	0
	.word	0x82AB,0x82E3	/* きゅ */
	.ascii	"kyo"
	.byte	0
	.word	0x82AB,0x82E5	/* きょ */
	.ascii	"kye"
	.byte	0
	.word	0x82AB,0x82A5	/* きぇ (gas38) */

/* サ行 */
	.ascii	"sa"
	.byte	0,0
	.word	0x82B3,0x0000	/* さ */
	.ascii	"si"
	.byte	0,0
	.word	0x82B5,0x0000	/* し */
	.ascii	"shi"
	.byte	0
	.word	0x82B5,0x0000	/* し */
	.ascii	"su"
	.byte	0,0
	.word	0x82B7,0x0000	/* す */
	.ascii	"se"
	.byte	0,0
	.word	0x82B9,0x0000	/* せ */
	.ascii	"so"
	.byte	0,0
	.word	0x82BB,0x0000	/* そ */
	.ascii	"sya"
	.byte	0
	.word	0x82B5,0x82E1	/* しゃ */
	.ascii	"syi"
	.byte	0
	.word	0x82B5,0x82A1	/* しぃ (gas40) */
	.ascii	"syu"
	.byte	0
	.word	0x82B5,0x82E3	/* しゅ */
	.ascii	"syo"
	.byte	0
	.word	0x82B5,0x82E5	/* しょ */
	.ascii	"sye"
	.byte	0
	.word	0x82B5,0x82A5	/* しぇ (gas38) */
	.ascii	"sha"
	.byte	0
	.word	0x82B5,0x82E1	/* しゃ */
	.ascii	"shu"
	.byte	0
	.word	0x82B5,0x82E3	/* しゅ */
	.ascii	"sho"
	.byte	0
	.word	0x82B5,0x82E5	/* しょ */
	.ascii	"she"
	.byte	0
	.word	0x82B5,0x82A5	/* しぇ (gas37) */

/* タ行 */
	.ascii	"ta"
	.byte	0,0
	.word	0x82BD,0x0000	/* た */
	.ascii	"ti"
	.byte	0,0
	.word	0x82BF,0x0000	/* ち */
	.ascii	"chi"
	.byte	0
	.word	0x82BF,0x0000	/* ち */
	.ascii	"tu"
	.byte	0,0
	.word	0x82C2,0x0000	/* つ */
	.ascii	"tsu"
	.byte	0
	.word	0x82C2,0x0000	/* つ */
	.ascii	"te"
	.byte	0,0
	.word	0x82C4,0x0000	/* て */
	.ascii	"to"
	.byte	0,0
	.word	0x82C6,0x0000	/* と */
	.ascii	"tya"
	.byte	0
	.word	0x82BF,0x82E1	/* ちゃ */
	.ascii	"tyi"
	.byte	0
	.word	0x82BF,0x82A1	/* ちぃ (gas40) */
	.ascii	"tyu"
	.byte	0
	.word	0x82BF,0x82E3	/* ちゅ */
	.ascii	"tyo"
	.byte	0
	.word	0x82BF,0x82E5	/* ちょ */
	.ascii	"tye"
	.byte	0
	.word	0x82BF,0x82A5	/* ちぇ (gas38) */
	.ascii	"cha"
	.byte	0
	.word	0x82BF,0x82E1	/* ちゃ */
	.ascii	"chu"
	.byte	0
	.word	0x82BF,0x82E3	/* ちゅ */
	.ascii	"cho"
	.byte	0
	.word	0x82BF,0x82E5	/* ちょ */
	.ascii	"che"
	.byte	0
	.word	0x82BF,0x82A5	/* ちぇ (gas37) */

/* ナ行 */
	.ascii	"na"
	.byte	0,0
	.word	0x82C8,0x0000	/* な */
	.ascii	"ni"
	.byte	0,0
	.word	0x82C9,0x0000	/* に */
	.ascii	"nu"
	.byte	0,0
	.word	0x82CA,0x0000	/* ぬ */
	.ascii	"ne"
	.byte	0,0
	.word	0x82CB,0x0000	/* ね */
	.ascii	"no"
	.byte	0,0
	.word	0x82CC,0x0000	/* の */
	.ascii	"nya"
	.byte	0
	.word	0x82C9,0x82E1	/* にゃ */
	.ascii	"nyi"
	.byte	0
	.word	0x82C9,0x82A1	/* にぃ (gas40) */
	.ascii	"nyu"
	.byte	0
	.word	0x82C9,0x82E3	/* にゅ */
	.ascii	"nyo"
	.byte	0
	.word	0x82C9,0x82E5	/* にょ */
	.ascii	"nye"
	.byte	0
	.word	0x82C9,0x82A5	/* にぇ (gas38) */

/* ハ行 */
	.ascii	"ha"
	.byte	0,0
	.word	0x82CD,0x0000	/* は */
	.ascii	"hi"
	.byte	0,0
	.word	0x82D0,0x0000	/* ひ */
	.ascii	"hu"
	.byte	0,0
	.word	0x82D3,0x0000	/* ふ */
	.ascii	"fu"
	.byte	0,0
	.word	0x82D3,0x0000	/* ふ */
	.ascii	"fa"
	.byte	0,0
	.word	0x82D3,0x829F	/* ふぁ (gas37) */
	.ascii	"fi"
	.byte	0,0
	.word	0x82D3,0x82A1	/* ふぃ (gas37) */
	.ascii	"fe"
	.byte	0,0
	.word	0x82D3,0x82A5	/* ふぇ (gas37) */
	.ascii	"fo"
	.byte	0,0
	.word	0x82D3,0x82A7	/* ふぉ (gas37) */
	.ascii	"he"
	.byte	0,0
	.word	0x82D6,0x0000	/* へ */
	.ascii	"ho"
	.byte	0,0
	.word	0x82D9,0x0000	/* ほ */
	.ascii	"hya"
	.byte	0
	.word	0x82D0,0x82E1	/* ひゃ */
	.ascii	"hyi"
	.byte	0
	.word	0x82D0,0x82A1	/* ひぃ (gas40) */
	.ascii	"hyu"
	.byte	0
	.word	0x82D0,0x82E3	/* ひゅ */
	.ascii	"hyo"
	.byte	0
	.word	0x82D0,0x82E5	/* ひょ */
	.ascii	"hye"
	.byte	0
	.word	0x82D0,0x82A5	/* ひぇ (gas38) */

/* マ行 */
	.ascii	"ma"
	.byte	0,0
	.word	0x82DC,0x0000	/* ま */
	.ascii	"mi"
	.byte	0,0
	.word	0x82DD,0x0000	/* み */
	.ascii	"mu"
	.byte	0,0
	.word	0x82DE,0x0000	/* む */
	.ascii	"me"
	.byte	0,0
	.word	0x82DF,0x0000	/* め */
	.ascii	"mo"
	.byte	0,0
	.word	0x82E0,0x0000	/* も */
	.ascii	"mya"
	.byte	0
	.word	0x82DD,0x82E1	/* みゃ */
	.ascii	"myi"
	.byte	0
	.word	0x82DD,0x82A1	/* みぃ (gas40) */
	.ascii	"myu"
	.byte	0
	.word	0x82DD,0x82E3	/* みゅ */
	.ascii	"myo"
	.byte	0
	.word	0x82DD,0x82E5	/* みょ */
	.ascii	"mye"
	.byte	0
	.word	0x82DD,0x82A5	/* みぇ (gas38) */

/* ヤ行 */
	.ascii	"ya"
	.byte	0,0
	.word	0x82E2,0x0000	/* や */
	.ascii	"yu"
	.byte	0,0
	.word	0x82E4,0x0000	/* ゆ */
	.ascii	"yo"
	.byte	0,0
	.word	0x82E6,0x0000	/* よ */

/* ラ行 */
	.ascii	"ra"
	.byte	0,0
	.word	0x82E7,0x0000	/* ら */
	.ascii	"ri"
	.byte	0,0
	.word	0x82E8,0x0000	/* り */
	.ascii	"ru"
	.byte	0,0
	.word	0x82E9,0x0000	/* る */
	.ascii	"re"
	.byte	0,0
	.word	0x82EA,0x0000	/* れ */
	.ascii	"ro"
	.byte	0,0
	.word	0x82EB,0x0000	/* ろ */
	.ascii	"rya"
	.byte	0
	.word	0x82E8,0x82E1	/* りゃ */
	.ascii	"ryi"
	.byte	0
	.word	0x82E8,0x82A1	/* りぃ (gas40) */
	.ascii	"ryu"
	.byte	0
	.word	0x82E8,0x82E3	/* りゅ */
	.ascii	"ryo"
	.byte	0
	.word	0x82E8,0x82E5	/* りょ */
	.ascii	"rye"
	.byte	0
	.word	0x82E8,0x82A5	/* りぇ (gas38) */

/* ワ行・ん */
	.ascii	"wa"
	.byte	0,0
	.word	0x82ED,0x0000	/* わ */
	.ascii	"wi"
	.byte	0,0
	.word	0x82EE,0x0000	/* ゐ */
	.ascii	"we"
	.byte	0,0
	.word	0x82EF,0x0000	/* ゑ */
	.ascii	"wo"
	.byte	0,0
	.word	0x82F0,0x0000	/* を */
	.ascii	"nn"
	.byte	0,0
	.word	0x82F1,0x0000	/* ん */
	.byte	0x6e,0x27,0,0
	.word	0x82F1,0x0000	/* ん */

/* ガ行 */
	.ascii	"ga"
	.byte	0,0
	.word	0x82AA,0x0000	/* が */
	.ascii	"gi"
	.byte	0,0
	.word	0x82AC,0x0000	/* ぎ */
	.ascii	"gu"
	.byte	0,0
	.word	0x82AE,0x0000	/* ぐ */
	.ascii	"ge"
	.byte	0,0
	.word	0x82B0,0x0000	/* げ */
	.ascii	"go"
	.byte	0,0
	.word	0x82B2,0x0000	/* ご */
	.ascii	"gya"
	.byte	0
	.word	0x82AC,0x82E1	/* ぎゃ */
	.ascii	"gyi"
	.byte	0
	.word	0x82AC,0x82A1	/* ぎぃ (gas40) */
	.ascii	"gyu"
	.byte	0
	.word	0x82AC,0x82E3	/* ぎゅ */
	.ascii	"gyo"
	.byte	0
	.word	0x82AC,0x82E5	/* ぎょ */
	.ascii	"gye"
	.byte	0
	.word	0x82AC,0x82A5	/* ぎぇ (gas38) */

/* ザ行 */
	.ascii	"za"
	.byte	0,0
	.word	0x82B4,0x0000	/* ざ */
	.ascii	"zi"
	.byte	0,0
	.word	0x82B6,0x0000	/* じ */
	.ascii	"ji"
	.byte	0,0
	.word	0x82B6,0x0000	/* じ */
	.ascii	"zu"
	.byte	0,0
	.word	0x82B8,0x0000	/* ず */
	.ascii	"ze"
	.byte	0,0
	.word	0x82BA,0x0000	/* ぜ */
	.ascii	"zo"
	.byte	0,0
	.word	0x82BC,0x0000	/* ぞ */
	.ascii	"zya"
	.byte	0
	.word	0x82B6,0x82E1	/* じゃ */
	.ascii	"zyi"
	.byte	0
	.word	0x82B6,0x82A1	/* じぃ (gas40) */
	.ascii	"zyu"
	.byte	0
	.word	0x82B6,0x82E3	/* じゅ */
	.ascii	"zyo"
	.byte	0
	.word	0x82B6,0x82E5	/* じょ */
	.ascii	"zye"
	.byte	0
	.word	0x82B6,0x82A5	/* じぇ (gas38) */
	.ascii	"ja"
	.byte	0,0
	.word	0x82B6,0x82E1	/* じゃ */
	.ascii	"ju"
	.byte	0,0
	.word	0x82B6,0x82E3	/* じゅ */
	.ascii	"jo"
	.byte	0,0
	.word	0x82B6,0x82E5	/* じょ */
	.ascii	"je"
	.byte	0,0
	.word	0x82B6,0x82A5	/* じぇ (gas37) */
	.ascii	"jya"
	.byte	0
	.word	0x82B6,0x82E1	/* じゃ (gas39) */
	.ascii	"jyi"
	.byte	0
	.word	0x82B6,0x82A1	/* じぃ (gas39) */
	.ascii	"jyu"
	.byte	0
	.word	0x82B6,0x82E3	/* じゅ (gas39) */
	.ascii	"jye"
	.byte	0
	.word	0x82B6,0x82A5	/* じぇ (gas39) */
	.ascii	"jyo"
	.byte	0
	.word	0x82B6,0x82E5	/* じょ (gas39) */

/* ダ行 */
	.ascii	"da"
	.byte	0,0
	.word	0x82BE,0x0000	/* だ */
	.ascii	"di"
	.byte	0,0
	.word	0x82C0,0x0000	/* ぢ */
	.ascii	"du"
	.byte	0,0
	.word	0x82C3,0x0000	/* づ */
	.ascii	"de"
	.byte	0,0
	.word	0x82C5,0x0000	/* で */
	.ascii	"do"
	.byte	0,0
	.word	0x82C7,0x0000	/* ど */
	.ascii	"dya"
	.byte	0
	.word	0x82C0,0x82E1	/* ぢゃ */
	.ascii	"dyi"
	.byte	0
	.word	0x82C0,0x82A1	/* ぢぃ (gas40) */
	.ascii	"dyu"
	.byte	0
	.word	0x82C0,0x82E3	/* ぢゅ */
	.ascii	"dyo"
	.byte	0
	.word	0x82C0,0x82E5	/* ぢょ */
	.ascii	"dye"
	.byte	0
	.word	0x82C0,0x82A5	/* ぢぇ (gas38) */

/* バ行 */
	.ascii	"ba"
	.byte	0,0
	.word	0x82CE,0x0000	/* ば */
	.ascii	"bi"
	.byte	0,0
	.word	0x82D1,0x0000	/* び */
	.ascii	"bu"
	.byte	0,0
	.word	0x82D4,0x0000	/* ぶ */
	.ascii	"be"
	.byte	0,0
	.word	0x82D7,0x0000	/* べ */
	.ascii	"bo"
	.byte	0,0
	.word	0x82DA,0x0000	/* ぼ */
	.ascii	"bya"
	.byte	0
	.word	0x82D1,0x82E1	/* びゃ */
	.ascii	"byi"
	.byte	0
	.word	0x82D1,0x82A1	/* びぃ (gas40) */
	.ascii	"byu"
	.byte	0
	.word	0x82D1,0x82E3	/* びゅ */
	.ascii	"byo"
	.byte	0
	.word	0x82D1,0x82E5	/* びょ */
	.ascii	"bye"
	.byte	0
	.word	0x82D1,0x82A5	/* びぇ (gas38) */

/* パ行 */
	.ascii	"pa"
	.byte	0,0
	.word	0x82CF,0x0000	/* ぱ */
	.ascii	"pi"
	.byte	0,0
	.word	0x82D2,0x0000	/* ぴ */
	.ascii	"pu"
	.byte	0,0
	.word	0x82D5,0x0000	/* ぷ */
	.ascii	"pe"
	.byte	0,0
	.word	0x82D8,0x0000	/* ぺ */
	.ascii	"po"
	.byte	0,0
	.word	0x82DB,0x0000	/* ぽ */
	.ascii	"pya"
	.byte	0
	.word	0x82D2,0x82E1	/* ぴゃ */
	.ascii	"pyi"
	.byte	0
	.word	0x82D2,0x82A1	/* ぴぃ (gas40) */
	.ascii	"pyu"
	.byte	0
	.word	0x82D2,0x82E3	/* ぴゅ */
	.ascii	"pyo"
	.byte	0
	.word	0x82D2,0x82E5	/* ぴょ */
	.ascii	"pye"
	.byte	0
	.word	0x82D2,0x82A5	/* ぴぇ (gas38) */

/* ヴ行 (外来音, gas36) */
	.ascii	"va"
	.byte	0,0
	.word	0x8394,0x8340	/* ヴァ */
	.ascii	"vi"
	.byte	0,0
	.word	0x8394,0x8342	/* ヴィ */
	.ascii	"vu"
	.byte	0,0
	.word	0x8394,0x0000	/* ヴ */
	.ascii	"ve"
	.byte	0,0
	.word	0x8394,0x8346	/* ヴェ */
	.ascii	"vo"
	.byte	0,0
	.word	0x8394,0x8348	/* ヴォ */

/* 小書き文字 (l / x プレフィックス) & 長音・句読点 */
	.ascii	"la"
	.byte	0,0
	.word	0x829F,0x0000	/* ぁ */
	.ascii	"li"
	.byte	0,0
	.word	0x82A1,0x0000	/* ぃ */
	.ascii	"lu"
	.byte	0,0
	.word	0x82A3,0x0000	/* ぅ */
	.ascii	"le"
	.byte	0,0
	.word	0x82A5,0x0000	/* ぇ */
	.ascii	"lo"
	.byte	0,0
	.word	0x82A7,0x0000	/* ぉ */
	.ascii	"xa"
	.byte	0,0
	.word	0x829F,0x0000	/* ぁ */
	.ascii	"xi"
	.byte	0,0
	.word	0x82A1,0x0000	/* ぃ */
	.ascii	"xu"
	.byte	0,0
	.word	0x82A3,0x0000	/* ぅ */
	.ascii	"xe"
	.byte	0,0
	.word	0x82A5,0x0000	/* ぇ */
	.ascii	"xo"
	.byte	0,0
	.word	0x82A7,0x0000	/* ぉ */
	.ascii	"ltu"
	.byte	0
	.word	0x82C1,0x0000	/* っ */
	.ascii	"xtu"
	.byte	0
	.word	0x82C1,0x0000	/* っ */
	.ascii	"lya"
	.byte	0
	.word	0x82E1,0x0000	/* ゃ */
	.ascii	"lyu"
	.byte	0
	.word	0x82E3,0x0000	/* ゅ */
	.ascii	"lyo"
	.byte	0
	.word	0x82E5,0x0000	/* ょ */
	.ascii	"xya"
	.byte	0
	.word	0x82E1,0x0000	/* ゃ */
	.ascii	"xyu"
	.byte	0
	.word	0x82E3,0x0000	/* ゅ */
	.ascii	"xyo"
	.byte	0
	.word	0x82E5,0x0000	/* ょ */
	.byte	'-',0,0,0
	.word	0x815B,0x0000	/* ー */
	.byte	'.',0,0,0
	.word	0x8142,0x0000	/* 。 */
	.byte	',',0,0,0
	.word	0x8141,0x0000	/* 、 */

	.long	0,0	/* 終端マーカー (必須) */

	.balign	2
#ifdef MOFEP_FP_TRACE
	.globl	work_kmode	/* FP trace state snapshot */
#endif
work_kmode:	.long	0	/* 初期状態はFEP OFF(透過) */
work_imode:	.long	7	/* bit2:全角(1), bit1:平仮名(1), bit0:ローマ字(1) */
out_ptr:	.long	out_buf
rom_len:	.word	0
edit_len:	.word	0
out_len:	.word	0
pending_byte:	.byte	0
pending_flag:	.byte	0
del_entry_kmode:	.long	0	/* 委譲INPUT入口のkmode */
pend_def_remain:	.byte	0	/* drain回収した定義展開の残りバイト数 */
	.balign	2
kc_entry_kmode:	.long	0
kc_swallow_no_toggle:	.byte	0	/* hook toggle suppress
					   during kc_chain_input swallow */
kb_off_result:	.byte	0	/* kb_off_toggle_match result (0=match) */
	.balign	2
rom_buf:	.space	8
edit_buf:	.space	256
out_buf:	.space	256
/* 0.2: single return queue, 512 words scan/ascii */
retq_head:	.word	0
retq_tail:	.word	0
retq_buf:	.space	1024
kouho_buf:	.space	128
kouzoku_buf:	.space	256
/* 辞書指定オプション /D /U /L の取り込み先 (各128バイト、NUL終端、未指定は空) */
	.globl	dic_path
dic_path:	.space	128	/* /D システム辞書 */
	.globl	user_path
user_path:	.space	128	/* /U 個人辞書 */
	.globl	learn_path
learn_path:	.space	128	/* /L 学習記録 */
	.globl	arena_kb
arena_kb:	.long	0	/* /M アリーナ容量 KB (libRK、0=既定値) */
env_path:	.space	128	/* /E キー定義ファイル (gas32) */
	.balign	2
	.globl	mofep_verbose
mofep_verbose:	.long	0	/* /V 起動詳細表示 (C側起動ローダが参照) */

/* C言語用スタック (常駐部。C呼び出し時にspを切り替える) */
/* .bssはリンカスクリプトで.dataへ畳まれ、ファイル内ゼロ埋めになる */
	.section	.bss,"aw",@nobits
	.balign	4
	.globl	c_stack
c_stack:	.space	32768	/* gas11: libanthy用に拡大 */
	.globl	c_stack_top
c_stack_top:

/* ------------------------------------------------------------------------------ */
/* 初期化ルーチン (.init_text: 常駐末尾__resident_end以降、常駐後は解放される) */
/* ------------------------------------------------------------------------------ */
	.section	.init_text,"ax"
	.balign	2
cmd_init:
	move.l	18(%a5),init_arg_ptr.l	/* DEVIO_ARGUMENT: 引数文字列列へのポインタ */
	move.l	%a5,-(%sp)
	/* C言語用.bssゼロクリア (ファイル内ゼロ埋めに頼らず明示的に行う) */
	lea.l	__bss_start.l,%a0
	lea.l	__bss_end.l,%a1
L_bss_zero:
	cmpa.l	%a1,%a0
	jcc	L_bss_done	/* a0 >= a1 (unsigned) */
	clr.b	(%a0)+
	jra	L_bss_zero
L_bss_done:
	clr.w	-(%sp)
	pea.l	con_name(%pc)
	.word	0xff3d	/* DOS _OPEN */
	addq.l	#6,%sp
	tst.l	%d0
	jmi	L_init_hook
	move.w	%d0,%d4
	move.w	%d0,%d1
	subq.w	#6,%d1
	add.w	%d1,%d1
	movea.l	0x1c2c.l,%a0
	moveq.l	#0,%d0
	move.b	1(%a0,%d1.w),%d0
	subq.w	#6,%d0
	mulu.w	#96,%d0
	movea.l	0x1c30.l,%a0
	adda.l	%d0,%a0
	movea.l	2(%a0),%a0
	move.l	6(%a0),old_con_strat.l
	move.l	10(%a0),old_con_intr.l
	move.w	%d4,-(%sp)
	.word	0xff3e	/* DOS _CLOSE */
	addq.l	#2,%sp
L_init_hook:
	lea.l	h_ff21.l,%a0	/* 絶対アドレス: .init_textからPC16で届かない */
	move.w	#0xff21,%d1
	jbsr	Hook
	move.l	%d0,old_ff21.l
	lea.l	h_ff22.l,%a0	/* 絶対アドレス: .init_textからPC16で届かない */
	move.w	#0xff22,%d1
	jbsr	Hook
	move.l	%d0,old_knjvec.l
	lea.l	h_ff23.l,%a0	/* 絶対アドレス: .init_textからPC16で届かない */
	move.w	#0xff23,%d1
	jbsr	Hook
	move.l	%d0,old_ff23.l
	lea.l	h_ff24.l,%a0	/* 絶対アドレス: .init_textからPC16で届かない */
	move.w	#0xff24,%d1
	jbsr	Hook
	move.l	%d0,old_ff24.l
	/* _B_KEYINP hook removed: toggle detection is in get_key */
	jbsr	parse_dic_options
	jbsr	print_startup_msg	/* 通常時バナー1行、/V時はオプション詳細も */
	jbsr	print_dic_load	/* /D辞書読み込み (星の伸び、失敗時は理由表示) */
	jbsr	print_keybind_load	/* KEYBIND件数は/V時と不正行ありの時だけ */
	jbsr	print_anthy_init	/* libanthy初期化 (テスト行は/V時のみ) */
	move.b	#1,init_done.l
	movea.l	(%sp)+,%a5
	/* gas10: 辞書読み込み成功時は常駐末尾を辞書バッファ終端まで延ばす。
	   _MALLOC確保はcmd_init時点ではドライバ像と重なるため使わない。 */
	tst.l	dic_resident_end.l
	jeq	L_resident_dic
	move.l	dic_resident_end.l,14(%a5)	/* 辞書+作業アリーナ込みで常駐 */
	jra	L_resident_done
L_resident_dic:
	tst.l	dic_size.l
	jeq	L_resident_normal
	move.l	dic_buf.l,%d0
	add.l	dic_size.l,%d0
	move.l	%d0,14(%a5)	/* 辞書込みで常駐 (初期化コード部も含まれる) */
	jra	L_resident_done
L_resident_normal:
	move.l	#__resident_end,14(%a5)	/* .init_text以降を解放 */
L_resident_done:
	clr.w	%d0
	jmp	intr_exit.l	/* 常駐部へ戻る: PC16分岐不可 */
Hook:
	move.l	%a0,-(%sp)
	move.w	%d1,-(%sp)
	.word	0xff25	/* DOS _INTVCS */
	addq.l	#6,%sp
	rts
con_name:	.ascii	"CON"
	.byte	0

/* .end */


init_arg_ptr:	.long	0

/* 引数解析: DEVIO_ARGUMENTはNUL区切り文字列列。先頭は自ファイル名、以降が引数、空文字列で終端 (condrv.s option_check方式) */
/* /D<path> /U<path> /L<path> /E<path> (大小文字区別なし、/D=<path>形式も可) をワークエリアへコピー。
   /V は起動詳細表示フラグを立てるだけ (パスなし)。未知オプションは無視。 */
parse_dic_options:
	movem.l	%d0-%d2/%a0-%a2,-(%sp)
	movea.l	init_arg_ptr.l,%a2
	move.l	%a2,%d0
	jeq	L_pdo_done
L_pdo_skip_name:		/* 自ファイル名を読み飛ばす */
	tst.b	(%a2)+
	jne	L_pdo_skip_name
L_pdo_next:
	move.b	(%a2),%d0
	jeq	L_pdo_done	/* 空文字列=終端 */
	cmpi.b	#'/',%d0
	jne	L_pdo_skip_arg
	move.b	1(%a2),%d0
	ori.b	#0x20,%d0	/* 小文字化 */
	cmpi.b	#'v',%d0
	jeq	L_pdo_verbose
	cmpi.b	#'m',%d0
	jeq	L_pdo_arena
	lea.l	dic_path.l,%a0
	cmpi.b	#'d',%d0
	jeq	L_pdo_copy
	lea.l	user_path.l,%a0
	cmpi.b	#'u',%d0
	jeq	L_pdo_copy
	lea.l	learn_path.l,%a0
	cmpi.b	#'l',%d0
	jeq	L_pdo_copy
	lea.l	env_path.l,%a0
	cmpi.b	#'e',%d0
	jne	L_pdo_skip_arg
L_pdo_copy:
	addq.l	#2,%a2		/* "/X" を飛ばす */
	cmpi.b	#'=',(%a2)
	jne	L_pdo_copy_loop
	addq.l	#1,%a2
L_pdo_copy_loop:
	moveq.l	#127,%d1	/* 最大127文字+NUL */
L_pdo_cl:
	move.b	(%a2),%d0
	jeq	L_pdo_cl_done
	move.b	%d0,(%a0)+
	addq.l	#1,%a2
	subq.w	#1,%d1
	jne	L_pdo_cl
L_pdo_cl_done:
	clr.b	(%a0)
L_pdo_skip_arg:			/* この引数の末尾(NULの次)へ */
	tst.b	(%a2)+
	jne	L_pdo_skip_arg
	jra	L_pdo_next
L_pdo_verbose:			/* /V: 詳細表示フラグを立てて引数を飛ばす */
	move.l	#1,mofep_verbose.l
	jra	L_pdo_skip_arg
L_pdo_arena:		/* /M=<KB>: アリーナ容量指定 (libRK) */
	addq.l	#2,%a2		/* "/M" を飛ばす */
	cmpi.b	#'=',(%a2)
	jne	L_pdo_arena_num
	addq.l	#1,%a2
L_pdo_arena_num:
	moveq.l	#0,%d1
L_pdo_arena_loop:
	move.b	(%a2),%d0
	subi.b	#'0',%d0
	cmpi.b	#9,%d0
	jhi	L_pdo_arena_done
	cmpi.w	#2000,%d1	/* 暴走防止: 20000KB超は打ち切り */
	jhi	L_pdo_arena_done
	mulu.w	#10,%d1
	ext.w	%d0
	add.w	%d0,%d1
	addq.l	#1,%a2
	jra	L_pdo_arena_loop
L_pdo_arena_done:
	move.l	%d1,arena_kb.l
	jra	L_pdo_skip_arg
L_pdo_done:
	movem.l	(%sp)+,%d0-%d2/%a0-%a2
	rts

/* 起動メッセージ: 通常時は英語バナー1行だけ。/V時は従来の
   オプション表示 (/D /U /L /E の指定パスと /V) も続けて出す。
   バナーのバージョンは mofep.h の MOFEP_VERSION と同期させること。
   IOCS _B_PRINT ($21, a1=文字列) で直接表示し、CON経由の再入を避ける */
print_startup_msg:
	movem.l	%d0-%d7/%a0-%a6,-(%sp)
	lea.l	str_startup(%pc),%a1
	jbsr	L_psm_print
/* /V detail lines (Engine/Dictionary/Keybind/User dictionary/
   Learning/Test/Arena, banner proposal v3) are printed by the
   C startup stages below, in role-name form. */
L_psm_done:
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
	rts
L_psm_print:
	moveq.l	#0x21,%d0	/* IOCS _B_PRINT */
	trap	#15
L_psm_ret:
	rts
#if defined(MOFEP_FP_TRACE) && defined(MOFEP_ENGINE_RK)
str_startup:	.ascii	"\r\nJapanese Front-End Processor MoFEP/C for X68000 version 0.5+fpdebug\r\n"
#elif defined(MOFEP_FP_TRACE) && defined(MOFEP_ENGINE_SJ3)
str_startup:	.ascii	"\r\nJapanese Front-End Processor MoFEP/S for X68000 version 0.5+fpdebug\r\n"
#elif defined(MOFEP_FP_TRACE)
str_startup:	.ascii	"\r\nJapanese Front-End Processor MoFEP/A for X68000 version 0.5+fpdebug\r\n"
#elif defined(MOFEP_ENGINE_RK)
str_startup:	.ascii	"\r\nJapanese Front-End Processor MoFEP/C for X68000 version 0.5\r\n"
#elif defined(MOFEP_ENGINE_SJ3)
str_startup:	.ascii	"\r\nJapanese Front-End Processor MoFEP/S for X68000 version 0.5\r\n"
#elif defined(MOFEP_ENGINE_MZCJR)
str_startup:	.ascii	"\r\nJapanese Front-End Processor MoFEP/M for X68000 version 0.5\r\n"
#else
str_startup:	.ascii	"\r\nJapanese Front-End Processor MoFEP/A for X68000 version 0.5\r\n"
#endif
	.byte	0
	.balign	2

save_sp:	.long	0	/* init C呼び出し用 sp退避 (旧print_c_hello位置) */

/* C関数c_load_keybind(env_path)を専用スタックで呼び、戻り文字列を表示 (gas32) */
print_keybind_load:
	movem.l	%d0-%d7/%a0-%a6,-(%sp)
	move.l	%sp,save_sp.l
	lea.l	c_stack_top.l,%sp
	pea.l	env_path.l
	jsr	c_load_keybind.l
	addq.l	#4,%sp
	move.l	%d0,%a1
	moveq.l	#0x21,%d0	/* IOCS _B_PRINT */
	trap	#15
	movea.l	save_sp.l,%sp
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
	rts

/* C関数c_load_dic(dic_path, dic_area, dev_header)を専用スタックで呼び、戻り文字列を表示 */
/* 辞書バッファ/サイズはC側常駐ワーク dic_buf/dic_size に保持される */
/* 読み込み失敗時も常駐は続行する (ローマ字変換のみ) */
print_dic_load:
	movem.l	%d0-%d7/%a0-%a6,-(%sp)
	move.l	%sp,save_sp.l	/* 現在のspを退避 (.init_text内ワーク) */
	lea.l	c_stack_top.l,%sp	/* 専用スタックへ切り替え */
	pea.l	dev_header.l	/* 引数3: ドライバ先頭アドレス (重なり確認用) */
	pea.l	dic_area.l	/* 引数2: 辞書バッファ (初期化コード直後) */
	pea.l	dic_path.l	/* 引数1: /Dパス文字列 */
	jsr	c_load_dic.l	/* d0 = 状態文字列ポインタ */
	lea.l	12(%sp),%sp
	move.l	%d0,%a1
	moveq.l	#0x21,%d0	/* IOCS _B_PRINT */
	trap	#15
	movea.l	save_sp.l,%sp	/* sp復元 */
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
	rts

/* C関数c_engine_init(user_path, learn_path)を専用スタックで呼び、
   戻り文字列を表示。/U /Lのパスはここで渡すだけで、ファイルは
   初回変換時に遅延オープンされる。
   通常成功時は空文字列 (テスト行は/V時のみ)、失敗時は理由行。 */
print_anthy_init:
	movem.l	%d0-%d7/%a0-%a6,-(%sp)
	move.l	%sp,save_sp.l
	lea.l	c_stack_top.l,%sp
	pea.l	learn_path.l	/* 引数2: /Lパス文字列 */
	pea.l	user_path.l	/* 引数1: /Uパス文字列 */
	jsr	c_engine_init.l	/* d0 = 状態文字列ポインタ */
	addq.l	#8,%sp
	move.l	%d0,%a1
	moveq.l	#0x21,%d0	/* IOCS _B_PRINT */
	trap	#15
	movea.l	save_sp.l,%sp
	movem.l	(%sp)+,%d0-%d7/%a0-%a6
	rts

/* gas10: 辞書バッファは初期化コード直後。読み込み成功時は
   cmd_initが常駐末尾を dic_buf+dic_size まで延ばして申告する。
   イメージ末尾なのでファイルサイズには含まれない。 */
	.balign	4
	.globl	dic_area
dic_area:
