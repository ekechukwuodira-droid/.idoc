// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/container/manifest.hpp"
#include <cctype>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <stdexcept>

namespace idoc {
namespace {

std::string escape_json(const std::string& s) {
    std::ostringstream out;
    for (const char raw : s) {
        const unsigned char c = static_cast<unsigned char>(raw);
        switch (c) {
            case '"': out << "\\\""; break;
            case '\\': out << "\\\\"; break;
            case '\b': out << "\\b"; break;
            case '\f': out << "\\f"; break;
            case '\n': out << "\\n"; break;
            case '\r': out << "\\r"; break;
            case '\t': out << "\\t"; break;
            default:
                if (c < 0x20) out << "\\u" << std::hex << std::setw(4) << std::setfill('0') << static_cast<int>(c) << std::dec;
                else out << static_cast<char>(c);
        }
    }
    return out.str();
}

class JsonReader {
public:
    explicit JsonReader(const std::string& text) : text_(text) {}

    void object_begin() { expect('{'); }
    void object_end() { expect('}'); }
    void array_begin() { expect('['); }
    void array_end() { expect(']'); }
    void comma() { expect(','); }
    void colon() { expect(':'); }
    bool peek(char c) { skip(); return pos_ < text_.size() && text_[pos_] == c; }

    std::string string() {
        skip();
        expect('"');
        std::string out;
        while (pos_ < text_.size()) {
            const unsigned char c = static_cast<unsigned char>(text_[pos_++]);
            if (c == '"') return out;
            if (c != '\\') {
                out.push_back(static_cast<char>(c));
                continue;
            }
            if (pos_ >= text_.size()) throw std::runtime_error("manifest: incomplete escape");
            const char e = text_[pos_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    auto hex = [](char h) -> uint16_t {
                        if (h >= '0' && h <= '9') return static_cast<uint16_t>(h - '0');
                        if (h >= 'a' && h <= 'f') return static_cast<uint16_t>(h - 'a' + 10);
                        if (h >= 'A' && h <= 'F') return static_cast<uint16_t>(h - 'A' + 10);
                        throw std::runtime_error("manifest: invalid unicode escape");
                    };
                    auto read_u16_escape = [&]() -> uint16_t {
                        if (pos_ + 4 > text_.size())
                            throw std::runtime_error("manifest: incomplete unicode escape");
                        uint16_t v = 0;
                        for (int i = 0; i < 4; ++i)
                            v = static_cast<uint16_t>((v << 4) | hex(text_[pos_++]));
                        return v;
                    };
                    uint32_t cp = read_u16_escape();
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (pos_ + 6 > text_.size() || text_[pos_] != '\\' || text_[pos_ + 1] != 'u')
                            throw std::runtime_error("manifest: missing low surrogate");
                        pos_ += 2;
                        const uint16_t low = read_u16_escape();
                        if (low < 0xDC00 || low > 0xDFFF)
                            throw std::runtime_error("manifest: invalid low surrogate");
                        cp = 0x10000u + ((cp - 0xD800u) << 10) + (low - 0xDC00u);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        throw std::runtime_error("manifest: unexpected low surrogate");
                    }
                    if (cp <= 0x7F) out.push_back(static_cast<char>(cp));
                    else if (cp <= 0x7FF) {
                        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    } else if (cp <= 0xFFFF) {
                        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
                        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    } else {
                        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
                        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
                        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
                        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
                    }
                    break;
                }
                default: throw std::runtime_error("manifest: unsupported escape");
            }
        }
        throw std::runtime_error("manifest: unterminated string");
    }
    uint64_t number() {
        skip();
        const std::size_t start = pos_;
        while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) ++pos_;
        if (start == pos_) throw std::runtime_error("manifest: expected number");
        try {
            const std::string token = text_.substr(start, pos_ - start);
            std::size_t consumed = 0;
            const uint64_t value = std::stoull(token, &consumed, 10);
            if (consumed != token.size()) throw std::runtime_error("invalid number");
            return value;
        } catch (const std::exception&) {
            throw std::runtime_error("manifest: invalid or overflowing number");
        }
    }

    void skip_value() {
        skip();
        if (pos_ >= text_.size()) throw std::runtime_error("manifest: missing value");
        const char c = text_[pos_];
        if (c == '"') { (void)string(); return; }
        if (c == '{') {
            ++pos_;
            skip();
            if (peek('}')) { ++pos_; return; }
            while (true) {
                (void)string(); colon(); skip_value(); skip();
                if (peek('}')) { ++pos_; return; }
                comma();
            }
        }
        if (c == '[') {
            ++pos_;
            skip();
            if (peek(']')) { ++pos_; return; }
            while (true) {
                skip_value(); skip();
                if (peek(']')) { ++pos_; return; }
                comma();
            }
        }
        if (std::isdigit(static_cast<unsigned char>(c))) { (void)number(); return; }
        auto consume_literal = [&](const char* literal) {
            const std::size_t n = std::strlen(literal);
            if (text_.compare(pos_, n, literal) != 0)
                throw std::runtime_error("manifest: invalid value");
            pos_ += n;
        };
        if (c == 't') consume_literal("true");
        else if (c == 'f') consume_literal("false");
        else if (c == 'n') consume_literal("null");
        else throw std::runtime_error("manifest: unsupported JSON value");
    }

    void finish() { skip(); if (pos_ != text_.size()) throw std::runtime_error("manifest: trailing data"); }

private:
    const std::string& text_;
    std::size_t pos_ = 0;
    void skip() { while (pos_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[pos_]))) ++pos_; }
    void expect(char c) { skip(); if (pos_ >= text_.size() || text_[pos_] != c) throw std::runtime_error(std::string("manifest: expected '") + c + "'"); ++pos_; }
};

std::string key(JsonReader& r) { return r.string(); }

void read_block(JsonReader& r, ManifestBlockEntry& b) {
    r.object_begin();
    bool first = true;
    while (!r.peek('}')) {
        if (!first) r.comma();
        first = false;
        const auto k = key(r); r.colon();
        if (k == "id") b.id = static_cast<uint32_t>(r.number());
        else if (k == "type") b.type = r.string();
        else if (k == "version") b.version = static_cast<uint16_t>(r.number());
        else if (k == "offset") b.offset = r.number();
        else if (k == "length") b.length = r.number();
        else r.skip_value();
    }
    r.object_end();
}

} // namespace

std::string Manifest::to_json() const {
    std::ostringstream out;
    out << "{\n"
        << "  \"format_version\":\"" << escape_json(format_version) << "\",\n"
        << "  \"created_by\":\"" << escape_json(created_by) << "\",\n"
        << "  \"created_at\":\"" << escape_json(created_at) << "\",\n"
        << "  \"last_modified_by\":\"" << escape_json(last_modified_by) << "\",\n"
        << "  \"document_id\":\"" << escape_json(document_id) << "\",\n"
        << "  \"blocks\":[";
    for (std::size_t i = 0; i < blocks.size(); ++i) {
        if (i) out << ',';
        out << "{\"id\":" << blocks[i].id
            << ",\"type\":\"" << escape_json(blocks[i].type) << "\""
            << ",\"version\":" << blocks[i].version
            << ",\"offset\":" << blocks[i].offset
            << ",\"length\":" << blocks[i].length << '}';
    }
    out << "],\n  \"resource_count\":" << resource_count
        << ",\n  \"incremental_save_generation\":" << incremental_save_generation << "\n}\n";
    return out.str();
}

Manifest Manifest::from_json(const std::string& json_text) {
    JsonReader r(json_text);
    Manifest m;
    r.object_begin();
    bool first = true;
    while (!r.peek('}')) {
        if (!first) r.comma();
        first = false;
        const auto k = key(r); r.colon();
        if (k == "format_version") m.format_version = r.string();
        else if (k == "created_by") m.created_by = r.string();
        else if (k == "created_at") m.created_at = r.string();
        else if (k == "last_modified_by") m.last_modified_by = r.string();
        else if (k == "document_id") m.document_id = r.string();
        else if (k == "resource_count") m.resource_count = static_cast<uint32_t>(r.number());
        else if (k == "incremental_save_generation") m.incremental_save_generation = static_cast<uint32_t>(r.number());
        else if (k == "blocks") {
            r.array_begin();
            bool first_block = true;
            while (!r.peek(']')) {
                if (!first_block) r.comma();
                first_block = false;
                ManifestBlockEntry b;
                read_block(r, b);
                m.blocks.push_back(std::move(b));
            }
            r.array_end();
        } else {
            r.skip_value();
        }
    }
    r.object_end();
    r.finish();
    return m;
}

} // namespace idoc
