/* direct key io driver

  Authors: Anton Ertl, Bernd Paysan
  Copyright (C) 1995,1996,1997,1998,1999,2002,2003,2006,2007,2008,2009,2010,2012,2013,2016,2019,2022,2024,2025 Free Software Foundation, Inc.

  This file is part of Gforth.

  Gforth is free software; you can redistribute it and/or
  modify it under the terms of the GNU General Public License
  as published by the Free Software Foundation, either version 3
  of the License, or (at your option) any later version.

  This program is distributed in the hope that it will be useful,
  but WITHOUT ANY WARRANTY; without even the implied warranty of
  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
  GNU General Public License for more details.

  You should have received a copy of the GNU General Public License
  along with this program; if not, see http://www.gnu.org/licenses/.

  The following is stolen from the readline library for bash
*/

/*
   Use -D_POSIX_VERSION for POSIX systems.
*/

#include "config.h"
#include "forth.h"
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#if defined(apollo) || defined(_WIN32)
#define _POSIX_VERSION
#endif

#if !defined(Solaris) && defined(sun) && defined(__svr4__)
#define Solaris
typedef unsigned int uint32_t;
#endif

#include <stdlib.h>
#include <stdio.h>
#include <signal.h>
#include <string.h>
#if !defined(apollo) && !defined(MSDOS)
#include <sys/ioctl.h>
#endif
#include <fcntl.h>
#include <sys/file.h>
#ifdef _WIN32
#include <conio.h>
#include <windows.h>

#ifndef ENABLE_VIRTUAL_TERMINAL_INPUT
#define ENABLE_VIRTUAL_TERMINAL_INPUT 0x0200
#endif

#define GFORTH_WIN32_ESCAPE_TAIL_WAIT_MS 100

#include <errno.h>

/* Windows never delivers SIGWINCH, so rows/cols would stay at the values read
   at startup.  While Gforth reads the console, a watcher thread re-reads the
   console size.  On a change it updates rows/cols, raises the flag SIGWINCH
   raises on Unix (winch?), and sets an event that ends the wait for a key,
   so that getkey returns EINTR like a SIGWINCH-interrupted read(2).  The
   console read itself must not be interrupted (CancelSynchronousIo): each
   interrupted read swallows a later key.  Set GFORTH_WIN_NO_WINSIZE_WATCH to
   disable it. */
#define GFORTH_WIN32_WINSIZE_POLL_MS 40

extern Cell winch_addr;
extern UCell rows, cols;
void get_winsize(void);

static HANDLE gforth_win32_winch_event = NULL;
static int gforth_win32_watcher_started = 0;

static int gforth_win32_poll_winsize(void)
{
  UCell old_rows = rows;
  UCell old_cols = cols;

  get_winsize();
  if (rows == old_rows && cols == old_cols)
    return 0;
  winch_addr = -1;
  return 1;
}

static DWORD WINAPI gforth_win32_winsize_watcher(LPVOID arg)
{
  (void)arg;
  for (;;) {
    Sleep(GFORTH_WIN32_WINSIZE_POLL_MS);
    if (gforth_win32_poll_winsize())
      SetEvent(gforth_win32_winch_event);
  }
  return 0;
}

static void gforth_win32_start_winsize_watcher(void)
{
  HANDLE thread;

  if (gforth_win32_watcher_started)
    return;
  gforth_win32_watcher_started = 1;
  if (getenv("GFORTH_WIN_NO_WINSIZE_WATCH"))
    return;
  if (!isatty(0) || !isatty(1))
    return;
  gforth_win32_winch_event = CreateEventW(NULL, FALSE, FALSE, NULL);
  if (gforth_win32_winch_event == NULL)
    return;
  thread = CreateThread(NULL, 0, gforth_win32_winsize_watcher, NULL, 0, NULL);
  if (thread != NULL)
    CloseHandle(thread);
}

/* Switch the console to UTF-8 until Gforth exits.  utf-8.fs calls this through
   lib-sym and call-c when it selects UTF-8, so images without UTF-8 support
   keep the code page of the console. */
static UINT gforth_win32_input_cp = 0;
static UINT gforth_win32_output_cp = 0;

static void gforth_win32_restore_code_pages(void)
{
  if (gforth_win32_input_cp != 0)
    SetConsoleCP(gforth_win32_input_cp);
  if (gforth_win32_output_cp != 0)
    SetConsoleOutputCP(gforth_win32_output_cp);
}

__declspec(dllexport)
gforth_stackpointers gforth_win32_utf8_console(gforth_stackpointers x)
{
  static int registered = 0;
  UINT cp;

  if (!registered) {
    registered = 1;
    atexit(gforth_win32_restore_code_pages);
  }
  if (isatty(fileno(stdin)) && (cp = GetConsoleCP()) != CP_UTF8 &&
      SetConsoleCP(CP_UTF8))
    gforth_win32_input_cp = cp;
  if (isatty(fileno(stdout)) && (cp = GetConsoleOutputCP()) != CP_UTF8 &&
      SetConsoleOutputCP(CP_UTF8))
    gforth_win32_output_cp = cp;
  return x;
}

/* The text of the screen while getkey waits, if there are empty lines between it
   and the status bar in the last line.  On a resize the terminal then pushes
   text out at the top, because it takes the screen for full.  So the text is
   written again for the new size.  In WezTerm this is also done for a full
   screen: when it joins wrapped lines above the window, it moves the text, but
   the console does not know, and old copies of the bar stay on the screen. */
static CHAR_INFO *gforth_win32_snapshot = NULL;
static int gforth_win32_snapshot_size = 0;
static int gforth_win32_snapshot_lines = 0; /* 0: no snapshot */
static int gforth_win32_snapshot_columns = 0;
static int gforth_win32_snapshot_rows = 0; /* of the window */
static COORD gforth_win32_snapshot_cursor;

static int gforth_win32_in_wezterm(void)
{
  const char *program = getenv("TERM_PROGRAM");
  return program != NULL && strcmp(program, "WezTerm") == 0;
}

static int gforth_win32_line_length(const CHAR_INFO *line, int columns)
{
  while (columns > 0 && line[columns - 1].Char.UnicodeChar == L' ' &&
	 !(line[columns - 1].Attributes & COMMON_LVB_TRAILING_BYTE))
    columns--;
  return columns;
}

static void gforth_win32_take_snapshot(void)
{
  HANDLE output = GetStdHandle(STD_OUTPUT_HANDLE);
  CONSOLE_SCREEN_BUFFER_INFO info;
  SMALL_RECT region;
  COORD size, origin = {0, 0};
  int lines, columns;

  gforth_win32_snapshot_lines = 0;
  if (!GetConsoleScreenBufferInfo(output, &info))
    return;
  lines = info.srWindow.Bottom - info.srWindow.Top; /* without the last line */
  columns = info.srWindow.Right - info.srWindow.Left + 1;
  if (lines + 1 != rows || columns != cols) /* a resize is going on */
    return;
  if (info.dwCursorPosition.Y - info.srWindow.Top >= lines - !gforth_win32_in_wezterm())
    return;
  if (lines * columns > gforth_win32_snapshot_size) {
    CHAR_INFO *cells = realloc(gforth_win32_snapshot, lines * columns * sizeof(CHAR_INFO));
    if (cells == NULL)
      return;
    gforth_win32_snapshot = cells;
    gforth_win32_snapshot_size = lines * columns;
  }
  size.X = columns;
  size.Y = lines;
  region = info.srWindow;
  region.Bottom--;
  if (!ReadConsoleOutputW(output, gforth_win32_snapshot, size, origin, &region))
    return;
  gforth_win32_snapshot_cursor.X = info.dwCursorPosition.X - info.srWindow.Left;
  gforth_win32_snapshot_cursor.Y = info.dwCursorPosition.Y - info.srWindow.Top;
  while (lines > gforth_win32_snapshot_cursor.Y + 1 &&
	 gforth_win32_line_length(gforth_win32_snapshot + (lines - 1) * columns, columns) == 0)
    lines--;
  if (lines >= rows - 1 && !gforth_win32_in_wezterm())
    return;			/* no empty line */
  gforth_win32_snapshot_rows = rows;
  gforth_win32_snapshot_columns = columns;
  gforth_win32_snapshot_lines = lines;
}

static int gforth_win32_put_attributes(char *to, WORD attributes)
{
  static const char ansi[] = "04261537"; /* the console has blue and red swapped */

  attributes &= 0xff;
  if (attributes == 7)
    return sprintf(to, "\033[0m");
  return sprintf(to, "\033[0;%s%c;%s%cm",
		 attributes & FOREGROUND_INTENSITY ? "9" : "3", ansi[attributes & 7],
		 attributes & BACKGROUND_INTENSITY ? "10" : "4", ansi[(attributes >> 4) & 7]);
}

/* ( -- f ) Write the snapshot for the current size; f is false if there is none.
   status-line.fs calls this through lib-sym and call-c. */
__declspec(dllexport)
gforth_stackpointers gforth_win32_repaint(gforth_stackpointers x)
{
  CONSOLE_SCREEN_BUFFER_INFO info;
  int columns = gforth_win32_snapshot_columns, lines = gforth_win32_snapshot_lines;
  int new_lines, new_columns, line, first = 0, needed = 0, length;
  UINT cp = GetConsoleOutputCP();
  WORD attributes = 7;
  char *text, *to;

  gforth_win32_snapshot_lines = 0;
  *--x.spx = 0;
  if (lines == 0 ||
      !GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info) ||
      (text = malloc((size_t)lines * (columns + 1) * 24 + 64)) == NULL)
    return x;
  new_lines = info.srWindow.Bottom - info.srWindow.Top + 1;
  new_columns = info.srWindow.Right - info.srWindow.Left + 1;
  if (lines >= gforth_win32_snapshot_rows - 1 &&
      new_lines > gforth_win32_snapshot_rows) {
    /* the terminal shows earlier lines again; do not overwrite them */
    free(text);
    return x;
  }

  /* Leave out lines at the top if there is not enough room for all.  A line
     without a space at its end continues in the next line. */
  for (line = lines - 1; line >= 0; line--) {
    int start = line, cells;
    while (start > 0 &&
	   gforth_win32_line_length(gforth_win32_snapshot + (start - 1) * columns, columns) == columns)
      start--;
    cells = (line - start) * columns +
      gforth_win32_line_length(gforth_win32_snapshot + line * columns, columns);
    if (line == gforth_win32_snapshot_cursor.Y && cells % new_columns == 0)
      cells++;			/* room for the cursor */
    needed += cells == 0 ? 1 : (cells + new_columns - 1) / new_columns;
    if (needed > new_lines - 1) {
      first = line + 1;
      break;
    }
    line = start;
  }
  if (first > gforth_win32_snapshot_cursor.Y) {
    free(text);
    return x;
  }

  to = text + sprintf(text, "\033[0m\033[H\033[J");
  for (line = first; line < lines; line++) {
    const CHAR_INFO *cells = gforth_win32_snapshot + line * columns;
    int column;
    length = gforth_win32_line_length(cells, columns);
    for (column = 0; column < length || (line == gforth_win32_snapshot_cursor.Y &&
					 column <= gforth_win32_snapshot_cursor.X); column++) {
      if (line == gforth_win32_snapshot_cursor.Y && column == gforth_win32_snapshot_cursor.X)
	to += sprintf(to, "\0337"); /* save the cursor position */
      if (column >= length) {
	if (column < gforth_win32_snapshot_cursor.X)
	  *to++ = ' ';
	continue;
      }
      if (cells[column].Attributes & COMMON_LVB_TRAILING_BYTE)
	continue;
      if ((cells[column].Attributes & 0xff) != attributes) {
	attributes = cells[column].Attributes & 0xff;
	to += gforth_win32_put_attributes(to, attributes);
      }
      to += WideCharToMultiByte(cp, 0, &cells[column].Char.UnicodeChar, 1, to, 4, NULL, NULL);
    }
    if (line + 1 < lines && length < columns)
      to += sprintf(to, "\r\n");
  }
  to += sprintf(to, "\0338\033[0m");
  fwrite(text, 1, to - text, stdout);
  fflush(stdout);
  free(text);
  *x.spx = -1;
  return x;
}

/* Move the terminal's cursor to where the console has it; see sync-cursor in
   status-line.fs, which calls this through lib-sym and call-c. */
__declspec(dllexport)
gforth_stackpointers gforth_win32_sync_cursor(gforth_stackpointers x)
{
  CONSOLE_SCREEN_BUFFER_INFO info;

  if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &info)) {
    fprintf(stdout, "\033[%d;%dH",
	    info.dwCursorPosition.Y - info.srWindow.Top + 1,
	    info.dwCursorPosition.X - info.srWindow.Left + 1);
    fflush(stdout);
  }
  return x;
}

/* Bytes of keys that have been taken from the console, but not from getkey.
   getkey reads key events, not bytes: the console keeps the rest of a
   multi-byte character to itself, where a wait for input does not see it. */
static unsigned char gforth_win32_key_bytes[64];
static int gforth_win32_key_byte_count = 0;
static int gforth_win32_key_byte_next = 0;

static void gforth_win32_queue_key_event(const KEY_EVENT_RECORD *key)
{
  static WCHAR high_surrogate = 0;
  WCHAR chars[2];
  WCHAR c = key->uChar.UnicodeChar;
  char bytes[8];
  int n = 0, length, repeat;

  if (!key->bKeyDown) {
    /* characters entered as Alt+digits arrive when Alt is released */
    if (key->wVirtualKeyCode != VK_MENU || c == 0)
      return;
  } else if (c == 0 &&
	     !((key->dwControlKeyState & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED)) &&
	       (key->wVirtualKeyCode == VK_SPACE || key->wVirtualKeyCode == '2')))
    return;			/* except for Ctrl+Space and Ctrl+@: NUL */

  if (IS_HIGH_SURROGATE(c)) {
    high_surrogate = c;
    return;
  }
  if (IS_LOW_SURROGATE(c) && high_surrogate != 0)
    chars[n++] = high_surrogate;
  high_surrogate = 0;
  chars[n++] = c;
  length = WideCharToMultiByte(GetConsoleCP(), 0, chars, n, bytes, sizeof(bytes),
			       NULL, NULL);
  for (repeat = key->bKeyDown ? key->wRepeatCount : 1;
       repeat > 0 && length > 0 &&
	 gforth_win32_key_byte_count + length <= (int)sizeof(gforth_win32_key_bytes);
       repeat--) {
    memcpy(gforth_win32_key_bytes + gforth_win32_key_byte_count, bytes, length);
    gforth_win32_key_byte_count += length;
  }
}

/* The number of bytes that getkey can return without waiting.  Events that give
   no character, such as the release of a key, do not count. */
static int gforth_win32_key_bytes_available(HANDLE input)
{
  INPUT_RECORD record;
  DWORD n;

  while (gforth_win32_key_byte_count == 0 &&
	 GetNumberOfConsoleInputEvents(input, &n) && n > 0 &&
	 ReadConsoleInputW(input, &record, 1, &n) && n == 1)
    if (record.EventType == KEY_EVENT)
      gforth_win32_queue_key_event(&record.Event.KeyEvent);
  return gforth_win32_key_byte_count - gforth_win32_key_byte_next;
}

/* Get the next byte from the console.  Returns 1 if there is one, 0 if the
   window size has changed, and -1 on an error. */
static int gforth_win32_get_key_byte(HANDLE input, Cell *result)
{
  HANDLE handles[2];
  INPUT_RECORD record;
  DWORD n, count = 1;

  if (gforth_win32_key_byte_count == 0) {
    handles[0] = input;
    if (gforth_win32_winch_event != NULL)
      handles[count++] = gforth_win32_winch_event;
    gforth_win32_take_snapshot();
  }
  while (gforth_win32_key_byte_count == 0) {
    switch (WaitForMultipleObjects(count, handles, FALSE, INFINITE)) {
    case WAIT_OBJECT_0:
      if (!ReadConsoleInputW(input, &record, 1, &n))
	return -1;
      if (n == 1 && record.EventType == KEY_EVENT)
	gforth_win32_queue_key_event(&record.Event.KeyEvent);
      break;
    case WAIT_OBJECT_0 + 1:
      if (winch_addr != 0)	/* the Forth side has not seen it yet */
	return 0;
      break;
    default:
      return -1;
    }
  }
  gforth_win32_snapshot_lines = 0; /* the program can change the screen now */
  *result = gforth_win32_key_bytes[gforth_win32_key_byte_next++];
  if (gforth_win32_key_byte_next == gforth_win32_key_byte_count)
    gforth_win32_key_byte_next = gforth_win32_key_byte_count = 0;
  return 1;
}

#define GFORTH_KEYCODE_START 0x80000000U
#define GFORTH_K_LEFT   (GFORTH_KEYCODE_START + 0)
#define GFORTH_K_RIGHT  (GFORTH_KEYCODE_START + 1)
#define GFORTH_K_UP     (GFORTH_KEYCODE_START + 2)
#define GFORTH_K_DOWN   (GFORTH_KEYCODE_START + 3)
#define GFORTH_K_HOME   (GFORTH_KEYCODE_START + 4)
#define GFORTH_K_END    (GFORTH_KEYCODE_START + 5)

static int gforth_win32_pending_keys[8];
static int gforth_win32_pending_key_count = 0;
static int gforth_win32_pending_newline = -1;
static FILE *gforth_stream_pending_newline_stream = NULL;
static int gforth_stream_pending_newline = -1;

static int gforth_win32_newline_pair_mate(Cell c)
{
  if (c == '\r')
    return '\n';
  if (c == '\n')
    return '\r';
  return -1;
}

static int gforth_win32_should_skip_newline_pair(int *pending_newline, Cell c)
{
  int mate;

  if (*pending_newline >= 0) {
    if (c == *pending_newline) {
      *pending_newline = -1;
      return 1;
    }
    *pending_newline = -1;
  }

  mate = gforth_win32_newline_pair_mate(c);
  if (mate >= 0)
    *pending_newline = mate;
  return 0;
}

static int gforth_win32_should_skip_stream_newline_pair(FILE *stream, Cell c)
{
  int mate;

  if (gforth_stream_pending_newline_stream == stream &&
      gforth_stream_pending_newline >= 0) {
    if (c == gforth_stream_pending_newline) {
      gforth_stream_pending_newline_stream = NULL;
      gforth_stream_pending_newline = -1;
      return 1;
    }
    gforth_stream_pending_newline_stream = NULL;
    gforth_stream_pending_newline = -1;
  }

  mate = gforth_win32_newline_pair_mate(c);
  if (mate >= 0) {
    gforth_stream_pending_newline_stream = stream;
    gforth_stream_pending_newline = mate;
  }
  return 0;
}

static Cell gforth_win32_take_pending_key(void)
{
  int i;
  Cell result = gforth_win32_pending_keys[0];
  for (i = 1; i < gforth_win32_pending_key_count; i++)
    gforth_win32_pending_keys[i - 1] = gforth_win32_pending_keys[i];
  gforth_win32_pending_key_count--;
  return result;
}

static int gforth_win32_has_pending_key(void)
{
  return gforth_win32_pending_key_count > 0;
}

static void gforth_win32_queue_pending_key(int key)
{
  if (gforth_win32_pending_key_count <
      (int)(sizeof(gforth_win32_pending_keys) / sizeof(gforth_win32_pending_keys[0])))
    gforth_win32_pending_keys[gforth_win32_pending_key_count++] = key;
}

static Cell gforth_win32_queue_ansi_sequence(const char *sequence)
{
  const char *p;

  for (p = sequence + 1; *p; p++)
    gforth_win32_queue_pending_key((unsigned char)*p);
  return (unsigned char)sequence[0];
}

static int gforth_win32_vt_input_enabled(HANDLE input)
{
  DWORD mode = 0;

  return input != INVALID_HANDLE_VALUE && input != NULL &&
    GetConsoleMode(input, &mode) &&
    (mode & ENABLE_VIRTUAL_TERMINAL_INPUT) != 0;
}

static int gforth_win32_read_input_byte(HANDLE input)
{
  unsigned char c;
  DWORD read = 0;

  if (!ReadFile(input, &c, 1, &read, NULL) || read != 1)
    return -1;
  return c;
}

static int gforth_win32_read_input_byte_if_ready(HANDLE input)
{
  if (WaitForSingleObject(input, GFORTH_WIN32_ESCAPE_TAIL_WAIT_MS) != WAIT_OBJECT_0)
    return -1;
  return gforth_win32_read_input_byte(input);
}

static Cell gforth_win32_read_vt_input_key(HANDLE input)
{
  int first = gforth_win32_read_input_byte(input);
  int second;
  int third;
  int fourth;

  if (first != 0x1b)
    return first;

  second = gforth_win32_read_input_byte_if_ready(input);
  if (second < 0)
    return first;
  if (second != '[') {
    gforth_win32_queue_pending_key(second);
    return first;
  }

  third = gforth_win32_read_input_byte_if_ready(input);
  if (third < 0) {
    gforth_win32_queue_pending_key(second);
    return first;
  }

  if (third == '5' || third == '6') {
    fourth = gforth_win32_read_input_byte_if_ready(input);
    if (fourth == '~')
      return gforth_win32_queue_ansi_sequence(third == '5' ? "\x1b[A" : "\x1b[B");

    gforth_win32_queue_pending_key(second);
    gforth_win32_queue_pending_key(third);
    if (fourth >= 0)
      gforth_win32_queue_pending_key(fourth);
    return first;
  }

  gforth_win32_queue_pending_key(second);
  gforth_win32_queue_pending_key(third);
  return first;
}

static int gforth_win32_read_console_char_event_if_ready(HANDLE input)
{
  INPUT_RECORD record;
  DWORD read = 0;

  if (WaitForSingleObject(input, GFORTH_WIN32_ESCAPE_TAIL_WAIT_MS) != WAIT_OBJECT_0)
    return -1;

  if (!ReadConsoleInputW(input, &record, 1, &read) || read != 1)
    return -1;

  if (record.EventType == KEY_EVENT &&
      record.Event.KeyEvent.bKeyDown &&
      record.Event.KeyEvent.uChar.UnicodeChar != 0)
    return (unsigned char)record.Event.KeyEvent.uChar.UnicodeChar;

  return -1;
}

static Cell gforth_win32_normalize_console_escape_sequence(HANDLE input)
{
  int second = gforth_win32_read_console_char_event_if_ready(input);
  int third;
  int fourth;

  if (second < 0)
    return 0x1b;
  if (second != '[') {
    gforth_win32_queue_pending_key(second);
    return 0x1b;
  }

  third = gforth_win32_read_console_char_event_if_ready(input);
  if (third < 0) {
    gforth_win32_queue_pending_key(second);
    return 0x1b;
  }

  if (third == '5' || third == '6') {
    fourth = gforth_win32_read_console_char_event_if_ready(input);
    if (fourth == '~')
      return gforth_win32_queue_ansi_sequence(third == '5' ? "\x1b[A" : "\x1b[B");

    gforth_win32_queue_pending_key(second);
    gforth_win32_queue_pending_key(third);
    if (fourth >= 0)
      gforth_win32_queue_pending_key(fourth);
    return 0x1b;
  }

  gforth_win32_queue_pending_key(second);
  gforth_win32_queue_pending_key(third);
  return 0x1b;
}

static int gforth_win32_console_event_key(const KEY_EVENT_RECORD *key_event)
{
  if (!key_event->bKeyDown)
    return -1;

  switch (key_event->wVirtualKeyCode) {
  case VK_LEFT:
    return GFORTH_K_LEFT;
  case VK_RIGHT:
    return GFORTH_K_RIGHT;
  case VK_UP:
    return GFORTH_K_UP;
  case VK_DOWN:
    return GFORTH_K_DOWN;
  case VK_HOME:
    return GFORTH_K_HOME;
  case VK_END:
    return GFORTH_K_END;
  case VK_PRIOR:
    return GFORTH_K_UP;
  case VK_NEXT:
    return GFORTH_K_DOWN;
  }

  if (key_event->uChar.UnicodeChar != 0)
    return (unsigned char)key_event->uChar.UnicodeChar;

  return -1;
}

static int gforth_win32_console_event_key_available(const KEY_EVENT_RECORD *key_event)
{
  if (!key_event->bKeyDown)
    return 0;

  switch (key_event->wVirtualKeyCode) {
  case VK_LEFT:
  case VK_RIGHT:
  case VK_UP:
  case VK_DOWN:
  case VK_HOME:
  case VK_END:
  case VK_PRIOR:
  case VK_NEXT:
    return 1;
  }

  return key_event->uChar.UnicodeChar != 0;
}

static int gforth_win32_console_key_available(void)
{
  HANDLE input;
  INPUT_RECORD records[32];
  DWORD read = 0;
  DWORD i;

  if (gforth_win32_has_pending_key())
    return 1;

  input = GetStdHandle(STD_INPUT_HANDLE);
  if (input == INVALID_HANDLE_VALUE || input == NULL)
    return _kbhit();

  if (!PeekConsoleInputW(input, records,
                         sizeof(records) / sizeof(records[0]), &read))
    return _kbhit();

  for (i = 0; i < read; i++) {
    if (records[i].EventType == KEY_EVENT &&
        gforth_win32_console_event_key_available(&records[i].Event.KeyEvent))
      return 1;
  }

  return 0;
}

static Cell gforth_win32_read_console_key(void)
{
  HANDLE input;
  INPUT_RECORD record;
  DWORD read = 0;
  int mapped;
  Cell result;

  input = GetStdHandle(STD_INPUT_HANDLE);
  if (input != INVALID_HANDLE_VALUE && input != NULL) {
    for (;;) {
      if (ReadConsoleInputW(input, &record, 1, &read) && read == 1 &&
          record.EventType == KEY_EVENT) {
        mapped = gforth_win32_console_event_key(&record.Event.KeyEvent);
        if (mapped == 0x1b && !gforth_win32_has_pending_key())
          return gforth_win32_normalize_console_escape_sequence(input);
        if (mapped >= 0)
          return mapped;
      }
    }
  }

  result = _getch();
  if (result == 0 || result == 0xE0) {
    result = _getch();
    switch (result) {
    case 75: /* Left */
      return GFORTH_K_LEFT;
    case 77: /* Right */
      return GFORTH_K_RIGHT;
    case 72: /* Up */
      return GFORTH_K_UP;
    case 80: /* Down */
      return GFORTH_K_DOWN;
    case 71: /* Home */
      return GFORTH_K_HOME;
    case 79: /* End */
      return GFORTH_K_END;
    case 73: /* PageUp */
      return GFORTH_K_UP;
    case 81: /* PageDown */
      return GFORTH_K_DOWN;
    }
  }
  return result;
}

static Cell gforth_win32_read_console_logical_key(void)
{
  Cell result;

  for (;;) {
    if (gforth_win32_has_pending_key())
      result = gforth_win32_take_pending_key();
    else
      result = gforth_win32_read_console_key();

    if (gforth_win32_should_skip_newline_pair(&gforth_win32_pending_newline,
                                             result))
      continue;

    return result;
  }
}
#endif
#if (defined(__sun) || defined(__FreeBSD__)) && !defined(FIONREAD)
#include <sys/filio.h>
#endif
#include <setjmp.h>
#include "io.h"

#ifndef MSDOS
#if !defined(_WIN32)
#include <poll.h>
#endif
#if defined (__GNUC__) && !defined(alloca)
#  define alloca __builtin_alloca
#else
#  if defined (sparc) || defined (HAVE_ALLOCA_H)
#    include <alloca.h>
#  endif
#endif

#define NEW_TTY_DRIVER
#define HAVE_BSD_SIGNALS
/*
#ifndef apollo
#define USE_XON_XOFF
#endif
*/

#define HANDLE_SIGNALS

/* Some USG machines have BSD signal handling (sigblock, sigsetmask, etc.) */
#if defined (USG) && !defined (hpux)
#undef HAVE_BSD_SIGNALS
#endif

/* System V machines use termio. */
#if !defined (_POSIX_VERSION)
#  if defined (USG) || defined (hpux) || defined (Xenix) || defined (sgi) || defined (DGUX) || defined (ultrix) || defined (Solaris) || defined(_WIN32)
#    undef NEW_TTY_DRIVER
#    define TERMIO_TTY_DRIVER
#    include <termio.h>
#    if !defined (TCOON)
#      define TCOON 1
#    endif
#  endif /* USG || hpux || Xenix || sgi || DUGX || ultrix*/
#endif /* !_POSIX_VERSION */

/* Posix systems use termios and the Posix signal functions. */
#if defined (_POSIX_VERSION) || defined (NeXT)
#  if !defined (TERMIOS_MISSING)
#    undef NEW_TTY_DRIVER
#    define TERMIOS_TTY_DRIVER
#    include <termios.h>
#  endif /* !TERMIOS_MISSING */
#endif /* _POSIX_VERSION || NeXT */

#if defined (_POSIX_VERSION)
#  define HAVE_POSIX_SIGNALS
#  if !defined (O_NDELAY)
#    define O_NDELAY O_NONBLOCK	/* Posix-style non-blocking i/o */
#  endif /* O_NDELAY */
#endif /* _POSIX_VERSION */

/* Other (BSD) machines use sgtty. */
#if defined (NEW_TTY_DRIVER)
#include <sgtty.h>
#endif

/* Define _POSIX_VDISABLE if we are not using the `new' tty driver and
   it is not already defined.  It is used both to determine if a
   special character is disabled and to disable certain special
   characters.  Posix systems should set to 0, USG systems to -1. */
#if !defined (NEW_TTY_DRIVER) && !defined (_POSIX_VDISABLE)
#  if defined (_POSIX_VERSION) || defined (NeXT)
#    define _POSIX_VDISABLE 0
#  else /* !_POSIX_VERSION */
#    define _POSIX_VDISABLE -1
#  endif /* !_POSIX_VERSION */
#endif /* !NEW_TTY_DRIVER && !_POSIX_VDISABLE */

#include <errno.h>
/* extern int errno; */

#if defined (SHELL)
#  include <posixstat.h>
#else
#  include <sys/stat.h>
#endif /* !SHELL */
/* #define HACK_TERMCAP_MOTION */

#if defined (USG) && defined (hpux)
#  if !defined (USGr3)
#    define USGr3
#  endif /* USGr3 */
#endif /* USG && hpux */

#if (defined (_POSIX_VERSION) || defined (USGr3)) && !defined(apollo)
#  include <dirent.h>
#  define direct dirent
#  if defined (_POSIX_VERSION)
#    define D_NAMLEN(d) (strlen ((d)->d_name))
#  else /* !_POSIX_VERSION */
#    define D_NAMLEN(d) ((d)->d_reclen)
#  endif /* !_POSIX_VERSION */
#else /* !_POSIX_VERSION && !USGr3 */
#  define D_NAMLEN(d) ((d)->d_namlen)
#  if !defined (USG)
#    include <sys/dir.h>
#  else /* USG */
#    if defined (Xenix)
#      include <sys/ndir.h>
#    else /* !Xenix */
#      include <ndir.h>
#    endif /* !Xenix */
#  endif /* USG */
#endif /* !POSIX_VERSION && !USGr3 */

#if defined (USG) && defined (TIOCGWINSZ)
#  include <sys/stream.h>
#  if defined (USGr4) || defined (USGr3)
#    if defined (Symmetry) || defined (_SEQUENT_)
#      include <sys/pte.h>
#    else
#      include <sys/ptem.h>
#    endif /* !Symmetry || _SEQUENT_ */
#  endif /* USGr4 */
#endif /* USG && TIOCGWINSZ */

#if defined (TERMIOS_TTY_DRIVER)
static struct termios otio;
#else
static struct termio otio;
#endif /* !TERMIOS_TTY_DRIVER */

/* Non-zero means echo characters as they are read. */
int readline_echoing_p = 1;

/* The character that can generate an EOF.  Really read from
   the terminal driver... just defaulted here. */

#ifndef CTRL
#define CTRL(key)	((key)-'@')
#endif

static int eof_char = CTRL ('D');

/* **************************************************************** */
/*								    */
/*		      Saving and Restoring the TTY	    	    */
/*								    */
/* **************************************************************** */

/* Non-zero means that the terminal is in a prepped state. */
int terminal_prepped = 0;

#if defined (NEW_TTY_DRIVER)

/* Standard flags, including ECHO. */
static int original_tty_flags = 0;

/* Local mode flags, like LPASS8. */
static int local_mode_flags = 0;

/* Terminal characters.  This has C-s and C-q in it. */
static struct tchars original_tchars;

/* Local special characters.  This has the interrupt characters in it. */
#if defined (TIOCGLTC)
static struct ltchars original_ltchars;
#endif

/* Bind KEY to FUNCTION.  Returns non-zero if KEY is out of range. */

#if defined (TIOCGETC)
#if defined (USE_XON_XOFF)

int
bind_key (key, function)
     int key;
     Function *function;
{
  if (key < 0)
    return (key);

  if (key > 127 && key < 256)
    {
      if (keymap[ESC].type == ISKMAP)
	{
	  Keymap escmap = (Keymap)keymap[ESC].function;

	  key -= 128;
	  escmap[key].type = ISFUNC;
	  escmap[key].function = function;
	  return (0);
	}
      return (key);
    }

  keymap[key].type = ISFUNC;
  keymap[key].function = function;
 return (0);
}
#endif
#endif

/* We use this to get and set the tty_flags. */
static struct sgttyb the_ttybuff;

#if defined (USE_XON_XOFF)
/* If the terminal was in xoff state when we got to it, then xon_char
   contains the character that is supposed to start it again. */
static int xon_char, xoff_state;
#endif /* USE_XON_XOFF */

/* **************************************************************** */
/*								    */
/*			Bogus Flow Control      		    */
/*								    */
/* **************************************************************** */

restart_output (count, key)
     int count, key;
{
  int fildes = fileno (stdin);
#if defined (TIOCSTART)
#if defined (apollo)
  ioctl (&fildes, TIOCSTART, 0);
#else
  ioctl (fildes, TIOCSTART, 0);
#endif /* apollo */

#else
#  if defined (TERMIOS_TTY_DRIVER)
        tcflow (fildes, TCOON);
#  else
#    if defined (TCXONC)
        ioctl (fildes, TCXONC, TCOON);
#    endif /* TCXONC */
#  endif /* !TERMIOS_TTY_DRIVER */
#endif /* TIOCSTART */
}

/* Put the terminal in CBREAK mode so that we can detect key presses. */
void prep_terminal ()
{
  int tty = fileno (stdin);
#if defined (HAVE_BSD_SIGNALS)
  int oldmask;
#endif /* HAVE_BSD_SIGNALS */

  if (terminal_prepped)
    return;

#ifdef _WIN32
  setvbuf(stdout, NULL, _IONBF, 0);
#endif

  if (!isatty(tty)) {      /* added by MdG */
    terminal_prepped = 1;      /* added by MdG */
    return;      /* added by MdG */
  }      /* added by MdG */
   
  oldmask = sigblock (sigmask (SIGINT));

  /* We always get the latest tty values.  Maybe stty changed them. */
  ioctl (tty, TIOCGETP, &the_ttybuff);
  original_tty_flags = the_ttybuff.sg_flags;

  readline_echoing_p = (original_tty_flags & ECHO);

#if defined (TIOCLGET)
  ioctl (tty, TIOCLGET, &local_mode_flags);
#endif

#if !defined (ANYP)
#  define ANYP (EVENP | ODDP)
#endif

  /* If this terminal doesn't care how the 8th bit is used,
     then we can use it for the meta-key.  We check by seeing
     if BOTH odd and even parity are allowed. */
  if (the_ttybuff.sg_flags & ANYP)
    {
#if defined (PASS8)
      the_ttybuff.sg_flags |= PASS8;
#endif

      /* Hack on local mode flags if we can. */
#if defined (TIOCLGET) && defined (LPASS8)
      {
	int flags;
	flags = local_mode_flags | LPASS8;
	ioctl (tty, TIOCLSET, &flags);
      }
#endif /* TIOCLGET && LPASS8 */
    }

#if defined (TIOCGETC)
  {
    struct tchars temp;

    ioctl (tty, TIOCGETC, &original_tchars);
    temp = original_tchars;

#if defined (USE_XON_XOFF)
    /* Get rid of C-s and C-q.
       We remember the value of startc (C-q) so that if the terminal is in
       xoff state, the user can xon it by pressing that character. */
    xon_char = temp.t_startc;
    temp.t_stopc = -1;
    temp.t_startc = -1;

    /* If there is an XON character, bind it to restart the output. */
    if (xon_char != -1)
      bind_key (xon_char, restart_output);
#endif /* USE_XON_XOFF */

    /* If there is an EOF char, bind eof_char to it. */
    if (temp.t_eofc != -1)
      eof_char = temp.t_eofc;

#if defined (NO_KILL_INTR)
    /* Get rid of C-\ and C-c. */
    temp.t_intrc = temp.t_quitc = -1;
#endif /* NO_KILL_INTR */

    ioctl (tty, TIOCSETC, &temp);
  }
#endif /* TIOCGETC */

#if defined (TIOCGLTC)
  {
    struct ltchars temp;

    ioctl (tty, TIOCGLTC, &original_ltchars);
    temp = original_ltchars;

    /* Make the interrupt keys go away.  Just enough to make people
       happy. */
    temp.t_dsuspc = -1;	/* C-y */
    temp.t_lnextc = -1;	/* C-v */

    ioctl (tty, TIOCSLTC, &temp);
  }
#endif /* TIOCGLTC */

  the_ttybuff.sg_flags &= ~(ECHO | CRMOD);
  the_ttybuff.sg_flags |= CBREAK;
  ioctl (tty, TIOCSETN, &the_ttybuff);

  terminal_prepped = 1;

#if defined (HAVE_BSD_SIGNALS)
  sigsetmask (oldmask);
#endif
}

/* Restore the terminal to its original state. */
void deprep_terminal ()
{
  int tty = fileno (stdin);
#if defined (HAVE_BSD_SIGNALS)
  int oldmask;
#endif

  if (!terminal_prepped || tty<0)
    return;

/* Added by MdG */
  if (!isatty(tty)) {
    terminal_prepped = 0;
    return;
  }

#ifdef _WIN32
  terminal_prepped = 0;
  return;
#endif
   
  oldmask = sigblock (sigmask (SIGINT));

  the_ttybuff.sg_flags = original_tty_flags;
  ioctl (tty, TIOCSETN, &the_ttybuff);
  readline_echoing_p = 1;

#if defined (TIOCLGET)
  ioctl (tty, TIOCLSET, &local_mode_flags);
#endif

#if defined (TIOCSLTC)
  ioctl (tty, TIOCSLTC, &original_ltchars);
#endif

#if defined (TIOCSETC)
  ioctl (tty, TIOCSETC, &original_tchars);
#endif
  terminal_prepped = 0;

#if defined (HAVE_BSD_SIGNALS)
  sigsetmask (oldmask);
#endif
}

#else  /* !defined (NEW_TTY_DRIVER) */

#if !defined (VMIN)
#define VMIN VEOF
#endif

#if !defined (VTIME)
#define VTIME VEOL
#endif

void prep_terminal ()
{
  int tty = fileno (stdin);
#if defined (TERMIOS_TTY_DRIVER)
  struct termios tio;
#else
  struct termio tio;
#endif /* !TERMIOS_TTY_DRIVER */

#if defined (HAVE_POSIX_SIGNALS)
  sigset_t set, oset;
#else
#  if defined (HAVE_BSD_SIGNALS)
  int oldmask;
#  endif /* HAVE_BSD_SIGNALS */
#endif /* !HAVE_POSIX_SIGNALS */

  if (terminal_prepped)
    return;

  setvbuf(stdin, NULL, _IONBF, 0); /* terminals without buffering */
#ifdef _WIN32
  setvbuf(stdout, NULL, _IONBF, 0);
#endif
  
  if (!isatty(tty))  {     /* added by MdG */
    terminal_prepped = 1;      /* added by MdG */
    return;      /* added by MdG */
  }      /* added by MdG */

#ifdef _WIN32
  tcgetattr (tty, &tio);
  otio = tio;
  readline_echoing_p = (tio.c_lflag & ECHO);
  tio.c_lflag &= ~(ICANON | ECHO);
  tio.c_cc[VMIN] = 1;
  tio.c_cc[VTIME] = 0;
  tcsetattr (tty, TCSADRAIN, &tio);
  terminal_prepped = 1;
  return;
#endif
   
  /* Try to keep this function from being INTerrupted.  We can do it
     on POSIX and systems with BSD-like signal handling. */
#if defined (HAVE_POSIX_SIGNALS)
  sigemptyset (&set);
  sigemptyset (&oset);
  sigaddset (&set, SIGINT);
  sigprocmask (SIG_BLOCK, &set, &oset);
#else /* !HAVE_POSIX_SIGNALS */
#  if defined (HAVE_BSD_SIGNALS)
  oldmask = sigblock (sigmask (SIGINT));
#  endif /* HAVE_BSD_SIGNALS */
#endif /* !HAVE_POSIX_SIGNALS */

#if defined (TERMIOS_TTY_DRIVER)
  tcgetattr (tty, &tio);
#else
  ioctl (tty, TCGETA, &tio);
#endif /* !TERMIOS_TTY_DRIVER */

  otio = tio;

  readline_echoing_p = (tio.c_lflag & ECHO);

  tio.c_lflag &= ~(ICANON | ECHO);

  if (otio.c_cc[VEOF] != _POSIX_VDISABLE)
    eof_char = otio.c_cc[VEOF];

#if defined (USE_XON_XOFF)
#if defined (IXANY)
  tio.c_iflag &= ~(IXON | IXOFF | IXANY);
#else
  /* `strict' Posix systems do not define IXANY. */
  tio.c_iflag &= ~(IXON | IXOFF);
#endif /* IXANY */
#endif /* USE_XON_XOFF */

  /* Only turn this off if we are using all 8 bits. */
  if ((tio.c_cflag & CSIZE) == CS8)
    tio.c_iflag &= ~(ISTRIP | INPCK);

  /* Make sure we differentiate between CR and NL on input. */
  tio.c_iflag &= ~(ICRNL | INLCR);

#if !defined (HANDLE_SIGNALS)
  tio.c_lflag &= ~ISIG;
#else
  tio.c_lflag |= ISIG;
#endif

  tio.c_cc[VMIN] = 1;
  tio.c_cc[VTIME] = 0;

  /* Turn off characters that we need on Posix systems with job control,
     just to be sure.  This includes ^Y and ^V.  This should not really
     be necessary.  */
#if defined (TERMIOS_TTY_DRIVER) && defined (_POSIX_JOB_CONTROL)

#if defined (VLNEXT)
  tio.c_cc[VLNEXT] = _POSIX_VDISABLE;
#endif

#if defined (VDSUSP)
  tio.c_cc[VDSUSP] = _POSIX_VDISABLE;
#endif

#endif /* POSIX && JOB_CONTROL */

#if defined (TERMIOS_TTY_DRIVER)
  tcsetattr (tty, TCSADRAIN, &tio);
  tcflow (tty, TCOON);		/* Simulate a ^Q. */
#else
  ioctl (tty, TCSETAW, &tio);
  ioctl (tty, TCXONC, 1);	/* Simulate a ^Q. */
#endif /* !TERMIOS_TTY_DRIVER */

  terminal_prepped = 1;

#if defined (HAVE_POSIX_SIGNALS)
  sigprocmask (SIG_SETMASK, &oset, (sigset_t *)NULL);
#else
#  if defined (HAVE_BSD_SIGNALS)
  sigsetmask (oldmask);
#  endif /* HAVE_BSD_SIGNALS */
#endif /* !HAVE_POSIX_SIGNALS */
}

void deprep_terminal ()
{
  int tty = fileno (stdin);

  /* Try to keep this function from being INTerrupted.  We can do it
     on POSIX and systems with BSD-like signal handling. */
#if defined (HAVE_POSIX_SIGNALS)
  sigset_t set, oset;
#else /* !HAVE_POSIX_SIGNALS */
#  if defined (HAVE_BSD_SIGNALS)
  int oldmask;
#  endif /* HAVE_BSD_SIGNALS */
#endif /* !HAVE_POSIX_SIGNALS */

  if (!terminal_prepped)
    return;

/* Added by MdG */
  if (!isatty(tty)) {
    terminal_prepped = 0;
    return;
  }

#ifdef _WIN32
  tcsetattr (tty, TCSADRAIN, &otio);
  terminal_prepped = 0;
  return;
#endif

#if defined (HAVE_POSIX_SIGNALS)
  sigemptyset (&set);
  sigemptyset (&oset);
  sigaddset (&set, SIGINT);
  sigprocmask (SIG_BLOCK, &set, &oset);
#else /* !HAVE_POSIX_SIGNALS */
#  if defined (HAVE_BSD_SIGNALS)
  oldmask = sigblock (sigmask (SIGINT));
#  endif /* HAVE_BSD_SIGNALS */
#endif /* !HAVE_POSIX_SIGNALS */

#if defined (TERMIOS_TTY_DRIVER)
  tcsetattr (tty, TCSADRAIN, &otio);
  tcflow (tty, TCOON);		/* Simulate a ^Q. */
#else /* TERMIOS_TTY_DRIVER */
  ioctl (tty, TCSETAW, &otio);
  ioctl (tty, TCXONC, 1);	/* Simulate a ^Q. */
#endif /* !TERMIOS_TTY_DRIVER */

  terminal_prepped = 0;

#if defined (HAVE_POSIX_SIGNALS)
  sigprocmask (SIG_SETMASK, &oset, (sigset_t *)NULL);
#else /* !HAVE_POSIX_SIGNALS */
#  if defined (HAVE_BSD_SIGNALS)
  sigsetmask (oldmask);
#  endif /* HAVE_BSD_SIGNALS */
#endif /* !HAVE_POSIX_SIGNALS */
}
#endif  /* NEW_TTY_DRIVER */

#if !defined(LEGACY_GF)
long key_avail (FILE * stream)
{
  int tty = fileno(stream);
  int chars_avail;
  if(!terminal_prepped && stream == stdin) {
    prep_terminal();
  }
#ifdef _WIN32
  if (stream == stdin && isatty(tty))
    return gforth_win32_key_bytes_available((HANDLE)_get_osfhandle(tty));
#endif
  int result = ioctl(tty, FIONREAD, &chars_avail);
  return (result==-1) ? -errno : chars_avail;
}

Cell getkey(FILE * stream)
{
  Cell result;

  if(!terminal_prepped && stream == stdin) {
    prep_terminal();
  }

#ifdef _WIN32
  if (stream == stdin && isatty(fileno(stream))) {
    gforth_win32_start_winsize_watcher();
    switch (gforth_win32_get_key_byte((HANDLE)_get_osfhandle(fileno(stream)), &result)) {
    case 0:
      return TOIOR(EINTR);
    case 1:
      return result;
    }
  }
#endif
  errno=0;
  result = fgetc(stream);
  return (result<0) ? IOR(1) : result;
}
#else
/* an ungetc() variant where we can know that there is a character waiting:
   gf_ungetc: like ungetc
   gf_regetc: call when reading a char, but does not get the character
   gf_ungottenc: true if there is a char waiting

   Implementation: just an array containing all the FILEs with ungotten chars.
   Sequential search for membership checking (there should not be many elements)
*/

static FILE **ungotten_files = NULL;
static size_t n_ungotten = 0; /* actual number */
static size_t max_ungotten = 0; /* buffer size */

int gf_ungetc(int c, FILE *stream)
/* like ungetc, but works with the others */
{
  if (n_ungotten>=max_ungotten) {
    max_ungotten = max_ungotten*2+1;
    ungotten_files = realloc(ungotten_files, max_ungotten*sizeof(FILE *));
  }
  ungotten_files[n_ungotten++] = stream;
  return ungetc(c, stream);
}

static long search_ungotten(FILE *stream)
{
  long i;
  for (i=0; i<n_ungotten; i++)
    if (ungotten_files[i] == stream)
      return i;
  return -1;
}

void gf_regetc(FILE *stream)
/* remove STREAM from ungotten_files */
{
  long i = search_ungotten(stream);
  if (i>=0)
    ungotten_files[i] = ungotten_files[--n_ungotten];
}

int gf_ungottenc(FILE *stream)
/* true if stream has been ungotten */
{
  return search_ungotten(stream)>=0;
}

long key_avail (FILE *stream)
{
  int tty = fileno (stream);
  int chars_avail;

  if (gf_ungottenc(stream))
    return 1;
  if(!terminal_prepped && stream == stdin)
    prep_terminal();

#ifdef _WIN32
  if (stream == stdin && isatty(tty))
    return gforth_win32_console_key_available();
#endif

#if defined(FIONREAD)
  if(isatty (tty)) {
    MAYBE_UNUSED int result = ioctl (tty, FIONREAD, &chars_avail);
  } else
#else
#warning FIONREAD undefined
#endif
  {
    struct pollfd fds = { tty, POLLIN, 0 };
    chars_avail = poll(&fds, 1, 0);
  }
#ifndef __ANDROID__
  if (chars_avail > 0) {
    /* getc won't block */
    int c = getc(stream);
    if (c==EOF)
      return 1;
    gf_ungetc(c, stream);
  }
#endif
  return (chars_avail == -1) ? 0 : chars_avail;
}

/* Get a key from the buffer of characters to be read.
   Return the key in KEY.
   Result is KEY if there was a key, or 0 if there wasn't. */

/* When compiling and running in the `Posix' environment, Ultrix does
   not restart system calls, so this needs to do it. */

Cell getkey(FILE * stream)
{
  Cell result;
  unsigned char c;

  if (!gf_ungottenc(stream))
    setvbuf(stream, NULL, _IONBF, 0);
  if(!terminal_prepped && stream == stdin)
    prep_terminal();

#ifdef _WIN32
  if (stream == stdin && isatty(fileno(stream)))
    return gforth_win32_read_console_logical_key();
#endif

  for (;;) {
    errno=0;
    result = fread(&c, sizeof(c), 1, stream);
    if (result>0)
      gf_regetc(stream);
    if (result==0)
      return IOR(1);

#ifdef _WIN32
    if (gforth_win32_should_skip_stream_newline_pair(stream, c))
      continue;
#endif

    return c;
  }
}
#endif

#ifdef STANDALONE
void emit_char(char x)
{
  putc(x, stdout);
}

void type_chars(char *addr, unsigned int l)
{
  fwrite(addr, l, 1, stdout);
}
#endif

#ifdef TEST

#include <time.h>

int timewait=100000;

int main()
{
	unsigned char c;

	prep_terminal();

	do
	{
		int i=0;

		while(!key_avail(stdin))
		{
			printf("%04d",i);
			fflush(stdout);
			{
				struct timeval timeout;
				timeout.tv_sec=timewait/1000000;
				timeout.tv_usec=timewait%1000000;
				(void)select(0,0,0,0,&timeout);
			}
			i++;
			printf("\b\b\b\b");
			fflush(stdout);
		}
		c = getkey(stdin);
		printf("%02x,",(int)c);
		fflush(stdout);
	}	while(c != 0x1B);

	deprep_terminal();
	puts("");
}
#endif
#endif /* MSDOS */
