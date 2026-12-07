// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
using System.Runtime.InteropServices;
using System.Text;

namespace iDoc.DotNet;

/// <summary>
/// SafeHandle-backed session pointer so the native IDocSession is released reliably.
/// </summary>
public sealed class NativeSessionHandle : SafeHandle
{
    public NativeSessionHandle() : base(IntPtr.Zero, ownsHandle: true) { }

    public override bool IsInvalid => handle == IntPtr.Zero;

    protected override bool ReleaseHandle()
    {
        if (!IsInvalid)
            NativeDocument.NativeMethods.idoc_session_destroy(handle);
        return true;
    }

    internal void SetHandleFromCreate(IntPtr h) => SetHandle(h);
}

/// <summary>
/// Managed facade over the narrow C ABI. The native document model is authoritative;
/// this type is the only managed/native boundary used by the iUI application.
/// </summary>
public sealed class NativeDocument : IDisposable
{
    public static Action<string>? TraceSink { get; set; }
    public static Func<string?>? ClipboardGet { get; set; }
    public static Action<string>? ClipboardSet { get; set; }

    public static class NativeMethods
    {
        private const string Dll = "iDoc.NativeBridge.dll";

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr idoc_session_create();

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern void idoc_session_destroy(IntPtr session);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_new_document(IntPtr session);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int idoc_session_open(IntPtr session, string path);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int idoc_session_save(IntPtr session, string path);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int idoc_session_open_docx(IntPtr session, string path);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_set_text(IntPtr session, byte[] utf8);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_set_selection(IntPtr session, uint start, uint end);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_apply_format(IntPtr session, int bold, int italic, int underline,
            float sizePt, byte[]? fontUtf8);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_apply_format_range(IntPtr session, uint start, uint end,
            int bold, int italic, int underline, float sizePt, byte[]? fontUtf8);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_insert_text(IntPtr session, byte[] utf8);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_delete_selection(IntPtr session);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_delete_range(IntPtr session, uint start, uint end);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_move_left(IntPtr session, int extendSelection);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_move_right(IntPtr session, int extendSelection);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_move_word_left(IntPtr session, int extendSelection);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_move_word_right(IntPtr session, int extendSelection);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_move_home(IntPtr session, int extendSelection);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_move_end(IntPtr session, int extendSelection);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_move_document_start(IntPtr session, int extendSelection);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_move_document_end(IntPtr session, int extendSelection);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_select_all(IntPtr session);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_insert_newline(IntPtr session);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_backspace(IntPtr session);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_delete_forward(IntPtr session);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_begin_edit_group(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string changeId);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_end_edit_group(IntPtr session);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_cancel_edit_group(IntPtr session);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_selection(IntPtr session, out uint start, out uint end);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_set_track_changes(IntPtr session, int enabled, [MarshalAs(UnmanagedType.LPUTF8Str)] string? author);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_track_changes(IntPtr session, out int enabled);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_accept_revision(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string revisionId);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_reject_revision(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string revisionId);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_text(IntPtr session, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_word_count(IntPtr session, out ulong words);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_text_before(IntPtr session, uint endCodepoint, uint maxCodepoints, byte[] buffer, uint capacity, out uint needed);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_formatting_json(IntPtr session, byte[] buffer, uint capacity,
            out uint needed);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_layout_json(IntPtr session, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_request_layout(IntPtr session);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_layout_generation(IntPtr session, out ulong generation);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_layout_snapshot(IntPtr session, byte[]? buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_display_list(IntPtr session, byte[]? buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_recalculate_fields(IntPtr session);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int idoc_session_needs_save(IntPtr session);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int idoc_session_autosave_journal(IntPtr session, string documentPath);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int idoc_session_has_recovery(IntPtr session, string documentPath);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int idoc_session_recover_journal(IntPtr session, string documentPath);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int idoc_session_clear_recovery(IntPtr session, string documentPath);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_hit_test(IntPtr session, uint page, int xTwips, int yTwips, out uint codepointOffset);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_resource(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string resourceId, byte[] buffer, uint capacity, out uint needed);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_undo(IntPtr session);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_redo(IntPtr session);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_insert_table(IntPtr session, uint rows, uint columns, uint width, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_add_table_row(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string tableId, int headerRow);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_add_table_column(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string tableId, uint width);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_delete_table_row(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string tableId, uint row);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_delete_table_column(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string tableId, uint column);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_merge_table_cells(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string tableId, uint row, uint firstColumn, uint secondColumn);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_set_table_repeat_header(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string tableId, int repeat);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_set_table_autofit(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string tableId, int autofit);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_insert_inline_image(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string resourceId, uint width, uint height);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_create_floating_image(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string resourceId, uint width, uint height, int wrapMode, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_create_shape(IntPtr session, int shapeType, uint width, uint height, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_move_object(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string objectId, int x, int y);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_resize_object(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string objectId, uint width, uint height);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_set_object_wrap(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string objectId, int wrapMode);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_delete_object(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string objectId);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_create_bookmark(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_create_hyperlink(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string target, [MarshalAs(UnmanagedType.LPUTF8Str)] string? tooltip, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_create_comment(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string author, [MarshalAs(UnmanagedType.LPUTF8Str)] string text, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_set_comment_resolved(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string commentId, int resolved);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_delete_comment(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string commentId);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_insert_page_number_field(IntPtr session, int totalPages, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
        public static extern int idoc_session_insert_note(IntPtr session, int endnote, [MarshalAs(UnmanagedType.LPUTF8Str)] string text, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_insert_toc_field(IntPtr session, uint minLevel, uint maxLevel, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_insert_custom_field(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string name, [MarshalAs(UnmanagedType.LPUTF8Str)] string value, byte[] buffer, uint capacity, out uint needed);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_apply_paragraph_alignment(IntPtr session, int alignment);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_apply_paragraph_style(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string styleId);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_apply_paragraph_indent(IntPtr session, int leftTwips, int rightTwips, int firstLineTwips, int hangingTwips);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_adjust_paragraph_indent(IntPtr session, int deltaTwips);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_apply_paragraph_spacing(IntPtr session, uint beforeTwips, uint afterTwips, int line, int lineRule);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_apply_list(IntPtr session, int ordered, int level);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_clear_list(IntPtr session);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_ensure_builtin_styles(IntPtr session);


        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_insert_image_bytes(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string resourceId, byte[] bytes, uint length, uint widthTwips, uint heightTwips);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_create_style(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string styleId, [MarshalAs(UnmanagedType.LPUTF8Str)] string displayName, float sizePt, int bold);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_outline_text(IntPtr session, byte[]? buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_list_comments(IntPtr session, byte[]? buffer, uint capacity, out uint needed);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_autocorrect_word([MarshalAs(UnmanagedType.LPUTF8Str)] string lang, [MarshalAs(UnmanagedType.LPUTF8Str)] string word, byte[]? buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_autocorrect_language_supported([MarshalAs(UnmanagedType.LPUTF8Str)] string lang);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_insert_page_break(IntPtr session);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int idoc_session_set_page_setup(IntPtr session, int orientation, int top, int right, int bottom, int left, uint gutter, uint columns, uint columnSpacing, int mirrorMargins, int differentFirstPage, int differentOddEven, uint widthTwips, uint heightTwips);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_set_vertical_alignment(IntPtr session, int alignment);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_set_page_number_restart(IntPtr session, int restart, uint startAt);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int idoc_session_export_pdf(IntPtr session, string path);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int idoc_session_export_docx(IntPtr session, string path);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Unicode)]
        public static extern int idoc_session_save_docx(IntPtr session, string path);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_print(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string printerName, uint firstPage, uint lastPage, int copies, int collate, int duplex, float scale, int fitToPage, int selectionOnly, int landscape);
        // ---- iWord shell support (additive bridge exports)
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_apply_run_format_ex(IntPtr session, uint mask, int strike, int verticalAlign, int allCaps, int smallCaps, int underlineStyle, uint colorArgb, uint highlightArgb, float characterSpacingPt);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_clear_run_formatting(IntPtr session);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_selection_format_json(IntPtr session, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_page_setup_json(IntPtr session, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_list_styles_json(IntPtr session, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_list_headings_json(IntPtr session, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_layout_extras_json(IntPtr session, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_list_comments_json(IntPtr session, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_list_bookmarks_json(IntPtr session, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_reset_history(IntPtr session, int markClean);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_list_revisions_json(IntPtr session, byte[] buffer, uint capacity, out uint needed);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_reject_revision_revert(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string revisionId);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_set_table_cell_shading(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string tableId, uint row, uint column, uint argb);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_set_table_borders(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string tableId, int style, uint widthTwips, uint argb);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_set_cursor(IntPtr session, uint anchor, uint focus);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_cursor(IntPtr session, out uint anchor, out uint focus);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_delete_table(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string tableId);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_get_table_cell_offset(IntPtr session, [MarshalAs(UnmanagedType.LPUTF8Str)] string tableId, uint row, uint column, out uint offset);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern int idoc_session_apply_paragraph_flags(IntPtr session, uint mask, int keepWithNext, int keepLines, int pageBreakBefore, int widowControl);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint idoc_session_paragraph_count(IntPtr session);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint idoc_session_undo_count(IntPtr session);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern uint idoc_session_redo_count(IntPtr session);

        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        public static extern IntPtr idoc_last_error();
    }

    private const int IDOC_OK = 0;
    private const int IDOC_ERR_BUFFER = -5;

    private readonly NativeSessionHandle _handle;

    public NativeDocument()
    {
        var h = NativeMethods.idoc_session_create();
        if (h == IntPtr.Zero)
            throw new InvalidOperationException("Unable to initialize iDoc: " + LastError());
        _handle = new NativeSessionHandle();
        _handle.SetHandleFromCreate(h);
    }

    private IntPtr H
    {
        get
        {
            if (_handle.IsInvalid || _handle.IsClosed)
                throw new ObjectDisposedException(nameof(NativeDocument));
            return _handle.DangerousGetHandle();
        }
    }

    private static string LastError()
    {
        var p = NativeMethods.idoc_last_error();
        if (p == IntPtr.Zero) return "unknown error";
        return Marshal.PtrToStringUTF8(p) ?? "unknown error";
    }

    private static void Check(int status, string action)
    {
        if (status == IDOC_OK) return;
        throw new InvalidOperationException($"{action} failed ({status}): {LastError()}");
    }

    public void New() => Check(NativeMethods.idoc_session_new_document(H), "Create document");

    public void Open(string path) => Check(NativeMethods.idoc_session_open(H, path), "Open document");
    public void OpenDocx(string path) => Check(NativeMethods.idoc_session_open_docx(H, path), "Open DOCX");

    public void Save(string path) => Check(NativeMethods.idoc_session_save(H, path), "Save document");

    public bool NeedsSave => NativeMethods.idoc_session_needs_save(H) != 0;
    public void AutosaveJournal(string path) => Check(NativeMethods.idoc_session_autosave_journal(H, path), "Autosave journal");
    public bool HasRecovery(string path) => NativeMethods.idoc_session_has_recovery(H, path) != 0;
    public void RecoverJournal(string path) => Check(NativeMethods.idoc_session_recover_journal(H, path), "Recover journal");
    public void ClearRecovery(string path) => Check(NativeMethods.idoc_session_clear_recovery(H, path), "Clear recovery journal");

    public void SetText(string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text + "\0");
        Check(NativeMethods.idoc_session_set_text(H, bytes), "Set text");
    }

    /// <summary>
    /// Selects from <paramref name="startCodePoints"/> (the anchor) to <paramref name="endCodePoints"/> (where the caret
    /// goes). Either order works: a selection dragged backwards has its anchor after the caret.
    /// </summary>
    public void SetSelection(int startCodePoints, int endCodePoints)
    {
        TraceSink?.Invoke($"idoc set_selection {startCodePoints}..{endCodePoints}");
        startCodePoints = Math.Max(0, startCodePoints); endCodePoints = Math.Max(0, endCodePoints);
        if (startCodePoints <= endCodePoints)
            Check(NativeMethods.idoc_session_set_selection(H, (uint)startCodePoints, (uint)endCodePoints), "Set selection");
        else
            Check(NativeMethods.idoc_session_set_cursor(H, (uint)startCodePoints, (uint)endCodePoints), "Set selection");
    }

    /// <summary>The selection as anchor (fixed end) and focus (where the caret is).</summary>
    public (int Anchor, int Focus) Cursor
    {
        get { Check(NativeMethods.idoc_session_get_cursor(H, out var a, out var f), "Read cursor"); return ((int)a, (int)f); }
    }

    /// <summary>Sets bold / italic / underline (1 on, 0 off, -1 unchanged), size (0 = unchanged) and font (null = unchanged).</summary>
    public void ApplyFormat(int bold, int italic, int underline, float sizePt = 0, string? font = null)
    {
        var fontBytes = font == null ? null : Encoding.UTF8.GetBytes(font + "\0");
        Check(NativeMethods.idoc_session_apply_format(H, bold, italic, underline, sizePt, fontBytes), "Apply formatting");
    }

    /// <summary>
    /// Apply format to an explicit code-point range (no per-character UI selection needed).
    /// </summary>
    public void InsertText(string text)
    {
        var bytes = Encoding.UTF8.GetBytes(text + "\0");
        Check(NativeMethods.idoc_session_insert_text(H, bytes), "Insert text");
    }

    public void DeleteSelection() => Check(NativeMethods.idoc_session_delete_selection(H), "Delete selection");

    public void DeleteRange(int startCodePoints, int endCodePoints) =>
        Check(NativeMethods.idoc_session_delete_range(H, (uint)startCodePoints, (uint)endCodePoints),
            "Delete range");

    public (int Start, int End) Selection
    {
        get
        {
            TraceSink?.Invoke("idoc get_selection");
            Check(NativeMethods.idoc_session_get_selection(H, out var start, out var end), "Read selection");
            return ((int)start, (int)end);
        }
    }

    private delegate int StringResultCall(byte[] buffer, uint capacity, out uint needed);

    private string StringResult(StringResultCall call, string action)
    {
        uint needed;
        var buffer = new byte[512];
        var status = call(buffer, (uint)buffer.Length, out needed);
        if (status == IDOC_ERR_BUFFER && needed > buffer.Length)
        {
            buffer = new byte[needed];
            status = call(buffer, (uint)buffer.Length, out needed);
        }
        Check(status, action);
        return Encoding.UTF8.GetString(buffer, 0, checked((int)Math.Max(0, needed - 1)));
    }

    public string InsertTable(uint rows, uint columns, uint preferredWidthTwips = 0) =>
        StringResult((byte[] b, uint c, out uint n) => NativeMethods.idoc_session_insert_table(H, rows, columns, preferredWidthTwips, b, c, out n), "Insert table");
    public void AddTableRow(string tableId, bool header = false) => Check(NativeMethods.idoc_session_add_table_row(H, tableId, header ? 1 : 0), "Add table row");
    public void AddTableColumn(string tableId, uint width = 0) => Check(NativeMethods.idoc_session_add_table_column(H, tableId, width), "Add table column");
    public void DeleteTableRow(string tableId, uint row) => Check(NativeMethods.idoc_session_delete_table_row(H, tableId, row), "Delete table row");
    public void DeleteTableColumn(string tableId, uint column) => Check(NativeMethods.idoc_session_delete_table_column(H, tableId, column), "Delete table column");
    public void MergeTableCells(string tableId, uint row, uint firstColumn, uint secondColumn) => Check(NativeMethods.idoc_session_merge_table_cells(H, tableId, row, firstColumn, secondColumn), "Merge table cells");
    public void SetTableRepeatHeader(string tableId, bool repeat) => Check(NativeMethods.idoc_session_set_table_repeat_header(H, tableId, repeat ? 1 : 0), "Set table repeat header");
    public void SetTableAutoFit(string tableId, bool autoFit) => Check(NativeMethods.idoc_session_set_table_autofit(H, tableId, autoFit ? 1 : 0), "Set table autofit");
    public void InsertInlineImage(string resourceId, uint widthTwips, uint heightTwips) => Check(NativeMethods.idoc_session_insert_inline_image(H, resourceId, widthTwips, heightTwips), "Insert inline image");
    public string CreateFloatingImage(string resourceId, uint widthTwips, uint heightTwips, int wrapMode) => StringResult((byte[] b,uint c,out uint n)=>NativeMethods.idoc_session_create_floating_image(H,resourceId,widthTwips,heightTwips,wrapMode,b,c,out n),"Create floating image");
    public string CreateShape(int shapeType, uint widthTwips, uint heightTwips) => StringResult((byte[] b,uint c,out uint n)=>NativeMethods.idoc_session_create_shape(H,shapeType,widthTwips,heightTwips,b,c,out n),"Create shape");
    public void MoveObject(string objectId, int xTwips, int yTwips) => Check(NativeMethods.idoc_session_move_object(H, objectId, xTwips, yTwips), "Move object");
    public void ResizeObject(string objectId, uint widthTwips, uint heightTwips) => Check(NativeMethods.idoc_session_resize_object(H, objectId, widthTwips, heightTwips), "Resize object");
    public void SetObjectWrap(string objectId, int wrapMode) => Check(NativeMethods.idoc_session_set_object_wrap(H, objectId, wrapMode), "Set object wrap");
    public void DeleteObject(string objectId) => Check(NativeMethods.idoc_session_delete_object(H, objectId), "Delete object");
    public string CreateBookmark(string name) => StringResult((byte[] b,uint c,out uint n)=>NativeMethods.idoc_session_create_bookmark(H,name,b,c,out n),"Create bookmark");
    public string CreateHyperlink(string target, string? tooltip = null) => StringResult((byte[] b,uint c,out uint n)=>NativeMethods.idoc_session_create_hyperlink(H,target,tooltip,b,c,out n),"Create hyperlink");
    public string CreateComment(string author, string text) => StringResult((byte[] b,uint c,out uint n)=>NativeMethods.idoc_session_create_comment(H,author,text,b,c,out n),"Create comment");
    public void ResolveComment(string commentId, bool resolved) => Check(NativeMethods.idoc_session_set_comment_resolved(H,commentId,resolved?1:0),"Set comment state");
    public void DeleteComment(string commentId) => Check(NativeMethods.idoc_session_delete_comment(H,commentId),"Delete comment");
    public string InsertPageNumberField(bool includeTotalPages = false) => StringResult((byte[] b,uint c,out uint n)=>NativeMethods.idoc_session_insert_page_number_field(H,includeTotalPages?1:0,b,c,out n),"Insert page number field");
    public string InsertNote(bool endnote, string text) => StringResult((byte[] b,uint c,out uint n)=>NativeMethods.idoc_session_insert_note(H,endnote?1:0,text,b,c,out n), endnote ? "Insert endnote" : "Insert footnote");
    public string InsertTocField(uint minLevel = 1, uint maxLevel = 3) => StringResult((byte[] b,uint c,out uint n)=>NativeMethods.idoc_session_insert_toc_field(H,minLevel,maxLevel,b,c,out n),"Insert TOC field");
    public string InsertCustomField(string name, string value) => StringResult((byte[] b,uint c,out uint n)=>NativeMethods.idoc_session_insert_custom_field(H,name,value,b,c,out n),"Insert custom field");
    public void RecalculateFields() => Check(NativeMethods.idoc_session_recalculate_fields(H), "Recalculate fields");
    public void SetTrackChanges(bool enabled, string author = "User") => Check(NativeMethods.idoc_session_set_track_changes(H, enabled ? 1 : 0, author), "Set track changes");
    public bool TrackChanges { get { Check(NativeMethods.idoc_session_get_track_changes(H, out var v), "Get track changes"); return v != 0; } }
    public void AcceptRevision(string revisionId) => Check(NativeMethods.idoc_session_accept_revision(H, revisionId), "Accept revision");
    public void RejectRevision(string revisionId) => Check(NativeMethods.idoc_session_reject_revision(H, revisionId), "Reject revision");

    private static int Command(int status, string action)
    {
        Check(status, action);
        return status;
    }

    public void MoveLeft(bool extend = false) => Command(NativeMethods.idoc_session_move_left(H, extend ? 1 : 0), "Move left");
    public void MoveRight(bool extend = false) => Command(NativeMethods.idoc_session_move_right(H, extend ? 1 : 0), "Move right");
    public void MoveWordLeft(bool extend = false) => Command(NativeMethods.idoc_session_move_word_left(H, extend ? 1 : 0), "Move word left");
    public void MoveWordRight(bool extend = false) => Command(NativeMethods.idoc_session_move_word_right(H, extend ? 1 : 0), "Move word right");
    public void MoveHome(bool extend = false) => Command(NativeMethods.idoc_session_move_home(H, extend ? 1 : 0), "Move home");
    public void MoveEnd(bool extend = false) => Command(NativeMethods.idoc_session_move_end(H, extend ? 1 : 0), "Move end");
    public void MoveDocumentStart(bool extend = false) => Command(NativeMethods.idoc_session_move_document_start(H, extend ? 1 : 0), "Move document start");
    public void MoveDocumentEnd(bool extend = false) => Command(NativeMethods.idoc_session_move_document_end(H, extend ? 1 : 0), "Move document end");
    public void SelectAll() => Command(NativeMethods.idoc_session_select_all(H), "Select all");
    public void InsertNewline() => Command(NativeMethods.idoc_session_insert_newline(H), "Insert newline");
    public void Backspace() => Command(NativeMethods.idoc_session_backspace(H), "Backspace");
    public void DeleteForward() => Command(NativeMethods.idoc_session_delete_forward(H), "Delete");

    public void BeginEditGroup(string changeId = "typing") => Command(NativeMethods.idoc_session_begin_edit_group(H, changeId), "Begin edit group");
    public void EndEditGroup() => Command(NativeMethods.idoc_session_end_edit_group(H), "End edit group");
    public void CancelEditGroup() => Command(NativeMethods.idoc_session_cancel_edit_group(H), "Cancel edit group");

    private delegate int GetFn(IntPtr session, byte[] buffer, uint capacity, out uint needed);

    private string GetStringCore(GetFn fn, string action)
    {
        uint needed;
        var status = fn(H, Array.Empty<byte>(), 0, out needed);
        if (status != IDOC_OK && status != IDOC_ERR_BUFFER)
            Check(status, action);

        if (needed == 0) return string.Empty;

        var buffer = new byte[needed];
        status = fn(H, buffer, (uint)buffer.Length, out needed);
        Check(status, action);
        // needed includes NUL
        int len = (int)needed > 0 ? (int)needed - 1 : 0;
        if (len < 0) len = 0;
        if (len > buffer.Length) len = buffer.Length;
        // Trim at first NUL if present
        int nul = Array.IndexOf(buffer, (byte)0);
        if (nul >= 0 && nul < len) len = nul;
        return Encoding.UTF8.GetString(buffer, 0, len);
    }

    public string GetText() =>
        GetStringCore(NativeMethods.idoc_session_get_text, "Read document text");

    /// <summary>Words in the body text, counted natively (no copy of the document text).</summary>
    public int WordCount
    {
        get { Check(NativeMethods.idoc_session_get_word_count(H, out var words), "Count words"); return (int)Math.Min(words, int.MaxValue); }
    }

    /// <summary>Up to <paramref name="maxCodepoints"/> code points of text ending at code point <paramref name="endCodepoint"/>.</summary>
    public string GetTextBefore(int endCodepoint, int maxCodepoints)
    {
        if (endCodepoint <= 0 || maxCodepoints <= 0) return string.Empty;
        return GetStringCore((IntPtr h, byte[] b, uint cap, out uint needed) =>
            NativeMethods.idoc_session_get_text_before(h, (uint)endCodepoint, (uint)maxCodepoints, b, cap, out needed), "Read text before the caret");
    }

    public string GetSelectedText()
    {
        var (start, end) = Selection;
        if (end <= start) return string.Empty;
        // get_text_before(end, n) reads n code points ending at end: just the selection, not the whole document.
        return GetTextBefore(end, end - start);
    }

    /// <summary>True when the selection is not empty.</summary>
    public bool HasSelection { get { var (a, b) = Selection; return b > a; } }

    public void CopySelection()
    {
        var text = GetSelectedText();
        if (!string.IsNullOrEmpty(text)) ClipboardSet?.Invoke(text);
    }

    public bool CutSelection()
    {
        var text = GetSelectedText();
        if (string.IsNullOrEmpty(text)) return false;
        ClipboardSet?.Invoke(text);
        DeleteSelection();
        return true;
    }

    public bool PasteClipboard()
    {
        var text = ClipboardGet?.Invoke();
        if (string.IsNullOrEmpty(text)) return false;
        InsertTextWithParagraphs(text);
        return true;
    }

    public string GetLayoutJson() =>
        GetStringCore(NativeMethods.idoc_session_get_layout_json, "Read document layout");
    public void RequestLayout() { TraceSink?.Invoke("idoc request_layout"); Check(NativeMethods.idoc_session_request_layout(H), "Request layout"); }

    public ulong LayoutGeneration { get { Check(NativeMethods.idoc_session_get_layout_generation(H, out var generation), "Read layout generation"); return generation; } }

    public DocumentLayoutModel GetLayoutSnapshot()
    {
        uint needed;
        var status = NativeMethods.idoc_session_get_layout_snapshot(H, null, 0, out needed);
        if (status != IDOC_ERR_BUFFER && status != IDOC_OK) Check(status, "Read layout snapshot size");
        if (needed == 0) return new DocumentLayoutModel();
        var buffer = new byte[needed];
        Check(NativeMethods.idoc_session_get_layout_snapshot(H, buffer, (uint)buffer.Length, out needed), "Read layout snapshot");
        return DocumentLayoutModel.Parse(buffer.AsSpan(0, checked((int)needed)));
    }

    // Reused between snapshots: the display list of a long document is megabytes, and the size query that
    // used to precede every fetch made iDoc build and serialise the whole list twice.
    private byte[] _displayListBuffer = new byte[256 * 1024];
    private readonly object _displayListGate = new();

    public DisplayListModel GetDisplayListSnapshot()
    {
        lock (_displayListGate)   // the layout pump (worker thread) and Refresh (UI thread) both call this
        {
            for (var attempt = 0; attempt < 3; attempt++)
            {
                var buffer = _displayListBuffer;
                var status = NativeMethods.idoc_session_get_display_list(H, buffer, (uint)buffer.Length, out var needed);
                if (status == IDOC_OK)
                {
                    if (needed == 0) return new DisplayListModel();
                    return DisplayListModel.Parse(buffer.AsSpan(0, checked((int)needed)));
                }
                if (status != IDOC_ERR_BUFFER) Check(status, "Read display list");
                // Too small: grow with headroom (the document may grow again before the next call) and retry.
                _displayListBuffer = new byte[checked((int)Math.Min(int.MaxValue, (long)needed + needed / 4 + 4096))];
            }
            throw new InvalidOperationException("Read display list: the document kept growing while it was read.");
        }
    }

    public int HitTest(int page, int xTwips, int yTwips)
    {
        TraceSink?.Invoke($"idoc hit_test page {page} at {xTwips},{yTwips}");
        Check(NativeMethods.idoc_session_hit_test(H, (uint)page, xTwips, yTwips, out var offset), "Hit test");
        TraceSink?.Invoke($"idoc hit_test -> {offset}");
        return (int)offset;
    }

    public byte[] GetResource(string resourceId)
    {
        uint needed;
        var status = NativeMethods.idoc_session_get_resource(H, resourceId, Array.Empty<byte>(), 0, out needed);
        if (status != IDOC_ERR_BUFFER && status != IDOC_OK) Check(status, "Read resource");
        if (needed == 0) return Array.Empty<byte>();
        var buffer = new byte[needed];
        Check(NativeMethods.idoc_session_get_resource(H, resourceId, buffer, (uint)buffer.Length, out needed), "Read resource");
        if (needed < buffer.Length) Array.Resize(ref buffer, (int)needed);
        return buffer;
    }

    private readonly Dictionary<string, string> _resourceFiles = new(StringComparer.Ordinal);
    public string MaterializeResource(string resourceId)
    {
        if (string.IsNullOrWhiteSpace(resourceId)) throw new ArgumentException("Resource id is empty.", nameof(resourceId));
        if (_resourceFiles.TryGetValue(resourceId, out var existing) && File.Exists(existing)) return existing;
        var bytes = GetResource(resourceId);
        var ext = bytes.Length >= 8 && bytes[0] == 0x89 && bytes[1] == 0x50 && bytes[2] == 0x4E && bytes[3] == 0x47 ? ".png"
            : bytes.Length >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF ? ".jpg"
            : bytes.Length >= 6 && System.Text.Encoding.ASCII.GetString(bytes,0,6) == "GIF89a" ? ".gif"
            : ".bin";
        var dir = Path.Combine(Path.GetTempPath(), "iWord", "resources");
        Directory.CreateDirectory(dir);
        var path = Path.Combine(dir, Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(System.Text.Encoding.UTF8.GetBytes(resourceId))).ToLowerInvariant() + ext);
        File.WriteAllBytes(path, bytes);
        _resourceFiles[resourceId] = path;
        return path;
    }

    public string GetFormattingJson()
    {
        try
        {
            return GetStringCore(NativeMethods.idoc_session_get_formatting_json, "Read formatting");
        }
        catch
        {
            return "[]";
        }
    }

    public bool Undo() => NativeMethods.idoc_session_undo(H) == IDOC_OK;
    public bool Redo() => NativeMethods.idoc_session_redo(H) == IDOC_OK;

    public void ApplyParagraphAlignment(int alignment) => Check(NativeMethods.idoc_session_apply_paragraph_alignment(H, alignment), "Apply paragraph alignment");
    public void EnsureBuiltinStyles() => Check(NativeMethods.idoc_session_ensure_builtin_styles(H), "Ensure builtin styles");
    public void ApplyParagraphIndent(int leftTwips, int rightTwips, int firstLineTwips = 0, int hangingTwips = 0) =>
        Check(NativeMethods.idoc_session_apply_paragraph_indent(H, leftTwips, rightTwips, firstLineTwips, hangingTwips), "Apply paragraph indent");
    public void AdjustParagraphIndent(int deltaTwips) =>
        Check(NativeMethods.idoc_session_adjust_paragraph_indent(H, deltaTwips), "Adjust paragraph indent");
    public void ApplyParagraphSpacing(uint beforeTwips, uint afterTwips, int line = 0, int lineRule = 0) =>
        Check(NativeMethods.idoc_session_apply_paragraph_spacing(H, beforeTwips, afterTwips, line, lineRule), "Apply paragraph spacing");
    public void ApplyList(bool ordered, int level = 0) =>
        Check(NativeMethods.idoc_session_apply_list(H, ordered ? 1 : 0, level), "Apply list");
    public void ClearList() => Check(NativeMethods.idoc_session_clear_list(H), "Clear list");

    public void ApplyParagraphStyle(string styleId)
    {
        EnsureBuiltinStyles();
        Check(NativeMethods.idoc_session_apply_paragraph_style(H, styleId), "Apply paragraph style");
    }


    /// <summary>Inserts a picture. 0 for both sizes: its natural size, fitted to the page; 0 for one: aspect kept.</summary>
    public void InsertImageBytes(string resourceId, byte[] bytes, uint widthTwips = 0, uint heightTwips = 0) =>
        Check(NativeMethods.idoc_session_insert_image_bytes(H, resourceId, bytes, (uint)bytes.Length, widthTwips, heightTwips), "Insert image bytes");
    public void CreateStyle(string styleId, string displayName, float sizePt, bool bold) =>
        Check(NativeMethods.idoc_session_create_style(H, styleId, displayName, sizePt, bold ? 1 : 0), "Create style");
    public string OutlineText() => GetStringCore(NativeMethods.idoc_session_outline_text, "Outline");
    public string ListComments() => GetStringCore(NativeMethods.idoc_session_list_comments, "List comments");

    public void InsertPageBreak() => Check(NativeMethods.idoc_session_insert_page_break(H), "Insert page break");
    /// <summary>
    /// Sets the whole page setup. Width and height are the portrait paper size in twips; leave them 0 to keep the
    /// document's current paper (they used to default to A4, so every margin or column change resized a Letter page).
    /// </summary>
    public void SetPageSetup(bool landscape, int top, int right, int bottom, int left, uint gutter, uint columns, uint columnSpacing, bool mirrorMargins, bool differentFirstPage, bool differentOddEven, uint widthTwips = 0, uint heightTwips = 0)
    {
        if (widthTwips == 0 || heightTwips == 0) { var current = GetPageSetup(); widthTwips = (uint)current.Width; heightTwips = (uint)current.Height; }
        Check(NativeMethods.idoc_session_set_page_setup(H, landscape ? 1 : 0, top, right, bottom, left, gutter, columns, columnSpacing, mirrorMargins ? 1 : 0, differentFirstPage ? 1 : 0, differentOddEven ? 1 : 0, widthTwips, heightTwips), "Set page setup");
    }

    /// <summary>Applies <paramref name="setup"/> as the document's page setup.</summary>
    public void ApplyPageSetup(PageSetupInfo setup) =>
        SetPageSetup(setup.Landscape, setup.Top, setup.Right, setup.Bottom, setup.Left, (uint)Math.Max(0, setup.Gutter), (uint)Math.Clamp(setup.Columns, 1, 32),
            (uint)Math.Max(0, setup.ColumnSpacing), setup.MirrorMargins, setup.DifferentFirstPage, setup.DifferentOddEven, (uint)Math.Max(100, setup.Width), (uint)Math.Max(100, setup.Height));

    /// <summary>The first section's page setup (paper size is the portrait size; <see cref="PageSetupInfo.Landscape"/> turns it).</summary>
    public PageSetupInfo GetPageSetup() => PageSetupInfo.Parse(GetStringCore(NativeMethods.idoc_session_get_page_setup_json, "Read page setup"));

    // ---- character formatting the original apply_format cannot reach
    [Flags] public enum RunFormat : uint { Strike = 0x1, VerticalAlign = 0x2, AllCaps = 0x4, SmallCaps = 0x8, Underline = 0x10, Color = 0x20, Highlight = 0x40, CharacterSpacing = 0x80 }

    public void ApplyRunFormatEx(RunFormat mask, bool strike = false, int verticalAlign = 0, bool allCaps = false, bool smallCaps = false, int underlineStyle = 0, uint colorArgb = 0, uint highlightArgb = 0, float characterSpacingPt = 0) =>
        Check(NativeMethods.idoc_session_apply_run_format_ex(H, (uint)mask, strike ? 1 : 0, verticalAlign, allCaps ? 1 : 0, smallCaps ? 1 : 0, underlineStyle, colorArgb, highlightArgb, characterSpacingPt), "Apply character formatting");
    public void SetStrikethrough(bool on) => ApplyRunFormatEx(RunFormat.Strike, strike: on);
    /// <summary>0 baseline, 1 superscript, 2 subscript.</summary>
    public void SetVerticalAlign(int align) => ApplyRunFormatEx(RunFormat.VerticalAlign, verticalAlign: align);
    public void SetAllCaps(bool on) => ApplyRunFormatEx(RunFormat.AllCaps, allCaps: on);
    public void SetSmallCaps(bool on) => ApplyRunFormatEx(RunFormat.SmallCaps, smallCaps: on);
    /// <summary>0 none, 1 single, 2 double, 3 words only, 4 dotted.</summary>
    public void SetUnderlineStyle(int style) => ApplyRunFormatEx(RunFormat.Underline, underlineStyle: style);
    /// <summary>Text colour as ARGB; alpha 0 means Automatic.</summary>
    public void SetFontColor(uint argb) => ApplyRunFormatEx(RunFormat.Color, colorArgb: argb);
    /// <summary>Highlight as ARGB; alpha 0 removes the highlight.</summary>
    public void SetHighlight(uint argb) => ApplyRunFormatEx(RunFormat.Highlight, highlightArgb: argb);
    public void SetCharacterSpacing(float points) => ApplyRunFormatEx(RunFormat.CharacterSpacing, characterSpacingPt: points);
    /// <summary>Removes direct character formatting from the selection (and any pending at the caret).</summary>
    public void ClearRunFormatting() => Check(NativeMethods.idoc_session_clear_run_formatting(H), "Clear formatting");

    /// <summary>The formatting of the selection (or at the caret) as the ribbon shows it.</summary>
    public SelectionFormat GetSelectionFormat() => SelectionFormat.Parse(GetStringCore(NativeMethods.idoc_session_get_selection_format_json, "Read selection formatting"));

    /// <summary>Paragraph and character styles defined in the document.</summary>
    public IReadOnlyList<StyleInfo> ListStyles() => StyleInfo.ParseList(GetStringCore(NativeMethods.idoc_session_list_styles_json, "List styles"));

    /// <summary>Empty-line caret positions and table cell geometry of the published layout.</summary>
    public LayoutExtras GetLayoutExtras() => LayoutExtras.Parse(GetStringCore(NativeMethods.idoc_session_get_layout_extras_json, "Read layout geometry"));
    /// <summary>Headings (and the title) in document order, with the offset where each starts.</summary>
    public IReadOnlyList<HeadingInfo> ListHeadings() => HeadingInfo.ParseList(GetStringCore(NativeMethods.idoc_session_list_headings_json, "List headings"));
    /// <summary>Comments with their text, author, state and anchored range.</summary>
    public IReadOnlyList<CommentInfo> ListCommentInfos() => CommentInfo.ParseList(GetStringCore(NativeMethods.idoc_session_list_comments_json, "List comments"));
    /// <summary>Bookmarks with their names and ranges.</summary>
    public IReadOnlyList<BookmarkInfo> ListBookmarks() => BookmarkInfo.ParseList(GetStringCore(NativeMethods.idoc_session_list_bookmarks_json, "List bookmarks"));

    /// <summary>
    /// Inserts text that may hold line breaks: each CR LF, LF or CR becomes a new paragraph (insert_text keeps line
    /// breaks inside the run, so pasted or imported text used to land as one paragraph with raw line breaks).
    /// </summary>
    public void InsertTextWithParagraphs(string text)
    {
        if (string.IsNullOrEmpty(text)) return;
        var lines = text.Replace("\r\n", "\n").Replace('\r', '\n').Split('\n');
        if (lines.Length == 1) { InsertText(lines[0]); return; }
        for (var i = 0; i < lines.Length; i++)
        {
            if (i > 0) InsertNewline();
            if (lines[i].Length > 0) InsertText(lines[i]);
        }
    }

    /// <summary>Drops undo/redo history; <paramref name="markClean"/> also marks the document unmodified.</summary>
    public void ResetHistory(bool markClean) => Check(NativeMethods.idoc_session_reset_history(H, markClean ? 1 : 0), "Reset history");

    /// <summary>Per-paragraph and per-run formatting of the whole body (used by the RTF writer).</summary>
    public string GetFormattingJsonRaw() => GetStringCore(NativeMethods.idoc_session_get_formatting_json, "Read formatting");

    /// <summary>Tracked changes in the order they were made.</summary>
    public IReadOnlyList<RevisionInfo> ListRevisions() => RevisionInfo.ParseList(GetStringCore(NativeMethods.idoc_session_list_revisions_json, "List changes"));
    /// <summary>Rejects a tracked change and undoes it in the text (an insertion is removed, a deletion put back).</summary>
    public void RejectRevisionAndRevert(string revisionId) => Check(NativeMethods.idoc_session_reject_revision_revert(H, revisionId), "Reject change");

    /// <summary>Fills a table cell (alpha 0 clears the fill).</summary>
    public void SetTableCellShading(string tableId, int row, int column, uint argb) => Check(NativeMethods.idoc_session_set_table_cell_shading(H, tableId, (uint)Math.Max(0, row), (uint)Math.Max(0, column), argb), "Shade cell");
    /// <summary>Sets all borders of a table: style 0 none, 1 single, 2 double, 3 dotted, 4 dashed, 5 thick.</summary>
    public void SetTableBorders(string tableId, int style, uint widthTwips = 10, uint argb = 0xFF000000) => Check(NativeMethods.idoc_session_set_table_borders(H, tableId, style, widthTwips, argb), "Table borders");

    /// <summary>Deletes a whole table and its text.</summary>
    public void DeleteTable(string tableId) => Check(NativeMethods.idoc_session_delete_table(H, tableId), "Delete table");

    /// <summary>The code point where a table cell's text starts.</summary>
    public int TableCellOffset(string tableId, int row, int column) { Check(NativeMethods.idoc_session_get_table_cell_offset(H, tableId, (uint)Math.Max(0, row), (uint)Math.Max(0, column), out var o), "Find table cell"); return (int)o; }

    [Flags] public enum ParagraphFlag : uint { KeepWithNext = 0x1, KeepLines = 0x2, PageBreakBefore = 0x4, WidowControl = 0x8 }
    public void ApplyParagraphFlags(ParagraphFlag mask, bool keepWithNext, bool keepLines, bool pageBreakBefore, bool widowControl) =>
        Check(NativeMethods.idoc_session_apply_paragraph_flags(H, (uint)mask, keepWithNext ? 1 : 0, keepLines ? 1 : 0, pageBreakBefore ? 1 : 0, widowControl ? 1 : 0), "Apply paragraph options");
    public void SetVerticalAlignment(int alignment) => Check(NativeMethods.idoc_session_set_vertical_alignment(H, alignment), "Set vertical alignment");
    public void SetPageNumberRestart(bool restart, uint startAt = 1) => Check(NativeMethods.idoc_session_set_page_number_restart(H, restart ? 1 : 0, startAt), "Set page numbering restart");
    public void ExportPdf(string path) => Check(NativeMethods.idoc_session_export_pdf(H, path), "Export PDF");
    public void ExportDocx(string path) => Check(NativeMethods.idoc_session_export_docx(H, path), "Export DOCX");
    /// <summary>Saves as .docx and marks the document saved (the document stays a Word file).</summary>
    public void SaveDocx(string path) => Check(NativeMethods.idoc_session_save_docx(H, path), "Save DOCX");
    public void Print(string printerName = "", uint firstPage = 1, uint lastPage = 0, int copies = 1, bool collate = true, int duplex = 0, float scale = 1.0f, bool fitToPage = false, bool selectionOnly = false, bool landscape = false) => Check(NativeMethods.idoc_session_print(H, printerName, firstPage, lastPage, copies, collate ? 1 : 0, duplex, scale, fitToPage ? 1 : 0, selectionOnly ? 1 : 0, landscape ? 1 : 0), "Print document");
    public uint ParagraphCount => NativeMethods.idoc_session_paragraph_count(H);
    public uint UndoCount => NativeMethods.idoc_session_undo_count(H);
    public uint RedoCount => NativeMethods.idoc_session_redo_count(H);

    public void Dispose() => _handle.Dispose();
}
