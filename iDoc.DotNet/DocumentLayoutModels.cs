// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
using System.Buffers.Binary;
using System.Text;

namespace iDoc.DotNet;

/// <summary>
/// Immutable-ish managed projection of the versioned native IDOC layout
/// snapshot. This is deliberately a binary, typed contract; JSON is retained
/// only as an explicit diagnostics API and is never used by the document
/// surface.
/// </summary>
public sealed class DocumentLayoutModel
{
    public ulong Generation { get; init; }
    public uint SnapshotVersion { get; init; } = 1;
    public List<PageLayoutModel> Pages { get; } = new();
    public List<TableLayoutModel> Tables { get; } = new();
    public List<ObjectLayoutModel> Objects { get; } = new();
    public List<NoteLayoutModel> Notes { get; } = new();
    public List<string> Warnings { get; } = new();

    public static DocumentLayoutModel Parse(ReadOnlySpan<byte> bytes)
    {
        var r = new SnapshotReader(bytes);
        if (r.U32() != 0x53444F49u) throw new InvalidDataException("Invalid iWord layout snapshot magic.");
        var version = r.U32();
        if (version != 1 && version != 2) throw new InvalidDataException($"Unsupported iWord layout snapshot version: {version}.");
        var model = new DocumentLayoutModel { Generation = r.U64(), SnapshotVersion = version };
        var pageCount = r.Count();
        var warningCount = r.Count();
        var objectCount = r.Count();
        for (var i = 0; i < pageCount; i++) model.Pages.Add(ReadPage(ref r, model));
        for (var i = 0; i < objectCount; i++) model.Objects.Add(ReadObject(ref r));
        for (var i = 0; i < warningCount; i++) model.Warnings.Add(r.String());
        return model;
    }

    private static PageLayoutModel ReadPage(ref SnapshotReader r, DocumentLayoutModel model)
    {
        var p = new PageLayoutModel {
            Number = checked((int)r.U32()),
            SectionPageNumber = checked((int)r.U32()),
            Section = r.String(), Width = checked((int)r.U32()), Height = checked((int)r.U32())
        };
        p.Margins.Left = r.I32(); p.Margins.Top = r.I32(); p.Margins.Right = r.I32(); p.Margins.Bottom = r.I32();
        p.Columns = checked((int)r.U32()); p.ColumnSpacing = checked((int)r.U32());
        ReadLines(ref r, p.Headers, model.SnapshotVersion);
        ReadLines(ref r, p.Lines, model.SnapshotVersion);
        ReadLines(ref r, p.Footers, model.SnapshotVersion);
        var tableCount = r.Count();
        for (var i = 0; i < tableCount; i++) {
            var t = ReadTable(ref r, p.Number, model.SnapshotVersion);
            p.Tables.Add(t); model.Tables.Add(t);
        }
        var noteCount = r.Count();
        for (var i = 0; i < noteCount; i++) {
            var n = new NoteLayoutModel {
                Id = r.String(), Kind = r.U8(), X = checked((int)r.U32()), Y = checked((int)r.U32()),
                Width = checked((int)r.U32()), Page = checked((int)r.U32()), Continuation = r.Bool(), Label = r.String()
            };
            var line = ReadLine(ref r, model.SnapshotVersion); n.Paragraph = line.Paragraph; n.Text = string.Concat(line.Atoms.Select(a => a.Text));
            n.Height = line.Height; model.Notes.Add(n); p.Notes.Add(n);
        }
        return p;
    }

    private static void ReadLines(ref SnapshotReader r, List<LineLayoutModel> destination, uint version)
    {
        var count = r.Count();
        for (var i = 0; i < count; i++) destination.Add(ReadLine(ref r, version));
    }

    private static LineLayoutModel ReadLine(ref SnapshotReader r, uint version)
    {
        var l = new LineLayoutModel {
            Paragraph = r.String(), Page = checked((int)r.U32()), Column = checked((int)r.U32()),
            X = checked((int)r.U32()), Y = checked((int)r.U32()), Height = checked((int)r.U32()),
            Baseline = checked((int)r.U32()), Rtl = r.Bool(), LeadingIndent = checked((int)r.U32()), LineStartOffset = checked((int)r.U32())
        };
        var count = r.Count();
        for (var i = 0; i < count; i++) {
            var a = new AtomLayoutModel {
                Run = r.String(), Text = r.String(), DisplayText = r.String(), Width = checked((int)r.U32()), Start = checked((int)r.U32()), End = checked((int)r.U32()), X = checked((int)r.U32()),
                Size = r.F32(), Font = r.String(),
            };
            _ = r.U32(); _ = r.U32(); // foreground/highlight; the native renderer owns actual color presentation.
            a.Underline = r.U8() != 0; a.Bold = r.Bool(); a.Italic = r.Bool(); a.Strike = r.Bool(); a.AllCaps = r.Bool(); a.SmallCaps = r.Bool();
            a.Tab = r.Bool(); a.Image = r.String(); a.ImageWidth = checked((int)r.U32()); a.ImageHeight = checked((int)r.U32());
            a.Note = r.String(); a.NoteKind = r.U8(); a.IsField = r.Bool(); a.FieldId = r.String();
            a.BaselineShift = r.I32(); a.BidiLevel = r.U8(); a.CharacterSpacing = r.F32();
            var advances = r.Count();
            a.ClusterAdvances = new int[advances];
            for (var j = 0; j < advances; j++) a.ClusterAdvances[j] = r.I32();
            var ends = r.Count();
            a.ClusterSourceEnds = new int[ends];
            for (var j = 0; j < ends; j++) a.ClusterSourceEnds[j] = checked((int)r.U32());
            if (version >= 2) {
                a.Language = r.String();
                var runCount = r.Count();
                for (var ri = 0; ri < runCount; ri++) {
                    var gr = new GlyphRunModel {
                        Family = r.String(),
                        FaceName = r.String(),
                        Weight = checked((int)r.U32()),
                        Style = r.U8(),
                        Stretch = r.U8(),
                        SizePt = r.F32(),
                        Locale = r.String(),
                        FaceIndex = checked((int)r.U32()),
                        FaceHash = r.U64(),
                        BidiLevel = r.U8(),
                        Script = checked((int)r.U32()),
                        IsRtl = r.Bool(),
                        IsSideways = r.Bool(),
                        SourceBegin = checked((int)r.U32()),
                        SourceEnd = checked((int)r.U32()),
                        DisplayBegin = checked((int)r.U32()),
                        DisplayEnd = checked((int)r.U32()),
                    };
                    var glyphCount = r.Count();
                    gr.Glyphs = new GlyphModel[glyphCount];
                    for (var gi = 0; gi < glyphCount; gi++) {
                        gr.Glyphs[gi] = new GlyphModel {
                            GlyphId = checked((int)r.U32()),
                            AdvanceTwips = r.I32(),
                            OffsetXTwips = r.I32(),
                            OffsetYTwips = r.I32(),
                        };
                    }
                    var mapCount = r.Count();
                    gr.ClusterMap = new int[mapCount];
                    for (var mi = 0; mi < mapCount; mi++) gr.ClusterMap[mi] = checked((int)r.U32());
                    a.GlyphRuns.Add(gr);
                }
            }
            l.Atoms.Add(a);
        }
        return l;
    }

    private static TableLayoutModel ReadTable(ref SnapshotReader r, int page, uint version)
    {
        var t = new TableLayoutModel {
            Id = r.String(), Page = page, X = checked((int)r.U32()), Y = checked((int)r.U32()), Width = checked((int)r.U32()), Height = checked((int)r.U32()),
            Fragment = checked((int)r.U32()), Continued = r.Bool(), ContinuesAfter = r.Bool()
        };
        var rows = r.Count();
        for (var i = 0; i < rows; i++) {
            var row = new TableRowLayoutModel { Id = r.String(), Y = checked((int)r.U32()), Height = checked((int)r.U32()), Header = r.Bool(), Continuation = r.Bool() };
            var cells = r.Count();
            for (var j = 0; j < cells; j++) {
                var c = new TableCellLayoutModel { Id = r.String(), X = checked((int)r.U32()), Y = checked((int)r.U32()), Width = checked((int)r.U32()), Height = checked((int)r.U32()), VerticalAlign = r.U8() };
                if (r.Bool()) c.Shading = new[] { (int)(r.U8()), (int)(r.U8()), (int)(r.U8()), (int)(r.U8()) };
                if (r.Bool()) c.Borders = new TableBordersModel { Top = ReadBorder(ref r), Bottom = ReadBorder(ref r), Left = ReadBorder(ref r), Right = ReadBorder(ref r), InsideH = ReadBorder(ref r), InsideV = ReadBorder(ref r) };
                ReadLines(ref r, c.Lines, version); row.Cells.Add(c);
            }
            t.Rows.Add(row);
        }
        return t;
    }

    private static TableBorderModel ReadBorder(ref SnapshotReader r) => new() { Style = r.U8(), Width = checked((int)r.U32()), Space = checked((int)r.U32()), R = r.U8(), G = r.U8(), B = r.U8(), A = r.U8() };

    private static ObjectLayoutModel ReadObject(ref SnapshotReader r) => new() {
        Id = r.String(), Page = checked((int)r.U32()), X = r.I32(), Y = r.I32(), Width = checked((int)r.U32()), Height = checked((int)r.U32()), Resource = r.String(), Shape = r.I32(), Wrap = r.U8()
    };

    private ref struct SnapshotReader
    {
        private readonly ReadOnlySpan<byte> _data; private int _offset;
        public SnapshotReader(ReadOnlySpan<byte> data) { _data = data; _offset = 0; }
        public byte U8() { Need(1); return _data[_offset++]; }
        public uint U32() { Need(4); var v = BinaryPrimitives.ReadUInt32LittleEndian(_data[_offset..]); _offset += 4; return v; }
        public ulong U64() { Need(8); var v = BinaryPrimitives.ReadUInt64LittleEndian(_data[_offset..]); _offset += 8; return v; }
        public int I32() => unchecked((int)U32());
        public float F32() => BitConverter.Int32BitsToSingle(I32());
        public bool Bool() => U8() != 0;
        public int Count() { var n = U32(); if (n > 10_000_000) throw new InvalidDataException("Layout snapshot count is unreasonable."); return checked((int)n); }
        public string String() { var n = Count(); Need(n); var s = Encoding.UTF8.GetString(_data.Slice(_offset, n)); _offset += n; return s; }
        private void Need(int n) { if (n < 0 || _offset > _data.Length - n) throw new InvalidDataException("Truncated iWord layout snapshot."); }
    }
}

public sealed class PageLayoutModel
{
    public int Number { get; set; }
    public int SectionPageNumber { get; set; }
    public string Section { get; set; } = "";
    public int Width { get; set; }
    public int Height { get; set; }
    public int Columns { get; set; } = 1;
    public int ColumnSpacing { get; set; }
    public PageMargins Margins { get; set; } = new();
    public List<LineLayoutModel> Headers { get; } = new();
    public List<LineLayoutModel> Lines { get; } = new();
    public List<LineLayoutModel> Footers { get; } = new();
    public List<TableLayoutModel> Tables { get; } = new();
    public List<NoteLayoutModel> Notes { get; } = new();
    public List<DisplayDecorationModel> Decorations { get; } = new();
}

public sealed class PageMargins { public int Left { get; set; } public int Top { get; set; } public int Right { get; set; } public int Bottom { get; set; } }
public sealed class LineLayoutModel
{
    public string Paragraph { get; set; } = ""; public int Page { get; set; } public int Column { get; set; } public int X { get; set; } public int Y { get; set; }
    public int Height { get; set; } public int Baseline { get; set; } public bool Rtl { get; set; } public int LeadingIndent { get; set; } public int LineStartOffset { get; set; }
    public List<AtomLayoutModel> Atoms { get; } = new();
}
public sealed class AtomLayoutModel
{
    public string Run { get; set; } = ""; public string Text { get; set; } = ""; public string DisplayText { get; set; } = ""; public int Start { get; set; } public int End { get; set; } public int X { get; set; } public int Width { get; set; }
    public float Size { get; set; } public string Font { get; set; } = "Aptos"; public bool Bold { get; set; } public bool Italic { get; set; } public bool Underline { get; set; } public bool Strike { get; set; } public bool AllCaps { get; set; } public bool SmallCaps { get; set; } public bool Tab { get; set; }
    public string Image { get; set; } = ""; public int ImageWidth { get; set; } public int ImageHeight { get; set; } public string Note { get; set; } = ""; public int NoteKind { get; set; } = -1; public bool IsField { get; set; } public string FieldId { get; set; } = "";
    public int BaselineShift { get; set; } public byte BidiLevel { get; set; } public float CharacterSpacing { get; set; }
    /// <summary>Hyperlink target when the run is part of a link (Ctrl+click opens it).</summary>
    public string Link { get; set; } = "";
    public int[] Foreground { get; set; } = new[] { 32, 32, 32, 255 };
    public int[] Highlight { get; set; } = Array.Empty<int>();
    // Wave 20 snapshot v2
    public string Language { get; set; } = "";
    public int[] ClusterAdvances { get; set; } = Array.Empty<int>();
    public int[] ClusterSourceEnds { get; set; } = Array.Empty<int>();
    public List<GlyphRunModel> GlyphRuns { get; } = new();
}

public sealed class GlyphRunModel
{
    public string Family { get; set; } = "";
    public string FaceName { get; set; } = "";
    public int Weight { get; set; } = 400;
    public byte Style { get; set; }
    public byte Stretch { get; set; } = 5;
    public float SizePt { get; set; } = 11f;
    public string Locale { get; set; } = "en-US";
    public int FaceIndex { get; set; }
    public ulong FaceHash { get; set; }
    public byte BidiLevel { get; set; }
    public int Script { get; set; }
    public bool IsRtl { get; set; }
    public bool IsSideways { get; set; }
    public int SourceBegin { get; set; }
    public int SourceEnd { get; set; }
    public int DisplayBegin { get; set; }
    public int DisplayEnd { get; set; }
    public GlyphModel[] Glyphs { get; set; } = Array.Empty<GlyphModel>();
    public int[] ClusterMap { get; set; } = Array.Empty<int>();
}

public sealed class GlyphModel
{
    public int GlyphId { get; set; }
    public int AdvanceTwips { get; set; }
    public int OffsetXTwips { get; set; }
    public int OffsetYTwips { get; set; }
}
public sealed class TableLayoutModel { public string Id { get; set; } = ""; public int Page { get; set; } public int X { get; set; } public int Y { get; set; } public int Width { get; set; } public int Height { get; set; } public int Fragment { get; set; } public bool Continued { get; set; } public bool ContinuesAfter { get; set; } public List<TableRowLayoutModel> Rows { get; } = new(); }
public sealed class TableRowLayoutModel { public string Id { get; set; } = ""; public bool Header { get; set; } public bool Continuation { get; set; } public int X { get; set; } public int Y { get; set; } public int Height { get; set; } public List<TableCellLayoutModel> Cells { get; } = new(); }
public sealed class TableCellLayoutModel { public string Id { get; set; } = ""; public int X { get; set; } public int Y { get; set; } public int Width { get; set; } public int Height { get; set; } public int VerticalAlign { get; set; } public int[] Shading { get; set; } = Array.Empty<int>(); public TableBordersModel Borders { get; set; } = new(); public List<LineLayoutModel> Lines { get; } = new(); }
public sealed class TableBordersModel { public TableBorderModel Top { get; set; } = new(); public TableBorderModel Bottom { get; set; } = new(); public TableBorderModel Left { get; set; } = new(); public TableBorderModel Right { get; set; } = new(); public TableBorderModel InsideH { get; set; } = new(); public TableBorderModel InsideV { get; set; } = new(); }
public sealed class TableBorderModel { public int Style { get; set; } public int Width { get; set; } public int Space { get; set; } public int R { get; set; } public int G { get; set; } public int B { get; set; } public int A { get; set; } }
public sealed class ObjectLayoutModel { public string Id { get; set; } = ""; public int Page { get; set; } public int X { get; set; } public int Y { get; set; } public int Width { get; set; } public int Height { get; set; } public string Resource { get; set; } = ""; public int Shape { get; set; } = -1; public int Wrap { get; set; } }
public sealed class NoteLayoutModel { public string Id { get; set; } = ""; public int Kind { get; set; } public int Page { get; set; } public int X { get; set; } public int Y { get; set; } public int Width { get; set; } public int Height { get; set; } public bool Continuation { get; set; } public string Label { get; set; } = ""; public string Paragraph { get; set; } = ""; public string Text { get; set; } = ""; }

public sealed record DisplayDecorationModel(DisplayListModel.DisplayRect Bounds, DisplayListModel.DisplayColor Fill, DisplayListModel.DisplayColor Stroke, uint StrokeWidth);
