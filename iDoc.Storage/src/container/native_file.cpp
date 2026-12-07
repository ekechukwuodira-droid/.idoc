// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/container/native_file.hpp"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <system_error>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif
namespace idoc { namespace {
std::vector<uint8_t> read_all(const std::filesystem::path&p){std::ifstream in(p,std::ios::binary|std::ios::ate);if(!in)throw std::runtime_error(std::string("NativeFile: unable to open file: ")+p.string());auto e=in.tellg();if(e<0)throw std::runtime_error("NativeFile: unable to determine file size");std::vector<uint8_t>b(static_cast<size_t>(e));in.seekg(0);if(!b.empty()&&!in.read(reinterpret_cast<char*>(b.data()),static_cast<std::streamsize>(b.size())))throw std::runtime_error("NativeFile: read failed");return b;}
std::filesystem::path temp_for(const std::filesystem::path&p){auto t=std::chrono::high_resolution_clock::now().time_since_epoch().count();return p.parent_path()/(p.filename().wstring()+L".idoc-tmp-"+std::to_wstring(static_cast<unsigned long long>(t)));}
void write_all(const std::filesystem::path&p,const std::vector<uint8_t>&b){std::ofstream out(p,std::ios::binary|std::ios::trunc);if(!out)throw std::runtime_error("NativeFile: cannot create temporary file");if(!b.empty())out.write(reinterpret_cast<const char*>(b.data()),static_cast<std::streamsize>(b.size()));out.flush();if(!out)throw std::runtime_error("NativeFile: write failed");}
}}
namespace idoc {
ContainerReader NativeFile::open_bytes(const std::vector<uint8_t>&b){return ContainerReader::open(b);}
ContainerReader NativeFile::open(const std::string&p){return ContainerReader::open(read_all(std::filesystem::path(p)));}
ContainerReader NativeFile::open(const std::filesystem::path&p){return ContainerReader::open(read_all(p));}
void NativeFile::save_atomic(const std::string&p,const std::vector<uint8_t>&b){save_atomic(std::filesystem::path(p),b);}
void NativeFile::save_atomic(const std::filesystem::path&p,const std::vector<uint8_t>&b){if(b.empty())throw std::invalid_argument("NativeFile: refusing to save an empty container");ContainerReader::open(b);if(!p.parent_path().empty())std::filesystem::create_directories(p.parent_path());const auto tmp=temp_for(p);try{write_all(tmp,b);
#ifdef _WIN32
if(!MoveFileExW(tmp.c_str(),p.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)){auto e=GetLastError();std::filesystem::remove(tmp);throw std::runtime_error("NativeFile: atomic replacement failed, Win32 error "+std::to_string(e));}
#else
std::error_code ec;std::filesystem::rename(tmp,p,ec);if(ec){std::filesystem::remove(tmp);throw std::runtime_error("NativeFile: atomic replacement failed: "+ec.message());}
#endif
}catch(...){std::error_code ec;std::filesystem::remove(tmp,ec);throw;}}
IntegrityReport NativeFile::inspect(const std::vector<uint8_t>&b,bool deep){try{auto r=ContainerReader::open(b);return r.validate(deep);}catch(const std::exception&e){IntegrityReport r;r.error("OPEN_FAILED",e.what());return r;}}
IntegrityReport NativeFile::inspect_file(const std::string&p,bool deep){try{return inspect(read_all(p),deep);}catch(const std::exception&e){IntegrityReport r;r.error("READ_FAILED",e.what());return r;}}
SalvageResult NativeFile::recover(const std::vector<uint8_t>&b){return ContainerReader::salvage(b);}
SalvageResult NativeFile::recover_file(const std::string&p){return ContainerReader::salvage(read_all(p));}
}
