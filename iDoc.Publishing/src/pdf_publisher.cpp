// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/publishing/pdf_publisher.hpp"
#include <cmath>
#include <sstream>

namespace idoc::publishing {
namespace {
void add(PdfPublishReport& r, PdfPreflightIssue::Severity sev, const std::string& code,
         const std::string& message, uint32_t page = 0) {
    r.issues.push_back({sev, code, message, page});
    if (sev == PdfPreflightIssue::Severity::kError) r.ok = false;
}
}

bool PdfPublisher::preflight(const render::DisplayList& list,
                             const PdfPublishOptions& options,
                             PdfPublishReport* out, std::string* error) {
    PdfPublishReport r; r.ok = true; r.pages = static_cast<uint32_t>(list.pages.size());
    if (list.pages.empty()) add(r, PdfPreflightIssue::Severity::kError, "NO_PAGES", "display list contains no pages");
    if (list.pages.size() > 100000) add(r, PdfPreflightIssue::Severity::kError, "PAGE_LIMIT", "display list exceeds the PDF publishing page safety limit");
    for (const auto& p : list.pages) {
        if (options.require_positive_page_bounds && (p.bounds.width <= 0 || p.bounds.height <= 0))
            add(r, PdfPreflightIssue::Severity::kError, "INVALID_PAGE_BOUNDS", "page bounds must be positive", p.page_number);
        for (const auto& c : p.commands) {
            switch (c.kind) {
                case render::CommandKind::Text:
                    ++r.text_commands;
                    if (!c.text) { add(r, PdfPreflightIssue::Severity::kError, "TEXT_PAYLOAD_MISSING", "text command has no payload", p.page_number); continue; }
                    if (options.require_finite_text_metrics && (!std::isfinite(c.text->size_pt) || c.text->size_pt <= 0.0f))
                        add(r, PdfPreflightIssue::Severity::kError, "INVALID_TEXT_METRICS", "text size is non-finite or non-positive", p.page_number);
                    if (!c.text->hyperlink_target.empty() && c.text->hyperlink_target.rfind("#", 0) != 0) ++r.link_commands;
                    break;
                case render::CommandKind::Image:
                    ++r.image_commands;
                    if (!c.image || c.image->resource_id.empty()) add(r, PdfPreflightIssue::Severity::kError, "IMAGE_RESOURCE_MISSING", "image command has no resource identifier", p.page_number);
                    break;
                case render::CommandKind::Rect: if (!c.rect) add(r, PdfPreflightIssue::Severity::kError, "RECT_PAYLOAD_MISSING", "rectangle command has no payload", p.page_number); break;
                case render::CommandKind::Line: if (!c.line) add(r, PdfPreflightIssue::Severity::kError, "LINE_PAYLOAD_MISSING", "line command has no payload", p.page_number); break;
                case render::CommandKind::Border: if (!c.border) add(r, PdfPreflightIssue::Severity::kError, "BORDER_PAYLOAD_MISSING", "border command has no payload", p.page_number); break;
                default: break;
            }
        }
    }
    if (!r.ok) {
        if (error) *error = r.issues.empty() ? "PDF preflight failed" : r.issues.back().message;
    } else if (options.fail_on_warnings) {
        for (const auto& i : r.issues) if (i.severity == PdfPreflightIssue::Severity::kWarning) { r.ok = false; if (error) *error = i.message; break; }
    }
    if (out) *out = r;
    return r.ok;
}

bool PdfPublisher::publish(const render::DisplayList& list, const PdfPublishOptions& options,
                           std::vector<uint8_t>& out, const ResourceProvider& resources,
                           PdfPublishReport* out_report, std::string* error) {
    PdfPublishReport r;
    if (!preflight(list, options, &r, error)) { if (out_report) *out_report = r; return false; }
    PdfStatus status = PdfWriter::write(list, options.writer, out, resources);
    if (!status) {
        add(r, PdfPreflightIssue::Severity::kError, "PDF_WRITE_FAILED", status.message);
        if (error) *error = status.message;
        if (out_report) *out_report = r;
        return false;
    }
    r.bytes = out.size(); r.ok = true;
    if (out_report) *out_report = r;
    return true;
}

} // namespace idoc::publishing
