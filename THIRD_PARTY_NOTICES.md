# Third-party notices for iDoc

iDoc is Copyright (c) 2026 Luminiz Technologies Limited and licensed under the Luminiz Open Enhancement Licence,
version 1.0 or any later version (see `LICENSE`). It contains or links the following third-party material.

## English hyphenation patterns

`modules/typography/src/layout/hyphenation_data_en.cpp` is generated from the TeX hyphenation patterns of the
hyph-utf8 project (https://www.hyphenation.org).

### US English (hyph-en-us, from ushyphmax.tex)

    Copyright (C) 1990, 2004, 2005 Gerard D.C. Kuiken.
    Copying and distribution of this file, with or without modification, are permitted in any medium without
    royalty provided the copyright notice and this notice are preserved.

The patterns include the plain TeX hyphenation tables by Donald E. Knuth, and the hyphenation exceptions from
TUGboat:

    Copyright 2007 TeX Users Group. You may freely use, modify and/or distribute this file.

### British English (hyph-en-gb)

    Copyright (C) 1992, 1996, 2005, 2016 Dominik Wujastyk, Graham Toal

    
    Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
    associated documentation files (the "Software"), to deal in the Software without restriction, including
    without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
    copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the
    following conditions:
    
    The above copyright notice and this permission notice shall be included in all copies or substantial
    portions of the Software.
    
    THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT
    LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO
    EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
    IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE
    USE OR OTHER DEALINGS IN THE SOFTWARE.

## Zstandard

iDoc's container compression links the Zstandard library (https://github.com/facebook/zstd), which is not
included in this repository. Zstandard is Copyright (c) Meta Platforms, Inc. and affiliates, and is used under
the BSD 3-Clause License. Programs that ship iDoc must include that licence with their binaries.
