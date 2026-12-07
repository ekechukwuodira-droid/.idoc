// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include <cstdint>
namespace idoc::model { struct Size2D { uint32_t width=0,height=0; bool operator==(const Size2D&o)const{return width==o.width&&height==o.height;} }; }
