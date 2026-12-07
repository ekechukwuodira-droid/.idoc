// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
using System.Text.Json;

namespace iDoc.DotNet;

/// <summary>
/// The formatting of the selection (or at the caret), read from iDoc. Character toggles are true only when the whole
/// selection has them; <see cref="Font"/> is empty and <see cref="Size"/> 0 when the selection mixes several.
/// </summary>
public sealed record SelectionFormat
{
    public int SelectionStart { get; init; }
    public int SelectionEnd { get; init; }
    public bool HasSelection => SelectionEnd > SelectionStart;
    public bool Bold { get; init; }
    public bool Italic { get; init; }
    /// <summary>iDoc underline value: 0 none, 1 single, 2 double, 3 words, 4 dotted.</summary>
    public int Underline { get; init; }
    public bool Strike { get; init; }
    public bool Superscript { get; init; }
    public bool Subscript { get; init; }
    public bool AllCaps { get; init; }
    public bool SmallCaps { get; init; }
    public string Font { get; init; } = "";
    public float Size { get; init; }
    /// <summary>ARGB text colour, 0 when mixed.</summary>
    public uint Color { get; init; }
    /// <summary>ARGB highlight, alpha 0 for none, 0 when mixed.</summary>
    public uint Highlight { get; init; }
    /// <summary>0 left, 1 right, 2 centre, 3 justify, 4 distribute (iDoc's Alignment).</summary>
    public int Alignment { get; init; }
    public int IndentLeft { get; init; }
    public int IndentRight { get; init; }
    public int FirstLine { get; init; }
    public int Hanging { get; init; }
    public int SpaceBefore { get; init; }
    public int SpaceAfter { get; init; }
    public int Line { get; init; }
    /// <summary>0 single, 1 one-and-a-half, 2 double, 3 at least, 4 exact, 5 multiple (iDoc's LineRule).</summary>
    public int LineRule { get; init; }
    public bool KeepWithNext { get; init; }
    public bool KeepLines { get; init; }
    public bool PageBreakBefore { get; init; }
    public bool WidowControl { get; init; } = true;
    public string Style { get; init; } = "Normal";
    /// <summary>"none", "bullet" or "number".</summary>
    public string List { get; init; } = "none";
    public int ListLevel { get; init; }
    public bool TrackChanges { get; init; }
    public string ParagraphId { get; init; } = "";
    /// <summary>The table holding the caret, or empty.</summary>
    public string TableId { get; init; } = "";
    public int TableRow { get; init; }
    public int TableColumn { get; init; }
    public int TableRows { get; init; }
    public int TableColumns { get; init; }
    public bool HeaderRow { get; init; }
    public bool InTable => TableId.Length > 0;

    public static readonly SelectionFormat Default = new() { Font = "Aptos", Size = 11, Color = 0xFF000000 };

    public static SelectionFormat Parse(string json)
    {
        if (string.IsNullOrWhiteSpace(json)) return Default;
        try
        {
            using var doc = JsonDocument.Parse(json);
            var r = doc.RootElement;
            return new SelectionFormat
            {
                SelectionStart = I(r, "selectionStart"), SelectionEnd = I(r, "selectionEnd"),
                Bold = B(r, "bold"), Italic = B(r, "italic"), Underline = I(r, "underline"), Strike = B(r, "strike"),
                Superscript = B(r, "superscript"), Subscript = B(r, "subscript"), AllCaps = B(r, "allCaps"), SmallCaps = B(r, "smallCaps"),
                Font = S(r, "font"), Size = F(r, "size"), Color = U(r, "color"), Highlight = U(r, "highlight"),
                Alignment = I(r, "alignment"), IndentLeft = I(r, "indentLeft"), IndentRight = I(r, "indentRight"),
                FirstLine = I(r, "firstLine"), Hanging = I(r, "hanging"), SpaceBefore = I(r, "spaceBefore"), SpaceAfter = I(r, "spaceAfter"),
                Line = I(r, "line"), LineRule = I(r, "lineRule"), KeepWithNext = B(r, "keepWithNext"), KeepLines = B(r, "keepLines"),
                PageBreakBefore = B(r, "pageBreakBefore"), WidowControl = B(r, "widowControl", true),
                Style = S(r, "style", "Normal"), List = S(r, "list", "none"), ListLevel = I(r, "listLevel"), TrackChanges = B(r, "trackChanges"),
                ParagraphId = S(r, "paragraphId"), TableId = S(r, "tableId"), TableRow = I(r, "tableRow"), TableColumn = I(r, "tableColumn"),
                TableRows = I(r, "tableRows"), TableColumns = I(r, "tableColumns"), HeaderRow = B(r, "headerRow")
            };
        }
        catch (JsonException) { return Default; }
    }

    /// <summary>The line spacing as a multiple of single (1.0, 1.15, 1.5, 2.0...), or 0 when it is an exact / at-least value.</summary>
    public double LineMultiple => LineRule switch
    {
        0 => Line > 0 ? Line / 240.0 : 1.0,
        1 => 1.5,
        2 => 2.0,
        5 => Line > 0 ? Line / 240.0 : 1.0,
        _ => 0
    };

    public static int I(JsonElement e, string n) => e.TryGetProperty(n, out var v) && v.ValueKind == JsonValueKind.Number && v.TryGetInt64(out var x) ? (int)Math.Clamp(x, int.MinValue, int.MaxValue) : 0;
    public static uint U(JsonElement e, string n) => e.TryGetProperty(n, out var v) && v.ValueKind == JsonValueKind.Number && v.TryGetUInt32(out var x) ? x : 0;
    public static float F(JsonElement e, string n) => e.TryGetProperty(n, out var v) && v.ValueKind == JsonValueKind.Number ? (float)v.GetDouble() : 0;
    public static bool B(JsonElement e, string n, bool fallback = false) => e.TryGetProperty(n, out var v) ? v.ValueKind == JsonValueKind.True || (v.ValueKind != JsonValueKind.False && fallback) : fallback;
    public static string S(JsonElement e, string n, string fallback = "") => e.TryGetProperty(n, out var v) && v.ValueKind == JsonValueKind.String ? v.GetString() ?? fallback : fallback;
}

/// <summary>A section's page setup. Width and height are the portrait paper size in twips.</summary>
public sealed record PageSetupInfo
{
    public int Width { get; init; } = 12240;
    public int Height { get; init; } = 15840;
    public bool Landscape { get; init; }
    public int Top { get; init; } = 1440;
    public int Bottom { get; init; } = 1440;
    public int Left { get; init; } = 1440;
    public int Right { get; init; } = 1440;
    public int Gutter { get; init; }
    public int Columns { get; init; } = 1;
    public int ColumnSpacing { get; init; } = 720;
    public bool ColumnRule { get; init; }
    public bool MirrorMargins { get; init; }
    public bool DifferentFirstPage { get; init; }
    public bool DifferentOddEven { get; init; }
    /// <summary>0 top, 1 centre, 2 bottom.</summary>
    public int VerticalAlignment { get; init; }

    /// <summary>The page as it lies (landscape swaps width and height).</summary>
    public int PageWidth => Landscape ? Height : Width;
    public int PageHeight => Landscape ? Width : Height;

    public static PageSetupInfo Parse(string json)
    {
        if (string.IsNullOrWhiteSpace(json)) return new PageSetupInfo();
        try
        {
            using var doc = JsonDocument.Parse(json);
            var r = doc.RootElement;
            int I(string n, int fallback) => r.TryGetProperty(n, out var v) && v.ValueKind == JsonValueKind.Number ? v.GetInt32() : fallback;
            return new PageSetupInfo
            {
                Width = I("width", 12240), Height = I("height", 15840), Landscape = SelectionFormat.B(r, "landscape"),
                Top = I("top", 1440), Bottom = I("bottom", 1440), Left = I("left", 1440), Right = I("right", 1440), Gutter = I("gutter", 0),
                Columns = Math.Max(1, I("columns", 1)), ColumnSpacing = I("columnSpacing", 720), ColumnRule = SelectionFormat.B(r, "columnRule"),
                MirrorMargins = SelectionFormat.B(r, "mirrorMargins"), DifferentFirstPage = SelectionFormat.B(r, "differentFirstPage"),
                DifferentOddEven = SelectionFormat.B(r, "differentOddEven"), VerticalAlignment = I("verticalAlignment", 0)
            };
        }
        catch (JsonException) { return new PageSetupInfo(); }
    }
}

public sealed record StyleInfo(string Id, string Name, bool Character, bool Quick)
{
    public static IReadOnlyList<StyleInfo> ParseList(string json)
    {
        var list = new List<StyleInfo>();
        if (string.IsNullOrWhiteSpace(json)) return list;
        try
        {
            using var doc = JsonDocument.Parse(json);
            if (doc.RootElement.ValueKind != JsonValueKind.Array) return list;
            foreach (var e in doc.RootElement.EnumerateArray())
                list.Add(new StyleInfo(SelectionFormat.S(e, "id"), SelectionFormat.S(e, "name"), SelectionFormat.B(e, "character"), SelectionFormat.B(e, "quick")));
        }
        catch (JsonException) { }
        return list;
    }
}

/// <summary>Named paper sizes (portrait, twips).</summary>
public static class PaperSizes
{
    public static readonly (string Name, int Width, int Height)[] All =
    {
        ("Letter (8.5\" Ã— 11\")", 12240, 15840),
        ("Legal (8.5\" Ã— 14\")", 12240, 20160),
        ("Executive (7.25\" Ã— 10.5\")", 10440, 15120),
        ("Tabloid (11\" Ã— 17\")", 15840, 24480),
        ("A3 (297 Ã— 420 mm)", 16838, 23811),
        ("A4 (210 Ã— 297 mm)", 11906, 16838),
        ("A5 (148 Ã— 210 mm)", 8391, 11906),
        ("A6 (105 Ã— 148 mm)", 5953, 8391),
        ("B4 JIS (257 Ã— 364 mm)", 14570, 20636),
        ("B5 JIS (182 Ã— 257 mm)", 10318, 14570),
    };

    /// <summary>The index of the paper matching <paramref name="width"/> Ã— <paramref name="height"/> (within 20 twips), or -1.</summary>
    public static int Find(int width, int height)
    {
        for (var i = 0; i < All.Length; i++)
            if (Math.Abs(All[i].Width - width) <= 20 && Math.Abs(All[i].Height - height) <= 20) return i;
        return -1;
    }

    public static string Describe(int width, int height)
    {
        var i = Find(width, height);
        return i >= 0 ? All[i].Name : $"Custom ({width / 1440.0:0.##}\" Ã— {height / 1440.0:0.##}\")";
    }
}

public sealed record HeadingInfo(int Level, string Style, string Text, int Offset)
{
    public static IReadOnlyList<HeadingInfo> ParseList(string json) => JsonList.Parse(json, e =>
        new HeadingInfo(SelectionFormat.I(e, "level"), SelectionFormat.S(e, "style"), SelectionFormat.S(e, "text"), SelectionFormat.I(e, "offset")));
}

public sealed record CommentInfo(string Id, string Author, string Created, bool Resolved, string Text, int Start, int End)
{
    public static IReadOnlyList<CommentInfo> ParseList(string json) => JsonList.Parse(json, e =>
        new CommentInfo(SelectionFormat.S(e, "id"), SelectionFormat.S(e, "author"), SelectionFormat.S(e, "created"), SelectionFormat.B(e, "resolved"),
            SelectionFormat.S(e, "text"), SelectionFormat.I(e, "start"), SelectionFormat.I(e, "end")));
}

public sealed record BookmarkInfo(string Id, string Name, int Start, int End)
{
    public static IReadOnlyList<BookmarkInfo> ParseList(string json) => JsonList.Parse(json, e =>
        new BookmarkInfo(SelectionFormat.S(e, "id"), SelectionFormat.S(e, "name"), SelectionFormat.I(e, "start"), SelectionFormat.I(e, "end")));
}

/// <summary>A line without text (empty paragraph or empty table cell): where the caret goes when it is there.</summary>
public sealed record EmptyLine(int Page, int Offset, int X, int Y, int Height);

public sealed record CellBorder(int Width, uint Argb) { public bool Visible => Width > 0; }

public sealed record CellBox(int X, int Y, int Width, int Height, uint Shading, CellBorder Top, CellBorder Bottom, CellBorder Left, CellBorder Right);

public sealed record TableBox(string Id, int Page, int X, int Y, int Width, int Height, IReadOnlyList<(bool Header, IReadOnlyList<CellBox> Cells)> Rows)
{
    public IEnumerable<CellBox> Cells => Rows.SelectMany(r => r.Cells);
}

/// <summary>Geometry from the published layout that the display list does not carry (see idoc_session_get_layout_extras_json).</summary>
public sealed class LayoutExtras
{
    public ulong Generation { get; init; }
    public IReadOnlyList<EmptyLine> EmptyLines { get; init; } = Array.Empty<EmptyLine>();
    public IReadOnlyList<TableBox> Tables { get; init; } = Array.Empty<TableBox>();
    public static readonly LayoutExtras Empty = new();

    public static LayoutExtras Parse(string json)
    {
        if (string.IsNullOrWhiteSpace(json)) return Empty;
        try
        {
            using var doc = JsonDocument.Parse(json);
            var r = doc.RootElement;
            var lines = new List<EmptyLine>();
            if (r.TryGetProperty("emptyLines", out var el) && el.ValueKind == JsonValueKind.Array)
                foreach (var e in el.EnumerateArray()) lines.Add(new EmptyLine(SelectionFormat.I(e, "page"), SelectionFormat.I(e, "offset"), SelectionFormat.I(e, "x"), SelectionFormat.I(e, "y"), SelectionFormat.I(e, "height")));
            var tables = new List<TableBox>();
            CellBorder B(JsonElement c, string n)
            {
                if (!c.TryGetProperty(n, out var a) || a.ValueKind != JsonValueKind.Array || a.GetArrayLength() < 2) return new CellBorder(0, 0);
                return new CellBorder(a[0].TryGetInt32(out var w) ? w : 0, a[1].TryGetUInt32(out var col) ? col : 0);
            }
            if (r.TryGetProperty("tables", out var tl) && tl.ValueKind == JsonValueKind.Array)
                foreach (var t in tl.EnumerateArray())
                {
                    var rows = new List<(bool, IReadOnlyList<CellBox>)>();
                    if (t.TryGetProperty("rows", out var rl) && rl.ValueKind == JsonValueKind.Array)
                        foreach (var row in rl.EnumerateArray())
                        {
                            var cells = new List<CellBox>();
                            if (row.TryGetProperty("cells", out var cl) && cl.ValueKind == JsonValueKind.Array)
                                foreach (var c in cl.EnumerateArray())
                                    cells.Add(new CellBox(SelectionFormat.I(c, "x"), SelectionFormat.I(c, "y"), SelectionFormat.I(c, "width"), SelectionFormat.I(c, "height"), SelectionFormat.U(c, "shading"), B(c, "top"), B(c, "bottom"), B(c, "left"), B(c, "right")));
                            rows.Add((SelectionFormat.B(row, "header"), cells));
                        }
                    tables.Add(new TableBox(SelectionFormat.S(t, "id"), SelectionFormat.I(t, "page"), SelectionFormat.I(t, "x"), SelectionFormat.I(t, "y"), SelectionFormat.I(t, "width"), SelectionFormat.I(t, "height"), rows));
                }
            return new LayoutExtras { Generation = (ulong)Math.Max(0, SelectionFormat.I(r, "generation")), EmptyLines = lines, Tables = tables };
        }
        catch (JsonException) { return Empty; }
    }
}

public static class JsonList
{
    public static IReadOnlyList<T> Parse<T>(string json, Func<JsonElement, T> read)
    {
        var list = new List<T>();
        if (string.IsNullOrWhiteSpace(json)) return list;
        try
        {
            using var doc = JsonDocument.Parse(json);
            if (doc.RootElement.ValueKind != JsonValueKind.Array) return list;
            foreach (var e in doc.RootElement.EnumerateArray()) list.Add(read(e));
        }
        catch (JsonException) { }
        return list;
    }
}

public sealed record RevisionInfo(string Id, string Type, string Author, string Date, string Text, int Offset, string Status)
{
    public bool IsPending => Status == "pending";
    public static IReadOnlyList<RevisionInfo> ParseList(string json) => JsonList.Parse(json, e =>
        new RevisionInfo(SelectionFormat.S(e, "id"), SelectionFormat.S(e, "type"), SelectionFormat.S(e, "author"), SelectionFormat.S(e, "date"),
            SelectionFormat.S(e, "text"), SelectionFormat.I(e, "offset"), SelectionFormat.S(e, "status", "pending")));
}
