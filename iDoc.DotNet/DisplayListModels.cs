// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
using System.Buffers.Binary;
using System.Text;

namespace iDoc.DotNet;

/// <summary>
/// Managed transport model for the native authoritative display list. It is a
/// rendering projection only: it contains no document-model ownership and is
/// rebuilt from the native command stream for each published generation.
/// </summary>
public sealed class DisplayListModel
{
    public ulong Generation { get; init; }
    public ulong ContentHash { get; init; }
    public ulong VisualHash { get; init; }
    public List<DisplayPageModel> Pages { get; } = new();
    public List<string> Warnings { get; } = new();

    public static DisplayListModel Parse(ReadOnlySpan<byte> bytes)
    {
        var r = new Reader(bytes);
        if (r.U32() != 0x53444F44u) throw new InvalidDataException("Invalid iWord display-list magic.");
        if (r.U32() != 1) throw new InvalidDataException("Unsupported iWord display-list version.");
        var model = new DisplayListModel { Generation = r.U64(), ContentHash = r.U64(), VisualHash = r.U64() };
        // Order matches idoc::render::serialize_display_list: page count, warning count, warnings, pages.
        var pages = r.Count();
        var warnings = r.Count();
        for (var i = 0; i < warnings; i++) model.Warnings.Add(r.String());
        for (var i = 0; i < pages; i++) model.Pages.Add(ReadPage(ref r));
        // Any leftover bytes mean this reader and the native writer have drifted apart.
        if (r.Remaining != 0)
        {
            var msg = $"iWord display list has {r.Remaining} unread bytes; the managed reader does not match the native format.";
            model.Warnings.Add(msg);
            System.Diagnostics.Debug.WriteLine(msg);
        }
        return model;
    }

    public DocumentLayoutModel ToLayoutProjection()
    {
        var result = new DocumentLayoutModel { Generation = Generation, SnapshotVersion = 3 };
        foreach (var page in Pages)
        {
            var p = new PageLayoutModel { Number = page.Number, Width = page.Width, Height = page.Height };
            var groups = page.Commands.OfType<DisplayTextCommandModel>()
                .GroupBy(c => (c.Paragraph, c.Page, c.Column, c.Bounds.Y))
                .OrderBy(g => g.Key.Y);
            foreach (var group in groups)
            {
                var first = group.First();
                var line = new LineLayoutModel
                {
                    Paragraph = first.Paragraph, Page = page.Number, Column = checked((int)first.Column),
                    X = group.Min(x => x.Bounds.X), Y = group.Key.Y,
                    Height = group.Max(x => x.Bounds.Height), Baseline = group.Max(x => x.Bounds.Height),
                    Rtl = group.Any(x => (x.BidiLevel & 1) != 0)
                };
                foreach (var a in group.OrderBy(x => x.Bounds.X))
                {
                    line.Atoms.Add(new AtomLayoutModel {
                        Run = a.Run, Text = a.SourceText, DisplayText = a.Text,
                        Start = checked((int)a.SourceBegin), End = checked((int)a.SourceEnd),
                        X = a.Bounds.X - line.X, Width = a.Bounds.Width, Size = a.SizePt,
                        Font = a.FontFamily, Bold = a.Bold, Italic = a.Italic, Underline = a.Underline,
                        Strike = a.Strike, AllCaps = a.AllCaps, SmallCaps = a.SmallCaps,
                        BaselineShift = a.BaselineShift, BidiLevel = checked((byte)a.BidiLevel),
                        CharacterSpacing = a.CharacterSpacing, Language = a.Language,
                        Foreground = new[] { (int)a.Foreground.R, (int)a.Foreground.G, (int)a.Foreground.B, (int)a.Foreground.A },
                        Highlight = new[] { (int)a.Highlight.R, (int)a.Highlight.G, (int)a.Highlight.B, (int)a.Highlight.A },
                        ClusterAdvances = a.ClusterAdvances, ClusterSourceEnds = a.ClusterSourceEnds, Link = a.HyperlinkTarget
                    });
                }
                p.Lines.Add(line);
            }
            foreach (var command in page.Commands)
            {
                switch (command)
                {
                    case DisplayImageCommandModel image:
                        p.Lines.Add(new LineLayoutModel { Paragraph = "__image__", Page = page.Number, X = image.Bounds.X, Y = image.Bounds.Y, Height = image.Bounds.Height,
                            Atoms = { new AtomLayoutModel { Image = image.Resource, ImageWidth = image.Bounds.Width, ImageHeight = image.Bounds.Height, X = 0, Width = image.Bounds.Width } } });
                        break;
                    case DisplayObjectCommandModel obj:
                        result.Objects.Add(new ObjectLayoutModel { Id = obj.Id, Page = page.Number, X = obj.Bounds.X, Y = obj.Bounds.Y, Width = obj.Bounds.Width, Height = obj.Bounds.Height, Resource = obj.Resource, Shape = obj.Shape, Wrap = obj.Wrap });
                        break;
                }
            }
            foreach (var d in page.Commands.OfType<DisplayRectCommandModel>()) p.Decorations.Add(new DisplayDecorationModel(d.Bounds, d.Fill, d.Stroke, d.StrokeWidth));
            foreach (var b in page.Commands.OfType<DisplayBorderCommandModel>()) p.Decorations.Add(new DisplayDecorationModel(b.Bounds, b.Color, b.Color, b.Width));
            result.Pages.Add(p);
        }
        result.Warnings.AddRange(Warnings);
        return result;
    }

    private static DisplayPageModel ReadPage(ref Reader r)
    {
        var p = new DisplayPageModel { Number = checked((int)r.U32()), Bounds = r.Rect() };
        var count = r.Count();
        for (var i = 0; i < count; i++)
        {
            var kind = r.U8(); var z = r.U32();
            p.Commands.Add(kind switch
            {
                // Values follow idoc::render::CommandKind:
                // Page, Clip, Text, Image, Rect, Line, Border, Table, Note, Selection, Caret, Object.
                0 => new DisplayPageCommandModel(z, r.U32(), r.U32(), r.String(), r.Rect()),
                1 => new DisplayClipCommandModel(z, r.Rect()),
                2 => ReadText(ref r, z),
                3 => new DisplayImageCommandModel(z, r.String(), r.Rect(), r.U32()),
                4 => new DisplayRectCommandModel(z, r.Rect(), r.Color(), r.Color(), r.U32()),
                5 => new DisplayLineCommandModel(z, r.I32(), r.I32(), r.I32(), r.I32(), r.Color(), r.U32()),
                6 => new DisplayBorderCommandModel(z, r.Rect(), r.Color(), r.U32(), r.U8()),
                7 => new DisplayTableCommandModel(z, r.String(), r.Rect(), r.U32(), r.U32(), r.U32()),
                8 => new DisplayNoteCommandModel(z, r.String(), r.String(), r.Rect(), r.U32(), r.U8(), r.Bool()),
                9 => new DisplaySelectionCommandModel(z, r.Rect(), r.Color()),
                10 => new DisplayCaretCommandModel(z, r.I32(), r.I32(), r.I32(), r.Color()),
                11 => new DisplayObjectCommandModel(z, r.String(), r.String(), r.Rect(), r.U32(), r.U8(), r.I32()),
                _ => throw new InvalidDataException($"Unknown display command kind {kind}.")
            });
        }
        return p;
    }

    private static DisplayTextCommandModel ReadText(ref Reader r, uint z)
    {
        var t = new DisplayTextCommandModel(z) {
            Paragraph = r.String(), Run = r.String(), HyperlinkTarget = r.String(), Text = r.String(), SourceText = r.String(), Bounds = r.Rect(),
            Page = r.U32(), Column = r.U32(), SourceBegin = r.U32(), SourceEnd = r.U32(), SizePt = r.F32(), FontFamily = r.String(),
            Foreground = r.Color(), Highlight = r.Color(), UnderlineColor = r.Color(), CharacterSpacing = r.F32(), BaselineShift = r.I32(), Language = r.String()
        };
        var flags = r.U32(); t.Bold=(flags&1)!=0; t.Italic=(flags&2)!=0; t.Underline=(flags&4)!=0; t.Strike=(flags&8)!=0; t.AllCaps=(flags&16)!=0; t.SmallCaps=(flags&32)!=0;
        t.BidiLevel = r.U8(); t.ClusterAdvances = r.IntArray(); t.ClusterSourceEnds = r.UIntArray();
        t.GlyphRunCount = r.Count();
        for (var i=0;i<t.GlyphRunCount;i++) SkipGlyphRun(ref r);
        return t;
    }

    private static void SkipGlyphRun(ref Reader r)
    {
        _=r.String(); _=r.String(); _=r.U32(); _=r.U8(); _=r.U8(); _=r.F32(); _=r.String(); _=r.U32(); _=r.U64(); _=r.U8(); _=r.U32(); _=r.Bool(); _=r.Bool();
        _=r.U32(); _=r.U32(); _=r.U32(); _=r.U32();
        var f=r.Count(); for(var i=0;i<f;i++){_=r.U32();_=r.U32();}
        var g=r.Count(); for(var i=0;i<g;i++){_=r.U32();_=r.I32();_=r.I32();_=r.I32();}
        var c=r.Count(); for(var i=0;i<c;i++)_=r.U32();
    }

    public readonly record struct DisplayRect(int X, int Y, int Width, int Height);
    public readonly record struct DisplayColor(byte R, byte G, byte B, byte A);

    private ref struct Reader
    {
        private readonly ReadOnlySpan<byte> _data; private int _offset;
        public Reader(ReadOnlySpan<byte> data){_data=data;_offset=0;}
        public byte U8(){Need(1);return _data[_offset++];}
        public uint U32(){Need(4);var v=BinaryPrimitives.ReadUInt32LittleEndian(_data[_offset..]);_offset+=4;return v;}
        public ulong U64(){Need(8);var v=BinaryPrimitives.ReadUInt64LittleEndian(_data[_offset..]);_offset+=8;return v;}
        public int I32()=>unchecked((int)U32());
        public float F32()=>BitConverter.Int32BitsToSingle(I32());
        public bool Bool()=>U8()!=0;
        public int Count(){var n=U32();if(n>10_000_000)throw new InvalidDataException("Display-list count is unreasonable.");return checked((int)n);}
        public string String(){var n=Count();Need(n);var s=Encoding.UTF8.GetString(_data.Slice(_offset,n));_offset+=n;return s;}
        public int Remaining=>_data.Length-_offset;
        public DisplayRect Rect()=>new(I32(),I32(),I32(),I32());
        public DisplayColor Color()=>new(U8(),U8(),U8(),U8());
        public int[] IntArray(){var n=Count();var a=new int[n];for(var i=0;i<n;i++)a[i]=I32();return a;}
        public int[] UIntArray(){var n=Count();var a=new int[n];for(var i=0;i<n;i++)a[i]=checked((int)U32());return a;}
        private void Need(int n){if(n<0||_offset>_data.Length-n)throw new InvalidDataException("Truncated iWord display list.");}
    }
}

public abstract record DisplayCommandModel(uint Z);
public sealed record DisplayPageCommandModel(uint Z,uint Page,uint SectionPage,string Section,DisplayListModel.DisplayRect Bounds):DisplayCommandModel(Z);
public sealed record DisplayImageCommandModel(uint Z,string Resource,DisplayListModel.DisplayRect Bounds,uint Page):DisplayCommandModel(Z);
public sealed record DisplayObjectCommandModel(uint Z,string Id,string Resource,DisplayListModel.DisplayRect Bounds,uint Page,byte Wrap,int Shape):DisplayCommandModel(Z);
public sealed record DisplayRectCommandModel(uint Z,DisplayListModel.DisplayRect Bounds,DisplayListModel.DisplayColor Fill,DisplayListModel.DisplayColor Stroke,uint StrokeWidth):DisplayCommandModel(Z);
public sealed record DisplayLineCommandModel(uint Z,int X1,int Y1,int X2,int Y2,DisplayListModel.DisplayColor Color,uint Width):DisplayCommandModel(Z);
public sealed record DisplayBorderCommandModel(uint Z,DisplayListModel.DisplayRect Bounds,DisplayListModel.DisplayColor Color,uint Width,byte Style):DisplayCommandModel(Z);
public sealed record DisplayClipCommandModel(uint Z,DisplayListModel.DisplayRect Bounds):DisplayCommandModel(Z);
public sealed record DisplayTableCommandModel(uint Z,string Id,DisplayListModel.DisplayRect Bounds,uint Page,uint Fragment,uint NestingDepth):DisplayCommandModel(Z);
public sealed record DisplayNoteCommandModel(uint Z,string Id,string Label,DisplayListModel.DisplayRect Bounds,uint Page,byte Kind,bool Continuation):DisplayCommandModel(Z);
public sealed record DisplaySelectionCommandModel(uint Z,DisplayListModel.DisplayRect Bounds,DisplayListModel.DisplayColor Color):DisplayCommandModel(Z);
public sealed record DisplayCaretCommandModel(uint Z,int X,int Y,int Height,DisplayListModel.DisplayColor Color):DisplayCommandModel(Z);

public sealed record DisplayTextCommandModel : DisplayCommandModel
{
    public DisplayTextCommandModel(uint z):base(z){}
    public string Paragraph {get;set;}=""; public string Run {get;set;}=""; public string HyperlinkTarget {get;set;}=""; public string Text {get;set;}=""; public string SourceText {get;set;}="";
    public DisplayListModel.DisplayRect Bounds {get;set;} public uint Page {get;set;} public uint Column {get;set;} public uint SourceBegin {get;set;} public uint SourceEnd {get;set;}
    public float SizePt {get;set;} public string FontFamily {get;set;}="Aptos"; public DisplayListModel.DisplayColor Foreground {get;set;} public DisplayListModel.DisplayColor Highlight {get;set;} public DisplayListModel.DisplayColor UnderlineColor {get;set;}
    public float CharacterSpacing {get;set;} public int BaselineShift {get;set;} public string Language {get;set;}=""; public uint BidiLevel {get;set;}
    public bool Bold {get;set;} public bool Italic {get;set;} public bool Underline {get;set;} public bool Strike {get;set;} public bool AllCaps {get;set;} public bool SmallCaps {get;set;}
    public int[] ClusterAdvances {get;set;}=Array.Empty<int>(); public int[] ClusterSourceEnds {get;set;}=Array.Empty<int>(); public int GlyphRunCount {get;set;}
}

public sealed class DisplayPageModel
{
    public int Number {get;set;} public DisplayListModel.DisplayRect Bounds {get;set;} public int Width=>Bounds.Width; public int Height=>Bounds.Height;
    public List<DisplayCommandModel> Commands {get;}=new();
}
