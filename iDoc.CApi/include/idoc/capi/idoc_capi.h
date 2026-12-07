// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include <stddef.h>
#if defined(_WIN32) && !defined(IDOC_CAPI_STATIC)
  #ifdef IDOC_CAPI_EXPORTS
    #define IDOC_CAPI __declspec(dllexport)
  #else
    #define IDOC_CAPI __declspec(dllimport)
  #endif
#else
  #define IDOC_CAPI
#endif

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Contract summary (see docs/CONSUMING_IDOC.md for the full reference):
 *
 * - IDocSession is an opaque handle issued by idoc_session_create. A handle is
 *   valid until idoc_session_destroy is called with it. Stale, repeated or
 *   forged handles are rejected with IDOC_ERR_ARG and never dereferenced.
 * - Every call locks its session internally. A session may be used from any
 *   thread, but calls on the same session are serialized. Destroying a session
 *   while another thread is inside a call is safe; the call completes first.
 * - Strings: prefer the *_n variants, which take an explicit length. They reject
 *   NULL-with-length, embedded NUL, invalid UTF-8, and inputs over the limits below.
 *   The NUL-terminated variants require a valid NUL-terminated string and a
 *   maximum of IDOC_MAX_ID_BYTES for identifiers. The caller owns all input buffers.
 * - Output buffers: pass capacity and a needed-size pointer; if capacity is too
 *   small, IDOC_ERR_BUFFER is returned and *needed holds the required size.
 * - idoc_last_error returns a pointer valid until the next iDoc call on the same thread.
 */
#define IDOC_MAX_TEXT_BYTES ((size_t)64u * 1024u * 1024u)
#define IDOC_MAX_PATH_CHARS 32767u
#define IDOC_MAX_ID_BYTES   256u
#define IDOC_MAX_LABEL_BYTES 4096u   /* hyperlink targets, author and field names */

typedef void* IDocSession;

/* Status codes. Positive/zero success; negative failures. */
typedef enum IDocStatus {
    IDOC_OK = 0,
    IDOC_ERR_ARG = -1,
    IDOC_ERR_STATE = -2,
    IDOC_ERR_IO = -3,
    IDOC_ERR_INTEGRITY = -4,
    IDOC_ERR_BUFFER = -5,
    IDOC_ERR_RANGE = -6,
    IDOC_ERR_INTERNAL = -7
} IDocStatus;

IDOC_CAPI IDocSession idoc_session_create(void);
IDOC_CAPI void idoc_session_destroy(IDocSession session);

/* Lifecycle */
IDOC_CAPI int idoc_session_new_document(IDocSession session);
IDOC_CAPI int idoc_session_open(IDocSession session, const wchar_t* path);
IDOC_CAPI int idoc_session_open_docx(IDocSession session, const wchar_t* path);
IDOC_CAPI int idoc_session_save(IDocSession session, const wchar_t* path);

/* Bulk text (still used for open/save projection). Prefer incremental APIs for edits. */
IDOC_CAPI int idoc_session_set_text(IDocSession session, const char* utf8);

/*
 * Selection is in UTF-8 code-point offsets over the concatenated document text
 * (paragraphs joined by '\n'). Implemented via document index, not O(n) cursor walks.
 */
IDOC_CAPI int idoc_session_set_selection(IDocSession session, unsigned long start, unsigned long end);

/* Apply run format to the current selection. -1 for bold/italic/underline means leave unchanged. */
IDOC_CAPI int idoc_session_apply_format(IDocSession session, int bold, int italic, int underline,
                                      float size_pt, const char* font_utf8);

/*
 * Apply format to an explicit code-point range without requiring a prior set_selection.
 * Returns IDOC_OK or a negative IDocStatus.
 */
IDOC_CAPI int idoc_session_apply_format_range(IDocSession session, unsigned long start, unsigned long end,
                                             int bold, int italic, int underline, float size_pt,
                                             const char* font_utf8);

/* Incremental editing */
IDOC_CAPI int idoc_session_insert_text(IDocSession session, const char* utf8);
IDOC_CAPI int idoc_session_delete_selection(IDocSession session);
IDOC_CAPI int idoc_session_delete_range(IDocSession session, unsigned long start, unsigned long end);

/* Canonical editor commands. Selection/caret state lives in the native editor. */
IDOC_CAPI int idoc_session_move_left(IDocSession session, int extend_selection);
IDOC_CAPI int idoc_session_move_right(IDocSession session, int extend_selection);
IDOC_CAPI int idoc_session_move_word_left(IDocSession session, int extend_selection);
IDOC_CAPI int idoc_session_move_word_right(IDocSession session, int extend_selection);
IDOC_CAPI int idoc_session_move_home(IDocSession session, int extend_selection);
IDOC_CAPI int idoc_session_move_end(IDocSession session, int extend_selection);
IDOC_CAPI int idoc_session_move_document_start(IDocSession session, int extend_selection);
IDOC_CAPI int idoc_session_move_document_end(IDocSession session, int extend_selection);
IDOC_CAPI int idoc_session_select_all(IDocSession session);
IDOC_CAPI int idoc_session_insert_newline(IDocSession session);
IDOC_CAPI int idoc_session_backspace(IDocSession session);
IDOC_CAPI int idoc_session_delete_forward(IDocSession session);
IDOC_CAPI int idoc_session_begin_edit_group(IDocSession session, const char* change_id_utf8);
IDOC_CAPI int idoc_session_end_edit_group(IDocSession session);
IDOC_CAPI int idoc_session_cancel_edit_group(IDocSession session);
IDOC_CAPI int idoc_session_get_selection(IDocSession session, unsigned long* start, unsigned long* end);
IDOC_CAPI int idoc_session_set_track_changes(IDocSession session, int enabled, const char* author_utf8);
IDOC_CAPI int idoc_session_get_track_changes(IDocSession session, int* enabled);
IDOC_CAPI int idoc_session_accept_revision(IDocSession session, const char* revision_id);
IDOC_CAPI int idoc_session_reject_revision(IDocSession session, const char* revision_id);

/*
 * Getters: if capacity is insufficient, *needed is set to required bytes (including NUL)
 * and IDOC_ERR_BUFFER is returned. On success *needed is the written size including NUL.
 */
/* Word count of the body text (whitespace-separated, as .NET char.IsWhiteSpace), without copying the text. */
IDOC_CAPI int idoc_session_get_word_count(IDocSession session, unsigned long long* words);
/* Up to max_codepoints of body text ending at end_codepoint (selection offsets). Two-call protocol like get_text. */
IDOC_CAPI int idoc_session_get_text_before(IDocSession session, unsigned long end_codepoint, unsigned long max_codepoints,
                                           char* buffer, unsigned long capacity, unsigned long* needed);
IDOC_CAPI int idoc_session_get_text(IDocSession session, char* buffer, unsigned long capacity,
                                   unsigned long* needed);
IDOC_CAPI int idoc_session_get_formatting_json(IDocSession session, char* buffer, unsigned long capacity,
                                              unsigned long* needed);
IDOC_CAPI int idoc_session_get_display_list(IDocSession session, unsigned char* buffer, unsigned long capacity,
                                           unsigned long* needed);

IDOC_CAPI int idoc_session_undo(IDocSession session);
IDOC_CAPI int idoc_session_redo(IDocSession session);

/* Wave 6 professional document editing. Returned IDs are UTF-8 strings.
   If capacity is insufficient, *needed receives bytes including NUL. */
IDOC_CAPI int idoc_session_insert_table(IDocSession session, unsigned long rows, unsigned long columns,
                                       unsigned long preferred_width_twips, char* id_buffer,
                                       unsigned long id_capacity, unsigned long* id_needed);
IDOC_CAPI int idoc_session_add_table_row(IDocSession session, const char* table_id, int header_row);
IDOC_CAPI int idoc_session_add_table_column(IDocSession session, const char* table_id, unsigned long width_twips);
IDOC_CAPI int idoc_session_delete_table_row(IDocSession session, const char* table_id, unsigned long row_index);
IDOC_CAPI int idoc_session_delete_table_column(IDocSession session, const char* table_id, unsigned long column_index);
IDOC_CAPI int idoc_session_merge_table_cells(IDocSession session, const char* table_id, unsigned long row_index,
                                            unsigned long first_column, unsigned long second_column);
IDOC_CAPI int idoc_session_set_table_repeat_header(IDocSession session, const char* table_id, int repeat);
IDOC_CAPI int idoc_session_set_table_autofit(IDocSession session, const char* table_id, int autofit);
IDOC_CAPI int idoc_session_insert_inline_image(IDocSession session, const char* resource_id,
                                              unsigned long width_twips, unsigned long height_twips);
IDOC_CAPI int idoc_session_create_floating_image(IDocSession session, const char* resource_id,
                                                unsigned long width_twips, unsigned long height_twips,
                                                int wrap_mode, char* id_buffer, unsigned long id_capacity,
                                                unsigned long* id_needed);
IDOC_CAPI int idoc_session_create_shape(IDocSession session, int shape_type, unsigned long width_twips,
                                       unsigned long height_twips, char* id_buffer, unsigned long id_capacity,
                                       unsigned long* id_needed);
IDOC_CAPI int idoc_session_move_object(IDocSession session, const char* object_id, int x_twips, int y_twips);
IDOC_CAPI int idoc_session_resize_object(IDocSession session, const char* object_id,
                                        unsigned long width_twips, unsigned long height_twips);
IDOC_CAPI int idoc_session_set_object_wrap(IDocSession session, const char* object_id, int wrap_mode);
IDOC_CAPI int idoc_session_delete_object(IDocSession session, const char* object_id);

/* Annotation commands. Anchors are taken from the current native selection. */
IDOC_CAPI int idoc_session_create_bookmark(IDocSession session, const char* name, char* id_buffer,
                                          unsigned long id_capacity, unsigned long* id_needed);
IDOC_CAPI int idoc_session_create_hyperlink(IDocSession session, const char* target, const char* tooltip,
                                            char* id_buffer, unsigned long id_capacity, unsigned long* id_needed);
IDOC_CAPI int idoc_session_create_comment(IDocSession session, const char* author, const char* text,
                                         char* id_buffer, unsigned long id_capacity, unsigned long* id_needed);
IDOC_CAPI int idoc_session_set_comment_resolved(IDocSession session, const char* comment_id, int resolved);
IDOC_CAPI int idoc_session_delete_comment(IDocSession session, const char* comment_id);
IDOC_CAPI int idoc_session_insert_note(IDocSession session, int endnote, const char* text, char* id_buffer, unsigned long id_capacity, unsigned long* id_needed);

/* Field commands. A field is inserted at the current caret/selection. */
IDOC_CAPI int idoc_session_insert_page_number_field(IDocSession session, int include_total_pages,
                                                   char* id_buffer, unsigned long id_capacity,
                                                   unsigned long* id_needed);
IDOC_CAPI int idoc_session_insert_custom_field(IDocSession session, const char* name, const char* value,
                                              char* id_buffer, unsigned long id_capacity,
                                              unsigned long* id_needed);
IDOC_CAPI int idoc_session_insert_toc_field(IDocSession session, unsigned long min_level, unsigned long max_level,
                                             char* id_buffer, unsigned long id_capacity, unsigned long* id_needed);
IDOC_CAPI int idoc_session_apply_paragraph_alignment(IDocSession session, int alignment);
IDOC_CAPI int idoc_session_apply_paragraph_style(IDocSession session, const char* style_id);
IDOC_CAPI int idoc_session_apply_paragraph_indent(IDocSession session, int left_twips, int right_twips, int first_line_twips, int hanging_twips);
IDOC_CAPI int idoc_session_adjust_paragraph_indent(IDocSession session, int delta_twips);
IDOC_CAPI int idoc_session_apply_paragraph_spacing(IDocSession session, unsigned int before_twips, unsigned int after_twips, int line, int line_rule);
IDOC_CAPI int idoc_session_apply_list(IDocSession session, int ordered, int level);
IDOC_CAPI int idoc_session_clear_list(IDocSession session);
IDOC_CAPI int idoc_session_ensure_builtin_styles(IDocSession session);
IDOC_CAPI int idoc_session_validate(IDocSession session);
IDOC_CAPI unsigned long idoc_session_paragraph_count(IDocSession session);
IDOC_CAPI unsigned long idoc_session_undo_count(IDocSession session);
IDOC_CAPI unsigned long idoc_session_redo_count(IDocSession session);

/* Wave 5 resilience and recovery. */
IDOC_CAPI int idoc_session_needs_save(IDocSession session);
IDOC_CAPI int idoc_session_autosave_journal(IDocSession session, const wchar_t* document_path);
IDOC_CAPI int idoc_session_has_recovery(IDocSession session, const wchar_t* document_path);
IDOC_CAPI int idoc_session_recover_journal(IDocSession session, const wchar_t* document_path);
IDOC_CAPI int idoc_session_clear_recovery(IDocSession session, const wchar_t* document_path);

/* Length-prefixed entry points (preferred). `length` counts bytes for UTF-8 and wchar_t units for paths. */
IDOC_CAPI int idoc_session_set_text_n(IDocSession session, const char* utf8, size_t length);
IDOC_CAPI int idoc_session_insert_text_n(IDocSession session, const char* utf8, size_t length);
IDOC_CAPI int idoc_session_open_n(IDocSession session, const wchar_t* path, size_t path_chars);
IDOC_CAPI int idoc_session_open_docx_n(IDocSession session, const wchar_t* path, size_t path_chars);
IDOC_CAPI int idoc_session_save_n(IDocSession session, const wchar_t* path, size_t path_chars);
IDOC_CAPI int idoc_session_export_pdf_n(IDocSession session, const wchar_t* path, size_t path_chars);
IDOC_CAPI int idoc_session_export_docx_n(IDocSession session, const wchar_t* path, size_t path_chars);
IDOC_CAPI int idoc_session_create_hyperlink_n(IDocSession session, const char* target, size_t target_len,
                                              const char* tooltip, size_t tooltip_len,
                                              char* id_buffer, unsigned long id_capacity, unsigned long* id_needed);
IDOC_CAPI int idoc_session_create_comment_n(IDocSession session, const char* author, size_t author_len,
                                            const char* text, size_t text_len,
                                            char* id_buffer, unsigned long id_capacity, unsigned long* id_needed);
IDOC_CAPI int idoc_session_insert_note_n(IDocSession session, int endnote, const char* text, size_t text_len,
                                         char* id_buffer, unsigned long id_capacity, unsigned long* id_needed);
IDOC_CAPI int idoc_session_insert_custom_field_n(IDocSession session, const char* name, size_t name_len,
                                                 const char* value, size_t value_len,
                                                 char* id_buffer, unsigned long id_capacity, unsigned long* id_needed);

/* Thread-local last error string for the most recent failure on this thread. */

/* Inserts a picture (PNG, JPEG, GIF or BMP; BMP is stored as PNG, camera photos are turned upright). Pass 0 for
   width_twips and height_twips to use the picture's natural size (96 dpi, fitted to 6.5 x 9 inches), or 0 for one
   of them to keep the aspect ratio. */
IDOC_CAPI int idoc_session_insert_image_bytes(IDocSession session, const char* resource_id, const unsigned char* bytes, unsigned long length, unsigned long width_twips, unsigned long height_twips);
IDOC_CAPI int idoc_session_create_style(IDocSession session, const char* style_id, const char* display_name, float size_pt, int bold);
IDOC_CAPI int idoc_session_outline_text(IDocSession session, char* buffer, unsigned long capacity, unsigned long* needed);
IDOC_CAPI int idoc_session_list_comments(IDocSession session, char* buffer, unsigned long capacity, unsigned long* needed);

IDOC_CAPI int idoc_session_insert_page_break(IDocSession session);
IDOC_CAPI int idoc_session_set_page_setup(IDocSession session, int orientation, int top, int right, int bottom, int left, unsigned int gutter, unsigned int columns, unsigned int column_spacing, int mirror_margins, int different_first_page, int different_odd_even, unsigned int width_twips, unsigned int height_twips);
IDOC_CAPI int idoc_session_set_vertical_alignment(IDocSession session, int alignment);
IDOC_CAPI int idoc_session_set_page_number_restart(IDocSession session, int restart, unsigned int start_at);
IDOC_CAPI int idoc_session_export_pdf(IDocSession session, const wchar_t* path);
IDOC_CAPI int idoc_session_export_docx(IDocSession session, const wchar_t* path);
/* Saves the document as .docx and marks it saved (export_docx leaves it marked modified). */
IDOC_CAPI int idoc_session_save_docx(IDocSession session, const wchar_t* path);
IDOC_CAPI int idoc_session_print(IDocSession session, const char* printer_name_utf8, unsigned long first_page, unsigned long last_page, int copies, int collate, int duplex, float scale, int fit_to_page, int selection_only, int landscape);
IDOC_CAPI const char* idoc_last_error(void);

/* ---- iWord shell support (additive) ------------------------------------------------------------------------
   apply_run_format_ex: applies the run properties named in mask to the selection (or to the next typing at a
   caret). Colours are 0xAARRGGBB; a colour with alpha 0 means Automatic (black), a highlight with alpha 0 means
   no highlight. vertical_align: 0 baseline, 1 superscript, 2 subscript. underline_style: idoc underline values
   (0 none, 1 single, 2 double, 3 words, 4 dotted...). */
#define IDOC_RUNFMT_STRIKE          0x001u
#define IDOC_RUNFMT_VERTICAL_ALIGN  0x002u
#define IDOC_RUNFMT_ALL_CAPS        0x004u
#define IDOC_RUNFMT_SMALL_CAPS      0x008u
#define IDOC_RUNFMT_UNDERLINE       0x010u
#define IDOC_RUNFMT_COLOR           0x020u
#define IDOC_RUNFMT_HIGHLIGHT       0x040u
#define IDOC_RUNFMT_CHAR_SPACING    0x080u
IDOC_CAPI int idoc_session_apply_run_format_ex(IDocSession session, unsigned int mask, int strike, int vertical_align,
                                               int all_caps, int small_caps, int underline_style,
                                               unsigned int color_argb, unsigned int highlight_argb,
                                               float character_spacing_pt);
/* Removes direct character formatting from the selection and any formatting pending at the caret. */
IDOC_CAPI int idoc_session_clear_run_formatting(IDocSession session);
/* JSON describing the selection: character toggles (true only when the whole selection has them), font and size
   (empty / 0 when mixed), colour and highlight (ARGB, 0 when mixed) and the caret paragraph's alignment, indents,
   spacing, style id, list kind ("none", "bullet", "number") and break flags. */
IDOC_CAPI int idoc_session_get_selection_format_json(IDocSession session, char* buffer, unsigned long capacity, unsigned long* needed);
/* JSON with the first section's page setup: base page size (portrait), landscape flag, margins, gutter, columns. */
IDOC_CAPI int idoc_session_get_page_setup_json(IDocSession session, char* buffer, unsigned long capacity, unsigned long* needed);
/* JSON array of paragraph and character styles: [{"id","name","character","quick"}]. */
IDOC_CAPI int idoc_session_list_styles_json(IDocSession session, char* buffer, unsigned long capacity, unsigned long* needed);
#define IDOC_PARAFLAG_KEEP_WITH_NEXT      0x1u
#define IDOC_PARAFLAG_KEEP_LINES          0x2u
#define IDOC_PARAFLAG_PAGE_BREAK_BEFORE   0x4u
#define IDOC_PARAFLAG_WIDOW_CONTROL       0x8u
/* JSON arrays for navigation: headings [{"level","style","text","offset"}], comments
   [{"id","author","created","resolved","text","start","end"}] and bookmarks [{"id","name","start","end"}].
   Offsets are document code points (as set_selection takes them); -1 when the anchor is outside the body text. */
IDOC_CAPI int idoc_session_list_headings_json(IDocSession session, char* buffer, unsigned long capacity, unsigned long* needed);
IDOC_CAPI int idoc_session_list_comments_json(IDocSession session, char* buffer, unsigned long capacity, unsigned long* needed);
IDOC_CAPI int idoc_session_list_bookmarks_json(IDocSession session, char* buffer, unsigned long capacity, unsigned long* needed);
/* Drops undo/redo history; mark_clean also marks the document unmodified (used after importing a file). */
IDOC_CAPI int idoc_session_reset_history(IDocSession session, int mark_clean);
/* Tracked changes: list them, and reject one by undoing it in the text (reject_revision only marks it). */
IDOC_CAPI int idoc_session_list_revisions_json(IDocSession session, char* buffer, unsigned long capacity, unsigned long* needed);
IDOC_CAPI int idoc_session_reject_revision_revert(IDocSession session, const char* revision_id);
/* Table styling: one cell's fill (alpha 0 clears it) and every border of a table (style 0 none, 1 single, 2 double,
   3 dotted, 4 dashed, 5 thick). */
IDOC_CAPI int idoc_session_set_table_cell_shading(IDocSession session, const char* table_id, unsigned int row, unsigned int column, unsigned int argb);
IDOC_CAPI int idoc_session_set_table_borders(IDocSession session, const char* table_id, int style, unsigned int width_twips, unsigned int argb);
/* Selection by anchor and focus in either order (the caret is at focus), and reading it back the same way. */
IDOC_CAPI int idoc_session_set_cursor(IDocSession session, unsigned long anchor, unsigned long focus);
IDOC_CAPI int idoc_session_get_cursor(IDocSession session, unsigned long* anchor, unsigned long* focus);
/* Deletes a whole table and its cell text; the caret moves to the paragraph before it. */
IDOC_CAPI int idoc_session_delete_table(IDocSession session, const char* table_id);
/* Where a table cell's text starts (code points), to put the caret in it. */
IDOC_CAPI int idoc_session_get_table_cell_offset(IDocSession session, const char* table_id, unsigned int row, unsigned int column, unsigned long* offset);
/* Published-layout geometry the display list lacks: empty lines (for the caret) and table cell boxes, borders and
   shading. JSON; see idoc_capi.cpp for the shape. */
IDOC_CAPI int idoc_session_get_layout_extras_json(IDocSession session, char* buffer, unsigned long capacity, unsigned long* needed);
IDOC_CAPI int idoc_session_apply_paragraph_flags(IDocSession session, unsigned int mask, int keep_with_next,
                                                 int keep_lines_together, int page_break_before, int widow_control);


/* Autocorrect (shared rule tables; see modules/autocorrect). Looks up `word` (a bare token) for language tag `lang`
   ("en", "en-GB"...). Returns IDOC_OK and writes the UTF-8 replacement (NUL-terminated) when a correction applies,
   1 when no correction applies, IDOC_ERR_BUFFER if the buffer is too small (needed is set), IDOC_ERR_ARG on bad input. */
IDOC_CAPI int idoc_autocorrect_word(const char* lang_utf8, const char* word_utf8, char* buffer, unsigned long capacity, unsigned long* needed);
/* 1 if the language has autocorrect rules, else 0. */
IDOC_CAPI int idoc_autocorrect_language_supported(const char* lang_utf8);

#ifdef __cplusplus
}
#endif
