// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/model/theme.hpp"
#include <cstdint>
#include <vector>
namespace idoc::model {
enum class BorderStyle:uint8_t{kNone=0,kSingle=1,kDouble=2,kDotted=3,kDashed=4,kThick=5,kHairline=6};
struct BorderLine { BorderStyle style=BorderStyle::kNone; uint32_t width_twips=0; uint32_t space_twips=0; Color color{}; bool operator==(const BorderLine&o)const{return style==o.style&&width_twips==o.width_twips&&space_twips==o.space_twips&&color==o.color;} };
struct BorderSet { BorderLine top{},bottom{},left{},right{},inside_horizontal{},inside_vertical{}; bool operator==(const BorderSet&o)const{return top==o.top&&bottom==o.bottom&&left==o.left&&right==o.right&&inside_horizontal==o.inside_horizontal&&inside_vertical==o.inside_vertical;} };
enum class ShadingPattern:uint8_t{kClear=0,kSolid=1,kPct5=2,kPct10=3,kPct20=4,kPct25=5,kPct50=6,kPct75=7,kDiagCross=8};
struct Shading { Color fill{},pattern_color{}; ShadingPattern pattern=ShadingPattern::kClear; bool operator==(const Shading&o)const{return fill==o.fill&&pattern_color==o.pattern_color&&pattern==o.pattern;} };
enum class TabAlignment:uint8_t{kLeft=0,kCenter=1,kRight=2,kDecimal=3,kBar=4}; enum class TabLeader:uint8_t{kNone=0,kDots=1,kDashes=2,kUnderline=3};
struct TabStop { int32_t position_twips=0; TabAlignment alignment=TabAlignment::kLeft; TabLeader leader=TabLeader::kNone; bool operator==(const TabStop&o)const{return position_twips==o.position_twips&&alignment==o.alignment&&leader==o.leader;} };
}
