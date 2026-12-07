// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/model/paragraph.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
namespace idoc::model {
enum class NumberFormat:uint8_t{kDecimal=0,kUpperRoman=1,kLowerRoman=2,kUpperLetter=3,kLowerLetter=4,kBullet=5,kOrdinal=6,kCardinalText=7,kOrdinalText=8,kHex=9,kChicago=10,kImage=11,kNone=255};
struct RestartRule { enum class Kind:uint8_t{kContinuous=0,kRestartEachSection=1,kRestartAfterHigherLevel=2}; Kind kind=Kind::kContinuous; std::optional<int32_t> level_index; bool operator==(const RestartRule&o)const{return kind==o.kind&&level_index==o.level_index;} };
constexpr size_t kNumberingLevelCount=9;
struct ResourceRef{std::string resource_id; bool operator==(const ResourceRef&o)const{return resource_id==o.resource_id;}};
struct LevelDefinition { int32_t level=0; NumberFormat format=NumberFormat::kDecimal; std::string text_pattern; std::optional<uint32_t> bullet_glyph; std::optional<ResourceRef> bullet_image; Alignment alignment=Alignment::kLeft; Indent indent{}; std::optional<RunProperties> number_run_props; int32_t start_at=1; RestartRule restart_rule{}; bool operator==(const LevelDefinition&o)const{return level==o.level&&format==o.format&&text_pattern==o.text_pattern&&bullet_glyph==o.bullet_glyph&&bullet_image==o.bullet_image&&alignment==o.alignment&&indent==o.indent&&number_run_props==o.number_run_props&&start_at==o.start_at&&restart_rule==o.restart_rule;} };
struct AbstractNum { std::string abstract_num_id; std::array<LevelDefinition,kNumberingLevelCount> levels{}; bool operator==(const AbstractNum&o)const{return abstract_num_id==o.abstract_num_id&&levels==o.levels;} };
struct LevelOverride { int32_t level=0; std::optional<int32_t> start_at; bool operator==(const LevelOverride&o)const{return level==o.level&&start_at==o.start_at;} };
struct NumberingInstance { std::string instance_id; std::string abstract_num_id; std::optional<std::vector<LevelOverride>> overrides; bool operator==(const NumberingInstance&o)const{return instance_id==o.instance_id&&abstract_num_id==o.abstract_num_id&&overrides==o.overrides;} };
struct NumberingDefinitions { std::vector<AbstractNum> abstract_nums; std::vector<NumberingInstance> instances; bool operator==(const NumberingDefinitions&o)const{return abstract_nums==o.abstract_nums&&instances==o.instances;} };
}
