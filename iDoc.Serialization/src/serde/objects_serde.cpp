// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/serde/objects_serde.hpp"
#include "idoc/container/tlv.hpp"
#include "idoc/container/byteorder.hpp"
#include "idoc/serde/common_serde.hpp"

namespace idoc::serde {
namespace rt { constexpr uint32_t kObject=1; }
namespace f { constexpr uint32_t id=1,type=2,res=3,shape=4,text=5,anchor=6,pos=7,size=8,wrap=9,fill=10,line=11,lw=12,alt=13,locked=14,hidden=15; }
static std::vector<uint8_t> u8(uint8_t v){return {v};}
static std::vector<uint8_t> b(bool v){return {static_cast<uint8_t>(v)};}
static std::vector<uint8_t> color(const model::Color& c){return {c.r,c.g,c.b,c.a};}
static model::Color decode_color(const std::vector<uint8_t>& p){return p.size()>=4?model::Color{p[0],p[1],p[2],p[3]}:model::Color{};}
static std::vector<uint8_t> encode_obj(const model::DocumentObject& o){
 std::vector<uint8_t> out;
 auto str=[&](uint32_t id,const std::string& s){std::vector<uint8_t> p;byteorder::write_string(p,s);tlv::write_record(out,id,kObjectsSchemaVersion,p);};
 str(f::id,o.object_id); tlv::write_record(out,f::type,kObjectsSchemaVersion,u8(static_cast<uint8_t>(o.type)));
 if (o.resource_id) str(f::res, *o.resource_id);
 if (o.shape_type) tlv::write_record(out, f::shape, kObjectsSchemaVersion, u8(static_cast<uint8_t>(*o.shape_type)));
 if (o.text) str(f::text, *o.text);
 str(f::anchor, o.anchor_paragraph_id);
 {std::vector<uint8_t> p;byteorder::write_u8(p,static_cast<uint8_t>(o.position.horizontal_anchor));byteorder::write_u8(p,static_cast<uint8_t>(o.position.vertical_anchor));byteorder::write_u32(p,static_cast<uint32_t>(o.position.x_twips));byteorder::write_u32(p,static_cast<uint32_t>(o.position.y_twips));byteorder::write_u32(p,static_cast<uint32_t>(o.position.rotation_tenths_degree));tlv::write_record(out,f::pos,kObjectsSchemaVersion,p);}
 {std::vector<uint8_t> p;byteorder::write_u32(p,o.size.width_twips);byteorder::write_u32(p,o.size.height_twips);byteorder::write_u8(p,o.size.lock_aspect_ratio?1:0);tlv::write_record(out,f::size,kObjectsSchemaVersion,p);}
 tlv::write_record(out,f::wrap,kObjectsSchemaVersion,u8(static_cast<uint8_t>(o.wrap))); if(o.fill)tlv::write_record(out,f::fill,kObjectsSchemaVersion,color(*o.fill)); if(o.line)tlv::write_record(out,f::line,kObjectsSchemaVersion,color(*o.line));
 {std::vector<uint8_t> p;byteorder::write_u32(p,o.line_width_eighth_pt);tlv::write_record(out,f::lw,kObjectsSchemaVersion,p);} if(o.alt_text)str(f::alt,*o.alt_text); tlv::write_record(out,f::locked,kObjectsSchemaVersion,b(o.locked)); tlv::write_record(out,f::hidden,kObjectsSchemaVersion,b(o.hidden)); return out;
}
static model::DocumentObject decode_obj(const std::vector<uint8_t>& payload){model::DocumentObject o;for(const auto&r:tlv::parse_records(payload)){byteorder::Reader br(r.payload);switch(r.header.type_id){case f::id:o.object_id=br.read_string();break;case f::type:o.type=static_cast<model::ObjectType>(br.read_u8());break;case f::res:o.resource_id=br.read_string();break;case f::shape:o.shape_type=static_cast<model::ShapeType>(br.read_u8());break;case f::text:o.text=br.read_string();break;case f::anchor:o.anchor_paragraph_id=br.read_string();break;case f::pos:o.position.horizontal_anchor=static_cast<model::HorizontalAnchor>(br.read_u8());o.position.vertical_anchor=static_cast<model::VerticalAnchor>(br.read_u8());o.position.x_twips=static_cast<int32_t>(br.read_u32());o.position.y_twips=static_cast<int32_t>(br.read_u32());o.position.rotation_tenths_degree=static_cast<int32_t>(br.read_u32());break;case f::size:o.size.width_twips=br.read_u32();o.size.height_twips=br.read_u32();o.size.lock_aspect_ratio=br.read_u8()!=0;break;case f::wrap:o.wrap=static_cast<model::WrapMode>(br.read_u8());break;case f::fill:o.fill=decode_color(r.payload);break;case f::line:o.line=decode_color(r.payload);break;case f::lw:o.line_width_eighth_pt=br.read_u32();break;case f::alt:o.alt_text=br.read_string();break;case f::locked:o.locked=br.read_u8()!=0;break;case f::hidden:o.hidden=br.read_u8()!=0;break;default:break;}}return o;}
std::vector<uint8_t> serialize_objects(const model::DocumentObjects& objects){std::vector<uint8_t> out;for(const auto&o:objects.objects)tlv::write_record(out,rt::kObject,kObjectsSchemaVersion,encode_obj(o));return out;}
model::DocumentObjects deserialize_objects(const std::vector<uint8_t>& payload){model::DocumentObjects out;for(const auto&r:tlv::parse_records(payload))if(r.header.type_id==rt::kObject)out.objects.push_back(decode_obj(r.payload));return out;}
}
