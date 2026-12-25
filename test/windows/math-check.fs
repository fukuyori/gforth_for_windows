\ Helpers for the bit-exact math tests in this directory.
\ This file is in the public domain. NO WARRANTY.

decimal
variable math-cases  0 math-cases !
variable math-errors 0 math-errors !
fvariable math-tmp
$7FF8000000000000 constant nan-bits

: bits>f ( u -- r ) math-tmp ! math-tmp f@ ;
: f>bits ( r -- u ) math-tmp f! math-tmp @ ;
: nan-bits? ( u -- flag ) $7FFFFFFFFFFFFFFF and $7FF0000000000000 u> ;

: math-fail ( input expected actual xt -- )
    1 math-errors +!
    math-errors @ 10 > if 2drop 2drop exit then
    >name name>string type ."  input " rot hex. ." expected " swap hex. ." got " hex. cr ;

: math-case ( input expected xt -- )
    1 math-cases +!
    2 pick bits>f dup execute f>bits { x want xt got }
    want nan-bits? if got nan-bits? else want got = then
    0= if x want got xt math-fail then ;

: check-sincos ( -- )
    20000 0 do
        i s>f 0.0137e f* 137e f- math-tmp f! math-tmp f@ { f: r }
        1 math-cases +!
        r fsincos r fcos f>bits f>bits <> r fsin f>bits f>bits <> or if
            1 math-errors +!
        then
    loop ;

: math-report ( -- )
    math-cases @ . ." cases, " math-errors @ . ." errors" cr
    math-errors @ if 1 (bye) then ;
