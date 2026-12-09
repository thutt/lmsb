/* Copyright (c) 2026 Logic Magicians Software */
/*
 * lmsb is free software: you can redistribute it and/or modify it under
 * the terms of the GNU General Public License as published by the Free
 * Software Foundation, either version 3 of the License, or (at your option)
 * any later version.
 *
 * lmsb is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE.  See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along
 * with lmsb.  If not, see <https://www.gnu.org/licenses/>.
 */

/*
 * The text buffer of lmsb.
 *
 * A buffer is a sequence of lines.  It holds bytes of any value (NUL and
 * 0x1a included, there is no end of file byte), and no line has a limit on
 * its length other than memory.  Nothing in this module knows of X, of the
 * screen, or of the cursor.
 *
 * Numbering.  Lines, byte offsets and screen columns all count from ZERO in
 * this module.  A caller which shows them to a person adds one.
 *
 * Characters.  For columns and for steps of the cursor, a CHARACTER is a valid
 * UTF-8 sequence of one to four bytes (overlong forms, surrogates and values
 * above U+10FFFF are not valid), or a single byte which is not part of one.
 * A character of East Asian width takes two columns and a combining mark none
 * (charwidth.h); every other takes one, except the tab, which goes to the next
 * tab stop.  A combining mark with no base (at the start of a line or after a
 * tab) takes one column.  A character and the marks after it are a CLUSTER:
 * the cursor steps over it as one.
 *
 * Lines.  The text of a line never holds a CR or an LF.  Each line has an END:
 * none, LF, CR LF or CR.  Only the last line can have no end, and the last
 * line never has an empty text and no end (it would stand for nothing).  So
 * the file "a\nb\n" has two lines, the file "a\nb" has two lines of which the
 * last has no end, and the empty file has no line.  Loading a file splits it
 * at LF, at CR LF, and at a CR which is not followed by LF; saving writes
 * every line with its own end, so load followed by save gives back the file
 * bit for bit.  A line made by an edit gets the end which is in the inserted
 * text, or the default end of the buffer when a function splits a line.  An
 * edit can leave a line with the end CR directly before an empty line with
 * the end LF; saved and loaded again, that pair becomes one line with the end
 * CR LF.
 *
 * Positions.  A position is a line and a byte offset in the text of that line;
 * the offset may be the length of the text (before the end of the line).
 * Beyond the last line there is one more position, line N offset 0 where N is
 * the number of lines, which stands for the empty text that follows the end
 * of the last line.  It is valid only if the last line has an end, or if the
 * buffer is empty.  Text inserted there makes new lines.
 *
 * Cost.  The lines are in an array with a gap at the place of the last edit,
 * so that a series of edits near each other costs time in proportion to what
 * they change, and moving to a distant place costs one move of memory of the
 * line records in between (a move of memory, not a loop of allocations).  The
 * text of each line is a block of its own which grows by doubling.
 *
 *   buffer_line_count, buffer_line_text, line length     constant
 *   inserting or deleting inside one line                the length of the
 *                                                        line after the point
 *   inserting or deleting lines                          the lines changed,
 *                                                        plus one move of the
 *                                                        gap
 *   loading                                              the size of the file
 *   column functions                                     the length of the
 *                                                        line up to the column
 *
 * Changes.  An observer, if one is set, is called for every change of the
 * text, so that undo, marks, the display and the interface for another
 * program can follow.  It must not change the buffer.  Replaying the changes
 * on a copy of the buffer gives the same text.
 */

#ifndef BUFFER_H
#define BUFFER_H

#include <stddef.h>
#include <stdint.h>

enum line_end {
    LINE_END_NONE,
    LINE_END_LF,
    LINE_END_CRLF,
    LINE_END_CR
};

enum change_kind {
    CHANGE_INSERT,
    CHANGE_DELETE,
    CHANGE_RESET
};

/*
 * One change.  A deletion removes the text from the start position to the end
 * position (both in the text as it was before), and "bytes" are the removed
 * bytes, with the ends of the lines as they were.  An insertion puts "bytes"
 * at the start position, and the end position is where the inserted text ends
 * in the text as it is after.  A reset (loading) has no positions and no
 * bytes: everything is new.
 */
struct change {
    enum change_kind kind;
    size_t line;
    size_t offset;
    size_t end_line;
    size_t end_offset;
    const char *bytes;
    size_t length;
    /* For a deletion: the ends of the lines which it removed, in order, one
     * for each line from "line" up to but not including "end_line".  They are
     * exact where the bytes are not: a CR line end directly before an empty
     * line with the end LF has the same bytes as one CR LF line end.  Valid
     * during the call of the observer; NULL and zero for other changes. */
    const enum line_end *ends;
    size_t ends_count;
};

typedef void (*buffer_observer)(void *context, const struct change *change);

/* Gets bytes which are written; returns zero to go on, and nonzero to stop. */
typedef int (*buffer_sink)(void *context, const char *bytes, size_t length);

/* The width of a character, with where it starts, in screen columns. */
struct column_info {
    size_t offset;
    size_t start;
    size_t end;
    size_t beyond;
};

struct buffer;


/* An empty buffer with tab stops every 8 columns and the default end LF.
 * Returns NULL when memory is short. */
struct buffer *
buffer_new(void);


void
buffer_free(struct buffer *buffer);


/* Set (or, with NULL, clear) the observer of the changes. */
void
buffer_set_observer(struct buffer *buffer, buffer_observer observer,
                    void *context);


/* The most observers which buffer_add_observer holds besides the first. */
#define BUFFER_EXTRA_OBSERVERS 8


/* Add an observer which hears every change after the one of
 * buffer_set_observer (which works as before).  The same observer and
 * context given twice count once.  Returns nonzero if there is no room. */
int
buffer_add_observer(struct buffer *buffer, buffer_observer observer,
                    void *context);


/* Take away an observer which buffer_add_observer added. */
void
buffer_remove_observer(struct buffer *buffer, buffer_observer observer,
                       void *context);


/* ---- Reading ---- */

size_t
buffer_line_count(const struct buffer *buffer);


/* The text of a line (no line end), not ended by NUL.  The pointer is good
 * until the next change.  Returns NULL if the line does not exist. */
const char *
buffer_line_text(const struct buffer *buffer, size_t line, size_t *length);


enum line_end
buffer_line_end(const struct buffer *buffer, size_t line);


/* The position of the end of the text. */
void
buffer_end_position(const struct buffer *buffer, size_t *line, size_t *offset);


/* The number of lines on which a cursor can stand: the lines, and the empty
 * line after the last one if the last has an end or there is no line. */
size_t
buffer_cursor_lines(const struct buffer *buffer);


/*
 * Old line numbers: the number which a line had when the text was loaded or
 * last saved (the macro primitive goto_old_line).  The line index of the old
 * number goes to *line (from 0).  Returns BUFFER_OLD_FOUND, or
 * BUFFER_OLD_GONE when that line was taken away (*line is not set), or
 * BUFFER_OLD_BEYOND when the number is larger than the lines there were
 * (*line is the last line on which a cursor can stand), or
 * BUFFER_OLD_UNKNOWN for the number zero and for a buffer which is too big to
 * be followed.  A line which was split keeps its number on the part which
 * starts at its first column, or on the first part when it was split inside;
 * a line which is new has no old number.
 */
#define BUFFER_OLD_FOUND 0
#define BUFFER_OLD_GONE 1
#define BUFFER_OLD_BEYOND 2
#define BUFFER_OLD_UNKNOWN 3

int
buffer_old_line(struct buffer *buffer, size_t number, size_t *line);


/* The number of bytes of the whole text, line ends included. */
size_t
buffer_size(const struct buffer *buffer);


/*
 * Read only.  A buffer with the flag set refuses every change of its text
 * made by the editing functions below (the one place is buffer_replace, to
 * which they all come): they return BUFFER_READ_ONLY, change nothing, count
 * no change and tell no observer, so that no undo step and no modified flag
 * follow.  Only the functions which load a whole text (buffer_load_bytes and
 * buffer_load_fd) ignore the flag, on purpose: the file layer, the network
 * layer (filebuf, the file handlers) and the recovery of a session fill a
 * buffer that way.  buffer_set_read_only returns the old flag.
 * buffer_refusals counts all refusals of all buffers, so that a caller can
 * tell that a primitive was refused: it reads the count before and after.
 */
#define BUFFER_READ_ONLY 2


int
buffer_set_read_only(struct buffer *buffer, int flag);


int
buffer_read_only(const struct buffer *buffer);


unsigned long
buffer_refusals(void);


/* For a function which would change the text in several steps and wants to
 * refuse before the first: returns BUFFER_READ_ONLY, and counts a refusal,
 * if the buffer is read only; returns zero otherwise. */
int
buffer_refuse(const struct buffer *buffer);


/* Counts how many changes have been made, and whether there are changes
 * which have not been saved. */
unsigned long
buffer_change_count(const struct buffer *buffer);


int
buffer_modified(const struct buffer *buffer);


/* ---- Loading and saving ---- */

/* Replace the whole text.  The observer is told of a reset.  The buffer is not
 * modified afterwards.  Returns zero, or nonzero if memory is short (the
 * buffer is then as it was). */
int
buffer_load_bytes(struct buffer *buffer, const char *bytes, size_t length);


/* The same, reading a whole file from a descriptor.  Returns zero on success,
 * and nonzero on a failure of reading or of memory. */
int
buffer_load_fd(struct buffer *buffer, int fd);


/* Give every byte of the text to the sink, line by line, with the ends.  The
 * buffer is not marked as saved; see buffer_mark_saved. */
int
buffer_save(const struct buffer *buffer, buffer_sink sink, void *context);


int
buffer_save_fd(const struct buffer *buffer, int fd);


void
buffer_mark_saved(struct buffer *buffer);


/* Set the modified flag by hand: a nonzero flag makes the buffer modified, a
 * zero flag makes it unmodified (as buffer_mark_saved does).  Returns the old
 * flag, 0 or 1.  The text, the count of changes and the undo history are not
 * touched. */
int
buffer_set_modified(struct buffer *buffer, int flag);


/* The whole text as one block (free with free()), for tests and tools. */
char *
buffer_to_bytes(const struct buffer *buffer, size_t *length);


/* The end given to lines which an edit makes (see buffer_split_line). */
void
buffer_set_default_end(struct buffer *buffer, enum line_end end);


enum line_end
buffer_default_end(const struct buffer *buffer);


/* ---- Editing ---- */

/*
 * Replace the text from one position to another with the given bytes, which
 * may hold line ends (LF, CR LF and CR make new lines).  The other primitives
 * are special cases.  Returns zero on success, 1 if a position is not valid,
 * BUFFER_READ_ONLY (2) if the buffer is read only, and a negative number if
 * memory is short; the buffer is not changed by a failure.
 */
int
buffer_replace(struct buffer *buffer, size_t line, size_t offset,
               size_t end_line, size_t end_offset, const char *bytes,
               size_t length);


int
buffer_insert(struct buffer *buffer, size_t line, size_t offset,
              const char *bytes, size_t length);


/*
 * Insert bytes as buffer_insert does, but the line ends of the inserted text
 * are given: ends[k] is the end of the k-th line which the bytes finish, for
 * k below ends_count.  A CR in the bytes which the ends call CR is one end
 * even if an LF follows it (that LF then starts an empty line with the end
 * LF), which is how a deletion is put back exactly (struct change).  Ends
 * which the list does not cover are read from the bytes.
 */
int
buffer_insert_with_ends(struct buffer *buffer, size_t line, size_t offset,
                        const char *bytes, size_t length,
                        const enum line_end *ends, size_t ends_count);


int
buffer_delete(struct buffer *buffer, size_t line, size_t offset,
              size_t end_line, size_t end_offset);


/* Break a line in two at the offset; the first part gets the default end. */
int
buffer_split_line(struct buffer *buffer, size_t line, size_t offset);


/* Join a line with the line after it (the end of the first goes). */
int
buffer_join_lines(struct buffer *buffer, size_t line);


/* Replace the text of a line (its end stays). */
int
buffer_replace_line(struct buffer *buffer, size_t line, const char *bytes,
                    size_t length);


/* Delete whole lines, with their ends. */
int
buffer_delete_lines(struct buffer *buffer, size_t line, size_t count);


/* Insert the bytes as new lines before the line (which may be the line
 * after the last); every one of them gets an end, the default if the bytes do
 * not end in one. */
int
buffer_insert_lines(struct buffer *buffer, size_t line, const char *bytes,
                    size_t length);


/* ---- Tabs and columns ---- */

/* A tab stop every "interval" columns (at least one). */
void
buffer_set_tab_interval(struct buffer *buffer, size_t interval);


/*
 * Tab stops at the given columns (counted from zero, in rising order); after
 * the last one the stops go on at the distance between the last two (or the
 * interval, if there is only one).  Returns nonzero if the list is not in
 * rising order or memory is short.
 */
int
buffer_set_tab_stops(struct buffer *buffer, const size_t *columns,
                     size_t count);


/* Nonzero: the Tab key and the filling of empty places before inserted text
 * use blanks only; zero (the default) uses tab characters. */
void
buffer_set_tab_blanks(struct buffer *buffer, int blanks);


int
buffer_tab_blanks(const struct buffer *buffer);


/* The first tab stop after the column. */
size_t
buffer_next_tab_stop(const struct buffer *buffer, size_t column);


/* The length in bytes of the character at the offset of the text. */
size_t
buffer_char_length(const char *text, size_t length, size_t offset);


/* The value of the character at the offset (a code point) and its length in
 * bytes.  A byte which is not part of a valid sequence gives its own value
 * and the length one.  Returns zero, with no value, at the end of the text. */
size_t
buffer_decode(const char *text, size_t length, size_t offset,
              uint32_t *code);


/* The columns of the character at the offset: 0, 1 or 2 (a tab counts one
 * here: its width depends on the tab stops).  Zero at the end of the text. */
size_t
buffer_char_columns(const char *text, size_t length, size_t offset);


/* The length in bytes of the cluster at the offset: the character and the
 * combining marks after it. */
size_t
buffer_cluster_length(const char *text, size_t length, size_t offset);


/* The columns of a text which has no tab (a tab counts one). */
size_t
buffer_text_columns(const char *text, size_t length);


/* The number of bytes of the text which fit in the given columns, whole
 * clusters only; the columns which they take are stored in "used" if it is
 * not NULL. */
size_t
buffer_fit_columns(const char *text, size_t length, size_t columns,
                   size_t *used);


/* The column of a byte offset (the start of the character at it, or the end
 * of the text if the offset is its length). */
size_t
buffer_column_of_offset(const struct buffer *buffer, size_t line,
                        size_t offset);


/* The column after the last character of the line. */
size_t
buffer_end_column(const struct buffer *buffer, size_t line);


/*
 * Find the cluster that covers a screen column.  The result holds its byte
 * offset and the columns it starts at and ends before (a tab covers several).
 * For a column beyond the text the offset is the length of the text, start and
 * end are the end column of the text, and "beyond" is the number of columns
 * past it; otherwise "beyond" is zero.  A column inside a tab gives the
 * offset of the tab.
 */
void
buffer_find_column(const struct buffer *buffer, size_t line, size_t column,
                   struct column_info *info);


/*
 * The byte offsets for a range of columns, from the first column up to but
 * not including the second, made wider so that no character is cut: a
 * character which the range touches is taken whole, a tab included.  A
 * range which starts beyond the text is empty at the end of the text.
 */
void
buffer_columns_to_offsets(const struct buffer *buffer, size_t line,
                          size_t first, size_t last, size_t *start_offset,
                          size_t *end_offset);


/*
 * Insert bytes at a line and a screen column.  If the column is beyond the end
 * of the text, the line is first padded up to the column the way BRIEF does:
 * with tabs as far as the tab stops allow, then with spaces.  If the column is
 * inside a tab, the text goes before the tab.  The line may be the one after
 * the last (see Positions).  The end of the inserted text is stored in
 * "end_line" and "end_offset" if they are not NULL.  Returns as
 * buffer_replace.
 */
int
buffer_insert_at_column(struct buffer *buffer, size_t line, size_t column,
                        const char *bytes, size_t length, size_t *end_line,
                        size_t *end_offset);

#endif
