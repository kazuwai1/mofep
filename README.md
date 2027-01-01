# MoFEP

X68000 / Human68k 用の日本語入力フロントエンドプロセッサ（FEP）です。
ローマ字入力からかなへ変換し、漢字変換（文節移動・伸縮、
候補選択・候補一覧、強制変換）を行います。デバイスドライバ
（`.sys`）として常駐します。

変換エンジンはビルド時に選択する4種類があり、生成物も別です。

| 生成物 | エンジン | ビルド |
|---|---|---|
| `mofepa.sys`（MoFEP/A） | Anthy（libanthy） | `make` |
| `mofepc.sys`（MoFEP/C） | Canna（libRK） | `make ENGINE=rk` |
| `mofeps.sys`（MoFEP/S） | sj3 | `make ENGINE=sj3` |
| `mofepm.sys`（MoFEP/M） | Mzcjr（Mozc風エンジン） | `make ENGINE=mzcjr` |

キー操作・キー定義は4版共通で、辞書の扱いと起動オプションの
意味はエンジンごとに異なります（各版の節を参照）。

旧称は myfep です（開発中の版は myfep / gasNN と呼ばれていました）。

## 動作環境

- X68000 シリーズ、Human68k
- 変換辞書ファイル（下記「辞書について」参照）。Anthy版は辞書を
  起動時にメモリへ読み込んで常駐するため、本体・辞書・作業領域
  （512KB）の分の空きメモリが必要です。Canna版・sj3版・Mzcjr版は辞書を
  開いて保持し、必要な部分だけをキャッシュします
- 辞書が読み込めない場合は、ローマ字→かな変換のみで常駐します

## 組み込み方法

`CONFIG.SYS` に次のように記述します。

```
DEVICE = A:\MOFEPA.SYS /D=A:\ANTHY-1.5M.DIC /E=A:\DEFAULT.ENV
```

パスは環境に合わせて読み替えてください。組み込み時は空行に続いて
バナー1行（`Japanese Front-End Processor MoFEP/A for X68000
version x.x.x` の形式で、エンジンにより MoFEP/A・MoFEP/C・
MoFEP/S・MoFEP/M）と辞書の状態1行が表示されます。Anthy版は辞書ロードの
進捗（`*` の伸び、完了時に `DONE` と辞書サイズ）、Canna版は
`DIC open DONE (page cache)`、sj3版は
`DIC open DONE (segment cache)`、Mzcjr版は
`DIC open DONE (bucket cache)` です。初期状態は FEP OFF です。

### 起動オプション

| オプション | 意味 |
|---|---|
| `/D=<path>` | 変換辞書ファイルのパス |
| `/E=<path>` | キー定義ファイルのパス（省略時は組み込みデフォルト） |
| `/V` | 起動時の詳細表示（エンジン、辞書、キー定義、ユーザー辞書、学習、テスト変換、メモリ内訳）。通常はバナーと辞書の状態表示のみ。失敗時の表示は `/V` の有無によらず出ます。テスト変換は `/U`・`/L` の遅延オープンを起こしません（4版とも抑制済み） |
| `/U=<path>` | ユーザー辞書ファイルのパス（参照のみ。FEP上からの登録は未対応） |
| `/L=<path>` | 学習記録ファイルのパス（候補順の学習を再起動後も保持） |

未知のオプションは無視されます。`/U`・`/L` は組み込み時にパスを
記憶するだけで、実際のファイルアクセスは変換で必要になった時に
行われます。指定例は次のとおりです。

```
DEVICE = A:\MOFEPA.SYS /D=A:\ANTHY-1.5M.DIC /E=A:\DEFAULT.ENV /U=A:\USERDIC.TXT /L=A:\LEARN.DAT
```

### Anthy版ユーザー辞書（`/U`）

Anthy版（`mofepa.sys`）では、テキスト形式のユーザー辞書を
参照できます。形式はUTF-8で1行1語、
`よみ #T35*頻度 表記` です（頻度は省略可）。行は「よみ」の
UTF-8バイト順にソートし、最終行にも改行を付けてください。
改行はLF／CRLFのどちらでも構いません。同梱の
`userdic.txt` は、このAnthy版向けユーザー辞書のサンプルです。
Canna版の `.ctd` 形式やsj3版・Mzcjr版のユーザー辞書形式とは異なるため、
そちらでは使えません。ファイルが無い／読めない場合は
ユーザー辞書なしで変換を続けます。FEP上からの単語登録は
まだできません。

### 学習記録（`/L`）

確定した候補の学習をファイルへ記録し、再起動後も候補順へ
反映します。`/L` で指定したファイルがbase、拡張子の前に
`2` を挿入した派生名（例：`LEARN.DAT` → `LEARN2.DAT`）が
journalです。ファイルが無ければ確定時にjournalが新規作成
されます。8.3形式の制約を避けるため、ファイル名部分は
7文字以内を推奨します。`/L` を指定しない場合も起動中は
メモリ上で学習しますが、再起動すると消え、ファイルは
作成されません。

## 辞書について

変換用メイン辞書ファイル（`.dic`）は本プロジェクトには含まれません。
辞書生成プロジェクト anthy-dic-x68k
（https://github.com/kazuwai1/anthy-dic-x68k 、alt-cannadic から生成）で
配布される辞書を取得し、`/D` でそのパスを指定してください。
辞書はバイナリに埋め込まず外部ファイルとして読み込む方式です。
なお、同梱の `userdic.txt` はメイン辞書ではなく、Anthy版の
`/U` で参照するユーザー辞書サンプルです。

## キー操作（デフォルト）

| キー | 動作 |
|---|---|
| Ctrl+XF1 | FEP ON/OFF |
| XF3 / SPACE | 変換開始（変換中は次候補） |
| Shift+XF3 / Shift+SPACE | 前候補（Shift+SPACE は変換中のみ） |
| XF1 / XF2 | 前／次文節へ移動 |
| Shift+XF1 / Shift+XF2 | 文節を縮小／伸長 |
| ENTER / XF5 | 確定（候補一覧中は注目文節の候補決定） |
| Shift+ENTER / Shift+XF5 | 先頭文節のみ確定 |
| ESC | 変換キャンセル（入力中はアプリへ透過） |
| Ctrl+XF2 | 強制ひらがな化 |
| Ctrl+XF3 | 強制カタカナ化 |
| Ctrl+XF4 | 強制半角化 |
| Ctrl+XF5 | 強制ローマ字化 |
| ← / →（候補一覧中） | 前／次候補 |
| ↑ / ↓（候補一覧中） | 前／次ページ |

入力が空のときは BS / DEL / カーソルキーがそのままアプリへ
透過します。ローマ字入力の対応表は `romaji_table.md` を
参照してください。

## キー定義ファイル

`/E` で読み込むテキストファイルで、キー割り当てを変更できます。

```
# コメントは行頭の # のみ
CONVERT1 = XF3
CONVERT2 = SPACE
CANCEL_CONVERSION2 = CTRL+G
COMMIT1 = NULL
```

- 書式は `機能名 = キー定義`。多重定義は機能名の末尾に
  1〜3 の数字を付けて最大3個まで（数字は必須）
- 書かれたスロットだけが置き換わり、書かれていないスロットは
  デフォルトのまま。`=NULL` と書くとそのスロットを意図的に
  無効化できます
- 修飾は `CTRL+` / `SHIFT+` のどちらか一方のみ（完全一致）
- XF キーの無いキーボード向けに `CTRL+[0-9A-Z]` 等も定義できます
- 定義ファイルが無い／読めない場合はデフォルトで動作し、
  不正な行は読み飛ばされます（組み込みは失敗しません）

サンプルとして、デフォルト再現の `default.env` と、
XF キーの無い環境向けの `xfless.env`（ON/OFF は Ctrl+\、
変換は SPACE、キャンセルは ESC と Ctrl+G の両方、強制変換は
F6〜F9 など）を同梱しています。設計の詳細は
`keybind_design.md` を参照してください。

## 制限事項

- 入力中の途中編集はできません（入力とバックスペースのみで、
  カーソルを戻しての挿入・削除はできません）
- ユーザー辞書への単語登録はFEP上からはできません
  （テキストファイルを直接編集してください）
- 逐次変換は日本語FPコール（#26 `MODE=0` の読み蓄積）経由では
  使えます（例：SX-WINDOW の HENWIN やシャーペンからの利用。
  FEP ON 時の F10 で一括変換・一括変換（先読）・逐次変換を
  切り替えられます）。ただし先読みは設定できるだけで、実際には
  蓄積中の先読み計算は行いません。変換キーを押した時点で変換
  するため、動作は一括変換と同じです。通常のキーボード入力
  （デバイスドライバモード）では使えません。#1 の変換モード2
  （先読み）・
  3（逐次）を設定しても動作は通常の一括変換のままです

## ビルド方法

ビルドには elf2x68k（m68k-xelf-gcc）が必要です。`m68k-xelf-gcc`
が PATH にある前提がデフォルトで、特定の配置を使う場合は
`ELF2X68K=/path/to/m68k-xelf` で指定してください（sj3版の
サブmakeへも伝搬します）。

エンジンライブラリは git submodule です。`git clone --recursive`
で `libanthy/`・`canna-librk-x68k/`・`sj3-x68k/`・
`mzcjr-x68k/` が揃います。

```sh
make ANTHY_DIR=libanthy         # mofepa.sys（Anthy版）
make ENGINE=rk                  # mofepc.sys（Canna版）
make ENGINE=sj3                 # mofeps.sys（sj3版）
make ENGINE=mzcjr               # mofepm.sys（Mzcjr版）
make test                       # ホスト側テストスイート
make test DIC=/path/to/anthy-1.5m.dic   # 辞書の場所を指定
```

Anthy版は libanthy のドライバ用アーカイブ
（`libanthy/x68k-obj-driver/libanthy.a`、`libanthy/build-driver.sh`
で生成）が必要です。`ANTHY_DIR` のデフォルトは兄弟ディレクトリ
`../libanthy-x68k` で、submodule 配置では上記のように上書きして
ください。`ANTHY_INC`（公開ヘッダの場所）と `LIBANTHY`
（アーカイブのパス）も個別に上書きできます。Canna版は
`RK_DIR`（デフォルト `canna-librk-x68k`）、sj3版は `SJ3_DIR`
（デフォルト `sj3-x68k`）、Mzcjr版は `MZCJR_DIR`
（デフォルト `mzcjr-x68k`）で配置を変更できます。clean なしで
4エンジンを交互にビルドしても生成物は混ざりません。テストの
詳細は `tests/README.md` を参照してください。

## 変更履歴

`CHANGELOG.md` を参照してください。

## ライセンス

MoFEP 本体（このプロジェクトのソース）は MIT License です。
詳細は `LICENSE` を参照してください。

ただし、配布バイナリ（`mofepa.sys`）には libanthy が静的リンク
されているため、バイナリ全体の配布には libanthy の LGPLv3
条件（Combined Works 条件：LGPLv3 全文と GPLv3 全文の同梱、
改変版 libanthy のソース入手手段の提供、再リンク用
オブジェクトの提供、改変・リバースエンジニアリングを制限する
追加条件を付けないこと等）が付きます。条文は `licenses/`
（`LGPL-3.0.txt` / `GPL-3.0.txt`）に同梱しています。
Canna版（`mofepc.sys`）の libRK と基本辞書、sj3版
（`mofeps.sys`）の sj3 コア・辞書、Mzcjr版（`mofepm.sys`）の
libmzcjr と辞書データのライセンスは各 submodule の
`licenses/` を参照してください。辞書ファイルは別プロジェクトの
成果物で、そのライセンスに従います。

## Canna版 (MoFEP/C)

`make ENGINE=rk` で `mofepc.sys` を生成します。変換エンジンは
Canna の libRK（https://github.com/kazuwai1/canna-librk-x68k、
git submodule `canna-librk-x68k/`、別配置なら `RK_DIR` で指定）
です。

メイン辞書 `/D`（合体 `.cbd` 可）は組み込み時に開いて保持し、
単語ページは変換時に読み込んでキャッシュします。ユーザー辞書
`/U`（`.ctd`）と学習・頻度ファイル `/L`（`.cld`）は組み込み時に
パスだけを記憶し、初回変換時に遅延オープンします（ドライブ名
変更後の絶対パスで指定してください）。どちらも無ければ自動作成
せず、失敗時は FEP 領域にエラー表示が出て変換ごとに再試行
します（ファイルを後から用意すれば再起動なしで回復します）。
`/L` 未指定時は学習無効で、初期頻度も無いため候補順が劣化
します。アリーナ容量は `/M=<KB>` で指定でき（既定
1,126,400 バイト、上限 10MB）、上限超過は丸めず組み込み失敗
（ローマ字変換のみで常駐）になります。

```
DEVICE = A:\MOFEPC.SYS /D=A:\CANNA.CBD /U=C:\USER.CTD /L=C:\LEARN.CLD /E=A:\DEFAULT.ENV /V
```

辞書データは canna-librk-x68k の `dic/` に同梱されています
（`CANNA.CBD` / `LEARN.CLD` / `USER.CTD`）。

## sj3版 (MoFEP/S)

`make ENGINE=sj3` で `mofeps.sys` を生成します。変換エンジンは
sj3 for x68k（https://github.com/kazuwai1/sj3-x68k、git submodule
`sj3-x68k/`、別配置なら `SJ3_DIR` で指定）の `libsj3anthy.a` です。

メイン辞書（sj3形式、例 `sj3main.dic`）はメモリに読み込まず、
組み込み時にオープンして保持し、2KBセグメント単位で必要時に
読み込んでキャッシュします。ユーザー辞書 `/U`（例 `private.dic`）と
学習ファイル `/L`（例 `study.dat`）は組み込み時にはパスだけを
記憶し、初回変換時に遅延オープンします（ドライブ名変更後の
絶対パスで指定してください）。無ければ自動作成します。
`/L` 未指定時は学習無効です。

```
DEVICE = A:\MOFEPS.SYS /D=A:\SJ3MAIN.DIC /U=A:\PRIVATE.DIC /L=A:\STUDY.DAT /E=A:\MOFEP_DEFAULT.ENV /V
```

常駐量はドライバ本体に加え、作業領域約75KB＋セグメント
キャッシュ24KB＋アリーナ16KBです。sj3コアと辞書のライセンスは
sj3-x68k の `licenses/SJ3-COPYRIGHT`（SonyのMIT形式）を
参照してください。

## Mzcjr版 (MoFEP/M)

`make ENGINE=mzcjr` で `mofepm.sys` を生成します。変換エンジンは
Mzcjr（Mozc風エンジン、https://github.com/kazuwai1/mzcjr-x68k、
git submodule `mzcjr-x68k/`、別配置なら `MZCJR_DIR` で指定）の
`libmzcjr.a` です。

メイン辞書 `MZCJR.DIC`（M68D形式、Mozc OSS辞書から生成）はメモリに
読み込まず、組み込み時にオープンして保持し、バケット単位で必要時に
読み込んでキャッシュします。ユーザー辞書 `/U`（`MUSERDIC.TXT`、
テキスト形式 `読み<TAB>表記<TAB>品詞ラベル`）と学習ファイル `/L`
（`MLEARN.DAT`）は組み込み時にはパスだけを記憶し、初回変換時に
遅延オープンします（ドライブ名変更後の絶対パスで指定してください）。
無ければ自動作成します。`/L` 未指定時は学習無効です。

```
DEVICE = A:\MOFEPM.SYS /D=A:\MZCJR.DIC /U=A:\MUSERDIC.TXT /L=A:\MLEARN.DAT /E=A:\MOFEP_DEFAULT.ENV /V
```

常駐量はドライバ本体に加え、作業領域約150KB（バケットキャッシュ
32KBを含む）＋アリーナ16KBです。辞書データのライセンス表記は
mzcjr-x68k の `licenses/MOZC-LICENSE` を参照してください
（Mozc OSS辞書データの派生で、元のデータと同じライセンス条件です）。
