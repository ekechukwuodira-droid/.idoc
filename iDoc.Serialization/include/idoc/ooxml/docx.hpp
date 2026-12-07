// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once

#include "idoc/model/document_state.hpp"
#include "idoc/model/paragraph.hpp"
#include "idoc/model/sections.hpp"
#include "idoc/model/tables.hpp"
#include "idoc/model/theme.hpp"
#include "idoc/model/annotations.hpp"
#include "idoc/model/metadata.hpp"
#include "idoc/model/numbering.hpp"
#include "idoc/model/styles.hpp"
#include "idoc/model/revision_log.hpp"
#include "idoc/model/fields.hpp"
#include "idoc/model/resources.hpp"

#include <cstdint>
#include <map>
#include <functional>
#include <string>
#include <vector>

namespace idoc::ooxml {

struct DocxPackageEntry {
    std::string name;
    std::vector<uint8_t> data;
};

struct DocxPackage {
    std::map<std::string, std::vector<uint8_t>> entries;

    bool has(const std::string& name) const { return entries.find(name) != entries.end(); }
    const std::vector<uint8_t>* find(const std::string& name) const;
};

enum class DocxError : uint8_t {
    kNone = 0,
    kInvalidPackage,
    kUnsupportedCompression,
    kMissingMainDocument,
    kInvalidXml,
    kModelValidation,
};

struct DocxStatus {
    DocxError error = DocxError::kNone;
    std::string message;
    explicit operator bool() const noexcept { return error == DocxError::kNone; }
};

// Package codec deliberately owns the ZIP boundary. The built-in codec writes
// standards-compliant STORE entries and reads STORE entries; a host can use
// read_entries() to inject entries obtained from a platform ZIP provider for
// deflated OOXML packages without coupling the document model to ZIP APIs.
class DocxPackageCodec final {
public:
    static DocxStatus read(const std::vector<uint8_t>& bytes, DocxPackage& out);
    static DocxStatus write(const DocxPackage& package, std::vector<uint8_t>& out);
};

struct DocxImportResult {
    model::DocumentContent content;
    model::Tables tables;
    model::Sections sections;
    model::Metadata metadata;
    model::NumberingDefinitions numbering;
    model::Styles styles;
    model::Comments comments;
    model::FootnotesEndnotes notes;
    model::BookmarksHyperlinks links;
    model::RevisionLog revisions;
    model::Fields fields;
    model::Theme theme;
    DocxStatus status;
};

struct DocxExportInput {
    const model::DocumentContent* content = nullptr;
    const model::Tables* tables = nullptr;
    const model::Sections* sections = nullptr;
    const model::Metadata* metadata = nullptr;
    const model::NumberingDefinitions* numbering = nullptr;
    const model::Styles* styles = nullptr;
    const model::Comments* comments = nullptr;
    const model::FootnotesEndnotes* notes = nullptr;
    const model::BookmarksHyperlinks* links = nullptr;
    const model::RevisionLog* revisions = nullptr;
    const model::Fields* fields = nullptr;
    const model::Theme* theme = nullptr;
    const model::ResourceIndex* resources = nullptr;
    std::function<bool(const std::string&, std::vector<uint8_t>&)> resource_bytes;
};

// OOXML mapping boundary. OOXML is translated into the canonical IDOC model;
// it is never used as the runtime document representation.
class DocxMapper final {
public:
    static DocxImportResult import_package(const DocxPackage& package);
    static DocxStatus export_package(const DocxExportInput& input, DocxPackage& package);

    static DocxImportResult import_document_xml(const std::string& xml);
    static std::string export_document_xml(const DocxExportInput& input);
};

} // namespace idoc::ooxml
