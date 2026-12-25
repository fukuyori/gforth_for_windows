\ Hardware exceptions must arrive as the documented Forth throw codes.
\ This file is in the public domain. NO WARRANTY.

decimal
variable exc-errors 0 exc-errors !
: div0 ( -- ) 1 0 / drop ;
: mod0 ( -- ) 1 0 mod drop ;
: div-overflow ( -- ) 1 63 lshift -1 / drop ;
: under ( -- ) begin drop again ;
: over-flow ( -- ) begin 1 again ;
: r-over ( -- ) begin 1 >r again ;
: bad-fetch ( -- ) 8 @ drop ;
variable exc-want
: exc-case ( xt want -- )
    exc-want ! dup >name name>string type space
    catch >r clearstack r> dup . exc-want @ <> if
        1 exc-errors +! ." expected " exc-want @ .
    then cr ;
' div0 -10 exc-case
' mod0 -10 exc-case
' div-overflow -11 exc-case
' under -4 exc-case
' over-flow -3 exc-case
' r-over -5 exc-case
' bad-fetch -9 exc-case
' bad-fetch -9 exc-case \ the handler must stay installed
: see-case ( -- ) s" see decode" evaluate ;
' see-case 0 exc-case
exc-errors @ [if] 1 (bye) [then]
