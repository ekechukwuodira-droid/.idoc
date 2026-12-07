// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/container/container_reader.hpp"
#include "idoc/container/byteorder.hpp"
#include "idoc/container/compression.hpp"
#include "idoc/container/crc64.hpp"
#include "idoc/container/tlv.hpp"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <unordered_set>
namespace idoc { namespace {
bool add_overflows(uint64_t a,uint64_t b){return b>std::numeric_limits<uint64_t>::max()-a;}
bool range_inside(uint64_t start,uint64_t length,uint64_t limit){return start<=limit&&!add_overflows(start,length)&&start+length<=limit;}
IntegrityReport validate_parts(const FileHeader& h,const Manifest& m,const BlockDirectory& d,const std::vector<uint8_t>& bytes,bool checksum,bool deep){
    IntegrityReport r; r.checksum_valid=checksum; r.header_valid=h.has_valid_magic()&&h.format_major==kFormatMajor; r.manifest_valid=true;r.directory_valid=true;r.blocks_valid=true;r.resources_valid=true;
    const uint64_t lim=bytes.size()>=8?bytes.size()-8:0;
    if(!r.header_valid)r.error("HEADER_VERSION","Unsupported or invalid IDOC header");
    if(!checksum)r.error("CHECKSUM","Trailing CRC64 does not match file contents");
    if(h.file_length!=0&&h.file_length!=bytes.size())r.error("FILE_LENGTH","Header file_length does not match actual file length");
    if(h.manifest_offset!=kFileHeaderSize)r.error("MANIFEST_OFFSET","Manifest does not begin immediately after the fixed header");
    if(!range_inside(h.manifest_offset,h.manifest_length,lim)){r.error("MANIFEST_BOUNDS","Manifest extends outside the file");r.manifest_valid=false;}
    if(h.manifest_offset>lim||h.manifest_length>lim-h.manifest_offset||h.block_directory_offset<h.manifest_offset+h.manifest_length||h.block_directory_offset>h.resource_area_offset||h.resource_area_offset>lim){r.error("AREA_BOUNDS","Block-directory/resource-area offsets are invalid");r.directory_valid=false;r.resources_valid=false;}
    if(m.format_version.empty()){r.error("MANIFEST_VERSION","Manifest format_version is empty");r.manifest_valid=false;}
    if(m.format_version.rfind("1.",0)!=0)r.warning("MANIFEST_VERSION_MISMATCH","Manifest version is newer or from a different minor format generation");
    std::unordered_set<uint32_t> ids;
    constexpr uint64_t kDirectoryHeaderSize = 4;
    constexpr uint64_t kDirectoryEntrySize = 4 + 4 + 2 + 8 + 8 + 1;
    const uint64_t directory_bytes =
        kDirectoryHeaderSize + static_cast<uint64_t>(d.entries.size()) * kDirectoryEntrySize;
    uint64_t directory_end = 0;
    if (add_overflows(h.block_directory_offset, directory_bytes)) {
        r.error("DIRECTORY_BOUNDS", "Block-directory offset/size overflows uint64");
        r.directory_valid = false;
    } else {
        directory_end = h.block_directory_offset + directory_bytes;
    }
    uint64_t previous_end = directory_end;
    for (size_t index = 0; index < d.entries.size(); ++index) {
        const auto& e = d.entries[index];
        if (!ids.insert(e.id).second) {
            r.error("DUPLICATE_BLOCK_ID", "Block directory contains duplicate block id",
                    e.id, e.type_id);
            r.directory_valid = false;
        }
        if (e.id != index) {
            r.error("BLOCK_ID_SEQUENCE", "Block directory ids must be contiguous and zero-based",
                    e.id, e.type_id);
            r.directory_valid = false;
        }
        if (!range_inside(e.offset, e.length, h.resource_area_offset)) {
            r.error("BLOCK_BOUNDS", "Block lies outside the logical block area",
                    e.id, e.type_id);
            r.directory_valid = false;
            r.blocks_valid = false;
        }
        if (e.length < tlv::kHeaderSize) {
            r.error("BLOCK_TOO_SHORT", "Block is shorter than a TLV header",
                    e.id, e.type_id);
            r.blocks_valid = false;
        }
        if (e.offset != previous_end) {
            r.error("BLOCK_LAYOUT_GAP", "Logical blocks must be contiguous with no gaps or overlap",
                    e.id, e.type_id);
            r.directory_valid = false;
            r.blocks_valid = false;
        }
        if (!add_overflows(e.offset, e.length))
            previous_end = e.offset + e.length;
    }
    if (previous_end != h.resource_area_offset) {
        r.error("RESOURCE_AREA_OFFSET", "Resource area must begin immediately after the last logical block");
        r.resources_valid = false;
        r.directory_valid = false;
    }
    if(m.blocks.size()!=d.entries.size()){
        r.error("MANIFEST_DIRECTORY_COUNT","Manifest and binary block directory contain different block counts");
        r.manifest_valid=false;
    }
    const size_t n=std::min(m.blocks.size(),d.entries.size());
    for(size_t i=0;i<n;++i){
        const auto&x=m.blocks[i];const auto&y=d.entries[i];
        if(x.id!=y.id||x.offset!=y.offset||x.length!=y.length||x.version!=y.schema_version){
            r.error("MANIFEST_DIRECTORY_MISMATCH","Manifest entry disagrees with binary block directory",y.id,y.type_id);
            r.manifest_valid=false;
        }
        if(x.type.empty()){
            r.error("MANIFEST_BLOCK_TYPE_EMPTY","Manifest block type name is empty",y.id,y.type_id);
            r.manifest_valid=false;
        }
    }
    if(deep&&r.directory_valid){for(const auto&e:d.entries){
        if(!range_inside(e.offset,e.length,lim)){r.blocks_valid=false;continue;}
        try{std::vector<uint8_t> rec(bytes.begin()+static_cast<std::ptrdiff_t>(e.offset),bytes.begin()+static_cast<std::ptrdiff_t>(e.offset+e.length));auto records=tlv::parse_records(rec);if(records.size()!=1||records[0].header.type_id!=e.type_id||records[0].header.schema_version!=e.schema_version)throw std::runtime_error("block directory metadata does not match TLV record");if(e.compressed)(void)compression::decompress(records[0].payload);}catch(const std::exception&ex){r.error("BLOCK_PAYLOAD_INVALID",ex.what(),e.id,e.type_id);r.blocks_valid=false;}
    }}
    return r;
}
}}
namespace idoc {
ContainerReader ContainerReader::open(const std::vector<uint8_t>& b){
    if(b.size()<kFileHeaderSize+8)throw std::out_of_range("ContainerReader::open: file too short to contain a header and checksum");
    const size_t cp=b.size()-8;byteorder::Reader cr(b,cp);const uint64_t stored=cr.read_u64();const uint64_t calc=crc64(b.data(),cp);if(stored!=calc)throw std::runtime_error("ContainerReader::open: trailing checksum mismatch, file is corrupt or truncated");
    FileHeader h=FileHeader::deserialize(std::vector<uint8_t>(b.begin(),b.begin()+kFileHeaderSize));if(h.format_major!=kFormatMajor)throw std::runtime_error("ContainerReader::open: unsupported format_major version");
    if(h.file_length!=0&&h.file_length!=b.size())throw std::runtime_error("ContainerReader::open: header file_length does not match actual file length");
    const uint64_t lim=cp;if(h.manifest_offset!=kFileHeaderSize||!range_inside(h.manifest_offset,h.manifest_length,lim))throw std::out_of_range("ContainerReader::open: manifest bounds invalid");
    if(h.block_directory_offset<h.manifest_offset+h.manifest_length||h.block_directory_offset>h.resource_area_offset||h.resource_area_offset>lim)throw std::out_of_range("ContainerReader::open: block/resource area bounds invalid");
    std::string mj(reinterpret_cast<const char*>(b.data()+h.manifest_offset),static_cast<size_t>(h.manifest_length));Manifest m=Manifest::from_json(mj);
    const uint64_t directory_end = m.blocks.empty() ? h.resource_area_offset : m.blocks.front().offset;
    if (directory_end < h.block_directory_offset || directory_end > h.resource_area_offset)
        throw std::out_of_range("ContainerReader::open: directory end is outside the container layout");
    std::vector<uint8_t> db(b.begin()+static_cast<std::ptrdiff_t>(h.block_directory_offset),b.begin()+static_cast<std::ptrdiff_t>(directory_end));
    BlockDirectory d=BlockDirectory::deserialize(db);
    constexpr size_t es=4+4+2+8+8+1;
    if(db.size()<4||d.entries.size()>(db.size()-4)/es||db.size()!=4+d.entries.size()*es)
        throw std::runtime_error("ContainerReader::open: malformed block directory length");
    if (!d.entries.empty() && d.entries.front().offset != directory_end)
        throw std::runtime_error("ContainerReader::open: first block offset does not terminate the directory");
    auto rep=validate_parts(h,m,d,b,true,true);if(!rep.valid)throw std::runtime_error("ContainerReader::open: integrity validation failed");
    ContainerReader x;x.header_=h;x.manifest_=std::move(m);x.directory_=std::move(d);x.file_bytes_=b;return x;
}
SalvageResult ContainerReader::salvage(const std::vector<uint8_t>& b){
    SalvageResult out;if(b.size()>=8){const size_t cp=b.size()-8;byteorder::Reader r(b,cp);out.checksum_valid=r.read_u64()==crc64(b.data(),cp);if(!out.checksum_valid)out.warnings.push_back("Trailing CRC64 is invalid; recovered data is untrusted until re-saved.");}else out.warnings.push_back("File is too short to contain a trailing CRC64.");
    if(b.size()<kFileHeaderSize){out.warnings.push_back("Fixed header is truncated; no structured recovery is possible.");return out;}
    try{out.header=FileHeader::deserialize(std::vector<uint8_t>(b.begin(),b.begin()+kFileHeaderSize));out.header_valid=out.header->format_major==kFormatMajor;if(!out.header_valid)out.warnings.push_back("Unsupported major format version.");}catch(const std::exception&e){out.warnings.push_back(std::string("Header recovery failed: ")+e.what());return out;}
    const auto&h=*out.header;const uint64_t lim=b.size()>=8?b.size()-8:0;
    if(h.manifest_offset==kFileHeaderSize&&range_inside(h.manifest_offset,h.manifest_length,lim)){try{std::string j(reinterpret_cast<const char*>(b.data()+h.manifest_offset),static_cast<size_t>(h.manifest_length));out.manifest=Manifest::from_json(j);}catch(const std::exception&e){out.warnings.push_back(std::string("Manifest recovery failed: ")+e.what());}}
    if(h.block_directory_offset<=h.resource_area_offset&&h.resource_area_offset<=lim&&h.block_directory_offset>=h.manifest_offset+h.manifest_length){try{
        const uint64_t directory_end = out.manifest && !out.manifest->blocks.empty() ? out.manifest->blocks.front().offset : h.resource_area_offset;
        if (directory_end < h.block_directory_offset || directory_end > h.resource_area_offset) throw std::runtime_error("directory end outside container layout");
        std::vector<uint8_t> db(b.begin()+static_cast<std::ptrdiff_t>(h.block_directory_offset),b.begin()+static_cast<std::ptrdiff_t>(directory_end));
        out.directory=BlockDirectory::deserialize(db);
        constexpr size_t es=4+4+2+8+8+1;
        if(db.size()<4||out.directory.entries.size()>(db.size()-4)/es||db.size()!=4+out.directory.entries.size()*es) throw std::runtime_error("malformed block directory length");
        for(const auto&e:out.directory.entries){SalvagedBlock sb;sb.directory_entry=e;if(!range_inside(e.offset,e.length,h.resource_area_offset)){sb.error="block lies outside the logical block area";out.blocks.push_back(std::move(sb));continue;}try{std::vector<uint8_t> rec(b.begin()+static_cast<std::ptrdiff_t>(e.offset),b.begin()+static_cast<std::ptrdiff_t>(e.offset+e.length));auto rs=tlv::parse_records(rec);if(rs.size()!=1||rs[0].header.type_id!=e.type_id||rs[0].header.schema_version!=e.schema_version)throw std::runtime_error("TLV metadata mismatch");sb.payload=e.compressed?compression::decompress(rs[0].payload):rs[0].payload;sb.payload_valid=true;sb.decompressed=e.compressed;}catch(const std::exception&ex){sb.error=ex.what();}out.blocks.push_back(std::move(sb));}
    }catch(const std::exception&e){out.warnings.push_back(std::string("Block-directory recovery failed: ")+e.what());}}
    if(h.resource_area_offset<=lim)out.resource_area.assign(b.begin()+static_cast<std::ptrdiff_t>(h.resource_area_offset),b.begin()+static_cast<std::ptrdiff_t>(lim));else out.warnings.push_back("Resource area offset lies outside the recoverable file body.");return out;
}
std::optional<std::vector<uint8_t>> ContainerReader::read_block(uint32_t type_id)const{for(const auto&e:directory_.entries)if(e.type_id==type_id){if(!range_inside(e.offset,e.length,file_bytes_.size()-8))throw std::out_of_range("ContainerReader::read_block: block extends past end of file");std::vector<uint8_t> rec(file_bytes_.begin()+static_cast<std::ptrdiff_t>(e.offset),file_bytes_.begin()+static_cast<std::ptrdiff_t>(e.offset+e.length));auto rs=tlv::parse_records(rec);if(rs.size()!=1||rs[0].header.type_id!=e.type_id||rs[0].header.schema_version!=e.schema_version)throw std::runtime_error("ContainerReader::read_block: block metadata/TLV mismatch");return e.compressed?compression::decompress(rs[0].payload):rs[0].payload;}return std::nullopt;}
std::vector<uint8_t> ContainerReader::read_resource(uint64_t off,uint64_t len)const{if(header_.resource_area_offset>file_bytes_.size()-8||!range_inside(off,len,(file_bytes_.size()-8)-header_.resource_area_offset))throw std::out_of_range("ContainerReader::read_resource: resource range outside resource area");const uint64_t s=header_.resource_area_offset+off;return std::vector<uint8_t>(file_bytes_.begin()+static_cast<std::ptrdiff_t>(s),file_bytes_.begin()+static_cast<std::ptrdiff_t>(s+len));}
IntegrityReport ContainerReader::validate(bool deep)const{const size_t cp=file_bytes_.size()-8;byteorder::Reader r(file_bytes_,cp);const bool ok=r.read_u64()==crc64(file_bytes_.data(),cp);return validate_parts(header_,manifest_,directory_,file_bytes_,ok,deep);}
}
