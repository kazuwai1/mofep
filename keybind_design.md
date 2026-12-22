# myfep キーバインド設計メモ

2026-12-19 Yasueと検討。参考: ASK68K v3.01 キー操作定義 ENV1.ASK。
前提: かな漢字変換エンジンは libanthy（SJISブリッジ経由）。状態は「入力中」と「変換中」の2状態に分け、同じキーが状態で意味を変える。

## 現在実装済み（myfep27）

- FEP ON/OFF: Ctrl+XF1（トグル）
- 確定: ENTER

## エンジン連携が必要な操作

| 操作 | キー | 備考 |
|---|---|---|
| かな→漢字変換 | XF3 または スペース | 入力中→変換中へ |
| 次候補 | XF3 または スペース | 変換中 |
| 前候補 | Shift+XF3 | 変換中 |
| 文節移動 | XF1（←）、XF2（→） | 変換中 |
| 文節切り直し | Shift+XF1（短く）、Shift+XF2（長く） | 変換中、anthy_resize_segment |
| 変換キャンセル | ESC | 変換中文字列をかなに戻して入力中へ。エンジン側は文節状態を破棄 |
| 候補一覧ページ送り | DOWN（次）/ UP（前） | ENV1のNEXTBLOCK/BACKBLOCK。候補一覧表示を入れるなら必須 |
| 確定＋学習通知 | ENTER / XF5 | 変換後に確定したら anthy_commit_segment で学習させる |
| 先頭文節だけ確定 | Shift+ENTER / Shift+XF5 | ENV1では未定義（TOPENTER=CTRL+Jの代替として採用）。残りは変換継続 |

## myfep側だけで処理できる操作

| 操作 | キー | 備考 |
|---|---|---|
| 確定 | XF5 | ENTERと同等。変換中は学習通知とセット |
| 強制ひらがな変換 | Ctrl+XF2 | 全角ひらがな化 |
| 強制かたかな変換 | Ctrl+XF3 | 全角カタカナ化 |
| 強制半角変換 | Ctrl+XF4 | 半角化 |
| ローマ字化 | Ctrl+XF5 | ENV1のZENKAKU定義だが実挙動はローマ字化（ASK68K v3.02実機確認、2026-12-19） |

変換中（連文節変換後）にXF1/XF2で文節移動し、Ctrl+XF2〜XF5を使うと選択中の文節だけに作用する（ASK68K v3.02実機確認）。再現にはlibanthy連携が必要（文節の読み・候補取得）。Ctrl+XF5→Ctrl+XF4のように連続操作すると、ローマ字化した文字列を半角化する、という逐次変換になる。
| 変換前編集 | LEFT/RIGHT/HOME、CLR、DEL、BackSpace | 途中編集を許すかは要決定（現状は末尾追加＋BackSpaceのみ） |
| 入力モード切替 | F10（TYPE） | ローマ字／かな、全角／半角。初期値はDEFROME/DEFZEN/DEFHIRA相当 |

## 後回し

- 単語登録 F8（DIC）／学習 F9（LEARN）: 学習辞書の固定ファイル名化とセット
- コード入力 F7（CODE）: JIS区点入力。KNJCTRL #9・#10と関係
- エコーモード F6（ECHO）: 表示方法の切替

## 候補一覧表示（ASK68Kの挙動、2026-12-19 Yasue確認）

- ローマ字かな変換でFEP領域の一行バッファに連文節を入力
- 変換（XF3/SPACE）で変換中モードに入り、まず最初の変換結果を表示
- その状態で注目文節の移動（XF1/XF2）、縮み伸ばし（Shift+XF1/XF2）ができる
- 注目文節をさらに変換（XF3/SPACE）すると、FEP領域が次候補一覧表示になる
- 一覧はFEP領域の幅を使って、次候補・次々候補…と横に並べて表示。各候補の前に数字が付いていたかもしれない（要実機確認）
- 一覧表示中は横カーソル（LEFT/RIGHT）で候補を1個ずつ前後、縦カーソル（UP/DOWN＝BACKBLOCK/NEXTBLOCK）で行（BLOCK）ごと更新

## キー定義の設定変更（2026-12-19 Yasue方針、2026-12-21設計確定・同日追補）

- ASK1.ENVのように、キー定義を設定変更可能にする
- 定義ファイルの書式を決めて、組み込み時に読み込む形式でよい
- 理由: X68000は実機とエミュレータで接続キーボードが全然違うことがあり、X68000専用キーボード以外ではXF1〜XF5が無い前提のキーバインドも考えておくと便利。XFの無い普通のキーボードでも日本語入力の敷居を下げるのが目的（2026-12-21 Yasue）
- 機能キーワードはASKから丸写しせず独自に決める（2026-12-19 Yasue方針）。下記の機能名がその案

### 書式

```
機能名 = キー定義
```

- 1行1定義。組み込み時に読む設定ファイル（起動オプションでパス指定する形を想定。オプション文字は実装時に決定）
- 空白は無視。空行は読み飛ばす
- **コメント行は行頭を `#` で始める**（2026-12-21 Yasue指示）。その行は行末まで読み飛ばす。行頭の空白の後に `#` がある場合もコメント行としてよい
- `;` はコメント記号として使わない（従来案の `;` コメントは撤回）。行末コメントも認めず、説明は `#` の行として定義行の前に書く。`;` を含む行は不正行として読み飛ばす
- 機能名・キー名の大文字小文字は区別しない
- 定義ファイルが無い／読めない場合は現行割り当て（gas31時点）で動作する。ファイルがあっても、書かれていないスロットは現行割り当てのまま（下記「スロット単位の置換」参照）
- 不正な行（未知の機能名・キー名、テイルレター付け忘れ・範囲外等）は、存在しないものとして扱う（2026-12-21 Yasue決定）。読み飛ばすだけでなく、「定義が現れた」ことにも数えないため、そのスロットは現行割り当てを維持する（組み込み自体は失敗させない）

### 多重定義（1機能に複数キー）

ASK68KのENVファイルの方式に倣い、各機能名に `1`〜`3` のテイルレター（末尾数字）を付けることで多重定義を3個まで認める（2026-12-21 Yasue指示）。

```
CONVERT1 = XF3
CONVERT2 = SPACE
CONVERT3 = CTRL+W
```

- **テイルレター `1`〜`3` は必須**。付け忘れた定義（例: `CONVERT = SPACE`）は無視される。従来案の「数字なしは `機能名1` と同じ扱い」は撤回する
- `0` や `4` 以上のテイルレターも範囲外として、その定義は無視される
- 同じ機能・同じテイルレターの定義が複数現れた場合の扱い（後勝ち等）は実装時に決める
- **置換はスロット単位**（2026-12-21 Yasue決定）。書かれたスロットだけを置き換え、書かれていないスロットはデフォルト（現行割り当て）を維持する。例えば `CONVERT2 = NULL` と書いても `CONVERT1` のXF3は残り、逆に `CONVERT3 = OPT2` を書き足してもXF3／Spaceは消えない。機能全体の割り当てを置き換える方式は採らない
- **同じキーの複数機能割り当ては、状態で有効な機能が排他になる範囲では共存可能**（2026-12-21 Yasue決定）。状態は入力中／変換中・文節表示／一覧中の3つで判定する。現行のSpace（入力中＝変換開始、変換中＝次候補）やENTER（固定確定＋`COMMIT`）はこの規則で共存する。排他にならない組み合わせ（例: 一覧中でも有効な文節移動と一覧操作を同じカーソルキーに割り当てる場合）の扱いは実装時に決める

### 未定義の明示（`= NULL`）

あえて未定義であることを定義ファイル中に書けるよう、キー定義に `NULL` を書けるようにする（2026-12-21 Yasue指示）。そのスロットにはキーを割り当てない、という明示である。

```
# 強制ローマ字化を使わない（機能ごと無効化）
FORCE_ROMAJI1 = NULL
# 多重定義の2つ目だけ無効化（CONVERT1／3は有効）
CONVERT2      = NULL
```

- 置換ルールとの関係: 置換はスロット単位なので、`NULL` はそのスロットを空にする（キーなしにする）という意味になる。ある機能の全スロットを `NULL` にすればその機能は無効化でき、書かれていないスロットはデフォルト維持である点と対比すると、「書かない＝デフォルト維持」「`NULL` と書く＝そのスロットを意図的に空にする」と区別できる
- 多重定義の一部だけを外す場合も同じで、`CONVERT2 = NULL` のように該当スロットだけ `NULL` にすれば、他のスロット（書かれていなければデフォルト含む）はそのまま有効
- `NULL` も大文字小文字は区別しない（`null` でも可）。修飾との組み合わせ（`CTRL+NULL` 等）は不正行として読み飛ばす
- 固定挙動（ENTER確定本体、BS/DEL後方削除）は定義対象外なので、`NULL` を書いても無効化できない。ESCキャンセルはgas34から `CANCEL_CONVERSION` として定義対象で、`NULL` で無効化できる

### キー定義の書き方

- 修飾: `CTRL+`、`SHIFT+` のどちらか一方だけをキー名の前に付ける。**Ctrl+Shift+キーの二重修飾は無し**（2026-12-21 Yasue決定）。定義不可であり、判定もしない（`CTRL+SHIFT+キー` と書いた行は不正行として読み飛ばし、実際にCtrlとShiftを両方押した打鍵はどの定義にもマッチしない）。仕様を簡単にするためである
- 修飾の一致方式は上記決定で解消する: 定義の修飾（なし／Ctrlのみ／Shiftのみ）と実際の修飾状態の完全一致で判定する。例えば `SPACE` の定義はShift+Spaceにはマッチせず、`SHIFT+SPACE` の別定義が必要になる。現行のCtrl優先判定（Ctrl+Shift+XF3が強制カタカナ化になる等）は採らない
- 特殊キー名: `XF1`〜`XF5`、`F1`〜`F10`、`SPACE`、`ESC`、`ENTER`、`BS`、`DEL`、`LEFT`、`RIGHT`、`UP`、`DOWN`、`HOME`、`END`、`CLR`、`OPT1`、`OPT2`、`BACKSLASH`（¥キー、gas34で追加。scan `$0E`）
- **Ctrl+英数字**: `CTRL+0`〜`CTRL+9`、`CTRL+A`〜`CTRL+Z` を定義可能にする（XFの無い普通のキーボード向け、2026-12-21 Yasue指示）。a-zとA-Zは別々に定義できなくてよい（大文字小文字区別なし）
  - 注意: Ctrl+英数字はアプリ側（エディタ等）の制御コードと衝突しうる。FEP ONの間はFEPが横取りするのが前提で、割り当ては利用者の責任とする。空入力時の透過（BS/DEL/カーソル）とは別扱い
  - コード衝突の注意: 端末コードとしては `CTRL+I`＝Tab、`CTRL+M`＝Enter（CR）、`CTRL+H`＝BS、`CTRL+[`＝Esc と同じコードになる。myfepのキー判定はscanコード＋修飾状態が基本なので区別できる可能性があるが、drainで回収したasciiのみのバイト（scanなし）では区別できない。区別できない経路がある間はこれらの割り当てを避けるのが安全（下記XF無し向けサンプルでも避けている）
  - Ctrl+数字のasciiは実機確認済み（keyprobe2、2026-12-21）: Ctrl+1〜9はscan `$02`〜`$0A`、Ctrl+0はscan `$0B`、いずれもascii=`$00`、SFTSNS=`$02`。asciiが数字にならないため、drain回収バイトが数字入力に混入する心配はない（判定はscanで行う）
- `CTRL+SPACE` と `CTRL+BACKSLASH`（uum／uim-anthyのON/OFF）は定義可能（gas34）。実機値（keyprobe2）: Ctrl+SPACEはscan `$35` ascii `$20`、Ctrl+\（¥キー）はscan `$0E` ascii `$1C`、どちらもSFTSNS `$02`。Ctrl+SPACEは既存キー名 `SPACE` の修飾付きで書け、`BACKSLASH` キー名を新設した。XF無し向けサンプルのON/OFFは、文節伸長のCtrl+Oと被るcanuum式Ctrl+Oを避け、エディタのset-markとぶつかりうるCtrl+SPACEも避けて、`CTRL+BACKSLASH` を採用する（2026-12-21 Yasue決定）。`CTRL+^`（コード入力）等の他の記号キーは未対応のまま
- 逃げ道としてscanコード直指定も用意する（例: `SCAN_55`）。未知キーボードでキー名に無いキーを使いたい場合用。修飾との組み合わせも可（例: `CTRL+SCAN_55`）
- 未定義の明示: `NULL`（上記「未定義の明示」節参照）

### 機能一覧（定義対象、19機能＋予約1）

状態による意味の分岐はドライバ側が持つ。定義は「キー→機能」を決めるだけ。

| 機能名 | 意味 | 現行割り当て（デフォルト） | 備考 |
|---|---|---|---|
| `TOGGLE_FEP` | FEP ON/OFFトグル | Ctrl+XF1 | ON/OFFは分けずトグル1つ。KEYINPフックで検出するため、割り当て可能なキーは特殊キー／修飾付きに制限する（通常文字キーは禁止）。**ON/OFFキーは原則アプリへ渡せない**点の考慮が要る（2026-12-21 Yasue指摘、下記実装時論点参照） |
| `CONVERT` | 変換開始 | XF3／Space | 入力中→変換中。**変換開始はSPACE（もしくはXF3）**であり、Shift+SPACEは変換開始には使わない（2026-12-21 Yasue決定、下記 `PREV_CANDIDATE` 参照）。空入力Spaceは半角スペース透過、辞書なし時はSpaceはかな確定・XF3は無効（固定挙動）。**OPT2へのデフォルト割り付けは無し**（2026-12-21 Yasue指示。gas31まではOPT.2も変換キーだが、デフォルト定義からは外す。使いたい場合は定義ファイルで `CONVERT3 = OPT2` のように割り当てれば使える） |
| `NEXT_CANDIDATE` | 次候補（一覧表示へ入る） | XF3／Space | 変換開始とは**分けて**定義する。デフォルトで同じキーを書けば現行挙動。「変換はSpace、次候補は別キー」も可能になる。OPT2は上記同様デフォルト無し（定義ファイルで割り当て可） |
| `PREV_CANDIDATE` | 前候補（一覧表示へ入る） | Shift+XF3／Shift+Space | 変換中のみ。**Shift+SPACEは変換中の前候補だけ**であり、入力中Shift+SPACEでの変換開始は廃止する（2026-12-21 Yasue決定。変換開始はSPACEもしくはXF3）。入力中にShift+SPACEを押しても変換は始まらない |
| `PREV_SEGMENT` | 注目文節を前へ | XF1 | 変換中のみ。一覧からは抜ける |
| `NEXT_SEGMENT` | 注目文節を次へ | XF2 | 同上 |
| `SHRINK_SEGMENT` | 文節を短く | Shift+XF1 | 変換中のみ |
| `EXTEND_SEGMENT` | 文節を長く | Shift+XF2 | 変換中のみ。最終文節では無効 |
| `COMMIT` | 確定 | ENTER／XF5 | ENTER本体は固定推奨（定義で外せない）。XF5相当の代替確定キーを変更可能にする。文節表示中＝全文節確定＋学習通知、一覧中＝候補決定して文節表示へ、入力中＝かな確定 |
| `COMMIT_FIRST_SEGMENT` | 先頭文節だけ確定 | Shift+ENTER／Shift+XF5 | 変換中のみ。残りは変換継続 |
| `CANCEL_CONVERSION` | 変換キャンセル | ESC | gas34でテーブル化（機能id 18、デフォルトはスロット1=ESC、2/3=NULL）。`CANCEL_CONVERSION2 = CTRL+G` でESCとCtrl+Gの両方にバインドでき、`CANCEL_CONVERSION1 = NULL` でESCキャンセルを本当に無効化できる。全状態で有効とし、変換中はキャンセル、入力中はESCをアプリへ透過しCtrl+G等は読み捨てることでESC透過を保つ。scanなしESCバイト（定義展開の先頭、ED.XのDEL=ESC $18等）は入力中はマッチさせず展開バイト素通しを優先する |
| `FORCE_HIRAGANA` | 強制ひらがな化 | Ctrl+XF2 | 入力中＝全体、変換中＝注目文節のみ |
| `FORCE_KATAKANA` | 強制カタカナ化 | Ctrl+XF3 | 同上 |
| `FORCE_HALFWIDTH` | 強制半角化 | Ctrl+XF4 | 同上 |
| `FORCE_ROMAJI` | 強制ローマ字化 | Ctrl+XF5 | gas32で実装済み。入力中・注目文節の両方。Ctrl+XF4との逐次操作（半角ローマ字化）も対応 |
| `LIST_PREV` | 一覧：前候補へ | LEFT | 一覧中のみ。文節移動にカーソルを使う定義と競合しうるため定義可能にする |
| `LIST_NEXT` | 一覧：次候補へ | RIGHT | 同上 |
| `LIST_PREV_PAGE` | 一覧：前ページ（BLOCK）へ | UP | 同上 |
| `LIST_NEXT_PAGE` | 一覧：次ページ（BLOCK）へ | DOWN | 同上 |
| `DELETE_BACKWARD` | 後方削除 | BS／DEL | 固定推奨。BSは固定、DELは空入力透過・定義展開と絡むため触らない方が安全。機能名は予約のみ |

固定挙動（定義対象外）:

- 空入力時のBS/DEL/カーソルキー透過（gas31で安定）
- 通常文字入力、空入力Space・空入力ENTERの透過
- 一覧表示への入場（次候補／前候補の副作用であり独立機能ではない）

### 将来候補（未実装、機能名の予約案）

| 機能名案 | 意味 | 備考 |
|---|---|---|
| `CYCLE_INPUT_MODE` | 入力モード切替（ローマ字／かな、全角／半角、ひらがな／カタカナ） | F10相当。1機能で循環か軸ごとに分けるか（`TOGGLE_ROMAJI_KANA` 等）は実装時に決定 |
| `REGISTER_WORD` | 単語登録 | F8相当。学習辞書とセット。uum／canuumではCtrl+T |
| `TOGGLE_LEARNING` | 学習の有効／無効切替 | F9相当 |
| `CODE_INPUT` | コード入力（JIS区点） | F7相当。uumではCtrl+^だが、記号キーは定義可能範囲外（未決定） |
| `CYCLE_ECHO_MODE` | エコー／表示モード切替 | F6相当 |
| `EDIT_LEFT`／`EDIT_RIGHT`／`EDIT_HOME`／`EDIT_END` | 変換前編集のカーソル移動 | 途中編集を許すか決めてから。一覧操作・空入力透過と競合。uum系ではCtrl+B／Ctrl+F／Ctrl+A／Ctrl+E |
| `DELETE_FORWARD`／`CLEAR_INPUT` | 前方削除・全消去 | DELは現行の後方削除・透過と衝突するため要整理。uum系では前方削除Ctrl+D、全消去Ctrl+U |
| `RECONVERT` | 再変換 | uumではCtrl+R（設定による）。確定済み文字列の再変換はmyfep側の仕組み自体が未検討 |

候補の数字直接選択（1〜9）は定義対象外の固定挙動を想定（一覧中のみ数字を横取りする形。ASKで数字表示があったか未確認）。

### デフォルト定義（現行割り当ての再現）

定義ファイルが無い場合の内部デフォルトはこれと等価。利用者が書き換える際の雛形としても使える。

```
TOGGLE_FEP1         = CTRL+XF1
CONVERT1            = XF3
CONVERT2            = SPACE
NEXT_CANDIDATE1     = XF3
NEXT_CANDIDATE2     = SPACE
PREV_CANDIDATE1     = SHIFT+XF3
PREV_CANDIDATE2     = SHIFT+SPACE
PREV_SEGMENT1       = XF1
NEXT_SEGMENT1       = XF2
SHRINK_SEGMENT1     = SHIFT+XF1
EXTEND_SEGMENT1     = SHIFT+XF2
COMMIT1             = XF5
COMMIT_FIRST_SEGMENT1 = SHIFT+XF5
FORCE_HIRAGANA1     = CTRL+XF2
FORCE_KATAKANA1     = CTRL+XF3
FORCE_HALFWIDTH1    = CTRL+XF4
FORCE_ROMAJI1       = CTRL+XF5
LIST_PREV1          = LEFT
LIST_NEXT1          = RIGHT
LIST_PREV_PAGE1     = UP
LIST_NEXT_PAGE1     = DOWN
CANCEL_CONVERSION1  = ESC
```

（ENTER確定、Shift+ENTER先頭文節確定、BS/DEL後方削除は固定挙動として常時有効。ESCキャンセルはgas34から `CANCEL_CONVERSION` のデフォルト定義）

使わない機能は `FORCE_ROMAJI1 = NULL` のように書けば無効化できる。例えばSpaceで変換したくない場合は `CONVERT2 = NULL` と `NEXT_CANDIDATE2 = NULL` を書く（XF3だけが変換キーになる）。逆にOPT2を変換キーにしたい場合は `CONVERT3 = OPT2` と `NEXT_CANDIDATE3 = OPT2` を書き足す（デフォルトではOPT2に割り付け無し）。

### XF無し環境向け代替定義例（uum／canuum／uim-anthy参考）

普通のキーボード（XF1〜XF5が無い）向けのサンプル。割り当ては端末向け日本語入力 `uum`（Wnn）／`canuum`（Canna）／`uim-anthy` の標準的なキーバインド（Emacs風・Ctrlキー中心）を参考にする（2026-12-21 Yasue指示）。割り当ては一例で、利用者が調整する前提。

参考にした対応（代表的な標準設定）:

| 操作 | uum | canuum | uim-anthy |
|---|---|---|---|
| 日本語ON/OFF | Ctrl+\／Ctrl+Space | Ctrl+O／XF1 | Ctrl+Space／Ctrl+\ |
| 変換開始 | Space／Ctrl+W | Space／Ctrl+W | Space |
| 次候補 | Space／Ctrl+N | Space／Ctrl+N | Space／Ctrl+N／↓ |
| 前候補 | Ctrl+P | Ctrl+P | Ctrl+P／↑ |
| 確定 | Enter／Ctrl+L | Enter | Enter／Ctrl+J |
| 現在文節のみ確定 | Ctrl+J | Ctrl+J（設定による） | ― |
| 変換キャンセル | Ctrl+C／Ctrl+G | Ctrl+G | Ctrl+G／Esc |
| 入力全消去 | Ctrl+U | Ctrl+U | Ctrl+U |
| 次／前の文節 | Ctrl+F／Ctrl+B（→／←） | 同左 | 同左 |
| 文節を伸ばす／縮める | Ctrl+O／Ctrl+I（Shift+→／Shift+←） | 同左 | 同左 |
| ひらがな／全角カタカナ／半角カタカナ／全角英数／半角英数 | F6／F7／F8／F9／F10 | 同左 | 同左 |
| 単語登録 | Ctrl+T | Ctrl+T | 外部ツール |
| 再変換 | Ctrl+R（設定による） | ― | 設定可 |

これをmyfepの機能名へ写したサンプル:

確定形は `myfep_xfless.env`（gas34、23定義）として同梱する。以下はその内容:

```
# XF1-XF5の無いキーボード向け（uum/canuum/uim-anthy参考）
# ON/OFFはCtrl+\（uum/uim-anthy）。canuumのCtrl+Oは文節伸長と
# 被るため避け、Ctrl+Spaceはエディタのset-markとぶつかりうるため避ける
TOGGLE_FEP1           = CTRL+BACKSLASH
# 変換・次候補はSpace、次候補の別キーとしてCtrl+N（uum系共通）
CONVERT1              = SPACE
CONVERT2              = CTRL+W
NEXT_CANDIDATE1       = SPACE
NEXT_CANDIDATE2       = CTRL+N
# 前候補はCtrl+P（uum系共通）。Shift+Spaceは変換中の前候補だけの別キー
# （入力中Shift+Spaceでの変換開始は廃止）
PREV_CANDIDATE1       = CTRL+P
PREV_CANDIDATE2       = SHIFT+SPACE
# 文節移動はCtrl+B／Ctrl+F（uum系共通）
PREV_SEGMENT1         = CTRL+B
NEXT_SEGMENT1         = CTRL+F
# 文節伸縮はShift+カーソル（uum系にもある形）。
# Ctrl+I（縮小）がTabとコード衝突するためCtrl+I／Ctrl+O対は未採用
SHRINK_SEGMENT1       = SHIFT+LEFT
EXTEND_SEGMENT1       = SHIFT+RIGHT
# 確定はENTER（固定）で足りるため代替確定キーは無しにする。
# 先頭文節確定はuum系のCtrl+J（Shift+ENTER固定も併用可）
COMMIT1               = NULL
COMMIT_FIRST_SEGMENT1 = CTRL+J
# 強制変換4種はF6-F9に対応付ける（下記注記参照）
FORCE_HIRAGANA1       = F6
FORCE_KATAKANA1       = F7
FORCE_HALFWIDTH1      = F8
FORCE_ROMAJI1         = F9
# キャンセルはESCとCtrl+Gの両方（gas34でテーブル化）
CANCEL_CONVERSION1    = ESC
CANCEL_CONVERSION2    = CTRL+G
# 候補一覧はカーソルキー（myfep従来通り、上下はページ送り）
LIST_PREV1            = LEFT
LIST_NEXT1            = RIGHT
LIST_PREV_PAGE1       = UP
LIST_NEXT_PAGE1       = DOWN
# 以下は未実装機能の予約例（コメント行なので現状は無効。
# 搭載するかどうかも含めて今後検討）
# CLEAR_INPUT1        = CTRL+U
# DELETE_FORWARD1     = CTRL+D
# REGISTER_WORD1      = CTRL+T
# RECONVERT1          = CTRL+R
```

対応付けと注意点:

- **強制変換4種とF6〜F9**: uum系の文字種変換はF6=ひらがな、F7=全角カタカナ、F8=半角カタカナ、F9=全角英数、F10=半角英数。myfepの強制変換はひらがな／カタカナ／半角／ローマ字の4種なので、F6〜F8はそのまま対応し、強制ローマ字化（全角ローマ字）をF9に対応付ける。F10（半角英数）に相当するmyfep機能は無く、半角ローマ字が欲しい場合はF9→F8の逐次操作（ローマ字化してから半角化）で得られる。なおuim-anthyには未変換時のCtrl+U（ひらがな）／Ctrl+I（カタカナ）／Ctrl+O（半角）／Ctrl+P（全角英数）／Ctrl+T（半角英数）という後変換キーもあるが、他機能と競合し状態依存も強いためサンプルでは採用しない
- **ON/OFF**: gas34で `BACKSLASH` キー名を新設し、サンプルはuum／uim-anthy式の `CTRL+BACKSLASH` を採用する。canuum式Ctrl+Oは文節伸長のCtrl+Oと被るため避け、Ctrl+Spaceはエディタによってset-mark機能とぶつかるため避ける（定義自体は可能、実機値scan `$35` ascii `$20`）。asciiのあるON/OFFキーをアプリへ渡さない仕組みはgas32で実装・実機確認済み（Ctrl+Oで確認）。空入力透過分類がCtrl+\のascii `$1C` を右カーソルと誤認しない対策もgas34で入れた（定義済みキー判定を透過判定より前に置き、ascii分類はscanなしバイトに限る）
- **コード衝突**: Ctrl+I＝Tab、Ctrl+M＝Enter、Ctrl+H＝BS、Ctrl+[＝Escは端末コードが同一。サンプルでは文節縮小にCtrl+Iを使わずShift+LEFTとし、確定にCtrl+M、後方削除にCtrl+H、キャンセルにCtrl+[は割り当てていない（ENTER／BS／ESCの固定挙動で足りる）。scanコードで区別できるかは実装時確認
- **確定と先頭文節確定**: uim-anthyではCtrl+Jが確定、uum／canuumではCtrl+Jが現在文節のみ確定と、流儀が割れる。myfepはENTER確定が固定で常時使えるため、サンプルではCtrl+Jを先頭文節確定（`COMMIT_FIRST_SEGMENT`）に充て、代替確定キー（`COMMIT`）は `NULL` で無効化する
- **候補一覧と↑↓**: uim-anthyでは次候補↓／前候補↑だが、myfepでは↑↓を一覧のページ送り（`LIST_PREV_PAGE`／`LIST_NEXT_PAGE`）に使っているため、サンプルでは次／前候補に↑↓を割り当てない。次／前候補は一覧中でも有効なのでページ送りとは状態で排他にならず、共存規則（排他範囲では共存可）の対象外である
- **文節移動とカーソル**: uum系では→／←でも文節移動できるが、myfepでは文節移動が一覧中でも有効（一覧から抜ける）で一覧操作（`LIST_PREV`／`LIST_NEXT`）と状態で排他にならないため、サンプルではCtrl+B／Ctrl+Fのみとする
- **キャンセル・全消去・削除**: キャンセルはgas34で `CANCEL_CONVERSION` をテーブル化し、サンプルではESCとCtrl+Gの両方にバインドする。Ctrl+U（全消去）、Ctrl+D（前方削除）、Ctrl+T（単語登録）、Ctrl+R（再変換）はmyfepに無い機能のため、サンプルではコメント行の予約例として示し、搭載するかどうかも含めて今後検討する
- Ctrl+英数字はエディタの制御コードと衝突しうる。FEP ONの間はFEPが横取りする前提で、実際の割り当ては利用環境に合わせて選ぶ

### 実装時の論点（未決定）

- 定義ファイルのパス指定方法（起動オプション文字。/D辞書・/U個人辞書・/L学習記録と並ぶ形が自然）
- 同じキーの複数機能割り当てのうち、状態（入力中／変換中・文節表示／一覧中）で排他にならない組み合わせの扱い（排他範囲での共存は2026-12-21決定済み）
- `TOGGLE_FEP` に割り当て可能なキーの制限範囲（フック検出の都合。Ctrl+英数字を許す場合、KEYINPフック側でscan＋修飾判定ができるか要確認）
- **FEP ON/OFFキーをアプリへ渡さない仕組み**（2026-12-21 Yasue指摘、未決定）: ON/OFFキーは原則アプリへ渡せない。現行Ctrl+XF1はascii=$00のためアプリ側で捨てられるが、Ctrl+O等asciiのあるキーを割り当てると、フックはキーを消費しないためFEP ON/OFFと同時にアプリ（エディタ等）のコマンドも実行されてしまう。シェルの1行エディタには「次の入力はエスケープする」ようなシーケンスもあり、ON/OFFキーがアプリ側の状態機械に食い込む可能性がある。フックで戻り値のasciiを潰す等の対策は、gas29のND_INPUT凍結の前例があるため、CON経路・KEYCTRL経路・旧CON委譲経路それぞれで挙動確認が要る。TOGGLEキーと他機能の同一キー割り当てによる二重発火（フックと入力ループの両方で発火）の禁止／抑止も含めて実装前に決める
- `CTRL+^` 等、BACKSLASH以外の記号キーをキー名として許すか（コード入力等）。`CTRL+SPACE`／`CTRL+BACKSLASH` はgas34で対応済み
- Ctrl+I／Ctrl+M／Ctrl+H／Ctrl+[ とTab／Enter／BS／Escを、scanコード判定で全経路（drain回収バイト含む）区別できるか
- `DELETE_BACKWARD` を実際に変更可能にするか（予約のみか）。`CANCEL_CONVERSION` はgas34で変更可能になった（XF無し向けはESC＋Ctrl+G）
- 定義の内部表現（キー判定はアセンブラ側、定義ファイル解析はC側が自然。判定テーブルをC側で構築してアセンブラから参照する形）

## 未決定事項

- 変換前文字列の途中編集を許すかどうか
- 強制変換キーを変換中に押したときの扱い（無効 or キャンセルして適用）
- 候補一覧の数字による直接選択を入れるかどうか（ASK68Kで数字が付いていたか要確認）
