// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once

#include "idoc/model/metadata.hpp"
#include "idoc/model/revision_log.hpp"
#include "idoc/model/paragraph.hpp"
#include "idoc/render/display_list.hpp"

#include <cstdint>
#include <string>
#include <vector>
#include <optional>
#include <functional>

namespace idoc::publishing {

enum class PdfError : uint8_t { kNone=0, kInvalidDisplayList, kUnsupportedResource, kWriteFailure };
struct PdfStatus { PdfError error=PdfError::kNone; std::string message; explicit operator bool() const noexcept { return error==PdfError::kNone; } };
struct PdfOptions { bool include_annotations=true; bool include_page_numbers=true; std::string title; std::string author; std::string subject; std::string keywords; std::string creator="iDoc"; };
using ResourceProvider = std::function<bool(const std::string&, std::vector<uint8_t>&, std::string&)>;
class PdfWriter final {
public:
    static PdfStatus write(const render::DisplayList& list, const PdfOptions& options, std::vector<uint8_t>& out, const ResourceProvider& resources = {});
};

enum class PrintDuplex : uint8_t { kSimplex=0, kLongEdge=1, kShortEdge=2 };
struct PrintSettings {
    std::string printer_name;
    int32_t paper_width_twips=12240, paper_height_twips=15840;
    bool landscape=false;
    int32_t copies=1;
    bool collate=true;
    PrintDuplex duplex=PrintDuplex::kSimplex;
    uint32_t first_page=1, last_page=0;
    float scale=1.0f;
    bool fit_to_page=false;
    bool selection_only=false;
};
struct PrintJob { PrintSettings settings; render::DisplayList display_list; };
class PrintPlanner final {
public:
    static std::vector<uint32_t> selected_pages(const render::DisplayList& list, const PrintSettings& settings);
    static bool validate(const PrintSettings& settings, std::string* error=nullptr);
    // Produces a deterministic, platform-neutral print job manifest. The
    // Windows adapter consumes this manifest to drive the native spooler.
    static bool build_job(const render::DisplayList& list, const PrintSettings& settings,
                          PrintJob& job, std::string* error=nullptr);
};

class PrintExecutor final {
public:
    // Native Windows spooler entry point. On non-Windows hosts this returns
    // false with a deterministic diagnostic rather than pretending to print.
    static bool print(const PrintJob& job, std::string* error=nullptr);
};

enum class ReviewAction : uint8_t { kAccept=0, kReject=1 };
class ReviewEngine final {
public:
    static bool apply(model::RevisionLog& log, model::DocumentContent& content,
                      const std::string& revision_id, ReviewAction action);
    static bool apply_all(model::RevisionLog& log, model::DocumentContent& content,
                          ReviewAction action);
    static std::size_t pending_count(const model::RevisionLog& log);
};

} // namespace idoc::publishing
