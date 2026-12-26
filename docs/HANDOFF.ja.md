# 引き継ぎ

作成日: 2026-12-25、更新日: 2026-12-26(コミット `5cf4f891` までの内容)

Gforth の Windows ネイティブ版フォーク(`fukuyori/gforth_for_windows`)の改修を、別の担当者やセッションが続けるための文書である。
詳しい設計と計測値は [WINDOWS-IMPROVEMENT-PLAN.ja.md](WINDOWS-IMPROVEMENT-PLAN.ja.md)、使い方と制限は [WINDOWS-NATIVE.md](WINDOWS-NATIVE.md) にある。

状態は変わるので、始める前に確認する。

```powershell
git fetch; git status -sb; git log --oneline -5
gh release list -R fukuyori/gforth_for_windows; git ls-remote --tags origin
gh issue view 2 -R fukuyori/gforth_for_windows
tque ls -r 3868 --tree --all
```

`gh` は `-R` を付けないと本家(`forthy42/gforth`)を参照する。

## 1. 残っている作業

| 管理 | 内容 | 状態と次の一手 |
| --- | --- | --- |
| issue #2 | `c-library` 対応(計画 E) | 未実装で保留。C のライブラリを呼ぶ具体的な用途が出たら着手する |
| なし | `scripts/run-advanced.ps1` の置き場所 | 拡張版を起動するスクリプトで、ビルド用ではない。README で起動方法として案内しているので残した。移すかどうかは保守者が決める |

tque 3868 とその子タスク(3869〜3872)は、すべて完了している。3871(`c-library`)は、実装せずに issue #2 へ移した。
新しい作業を始めるときは、親タスクを新しく作るか、3868 を未完了に戻す。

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
| `90c56c23` | ウィンドウの大きさを変えると、キー入力と表示が失われる不具合を修正 |
| `21f91778` | 日本語の入力と編集を修正(`LANG` などが未設定なら UTF-8 で動く)。大きさの変更後に画面を描き直す。`-O2` 版の手動の対話確認(tque 3872)は、これを含む版で保守者が行い完了した |
| `5cf4f891` | 版番号を `1.0.2+fukuyori.4.1` に更新し、`CHANGELOG.md` に変更をまとめた |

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
- Enter を押したときのステータスバーの消去と再表示は、複数の書き出しのままである。ウィンドウの大きさを変えたときは、画面の描き直しとバーの描き直しをそれぞれ 1 回で書き出す。
