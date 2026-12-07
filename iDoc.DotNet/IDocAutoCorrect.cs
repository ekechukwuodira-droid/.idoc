// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
using System;
using System.Text;

namespace iDoc.DotNet;

/// <summary>Thin binding to the shared iDoc autocorrect rule tables (all iSuite apps use the same native module).</summary>
public static class IDocAutoCorrect
{
    /// <summary>Returns the replacement for a bare typed word, or null when nothing applies (or the native module is unavailable).</summary>
    public static string? TryCorrect(string language, string word)
    {
        if (string.IsNullOrEmpty(word)) return null;
        try
        {
            var buf = new byte[128];
            var rc = NativeDocument.NativeMethods.idoc_autocorrect_word(language, word, buf, (uint)buf.Length, out var needed);
            if (rc != 0) return null;
            return Encoding.UTF8.GetString(buf, 0, (int)needed - 1);
        }
        catch (DllNotFoundException) { return null; }
        catch (EntryPointNotFoundException) { return null; }
    }
}
