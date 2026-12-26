\ status line, inspired by seedForth

\ Authors: Bernd Paysan
\ Copyright (C) 2020,2021,2022,2023,2024,2025,2026 Free Software Foundation, Inc.

\ This file is part of Gforth.

\ Gforth is free software; you can redistribute it and/or
\ modify it under the terms of the GNU General Public License
\ as published by the Free Software Foundation, either version 3
\ of the License, or (at your option) any later version.

\ This program is distributed in the hope that it will be useful,
\ but WITHOUT ANY WARRANTY; without even the implied warranty of
\ MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
\ GNU General Public License for more details.

\ You should have received a copy of the GNU General Public License
\ along with this program. If not, see http://www.gnu.org/licenses/.

0 Value status-offset

[IFDEF] screenw
    : status-screenw ( -- addr )  screenw ;
[ELSE]
    Variable (status-screenw)
    Defer status-screenw ( -- addr ) \ history.fs sets it if loaded later
    ' (status-screenw) is status-screenw
[THEN]

[IFUNDEF] save-cursor-position
    Defer save-cursor-position
    ' noop is save-cursor-position
    0 Constant status-has-save-cursor?
[ELSE]
    -1 Constant status-has-save-cursor?
[THEN]

[IFUNDEF] restore-cursor-position
    Defer restore-cursor-position
    ' noop is restore-cursor-position
    0 Constant status-has-restore-cursor?
[ELSE]
    -1 Constant status-has-restore-cursor?
[THEN]

[IFUNDEF] erase-display
    Defer erase-display
    ' drop is erase-display
    0 Constant status-has-erase-display?
[ELSE]
    -1 Constant status-has-erase-display?
[THEN]

status-has-save-cursor?
status-has-restore-cursor? and
status-has-erase-display? and
Constant status-terminal-ready?

Defer status-edit-pos ( -- col down ) \ history.fs sets it if loaded
\ column of the cursor, and the number of lines to the end of the edited line
:noname edit-linew @ cols mod 0 ; is status-edit-pos

\ A bar that is drawn in several writes can end up on the input line if the
\ size changes between them.
[IFDEF] write-at-once \ history.fs
    ' write-at-once Alias status-at-once ( i*x xt -- j*x )
[ELSE]
    Defer status-at-once ( i*x xt -- j*x ) \ history.fs sets it if loaded later
    ' execute is status-at-once
[THEN]

[IFUNDEF] is-color-terminal?
    0 Constant is-color-terminal?
[THEN]

[IFDEF] {
    [IFDEF] translator-max-offset#
	Create status-colors
	' status-color ,
	' compile-color ,
	' postpone-color ,
	' error-color ,
	' error-color ,
	' error-color ,
	' error-color ,
	' error-color ,
	' error-color ,
	' error-color ,
	DOES> state @ abs translator-max-offset# umin th@ execute ;
    [ELSE]
	Defer status-colors
	' noop is status-colors
    [THEN]

    : redraw-status ( addr u -- )
	save-cursor-position
	\ the terminal limits this to its last line; ROWS can be out of date during
	\ a resize, and then the bar would hide the input line
	0 #999 at-xy
	status-colors type  $1B emit ." [K"  default-color \ color the whole line
	restore-cursor-position ;
    : .unstatus-line ( -- )
	0 erase-display
	0 to status-offset ;
    : replace-char ( c1 c2 addr u -- )
	bounds U+DO
	    over I c@ = IF  dup I c!  THEN
	LOOP  2drop ;

    [IFUNDEF] -scan
	: -scan ( addr u char -- addr' u' )
	    >r  BEGIN  dup  WHILE  1- 2dup + c@ r@ =  UNTIL  THEN
	    rdrop ;
    [THEN]

    0 Value wide?

    : .base ( -- )
	base @ #10 <> IF  wide? IF  ." base="  ELSE  ." b="  THEN
	    [IFDEF] base-execute
		base @ 0 ['] .r #10 base-execute
	    [ELSE]
		base @ .
	    [THEN]
	    cr  THEN ;
    [IFDEF] .s
	: .stacks ( -- )
	    .s cr ;
    [ELSE]
    [IFDEF] f.s-precision
	: .stacks ( -- )
	    f.s-precision >r
	    wide? IF  #16  ELSE  #7  THEN  to f.s-precision
	    ... cr
	    r> to f.s-precision ;
    [ELSE]
	: .stacks ( -- ) ;
    [THEN]
    [THEN]

    [IFDEF] order
	: .order ( -- )
	    wide? IF  ."  order: " ELSE  ." o:" THEN  order ;
    [ELSE]
	: .order ( -- ) ;
    [THEN]

    10 stack: status-xts
    \ status line prints a stack of status words
    ' .base ' .stacks ' .order 3 status-xts set-stack

    : (status-text) ( addr -- ) { status$ }
	\ build the bar text in status$, truncated if the window is narrow
	cols #100 > to wide?
	[: status-xts $@ cell MEM+DO  I perform  LOOP ;] status$ $exec
	#lf '|' status$ $@ replace-char
	#cr bl status$ $@ replace-char
	\ When the window gets narrower, the terminal wraps a full line, and each
	\ time a line of text leaves the screen at the top.  So leave room.
	cols 3 4 */ { width }
	status$ $@ x-width width > IF
	    0 status$ $@ bounds U+DO
		I xc@+ swap >r
		dup #tab = IF  drop 1+ dfaligned  ELSE  xc-width +  THEN
		dup width u> IF  rdrop I status$ $@ drop - status$ $!len
		    leave  THEN
	    r> I - +LOOP  drop
	THEN
	;

    : (.status-line) ( addr -- ) { status$ }
	status$ (status-text)
	cr edit-linew @ status-screenw @ dup 0= IF  $100 +  THEN  mod -1 at-deltaxy
	status$ $@ redraw-status
	1 to status-offset ;

    : -status ( -- ) \ gforth "minus-status"
	\G Turn off the status bar at the bottom of the screen
	['] noop is .status ['] noop is .unstatus ;

    : .status-line ( -- )
	{ | w^ status$ }
	status$ [: ['] (.status-line) status-at-once ;] catch  status$ $free
	dup IF  -status  THEN  throw ;

    : +status ( -- ) \ gforth
	\G Turn on the status bar at the bottom of the screen
	['] .status-line is .status ['] .unstatus-line is .unstatus ;

    \ The terminal size changed (k-winch): rebuild the bar for the new width
    \ and redraw it at the new bottom row.  On Windows the engine detects the
    \ change by polling the console (engine/io.c).
    : size-settled ( -- )
	\ wait until the size has not changed for a while or a key is pressed;
	\ output while the terminal re-wraps its lines ends up in the wrong place
	BEGIN  winch? off  rows cols  #250 ms
	    cols = swap rows = and
	    infile-id key?-file or  UNTIL ; \ KEY? is also true on a resize
    : repaint ( -- f )
	\ With empty lines above the bar, the engine writes the text again for the
	\ new size: the terminal takes the screen for full because of the bar, and
	\ pushes text out at the top.
	s" gforth_win32_repaint" 0 lib-sym dup IF  call-c  THEN ;
    : sync-cursor ( -- )
	\ On a resize, WezTerm moves a cursor in the first column to the line
	\ above; then the erase below would delete text.  In other columns
	\ WezTerm is right, and the console can be wrong: WezTerm scrolls the
	\ screen when it joins wrapped lines that are above the window.
	status-edit-pos drop 0= IF
	    s" gforth_win32_sync_cursor" 0 lib-sym dup IF  call-c  ELSE  drop  THEN
	THEN ;
    : (status-winch) ( -- )
	\ The terminal re-wraps the screen on a resize, so old copies of the bar can
	\ be anywhere below the edited line: erase from the next line down.  The
	\ cursor can be in an earlier line of a long edited line.
	status-edit-pos { col down }  0 down at-deltaxy
	save-cursor-position  $1B emit ." [E"  0 erase-display  restore-cursor-position
	.status
	col edit-linew @ cols mod -  down negate at-deltaxy ;
    : status-winch ( -- )
	status-offset IF  size-settled  THEN
	\ the terminal has re-wrapped the edited line, too, so the editor's cursor
	\ position is right for the new width
	cols status-screenw !
	status-offset IF
	    repaint 0= IF  sync-cursor  THEN
	    ['] (status-winch) status-at-once  THEN ;

    [IFDEF] win-winch-hook
	' status-winch is win-winch-hook
    [THEN]
[ELSE]
    ' noop Alias +status ( -- ) \ gforth
    ' noop Alias -status ( -- ) \ gforth
[THEN]

[IFDEF] getenv
    : win-status-requested? ( -- flag )
	s" GFORTH_WIN_STATUS" getenv s" 1" str= ;

    : status-auto-enabled? ( -- flag )
	win-status-requested? IF
	    status-terminal-ready?
	ELSE
	    is-color-terminal?
	THEN ;
[ELSE]
    : status-auto-enabled? ( -- flag )
	is-color-terminal? ;
[THEN]

[IFDEF] getenv
    :noname
	defers bootmessage
	status-auto-enabled? IF  +status  ELSE  -status  THEN ;
    is bootmessage
[THEN]
