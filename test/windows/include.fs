\ INCLUDED, INCLUDE, REQUIRED and REQUIRE must load the file.
\ This file is in the public domain. NO WARRANTY.

0 value include-count
variable include-errors 0 include-errors !
: include-check ( want -- )
    dup include-count <> if
        1 include-errors +! ." expected " dup . ." loads, got " include-count . cr
    then drop ;

s" ./include-target.fs" included 1 include-check
include ./include-target.fs      2 include-check
: include-compiled ( -- ) s" ./include-target.fs" included ;
include-compiled                 3 include-check
s" ./include-target.fs" required 3 include-check \ already loaded
require ./include-target.fs      3 include-check
s" ./no-such-file.fs" ' included catch nip nip
0= [if] .( a missing file must throw) cr 1 include-errors +! [then]
include-errors @ [if] 1 (bye) [then]
