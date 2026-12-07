// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/model/story.hpp"
#include <cstdint>
#include <cstddef>
#include <optional>
#include <string>
namespace idoc::model {
enum class PositionAffinity:uint8_t{kUpstream=0,kDownstream=1};
struct DocumentPosition { StoryLocation story; static DocumentPosition paragraph_start(const StoryLocation&s,const std::string&p){return {s,p,std::nullopt,0,PositionAffinity::kDownstream};} static DocumentPosition paragraph_end(const StoryLocation&s,const std::string&p,std::size_t n=0){return {s,p,std::nullopt,n,PositionAffinity::kUpstream};} static DocumentPosition in_run(const StoryLocation&s,const std::string&p,const std::string&r,std::size_t off=0,PositionAffinity a=PositionAffinity::kDownstream){return {s,p,r,off,a};} std::string paragraph_id; std::optional<std::string> run_id; std::size_t offset=0; PositionAffinity affinity=PositionAffinity::kDownstream; bool operator==(const DocumentPosition&o)const{return story==o.story&&paragraph_id==o.paragraph_id&&run_id==o.run_id&&offset==o.offset&&affinity==o.affinity;} bool operator!=(const DocumentPosition&o)const{return !(*this==o);} };
struct DocumentSelection { DocumentPosition anchor{},active{}; };
struct NormalizedSelection { DocumentPosition start{},end{}; bool forward=true; bool collapsed()const{return start==end;} };
struct DocumentCursor { DocumentPosition position{}; std::optional<DocumentPosition> anchor; bool has_selection()const{return anchor.has_value()&&*anchor!=position;} DocumentSelection selection()const{return {anchor.value_or(position),position};} void set_position(const DocumentPosition&p){position=p;anchor.reset();} void extend_to(const DocumentPosition&p){if(!anchor)anchor=position;position=p;} };
}
