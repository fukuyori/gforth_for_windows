# 引き継ぎ

作成日: 2026-12-25、更新日: 2026-12-26(コミット `ee297e1e` までの内容)

Gforth の Windows ネイティブ版フォーク(`fukuyori/gforth_for_windows`)の改修を、別の担当者やセッションが続けるための文書である。
詳しい設計と計測値は [WINDOWS-IMPROVEMENT-PLAN.ja.md](WINDOWS-IMPROVEMENT-PLAN.ja.md)、使い方と制限は [WINDOWS-NATIVE.md](WINDOWS-NATIVE.md) にある。

状態は変わるので、始める前に確認する。

```powershell
git fetch; git status -sb; git log --oneline -5
gh release list -R fukuyori/gforth_for_windows; git ls-remote --tags origin
gh issue view 1 -R fukuyori/gforth_for_windows
tque ls -r 3868 --tree
```

`gh` は `-R` を付けないと本家(`forthy42/gforth`)を参照する。

## 1. 残っている作業

| tque | 内容 | 状態と次の一手 |
| --- | --- | --- |
| 3872 | `-O2` 版の手動の対話確認 | Windows Terminal と WezTerm で、履歴の呼び出し、ステータスバー、ウィンドウの大きさの変更を確認する。手順は `.\test\windows\check-windows-interactive-release.ps1 -ManualChecklistOnly` で表示される。ちらつきは確認済み。ここで見つかった大きさの変更の不具合(入力行が上へ動く、キー入力や表示が消える)は `engine/io.c` と `status-line.fs` などで修正し、保守者が実際の端末で確認した |
| 3871 | `c-library` 対応(計画 E) | 保留。C のライブラリを呼ぶ具体的な用途が出たら着手する |
| なし | 次のリリース | 版番号は保守者が決める。決まったら [version-update-checklist.md](version-update-checklist.md) に従い、`CHANGELOG.md` に `c79df7c0`(1.0.2+fukuyori.4.0)より後の変更をまとめる |
| なし | issue #1 を閉じる | 修正は `f71cca0f` で済み、結果もコメントした。修正を含むリリースのあとで閉じることを提案済み |
| なし | `scripts/run-advanced.ps1` の置き場所 | 拡張版を起動するスクリプトで、ビルド用ではない。README で起動方法として案内しているので残した。移すかどうかは保守者が決める |

tque 3869(ちらつき)と 3870(数学関数)は完了している。

## 2. 今回の変更

| コミット | 内容 |
| --- | --- |
| `7c0983ba` | 拡張イメージで `INCLUDE` と `INCLUDED` がファイルを読み込まない不具合を修正。回帰テスト `run-tests.ps1` を追加(現在は `test/windows/` にある) |
| `832ae4b9` | `FEXPM1` `FLNP1` `FALOG` の桁落ちを修正。使った CORE-MATH は `f71cca0f` で置き換えた |
| `abc2083e` | 改修計画と性能調査の文書 |
| `c860c713` | エンジンを `-O2` でコンパイル。`build-native.ps1 -Optimize O0` で以前の状態に戻せる |
| `6710ce85` | 行編集とステータスバーの再描画を 1 回の書き出しにまとめ、ちらつきを抑えた |
| `f71cca0f` | 数学関数を glibc 2.43 のソースに替え、オリジナル版と同じ結果にした |
| `ee297e1e` | テスト、検査、診断用のスクリプトを `test/windows/` に移した。libm との照合プログラムとこの文書を追加 |

## 3. ビルドと検査

```powershell
.\scripts\build-native.ps1 -SkipBootstrap                       # 約 1 分
.\scripts\build-advanced-interactive-image.ps1 -IncludeHistory
.\test\windows\run-tests.ps1
.\test\windows\check-advanced-image-runtime.ps1
python test/windows/check-console-resize.py                    # 大きさの変更中のキー入力と表示
python test/windows/check-japanese-input.py                    # 日本語の入力と編集
```

- 更新時の `run-tests.ps1` の結果は、13 件中 12 件が合格、1 件が既知の失敗である。既知の失敗は `read-line` で、このフォークが LF CR も 1 つの改行として扱うために起きる。
- `probe-advanced-page-keys-console.ps1` は本物のコンソールが必要である。端末から直接実行するか、`Start-Process pwsh -WindowStyle Hidden` で起動する。
- `probe-saccept-history-persistence.ps1` と `probe-reduced-interactive.ps1` は一時ファイルが衝突するので、同時に実行しない。

## 4. 保守者の決定事項

- **数学関数:** 速度とオリジナル版との一致を優先し、オリジナル版と同じ答えを出す。数学的に正しい丸めは目標にしない。
- **本家への追従:** リリースタグまでとし、タグのないコミットは取り込まない。
- **コミット、タグ、プッシュ:** 保守者の指示があったときだけ行う。issue への投稿は、文面の承認を得てから行う。
- **配布物(ZIP、インストーラー):** 保守者が `-Sign` 付きで作成する。
- **`scripts/`:** ビルドスクリプトだけを置く。テスト、検査、診断用のプログラムは `test/windows/` に置く。2026-12-25 に、`scripts/` にあった 9 本を移した。

## 5. 注意が必要な箇所

### 数学関数

- 仕組み、出典、ライセンスは `compat/win32/glibc-math/README.md` にある。
- clang の版やコンパイルの指定を変えると、最後の 1 ビットが変わる可能性がある。確認したのは clang 23.1.7 である。
- `test/windows/math.fs` の入力は約 2,200 件で、まれな違いは検出できない。`FATAN2` の違いは約 700 万件に 1 件で、libm と億単位で比べて初めて見つかった。clang を変えたときは、大量の照合もやり直す。
- 大量の照合は `python test/windows/libm-compare/compare.py` で行う。`math.fs` は同じ場所の `make-math-test.py` で作り直せる。どちらも WSL が必要で、使い方は同じ場所の `README.md` にある。
- 一致を確認したのは、x86-64 の glibc 2.43 だけである。

### 未解決の事項

- `FEXPM1` は、引数が毎回変わるとオリジナル版より 1 回あたり約 4 ns 遅い。関数単体の速度は同程度で、原因は特定していない。
- `stuff.fs` の `derived-output:` は、`default-out` を元にすると出力の表を正しく複製できない。ちらつきの対策中に見つけた不具合で、修正していない。`write-at-once` では使わずに避けた。
- Enter を押したときのステータスバーの消去と再表示、ウィンドウの大きさの変更は、複数の書き出しのままである。
