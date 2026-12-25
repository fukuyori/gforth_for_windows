# Gforth の実行速度の仕組み：変数とループの処理、Forth Sigma との比較

Gforth の最速エンジン gforth-fast は、`v @ 1 + v !`（変数の読み出し、加算、書き戻し）を AMD64 の機械語 5 命令で実行する。
`DO I + LOOP` の 1 周は 9 命令で、間接ジャンプは 1 回だけである。
この密度は、C で書いたプリミティブの機械語を実行時に複写して連結する方式（動的スーパー命令）と、その上に重ねた 4 つの最適化から生まれる。

Forth Sigma（ `D:\home\source\zig\forthz` 、Zig 製）は、16 ビットの添字で指す命令配列を `switch` で解釈する。
変数、定数、ループのどれも実行時に辞書の表を引き、スタックとアドレスの範囲を検査する。
同じ計算機で測ると、変数とループを使う小さなカーネルで gforth-fast の 14〜24 倍、デバッグ用の gforth エンジンの 3.3〜7.2 倍の CPU 時間を使う（§7.2）。

このリポジトリが Windows 用にビルドする `gforth.exe` は、gforth-fast の最適化をどれも使っていない（§5）。
計測した 14 カーネルのうち 11 個で、Sigma より遅い。
upstream の Gforth が速い理由と、このフォークの実行ファイルの速度は分けて読む必要がある。

Sigma を Gforth の速度に近づける修正方法は §8 にまとめた。
`switch` で解釈する構造のままでも、VM のレジスターを局所変数に置き、変数と定数をコンパイル時に解決すれば、gforth エンジンに近い水準に届く見込みがある。Sigma を模したモデル VM では、この変更で 2 カーネルが 2.2 倍と 3.3 倍速くなった（§8.3）。
gforth-fast の水準には、機械語の生成が要る。

## 1. 調査の対象

| 対象 | 版 | 用途 |
| --- | --- | --- |
| Gforth のソース | このリポジトリの `main`、コミット `3dff3595`（`1.0.2+fukuyori.4.0`、upstream 1.0.2 を統合済み） | 仕組みの読解 |
| gforth-fast、gforth、gforth-itc | 1.0.2（WSL の Ubuntu、 `/usr/local/bin` 、gcc 15.2.0 でコンパイル） | `see-code` による機械語の確認、計測 |
| フォーク版 `gforth.exe` | `build/native/gforth.exe`（2026-11-14 のビルド、`1.0.2+fukuyori.4.0`） | `simple-see` によるコンパイル結果の確認、計測 |
| Forth Sigma のソース | `D:\home\source\zig\forthz` の `main`、コミット `3fc587e`（VERSION は 0.13.1）。調査中に入った `35160fa` は文書の追加だけで、`src/` と `build.zig` の差分はない | 仕組みの読解 |
| Forth Sigma の実行ファイル | `.work/vm-speed/fast/bin/sigma.exe`（`zig build -Doptimize=fast`、コミット `7c26dcf` から作成） | 計測 |

WSL の Gforth 1.0.2 が、このリポジトリのソースと同一のソースからビルドされたかは確認していない。
Sigma のコミット `7c26dcf` と `3fc587e` の間に `src/` と `build.zig` の差分はない（`git diff --stat` で確認）。

機械語の例はすべて、WSL の gforth-fast 1.0.2 で次の定義を `see-code` に通した出力である。
レジスターの割り当てはビルドごとに変わる。

```forth
variable v
5 value w
7 constant c
: t-var      v @ 1 + v ! ;
: t-addstore c v +! ;
: t-val      w 1 + to w ;
: t-con      c 15 1 + * ;
: t-loop     0 10 0 do i + loop ;
: t-ploop    0 10 0 do i + 2 +loop ;
: t-loc      {: a b :} a b + ;
```

## 2. gforth-fast のエンジン

### 2.1 スレッデッドコードと NEXT

コロン定義の本体は、プリミティブの機械語アドレスを並べたセルの列である（直接スレッデッドコード、direct-threaded code）。
各プリミティブの末尾には、次のセルが指すアドレスへ飛ぶ NEXT がある。
NEXT は GNU C の labels-as-values（`&&label` と `goto *`）で書かれている。
`engine/threaded.h` の定義は次のとおりである。

```c
/* 直接スレッディング */
#  define NEXT_P1_5	do {KILLS GOTO(*ip);} while(0)

/* 間接スレッディング */
#  define NEXT_P1_5	do {cfa=*ip; GOTO(CODE_ADDRESS(cfa));} while(0)
```

直接スレッディングの NEXT は、AMD64 では IP の加算、ロード、間接ジャンプの 3 命令になる。
間接スレッディングは、セルが指すコードフィールドをもう 1 回読むので、ロードが 1 回増える。

VM のレジスター（`ip`、`sp`、`rp`、`lp`、TOS）は、`gforth_engine()` という 1 つの C 関数の局所変数である（`engine/engine.c` 547 行以降）。
全プリミティブがこの関数の中のラベルなので、C コンパイラーは VM のレジスターを機械のレジスターに割り当てたまま、プリミティブからプリミティブへ飛べる。
§1 の出力では、IP が `%rbx`、データスタックポインターが `%r13`、リターンスタックポインターが `%r15`、局所変数ポインターが `%rbp` に載っている。

### 2.2 プリミティブ中心のコード

Gforth は、プリミティブ以外の語の大半を「プリミティブ + インライン引数」にコンパイルする（primitive-centric code）。
変数はプリミティブ `lit` と本体アドレス、コロン定義の呼び出しは `call` と呼び出し先のアドレスになる。
`kernel/header-methods.fs` が語の種類ごとのコンパイル方法を定義している。

```forth
: constant, >body @ lit, ;
: :, ( xt -- ) call-check >body ['] call peephole-compile, , ;
: variable, >body lit, ;
: user, >body @ ['] up@ peephole-compile, ['] lit+ peephole-compile, , ;
: value, >body ['] lit peephole-compile, , ['] @ peephole-compile, ;
```

コードフィールドを経由する間接ディスパッチ（doer、たとえば `dovar:`）は、`execute` と遅延語が xt から語を実行するときだけ使う。
コンパイル済みのコードは doer を通らない。
この方式は Ertl の 2002 年の論文（参考文献 2）で説明されている。

### 2.3 動的スーパー命令

gforth-fast は、コロン定義をコンパイルするたびに、プリミティブの機械語を実行可能な領域へ複写して連結する。
連結したコードでは、あるプリミティブの NEXT の飛び先が直後のコードになるので、NEXT のロードとジャンプを省ける。
間接ジャンプが残るのは、分岐、呼び出し、`;s` のような制御の移動だけである。
Gforth のマニュアルはこの方式を code-copying compilation と呼んでいる。

複写できるのは、置く場所を変えても動く（relocatable）プリミティブに限られる。
`engine/main.c` の `check_prims()` は、起動時にこれを機械的に判定する。
エンジンの関数は `gforth_engine` と `gforth_engine2` の 2 回コンパイルされていて、後者はプリミティブの間に詰め物を入れてある。
2 つの関数で同じプリミティブのバイト列を比べ、1 バイトでも違えば、そのプリミティブは位置に依存するとみなして複写の対象から外す。

```c
    while (j<overall_length) {
      if (s1[j] != s2[j]) {
	pi->start = NULL; /* not relocatable */
```

複写できないプリミティブに当たると、直前のプリミティブを NEXT で終わらせ、元のコードへ飛ぶ。
最悪でも通常のスレッデッドコードに戻るだけなので、C コンパイラーの版が変わっても動作は保たれる。

基本ブロックごとに間接ジャンプの複製を持つことが分岐予測に与える効果は、今回の調査では測っていない。

### 2.4 スタックキャッシュ

gforth-fast は、データスタックの上位の項目をレジスターに置く。
置く個数の違う複数の表現（stack state）を持ち、AMD64 では 0〜3 個の 4 種類を使う。
頻度の高いプリミティブには、表現から表現への遷移ごとに別の機械語（変種）が用意されている。
`see-code` の `1->2` は、「1 個をレジスターに持つ表現で始まり、2 個持つ表現で終わる変種」を表す。

変種の選択は `engine/main.c` の `optimize_rewrite()` が基本ブロック単位で行う。
ブロックの末尾から動的計画法で最短経路を求め、既定では機械語のバイト数が最小になる組み合わせを選ぶ（コスト関数は `cost_codesize`）。
制御の移動の前後では、標準の表現（TOS だけをレジスターに持つ表現 1）に戻す。

`dup *` は、表現 1 → 2 → 1 と遷移して 2 命令になる（マニュアル「Stack caching」の例）。

```
<squared>     dup    1->2
   mov    %r13,%r15
<squared+$8>  *    2->1
   imul   %r15,%r13
```

### 2.5 IP 更新の最適化

連結したコードの中では、IP（スレッデッドコード上の位置）を使うのは、インライン引数を読むプリミティブと制御の移動だけである。
gforth-fast は IP の加算を必要になるまで遅らせ、インライン引数は古い IP からの変位で読む。
§3 の `mov 0x30(%rbx),%r11` の `0x30` がその変位である。

分岐では、分岐先のアドレスをロードする代わりに、IP に定数を足して分岐先を指させる。
ロード（待ち時間 3〜5 サイクル）がループを 1 周する依存の連鎖から外れるので、マニュアルは「ループが支配的なプログラムで 2 倍以上」の効果があると述べている（「IP-update optimization」の節）。

### 2.6 静的スーパー命令

ビルド時に、頻出するプリミティブ列を 1 つのプリミティブにまとめておく方式である。
`peeprules.vmg` が `< ?branch` や `>l >l` などの列を定義する。
マニュアルによると gforth-fast が持つのは 63 個だけで、スタックキャッシュと IP 更新の最適化が多くの場合に同じ効果を出す。

### 2.7 リテラルスタックと定数畳み込み

Gforth は、リテラルのコード生成を遅らせて、コンパイル時のリテラルスタックに積む（`kernel/recognizer.fs` の `lit,` は `>lits` の別名である）。
後続の語の `compile,` はリテラルスタックを見て、よりよいコードを出せる。
`fold.fs` は 100 語あまりに畳み込みを登録している。

```forth
2 1 fold-constant: fold2-1
' fold2-1 folds * and or xor
```

`+` は、リテラルが 2 個あれば計算結果のリテラルに、1 個なら `lit+`（インライン引数を足すプリミティブ）にする。
`*` は、リテラルが 2 の冪ならシフトにする。
この最適化は Forth のレベルで行うので、エンジンのオプションとは独立している。

### 2.8 段階ごとの効果

マニュアルの「Performance」の節に、最適化を 1 つずつ有効にした計測がある（Ryzen 8700G、単位はミリ秒）。

| 構成 | sieve | bubble | matrix | fib | fft |
| --- | ---: | ---: | ---: | ---: | ---: |
| スレッデッドコードだけ（`--no-dynamic --ss-number=0`） | 145.5 | 163.3 | 114.1 | 166.4 | 79.6 |
| + 動的スーパー命令 | 54.0 | 61.8 | 32.4 | 49.2 | 18.1 |
| + 静的スーパー命令 | 53.7 | 55.1 | 32.5 | 41.7 | 18.3 |
| + 複数表現のスタックキャッシュ | 53.4 | 59.5 | 31.8 | 42.7 | 14.7 |
| + IP 更新の最適化（gforth-fast の既定） | 20.1 | 21.4 | 11.7 | 27.1 | 12.8 |
| gforth（デバッグ用エンジン） | 82.4 | 128.7 | 49.7 | 106.6 | 32.9 |
| gforth-itc | 173.5 | 186.3 | 144.9 | 282.4 | 87.9 |

効果が大きいのは動的スーパー命令（2.6〜4.4 倍）と IP 更新の最適化（ループの多い sieve、bubble、matrix で約 2.7 倍）である。

## 3. 変数の処理

### 3.1 VARIABLE

`Variable` の定義は `Create 0 ,` である（`kernel/comp.fs` 495 行）。
変数名をコンパイルすると、`variable,` が本体アドレスをリテラルスタックに積む。
実行時には、名前の検索も、語の種類の判定も、コードフィールドの参照も残らない。

`: t-var v @ 1 + v ! ;` の出力は次のとおりである。

```
<t-var>       lit    1->2
<t-var+$8>    v
   mov    0x8(%rbx),%r9      \ v のアドレスをレジスターへ
<t-var+$10>   @    2->2
   mov    (%r9),%r9          \ 読み出し
<t-var+$18>   lit+    2->2
<t-var+$20>   #1
   add    0x20(%rbx),%r9     \ 1 を足す（1 + が lit+ になった）
<t-var+$28>   lit    2->3
<t-var+$30>   v
   mov    0x30(%rbx),%r11    \ v のアドレスをレジスターへ
<t-var+$38>   !    3->1
   mov    %r9,(%r11)         \ 書き込み
<t-var+$40>   ;s    1->1
   mov    (%r15),%rbx
   add    $0x8,%r15
   mov    (%rbx),%rax
   jmp    *%rax
```

本体の 6 語が 5 個のプリミティブ、5 命令になり、データスタックのメモリーには一度も触れていない。
IP（`%rbx`）は定義の先頭を指したままで、`0x8`、`0x20`、`0x30` の変位でインライン引数を読んでいる。

4 つの最適化がここで重なっている。

1. プリミティブ中心のコードが、変数を `lit` にした。
2. リテラルスタックが、`1 +` を `lit+` にした。
3. スタックキャッシュが、アドレスと値をレジスター `%r9`、`%r11` に置いた。
4. IP 更新の最適化が、プリミティブごとの `add $0x8,%rbx` を消した。

`+!` は 1 命令になる（`: t-addstore c v +! ;`）。

```
<t-addstore>     lit    1->2
<t-addstore+$8>  #7
   mov    0x8(%rbx),%r9
<t-addstore+$10> lit    2->3
<t-addstore+$18> v
   mov    0x18(%rbx),%r11
<t-addstore+$20> +!    3->1
   add    %r9,(%r11)
```

### 3.2 CONSTANT

定数は `constant,` が値そのものをリテラルスタックに積むので、数値リテラルと区別なく畳み込まれる。
`: t-con c 15 1 + * ;`（`c` は 7）は、`7 * 16` が計算済みになる。

```
<t-con>       lit    1->1
<t-con+$8>    #112
   mov    %r8,0x0(%r13)
   sub    $0x8,%r13
   mov    0x8(%rbx),%r8
```

### 3.3 VALUE と TO

`value,` は `lit` と `@` を出す。`to w` は `lit` と `!` になる。
`: t-val w 1 + to w ;` の機械語は、`t-var` と 1 命令も違わない。

```
<t-val>       lit    1->2
<t-val+$8>    w
   mov    0x8(%rbx),%r9
<t-val+$10>   @    2->2
   mov    (%r9),%r9
<t-val+$18>   lit+    2->2
<t-val+$20>   #1
   add    0x20(%rbx),%r9
<t-val+$28>   lit    2->3
<t-val+$30>   w
   mov    0x30(%rbx),%r11
<t-val+$38>   !    3->1
   mov    %r9,(%r11)
```

### 3.4 局所変数

局所変数は、専用の局所変数スタックに置く。
そのポインター `lp` は、AMD64 では `%rbp` に固定されている（`arch/amd64/machine.h` の `LPREG`）。
オフセット 0〜7 の読み書きには、インライン引数を持たない専用のプリミティブ `@local0`〜`@local7`、`!local0`〜`!local7` がある（`prim` 3112 行）。

```c
@local%i ( -- w )	gforth-internal	fetch_local_%i
w = ((Cell *)lp)[i];
```

`: t-loc {: a b :} a b + ;` の出力は次のとおりである。

```
<t-loc>       >l    1->1
   mov    %rbp,%rax
   add    $0x8,%r13
   lea    -0x8(%rbp),%rbp
   mov    %r8,-0x8(%rax)
   mov    0x0(%r13),%r8
<t-loc+$8>    >l @local0     1->1      \ 静的スーパー命令
<t-loc+$10>   @local0    1->1
   mov    %rbp,%rax
   lea    -0x8(%rbp),%rbp
   mov    %r8,-0x8(%rax)
<t-loc+$18>   @local1    1->2
   mov    0x8(%rbp),%r9
<t-loc+$20>   +    2->1
   add    %r9,%r8
<t-loc+$28>   lp+2    1->1
   add    $0x10,%rbp
```

`>l @local0` は静的スーパー命令である。
`b` を局所変数スタックに積んだ直後、その値は TOS のレジスターに残っているので、`a` の読み出しはメモリーを読まない。
`b` の読み出しは 1 命令、局所変数の解放（`lp+2`）も 1 命令である。

### 3.5 アドレスとスタックの検査

Gforth のアドレスは機械のアドレスそのもので、`@` と `!` は範囲を検査しない。
不正なアドレスへのアクセスは、OS のシグナル（SIGSEGV）をシグナルハンドラーが Forth の例外 -9 に変換して報告する。
スタックのあふれと下抜けも同じ経路で -3、-4、-5 になる（このフォークの Windows での実装は `docs/WINDOWS-NATIVE.md` の「Signal emulation」）。
正常な経路には、検査の命令が 1 つもない。

gforth-fast は TOS をレジスターに持つので、下抜けの一部を見逃す。
デバッグ用の gforth エンジンは、スタックの全項目をメモリーに置き、プリミティブごとに IP をメモリーへ保存して、例外の発生位置を正確に報告する（マニュアル「Differences between the engines」）。
速度と診断の質をエンジンの選択で切り替える設計である。

## 4. ループの処理

### 4.1 コンパイルされる命令列

`DO` は `(do)` を、`LOOP` は `(loop)` と分岐先、そのあとに `unloop` をコンパイルする（`kernel/cond.fs` 337〜385 行）。
ループのパラメーターはリターンスタックの上位 2 セルに置く。`rp[0]` が指標、`rp[1]` が上限である。

`prim` の定義は、スタック効果の宣言と C の数行でできている。

```
(do)    ( nlimit nstart -- R:nlimit R:nstart )  gforth-internal   paren_do

condbranch((loop),R:nlimit R:n1 -- R:nlimit R:n2,paren_loop,
n2=n1+1;
,if (n2 != nlimit) {
,...)

i	( R:n -- R:n n )		core
```

`(do)` と `i` には C のコードがない。
スタック効果の宣言から、生成器 `prims2x.fs` が項目の移動を生成する。

### 4.2 機械語

`: t-loop 0 10 0 do i + loop ;` の出力は次のとおりである。

```
<t-loop+$30>  (do)    3->1
   mov    %r9,-0x8(%r15)     \ 上限をリターンスタックへ
   sub    $0x10,%r15
   mov    %r11,(%r15)        \ 初期値をリターンスタックへ
   add    $0x38,%rbx         \ IP をループの先頭に合わせる
<t-loop+$38>  i    1->2
   mov    (%r15),%r9         \ 指標を読む
<t-loop+$40>  +    2->1
   add    %r9,%r8
<t-loop+$48>  (loop)    1->1
<t-loop+$50>  <t-loop+$38>
   mov    (%r15),%rax        \ 指標
   add    $0x1,%rax
   cmp    %rax,0x8(%r15)     \ 上限と比較
   mov    %rax,(%r15)
   je     0x79f7cba752ee     \ 一致したら直後の unloop へ抜ける
   mov    (%rbx),%rax        \ ループ先頭の機械語アドレス
   jmp    *%rax
<t-loop+$58>  unloop    1->1
   add    $0x10,%r15
```

1 周は `i` の 1 命令、`+` の 1 命令、`(loop)` の 7 命令で、合計 9 命令である。

- 指標と上限はリターンスタックのメモリーにあるが、ポインター `%r15` はレジスターにある。
- 累算値は TOS のレジスター `%r8` に乗ったままで、データスタックのメモリーには触れない。
- `(do)` が IP をループの先頭に合わせる。ループの中では IP を動かさないので、`(loop)` は分岐先のオペランドを読まずに `mov (%rbx),%rax` だけで戻り先を得る（§2.5）。
- ループを抜ける経路は、条件分岐 `je` が直後の `unloop` のコードへ直接飛ぶ。ディスパッチを通らない。

### 4.3 +LOOP

`(+loop)` は、指標が上限の境界をまたいだかを符号付きの桁あふれで判定する（`prim` 400 行）。
GCC の `__builtin_add_overflow` が使える環境では、判定が加算 1 回とフラグの検査になる。

```c
Cell olddiff = (n1-nlimit) ^(0x80UL<<((sizeof(Cell)-1)*8));
n2=n1+n;
if (!__builtin_add_overflow(olddiff,n,&olddiff)) {
```

増分が正のリテラルの場合は、`fold.fs` の `(+loop)-optimizer` が、コンパイル時に `(+loop)` を符号なし比較 1 回の `(/loop)` に置き換える。

```forth
: (+loop)-optimizer ( xt -- )
    lits# 1 u>= if
	lits> dup >lits 0> if
	    replace-(+loop) then
    then
    peephole-compile, ;
```

`: t-ploop 0 10 0 do i + 2 +loop ;` では、実際に `(/loop)` が選ばれている。

```
<t-ploop+$48> lit    1->2
<t-ploop+$50> #2
   mov    0x18(%rbx),%r9
<t-ploop+$58> (/loop)    2->1
<t-ploop+$60> <t-ploop+$38>
   mov    (%r15),%rax
   add    %r9,%rax
   mov    %rax,%rdx
   sub    0x8(%r15),%rdx
   mov    %rax,(%r15)
   cmp    %r9,%rdx
   jb     0x79f7cba75347
   mov    (%rbx),%rax
   jmp    *%rax
```

### 4.4 ループの変種

`?DO`、`+DO`、`U+DO`、`-DO` には、開始条件の比較が違う専用のプリミティブ `(?do)`、`(+do)`、`(u+do)`、`(-do)` がある（`prim` 465〜561 行）。
`FOR ... NEXT` は `(for)` と `(next)` を使う。
実行時に「どの種類のループか」を判定する分岐は存在しない。種類はコンパイル時にプリミティブの選択で決まる。

ループの中で局所変数を宣言した場合のために、条件分岐の各プリミティブには、分岐と同時に `lp` を戻す変種（`(loop)-lp+!#` など）がある。
`prim` の m4 マクロ `condbranch` が、通常の版とこの変種を 1 つの記述から生成する。

## 5. このフォークの Windows ビルドで有効な最適化

`scripts/build-native.ps1` は、エンジンを次の条件でコンパイルする。

- `-DGFORTH_DEBUGGING -DINDIRECT_THREADED`（867〜868 行）。
- コンパイラーは clang（既定値は `C:\Program Files\LLVM\bin\clang.exe`）。
- `Invoke-Compile`（683〜710 行）は `-O` で始まるオプションを渡していない。clang は最適化の指定がないと `-O0` でコンパイルする。
- `prim` の末尾にある `peeprules.vmg` の取り込みを読み飛ばす（442〜445 行）。

`engine/forth.h` は、`INDIRECT_THREADED` が定義されていると `NO_DYNAMIC` と `USE_NO_TOS` を定義する（53〜69 行）。
`engine/main.c` の `compile_prim1()` は、間接スレッディングでは何もせずに戻る（2217〜2218 行）。
間接スレッディングを選んだ理由は `docs/WINDOWS-NATIVE.md` の「Image handling」にある。直接スレッディングのビルドは、イメージの読み込み中に `compile-prims` がアクセス違反 -9 を起こすことがあった。

| 最適化 | gforth-fast | gforth | gforth-itc | フォーク版 `gforth.exe` |
| --- | --- | --- | --- | --- |
| スレッディング | 直接（`execute` だけ間接） | 直接（`execute` だけ間接） | 間接 | 間接 |
| 動的スーパー命令 | あり | あり | なし | なし |
| 静的スーパー命令 | あり | なし | なし | なし |
| スタックキャッシュ | 複数表現 | なし（全項目がメモリー） | なし | なし |
| IP 更新の最適化 | あり | なし | なし | なし |
| リテラルスタックによる最適化 | あり | あり | 利用者のコードには効かない | 利用者のコードには効かない |
| IP の保存、`rp` のメモリー保持（診断用） | なし | あり | あり | あり |
| C コンパイラーの最適化 | — | — | — | 指定なし（clang の既定） |

gforth-fast、gforth、gforth-itc の列はマニュアルの「Differences between the engines」による。
upstream のビルドが C コンパイラーに渡す最適化オプションは、今回確認していない。

フォーク版の `gforth.exe`（`gforth-advanced.fi` を使用）で §1 の定義を `simple-see` に通すと、次のようになる。

```
<t-var>       v            \ 変数の xt。実行時に dovar を通る
<t-var+$8>    @
<t-var+$10>   lit
<t-var+$18>   #1
<t-var+$20>   +            \ lit+ になっていない
<t-var+$28>   v
<t-var+$30>   !
<t-var+$38>   ;s

<t-con>       c            \ 定数の xt。実行時に docon を通る
<t-con+$8>    lit
<t-con+$10>   #15
<t-con+$18>   lit
<t-con+$20>   #1
<t-con+$28>   +            \ 15 1 + が畳み込まれていない
<t-con+$30>   *
<t-con+$38>   ;s

<t-ploop+$48> lit
<t-ploop+$50> #2
<t-ploop+$58> (+loop)      \ (/loop) に置き換わっていない
```

変数と定数は xt のままコンパイルされ、実行のたびにコードフィールドを経由して doer に入る。
`gforth-itc` は `compile,` の代わりに従来の `,` で語をコンパイルするので、リテラルスタックを使う最適化が働かない（マニュアルの同じ節）。
フォーク版もこの動作になっている。

## 6. Forth Sigma の実装

以下は `D:\home\source\zig\forthz\src` の読解による。

### 6.1 命令とディスパッチ

コンパイル済みのコードは、`Op` の配列 `State.code` である（`core/defs.zig` 1506 行）。

```zig
pub const Op = struct { kind: OpKind, value: Cell = 0 };
```

`kind` は 1 バイトの列挙、`value` は 64 ビットのセルである。
実行位置 `pc` は配列の添字で、コード全体は 65535 個までに限られる（`core/memory_map.zig` の `max_code`）。

内側のループは `forth.zig` の `runOperationsLoop()` である（2003 行）。
1 命令ごとに次の順で処理する。

1. `self.halted` を検査する。
2. `pc >= end_pc` を検査する。真なら、呼び出し元のフレームへ戻る。
3. `self.code[pc]` を読み、`pc` を進める。
4. `switch (op.kind)` で分岐する。
5. 処理のあと、ループの先頭へ戻る。

`+` や `@` のような頻度の高い 50 語は、`OpKind` に専用のタグがあり（`dup` 以降）、`inline else` で実装がループの中に展開される。
コロン定義の呼び出しは、ホストの関数呼び出しを使わずに、フレームの配列 `frames` へ戻り先を積んでこのループの中で続ける。
本体が 4 命令以下で分岐を含まない定義は、呼び出し側に複写される（`core/inline_calls.zig`、`max_body = 4`）。複写した場合も、呼び出しの深さを検査する `call_colon` の 1 命令が先頭に残る。

### 6.2 スタック

データスタックは `State` の中のスライスと深さである。
`push` と `pop` は、毎回、深さを検査する（`forth.zig` 2575〜2585 行）。

```zig
pub fn pop(self: *State) RuntimeError!Cell {
    if (self.data_depth == 0) return error.StackUnderflow;
    self.data_depth -= 1;
    return self.data_stack[self.data_depth];
}
```

TOS をレジスターに置く仕組みはない。
`a b +` は、`pop` 2 回と `push` 1 回で、深さの検査 3 回と `data_depth` の更新 3 回を伴う。

### 6.3 変数、定数、VALUE

変数、定数、`CREATE` した語は、どれも `call` 命令と語の番号にコンパイルされる（`forth.zig` の `compileCall()`、1484 行）。
実行時の処理は次のとおりである（2082〜2093 行）。

```zig
var id = try self.wordId(op.value);          // 語の番号の範囲を検査
var word = &self.words[id];                  // 辞書の表を引く
if (call_kind == .call and
    (word.kind == .constant or word.kind == .array or
        ((word.kind == .variable or word.kind == .created) and !word.has_does)))
{
    try self.push(word.value);               // アドレスまたは値を積む
    continue;
}
```

語の番号を命令に残すのは、`SEE` とイメージの再配置がそれを使うからである（ソースのコメント「Keep the word id in compiled code (SEE and image relocation use it)」）。

`@` は、アドレスを取り出し、範囲を検査してから読む。

```zig
pub fn memoryAddress(self: *State, address: Cell, length: usize) RuntimeError!usize {
    if (address < 0 or address > @as(Cell, @intCast(self.memory.len))) return error.InvalidAddress;
    const start: usize = @intCast(address);
    if (length > self.memory.len - start) return error.InvalidAddress;
    return start;
}
```

Sigma のアドレスは、`State.memory` というバイト配列の中の変位である。
機械のアドレスではないので、検査を省くと配列の外を読み書きする。
`!` と `+!` は、書き込みのあとにアドレス登録表の件数（`self.addresses.count`）も検査する。

`VALUE` の読み出しは、上の速い経路に入らず、汎用の `wordInLoop()` を通る。
`TO` は専用の `store_value` 命令で、語の番号の検査、`Word` 構造体の複写、種類による `switch` を経て書き込む。

局所変数は `local_fetch` と `local_store` で扱う（2358〜2382 行）。
フレームの有無の検査、アドレスの計算、局所変数の種類（セル、倍長、浮動小数点、文字、xt）による `switch`、`readCell` の範囲検査を通る。

### 6.4 ループ

ループのパラメーターは、リターンスタックとは別の `loop_stack` に、構造体 `Loop` として積む（`core/defs.zig` 1514 行）。

```zig
pub const Loop = struct { index: Cell, limit: Cell, exit_pc: u16, leave_keeps_frame: bool = false,
    stride: UCell = 1, mode: enum { normal, countdown, memory_up, memory_down } = .normal };
```

`LOOP` の処理は次のとおりである（`forth.zig` 2275〜2291 行）。

```zig
inline .loop, .plus_loop => |loop_kind| {
    if (self.loop_depth == 0) return error.LoopMismatch;
    if (self.loop_stack[self.loop_depth - 1].mode != .normal) { ... }
    const step: Cell = if (loop_kind == .plus_loop) try self.pop() else 1;
    const frame = &self.loop_stack[self.loop_depth - 1];
    const crossed = if (loop_kind == .plus_loop) integer_math.loopCrossed(frame.index, frame.limit, step) else false;
    frame.index +%= step;
    const again = if (loop_kind == .loop) frame.index != frame.limit else !crossed;
    if (again) pc = @as(u16, @intCast(op.value)) else self.loop_depth -= 1;
},
```

`LOOP` と `+LOOP` は命令の種類で分かれているが、ループの種類（`mode`）は実行のたびに検査する。
`I` は、`loopFrame(1)` で深さを検査してから `index` を積む。

## 7. 比較

### 7.1 処理ごとの対応

| 処理 | gforth-fast | Forth Sigma |
| --- | --- | --- |
| 命令の形式 | 8 バイトのセル（機械語アドレス）とインライン引数 | `Op`（種類 1 バイトと 64 ビットの値） |
| ディスパッチ | 基本ブロックの末尾だけ。ブロックの中は機械語が連続する | 1 命令ごとに、検査 2 回、配列の読み出し、`switch` |
| データスタック | 上位 0〜3 個をレジスターに置く。検査はしない | 配列と深さ。`push`、`pop` のたびに検査する |
| 変数のアドレス | コンパイル時に決まる。`mov` 1 命令 | 実行時に語の番号の検査、辞書の表の参照、種類の判定 |
| `@` | `mov (%r9),%r9` の 1 命令 | `pop`、範囲の検査、読み出し、`push` |
| `!` | `mov %r9,(%r11)` の 1 命令 | `pop` 2 回、範囲の検査、書き込み、登録表の検査 |
| 定数 | コンパイル時に畳み込む | 変数と同じ経路で実行時に値を積む |
| `VALUE` の読み出し | `lit` と `@` の 2 命令 | 汎用の経路 `wordInLoop()` |
| 局所変数の読み出し | `mov 0x8(%rbp),%r9` の 1 命令 | フレームの検査、種類の `switch`、範囲の検査 |
| ループのパラメーター | リターンスタックの 2 セル | 別のスタックの構造体（6 フィールド） |
| `LOOP` | 7 命令。種類の判定はコンパイル時 | 深さの検査、`mode` の検査、加算、比較、`pc` の代入、ディスパッチ |
| `I` | `mov (%r15),%r9` の 1 命令 | 深さの検査、`push` |
| 不正なアドレス | OS のシグナルを例外に変換する | 検査して `InvalidAddress` を返す |

差の中心は、決定の時点である。
Gforth は、語の種類、変数のアドレス、定数の値、ループの種類、スタックのどの項目がどのレジスターにあるかを、コンパイル時に決めて機械語に固定する。
Sigma は、これらを実行のたびに表から読んで判定する。

Sigma の検査には、それぞれ理由がある。
アドレスが配列の中の変位なので、範囲の検査が不正なアドレスを Forth の例外 `InvalidAddress` に変える唯一の手段になる。
語の番号を命令に残すのは `SEE` とイメージの再配置のためで、実行時に番号の範囲を検査するのは、`FORGET` と `MARKER` が実行中の語を辞書から取り除くことがあるからである（`forth.zig` 2073〜2076 行のコメント）。
Gforth は、不正なアドレスの検出を OS のメモリー保護とシグナルに任せ、正確な診断をデバッグ用エンジンに分担させている。

### 7.2 計測

forthz の `scripts/benchmark-runtime.py` の 18 カーネルを、5 つのエンジンで測った（2026-11-29）。

- 計算機は AMD Ryzen 7 7700、Windows 11（10.0.26300）。WSL は同じ計算機の WSL2（カーネル 6.18.33.2）である。
- 外側のループは 1 億回。予備の 1 回を捨てたあとの 5 回の中央値を、1 億で割って 1 回あたりのナノ秒にした。
- 時間は子プロセスの CPU 時間で、起動とコンパイルを含まない。Windows の CPU 時間は 15.625 ms 刻みである。
- 実行は CPU 4 に固定した（`--cpu 4`）。
- カーネルごとに、全エンジンのチェックサムが一致した。
- Sigma とフォーク版は Windows、gforth-itc、gforth、gforth-fast は WSL で動かした。OS が違うので、Windows と WSL の間の比は目安である。
- フォーク版の `gforth.fi` は浮動小数点、局所変数（`{:`）、`CASE` をコンパイルできないので、4 カーネルは測っていない。

カーネルの定義の例を示す。

```forth
\ variables
VARIABLE BENCH-V 7 CONSTANT BENCH-K
: BENCH-RUN 0 BENCH-V ! BENCH-ITERATIONS 0 DO BENCH-K BENCH-V +! LOOP BENCH-V @ ;
\ loops
: BENCH-RUN 0 BENCH-ITERATIONS 0 DO I 7 AND + LOOP ;
\ locals-read
: BENCH-A {: a b :} a b + ; : BENCH-RUN 0 BENCH-ITERATIONS 0 DO 3 7 BENCH-A + LOOP ;
```

単位はナノ秒/回。右の 2 列は Sigma の時間を割った比である。

| カーネル | Sigma | フォーク版 gforth | gforth-itc | gforth | gforth-fast | Sigma ÷ gforth | Sigma ÷ gforth-fast |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| arithmetic | 10.31 | 12.97 | 3.81 | 2.32 | 0.96 | 4.4 | 10.8 |
| stacks | 12.97 | 17.03 | 4.27 | 3.55 | 0.83 | 3.7 | 15.7 |
| calls | 15.00 | 74.22 | 13.06 | 7.55 | 4.38 | 2.0 | 3.4 |
| variables | 8.44 | 7.34 | 1.93 | 1.76 | 0.53 | 4.8 | 15.9 |
| loops | 7.66 | 9.53 | 2.46 | 2.01 | 0.45 | 3.8 | 17.2 |
| plus-loop | 4.22 | 5.94 | 6.43 | 1.29 | 0.26 | 3.3 | 16.0 |
| extended | 12.03 | 15.94 | 3.95 | 3.47 | 0.97 | 3.5 | 12.4 |
| float | 14.06 | — | 4.67 | 4.64 | 4.62 | 3.0 | 3.0 |
| empty-loop | 1.09 | 2.50 | 1.16 | 1.16 | 0.30 | 0.9 | 3.6 |
| execute | 7.34 | 10.78 | 2.43 | 2.33 | 2.12 | 3.2 | 3.5 |
| value-fetch | 7.50 | 5.94 | 1.60 | 1.82 | 0.44 | 4.1 | 16.9 |
| value-to | 6.88 | 10.94 | 2.07 | 1.76 | 0.49 | 3.9 | 14.0 |
| value-plus-to | 7.97 | 10.94 | 2.14 | 1.75 | 0.54 | 4.6 | 14.8 |
| locals-read | 30.16 | — | 7.44 | 4.20 | 1.27 | 7.2 | 23.7 |
| locals-uninitialized | 35.78 | — | 10.92 | 5.80 | 1.74 | 6.2 | 20.6 |
| variable-traffic | 17.66 | 15.16 | 3.76 | 3.47 | 0.89 | 5.1 | 19.9 |
| constant-literal | 6.56 | 9.38 | 2.45 | 1.35 | 0.37 | 4.8 | 17.9 |
| emulator-like | 141.56 | — | 59.73 | 33.22 | 6.10 | 4.3 | 23.2 |

実行ファイルの SHA-256 は、`sigma.exe` が `A341EE9E…FE552E8F`、フォーク版 `gforth.exe` が `CBEEF356…435B43CF` である。
`sigma.exe` のハッシュは、forthz の `docs/VM_SPEED_BASELINE.md` が基準とした実行ファイルと一致する。

読み取れることは次のとおりである。

- **空のループでは差がない。** `DO LOOP` だけの empty-loop は、Sigma が 1.09 ns、gforth が 1.16 ns である。Sigma の `LOOP` 命令 1 個の費用は、gforth の `(loop)` と同じ水準にある。
- **ループの中に命令を入れると差が開く。** loops カーネルは、empty-loop に `I 7 AND +` の 4 命令を足したものである。増分は Sigma が 6.57 ns（1 命令あたり 1.6 ns）、gforth が 0.85 ns（同 0.21 ns）、gforth-fast が 0.15 ns（同 0.04 ns）になる。差は、ループの機構よりも、1 命令ごとの共通の費用（ディスパッチとスタックの出し入れ）にある。
- **局所変数の差が最も大きい。** locals-read は gforth の 7.2 倍、gforth-fast の 23.7 倍である。
- **定数畳み込みの有無が見える。** constant-literal（`BENCH-K 15 AND +`）は、gforth が 1.35 ns、畳み込みの働かない gforth-itc が 2.45 ns である。
- **フォーク版 `gforth.exe` は、同じ間接スレッディングの gforth-itc の 2〜6 倍遅い（plus-loop を除く）。** calls は 74 ns で、Sigma の 4.9 倍かかる。エンジンを最適化なしでコンパイルしていること（§5）と整合するが、実行ファイルを逆アセンブルして確かめてはいない。plus-loop だけは gforth-itc のほうが遅く、理由は調べていない。

## 8. Sigma を Gforth の速度に近づける修正方法

### 8.1 到達できる水準

§7.2 の計測は、目標を 2 段に分けることを示している。

| 水準 | loops（ns/回） | variables（ns/回） | 必要な仕組み |
| --- | ---: | ---: | --- |
| Sigma の現在 | 7.66 | 8.44 | — |
| gforth-itc、gforth | 2.46、2.01 | 1.93、1.76 | 解釈実行のまま届く（§8.3 のモデルで確認） |
| gforth-fast | 0.45 | 0.53 | 機械語の生成（§8.5） |

gforth-itc は、機械語を生成せず、スタックの全項目をメモリーに置き、プリミティブごとに IP をメモリーへ保存する。
それでも Sigma の 3〜4 倍速い。
Sigma が最初に目指せるのはこの水準で、手段は「1 命令ごとの共通の費用を減らす」ことと「実行時の判定をコンパイル時に移す」ことである。

### 8.2 局所的な変更が届かなかった理由

forthz では、2026-11-15 以降、命令 1 種類ずつの変更が試されている。
forthz の `docs/VM_THREE_CANDIDATES_RESULTS.md` が記録する結果は次のとおりである。

| 単独の変更 | 専用カーネルの CPU 時間 | 標準の整数演算カーネル | 採否 |
| --- | --- | --- | --- |
| セル型の `local_fetch` の経路分離 | Windows −11〜12%、Linux −18% | +0.3〜0.8% | 未採用 |
| `VALUE` の経路分離 | −42〜45% | 0〜+0.3% | 未採用 |
| `literal` → `AND` の先読み | Windows +1〜2%、Linux −17% | 未測定 | 未採用 |

対象の命令は速くなるが、他の命令は変わらない。
採用基準（整数演算と LOOP の 10% 短縮）に届かないのは、変更が 1 命令の中身に限られ、全命令に共通する費用に触れないからである。

共通の費用の大きさは、forthz の `docs/VM_PERFORMANCE_INVESTIGATION.md` の Callgrind の計数に出ている。
整数演算カーネルは 1 周 7 命令で、実行した機械語は 179 命令、データの読み出しは 69 回、書き込みは 27 回だった（コミット `f1140c7`、Linux。現在の版の値ではない）。
VM の 1 命令あたり機械語 25 命令、メモリー参照 14 回である。
gforth-fast は、`I + (loop)` の 3 プリミティブを機械語 9 命令で実行する（§4.2）。

`runOperationsLoop()` の 1 命令には、次の共通の処理がある（§6.1、§6.2）。

1. `halted` と `pc >= end_pc` の検査。
2. `Op` の読み出しと `switch` の分岐。分岐のあと、ループの先頭へ戻るジャンプ。
3. `pop` と `push` のたびに、`State.data_depth` をメモリーから読み、検査し、書き戻す処理。

同じ記録は、`switch` に命令を足すだけで無関係なカーネルの時間が動くことも示している。
埋め込み資源の改行を変えただけで計測値が変わった例があり、約 8,500 バイトの 1 関数に全命令を収める形は、コンパイラーのレジスター割り当てとコード配置に結果が左右される。

### 8.3 モデル VM による確認

修正方法の効果を見積もるために、Sigma の構造を模した最小の VM を Zig 0.17.1 で書き、同じ計算機で測った（`-O ReleaseFast`、5 億周、CPU 4 に固定、5 回の中央値、チェックサムは全回一致）。
Sigma のコードではない。命令は 11 種類だけで、`CATCH`、トレース、ワーカー、ホストの呼び出しを持たない。

| 変種 | 内容 | loops（ns/周） | variables（ns/周） |
| --- | --- | ---: | ---: |
| 0 | Sigma と同じ形。ループの中の `switch`、状態は構造体のメンバー、`pop`、`push` ごとの検査、変数と定数は実行時に辞書の表を引く | 5.34 | 5.19 |
| 1 | 命令列は同じ。`pc`、スタックの深さ、ループの深さを局所変数に置く。各命令の末尾から次の命令へ直接分岐する（ラベル付き `switch`）。検査はすべて残す | 2.53 | 3.47 |
| 2 | 命令ごとに関数を分け、末尾呼び出しでつなぐ。TOS を引数のレジスターに置く。変数と定数はコンパイル時にリテラルにする。検査は残す | 3.00 | 2.75 |
| 3 | 変種 2 に命令の融合を加える（loops は `7 AND` を 1 命令、variables は `K V +!` を 1 命令） | 2.47 | 1.56 |
| 参考 | gforth（WSL） | 2.01 | 1.76 |
| 参考 | gforth-fast（WSL） | 0.45 | 0.53 |

変種 2 と 3 を SysV の呼び出し規約に変えた版は、loops が 2.66 と 2.22、variables が 3.03 と 1.66 だった。

読み取れることは次のとおりである。

- **VM のレジスターを局所変数に置き、ディスパッチを各命令の末尾に分散するだけで、loops は 2.1 倍、variables は 1.5 倍になる。** 検査は 1 つも外していない。
- **変数と定数のコンパイル時の解決と命令の融合で、variables はさらに 2.2 倍になる。** 変種 3 の 1.56 ns は、gforth の 1.76 ns と同じ水準である。
- **末尾呼び出しとラベル付き `switch` の差は、この 2 カーネルでは決まらなかった。** loops は変種 1 が速く、variables は変種 2 が速い。
- **gforth-fast との差（3〜5 倍）は残る。** 命令ごとの間接分岐と、ループの指標がメモリーを往復することによる。

モデルの変種 0 は 5.3 ns で、実物の Sigma の 7.7 ns より速い。
実物は命令が約 95 種類あり、処理も多いので、同じ比率で速くなるとは限らない。

モデルのソースは `C:\Users\n_fuk\AppData\Local\Temp\claude\248deed0de550738\847ec548-0ddc-4bfe-8913-5c87b5da5ec6\scratchpad\vmmodel\model.zig` にある。
一時領域なので、残す場合は別の場所へ移す必要がある。

### 8.4 修正方法

効果の裏付けがあるものから順に並べる。
1〜3 が土台で、4 以降はその上に載る。

#### 1. 実行用のコードを保存用のコードから分ける

現在の `Op` の配列は、実行、`SEE`、イメージの保存、`FORGET` の 4 つの用途を兼ねている。
語の番号を命令に残すのは `SEE` と再配置のためで、そのために実行のたびに辞書の表を引いている（§6.3）。

`Op` の配列を正本として残し、そこから実行専用の配列を導出する。
最適化（2〜7）は、すべて実行用の配列に対して行う。
`SEE`、イメージ、`OpKind` の番号は正本を見るので、変わらない。
`FORGET` と `MARKER` は、取り除いた語より後ろの実行用のコードを捨てて作り直す。

進行中の tque 1492（`.work/vm-speed/t1492-handoff.md`）は、同じ考えを変数の読み書きに限って使っている。実行時だけの命令を置き、イメージには元の命令を書き、復元のあとでキャッシュを作り直す。
ここでの提案は、それを命令 1 種類の特例から、コード全体の 2 層の構造に広げるものである。

Gforth の対応物は、スレッデッドコード（正本）と、複写した機械語（実行用）の 2 層である。`see` は前者を読み、実行は後者を使う。

#### 2. VM のレジスターを局所変数に置く高速ループを追加する

実行用のコードを解釈する新しいループを書き、`pc`、データスタックのポインター、ループスタックのポインター、局所変数フレームの基底を、そのループの局所変数にする。
モデルの変種 1 に当たる。

- **検査は残す。** 下抜けと容量の検査は、レジスター同士の比較と、ほぼ常に成立しない分岐になる。費用の大半は、検査そのものよりも、深さをメモリーから読んで書き戻すことにある。
- **失敗時の途中の状態も変えない。** forthz の `docs/VM_STACK_CHECK_INVESTIGATION.md` が挙げる `NIP` や `2DUP` の例（どの時点で失敗するか）は、命令ごとに現在と同じ順序で検査すれば保てる。
- **遅い経路は既存の実装を呼ぶ。** 高速ループが自前で実装するのは、頻度の高い約 50 命令だけにする。それ以外の命令では、局所変数を `State` に書き戻し、既存の `executeBuiltin()` を呼び、戻ったら読み直す。約 1,000 語の組み込み語は書き直さない。
- **エラーのときも書き戻す。** `failed_pc`、`CATCH` の復元、バックトレースは `State` の値を読むので、エラーを返す前に必ず書き戻す。forthz の案 A の実験（`docs/VM_PERFORMANCE_PLAN.md`）が洗い出した境界の一覧を、そのまま検証項目に使える。

既存の `runOperationsLoop()` は消さない。
トレース、プロファイル、ステップ実行、`WATCH`、ワーカーは、正本を既存のループで実行する。
Gforth が、診断用の gforth エンジンと速度用の gforth-fast エンジンを分けているのと同じ分担である。
2 つのループが同じ正本を実行するので、結果を突き合わせる差分テストが書ける。

#### 3. ディスパッチを各命令の末尾に置く

`while (true) { switch (op.kind) { ... } }` は、全命令が 1 個の間接分岐を共有し、命令のたびにループの先頭へ戻る。
Zig のラベル付き `switch`（`continue :sw code[pc].kind`）を使うと、各命令の末尾に分岐が複製される。
モデルの変種 1 は、Zig 0.17.1 でこの形にコンパイルできた。

同時に、次の 2 つの検査を命令ごとの経路から外す。

- `pc >= end_pc`：定義の末尾に必ず `exit` 命令を置けば、検査は要らない。
- `halted`：頻度の高い命令は `halted` を変えない。変え得る命令（遅い経路の呼び出し）のあとだけ検査する。`BYE` とホストの再入を含む全境界で、現在と同じ位置で停止を観測できることの証明が要る（forthz の `docs/VM_PERFORMANCE_PLAN.md` の案 A0 の条件）。

命令ごとの関数と末尾呼び出し（変種 2）は、命令の追加が他の命令の機械語に影響しない利点がある。
速度の優劣はモデルでは決まらなかったので、実物の部分実装で両方を測ってから選ぶ。

#### 4. 変数、定数、VALUE をコンパイル時に解決する

実行用のコードでは、語の番号の代わりに値を持たせる。

| 元の命令 | 実行用の命令 | 実行時に残る処理 |
| --- | --- | --- |
| 変数、`CREATE` した語（`DOES>` なし） | アドレスのリテラル | `push` |
| 定数 | 値のリテラル | `push` |
| `VALUE` の読み出し | 検査済みのアドレスからの読み出し | 読み出し、`push` |
| `TO` | 検査済みのアドレスへの書き込み | `pop`、書き込み、登録表の検査 |

アドレスはコンパイル時に決まるので、範囲の検査もコンパイル時に済む。
`.work/vm-speed/t1492-handoff.md` の調査によると、`State.memory` の実体は起動時に 1 回確保され、製品のコードには差し替えや縮小の経路がない。

変数と定数は定義のあとで種類が変わらないが、`DOES>` は、あとから語の動作を変える。
`DOES>` を実行したとき、その語を参照する実行用のコードを作り直す必要がある。

モデルでは、この解決と 5 の融合を合わせて、variables が 3.47 ns から 1.56 ns になった。

#### 5. 定数畳み込みと命令の融合

実行用のコードを作るときに、Gforth のリテラルスタック（§2.7）と同じ処理を入れる。

- リテラルが続く `+`、`*`、`AND`、`LSHIFT` などは、計算結果のリテラルにする。4 で定数がリテラルになるので、`BENCH-K 15 AND` のような式も畳み込める。
- リテラル 1 個と演算の組は、即値を持つ 1 命令にする（Gforth の `lit+` に当たる）。
- 変数のアドレスと `@`、`!`、`+!` の組は、1 命令にする。

融合は実行用のコードだけで行うので、保存形式、`SEE`、`OpKind` の番号には影響しない。
forthz の先読みの試作は、`literal` の実行時に次の命令を調べる方式で、外れたときに遅くなった。
コンパイル時に融合すれば、外れの費用は生じない。

#### 6. ループの命令を種類で分け、指標を近くに置く

- `LOOP` が実行のたびに調べている `mode` は、コンパイル時に決まる。`DO` に対応する `LOOP`、`FOR` に対応する `NEXT`、`MEM+DO` に対応する `LOOP` を、実行用のコードで別の命令にする。Gforth の `(loop)`、`(next)`、`(+loop)`、`(/loop)` の分け方である（§4.4）。
- 増分が正のリテラルの `+LOOP` は、符号なしの比較 1 回で終了を判定できる（§4.3 の `(/loop)`）。
- ループスタックの先頭を指すポインターを、高速ループの局所変数にする。`I` は深さの検査なしで読める。`DO` の外で `I` を使った場合の `LoopMismatch` は、コンパイル時に検出できる範囲と、実行時にしか分からない範囲（`EXECUTE` 経由など）を分けて設計する。
- 構造体 `Loop` は 6 フィールドある。`I` と `LOOP` が触るのは `index` と `limit` だけなので、この 2 つを先頭に置く。

empty-loop の計測では、Sigma の `LOOP` 単体はすでに gforth と同じ速さである（§7.2）。
ループの修正の効果は、2 と 3 より小さい。

#### 7. 局所変数

差が最も大きい（gforth の 7.2 倍）。

- セル型の読み書きを専用の命令にする。型による `switch` と、フレームの有無の検査が消える。フレームの確保は、定義の先頭の `local_frame` が保証する。
- フレームの基底を高速ループの局所変数に置く。
- オフセットはコンパイル時に決まるので、フレームの大きさに収まっていることもコンパイル時に確かめられる。
- 定義の入口でのフレームの 0 埋め（`@memset`）は、全局所変数が読み出しの前に初期化されるとコンパイル時に分かる定義では省ける。`{: a b :}` の `a` と `b` は必ず初期化される。

forthz の試作では、セル型の `local_fetch` の経路分離だけで 11〜18% 短くなっている（§8.2）。

#### 8. TOS のキャッシュ

データスタックの最上位を局所変数（レジスター）に置く。
`+` は、メモリーの読み出し 1 回とポインターの減算になる。
モデルの変種 2 に含めたが、単独の効果は分離していない。
遅い経路を呼ぶ前に TOS をメモリーへ書き戻す必要があり、2 の書き戻しの規則に 1 項目が加わる。
2〜5 の効果を測ったあとで判断する。

### 8.5 gforth-fast の水準に必要なもの

gforth-fast と gforth の差（4〜5 倍）は、動的スーパー命令、複数表現のスタックキャッシュ、IP 更新の最適化から来る（§2.8）。
3 つとも、実行時に機械語を置くことが前提である。

Gforth の code-copying は、C コンパイラーが出したプリミティブの機械語を複写する。
GNU C の labels-as-values で各プリミティブの開始と終了のアドレスを取り、2 回コンパイルした関数を比べて複写の可否を判定する（§2.3）。
Zig には、関数の中のラベルのアドレスを取る機能がない。
Sigma で同じ水準を目指すなら、機械語を自前で生成する仕組み（アセンブラーまたはテンプレートの複写）、実行可能メモリーの管理、対象の CPU ごとの実装が要る。
forthz の `docs/VM_PERFORMANCE_PLAN.md` は、JIT とアセンブラーを対象外としている。
この文書も、8.4 の範囲を超える提案はしない。

### 8.6 これまでの方針との相違

forthz の `docs/VM_PERFORMANCE_PLAN.md` と `docs/VM_CANDIDATE_REPRIORITIZATION.md` は、次の案を見送りまたは保留にしている。

| forthz の記録 | 記録上の扱い | この文書の提案との関係 |
| --- | --- | --- |
| 案 C：全実行状態をローカル化し、スタックポインターもキャッシュする（#799） | 大規模になるなら見送り | 8.4 の 2 と 8 が当たる |
| ディスパッチ方式の変更（#801） | 間接分岐の寄与が観測されるまで保留 | 8.4 の 3 が当たる |
| 命令の融合、追加の特殊化（#800） | 保存形式、`SEE`、トレースへ波及するので費用が大きい | 8.4 の 5 が当たる。実行用のコードを分ければ波及しない |
| VM の複製（#802）、JIT（#803） | 見送り | 8.4 の 2 は、ループを 1 本追加する。VM 全体の複製ではないが、解釈ループは 2 本になる |

筆者（Claude）の見解は、これらの記録と次の点で異なる。

- gforth の水準（現在の Sigma の 3〜5 倍の速度）は、見送られた案 C と #801 に当たる変更なしには届かない。局所的な変更の最良の結果は、専用カーネルで 45% の短縮、標準カーネルでは 1% 以内である（§8.2）。
- 見送りの理由は、同期の誤りの危険と実装量である。8.4 の 1 と 2 は、既存のループを参照用に残し、高速ループを頻度の高い命令に限ることで、この危険を小さくする設計である。危険がなくなるわけではない。書き戻しの漏れは、`CATCH`、ホストの再入、`BYE` で誤動作になる。
- 実装量は増える。高速ループ、実行用のコードの生成、`FORGET` と `DOES>` での作り直し、差分テストが加わる。「システムが巨大になるなら見送る」という方針に反するかどうかは、利用者の判断である。

モデルの計測は、Sigma そのものの計測の代わりにはならない。
採否は、forthz の既存の基準（A/A の校正、標準 34 条件、`CATCH` の専用カーネル、実行ファイルのサイズ）で決めるべきである。

### 8.7 進め方の案

1. **部分実装で効果を確かめる。** 高速ループを、arithmetic、loops、variables の 3 カーネルが使う命令（リテラル、`+`、`*`、`AND`、`I`、`DO`、`LOOP`、変数、定数、`+!`、`@`、`!`）だけに実装する。それ以外の命令を含む定義は、既存のループで実行する。この段階では、実行用のコードの保存や `FORGET` への対応は要らない。
2. **打ち切りの条件を先に決める。** 3 カーネルで 2 倍に届かなければ、構造の変更をやめる。モデルの比率（2.1 倍、1.5 倍、3.3 倍）が実物で再現するかを、最初に確かめる。
3. **再現したら、遅い経路への切り替えと書き戻しを実装する。** 全命令を実行できるようにし、既存のテストと差分テストを通す。
4. **4〜7 を 1 つずつ加え、そのたびに測る。**

### 8.8 このフォークの gforth.exe

フォーク版の `gforth.exe` は、gforth-itc の 2〜6 倍遅い（§7.2、plus-loop を除く）。
`build-native.ps1` の `Invoke-Compile` に最適化オプション（たとえば `-O2`）を加えると、速度が変わる見込みがある。
`GFORTH_DEBUGGING` の診断用のコード（`asm volatile` による並べ替えの抑止など）が clang の最適化と両立するかは、試していない。
gforth-fast の最適化を Windows で使うには、直接スレッディングのビルドがイメージの読み込みで -9 を起こす問題（`docs/WINDOWS-NATIVE.md` の「Image handling」）を解く必要がある。

## 9. ライセンスに関する注意

この文書は Gforth のソース（GPL-3.0-or-later）の断片を引用している。
文書を forthz のリポジトリへ移す場合や、ここに示したコードを Sigma の実装に使う場合は、ライセンスの両立を確認すること。
forthz の `docs/GFORTH_VM_REFERENCE.md` は、Gforth のコードとマクロを Sigma の `src` へ転用しない方針を記録している。

## 参考文献

2〜6 の論文は、Gforth のマニュアルが挙げている文献である。今回の調査では本文を読んでいない。

1. Gforth Project, Gforth Manual, "Optimizations"、"Engine Construction"（Gforth 1.0.2 時点）. このリポジトリの `doc/gforth.texi.in` 22017〜22940 行.
2. M. Anton Ertl, "Threaded code variations and optimizations (extended version)," Forth-Tagung 2002. https://www.complang.tuwien.ac.at/papers/ertl02.ps.gz
3. M. Anton Ertl ほか, "vmgen — A Generator of Efficient Virtual Machine Interpreters," *Software: Practice and Experience*, Vol. 32, No. 3, pp. 265–294, 2002. https://www.complang.tuwien.ac.at/papers/ertl+02.ps.gz
4. M. Anton Ertl, David Gregg, "Stack Caching in Forth," EuroForth 2005. http://www.euroforth.org/ef05/ertl-gregg05.pdf
5. M. Anton Ertl, Bernd Paysan, "The Performance Effects of Virtual-Machine Instruction Pointer Updates," ECOOP 2024. https://drops.dagstuhl.de/storage/00lipics/lipics-vol313-ecoop2024/LIPIcs.ECOOP.2024.14/LIPIcs.ECOOP.2024.14.pdf
6. M. Anton Ertl, Bernd Paysan, "Code-Copying Compilation in Production — An Experience Report," EuroForth 2025. http://www.euroforth.org/ef25/papers/ertl.pdf
7. forthz, `docs/VM_SPEED_BASELINE.md`、`docs/GFORTH_VM_REFERENCE.md`、`docs/VM_PERFORMANCE_PLAN.md`、`docs/VM_PERFORMANCE_INVESTIGATION.md`、`docs/VM_CANDIDATE_REPRIORITIZATION.md`、`docs/VM_THREE_CANDIDATES_RESULTS.md`、`docs/VM_STACK_CHECK_INVESTIGATION.md`（コミット `3fc587e`）.
