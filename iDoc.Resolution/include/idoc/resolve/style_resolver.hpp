// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/model/numbering.hpp"
#include <unordered_map>
#include "idoc/model/paragraph.hpp"
#include "idoc/model/styles.hpp"
#include <optional>
#include <string>
#include <vector>
#include <unordered_map>

namespace idoc::resolve {

struct ResolvedRunFormat {
    model::FontRef font{"Calibri", std::nullopt};
    float size_pt = 11.0f;
    bool bold = false;
    bool italic = false;
    uint8_t underline = model::underline_value::kNone;
    model::BorderSet borders{};
    model::Shading shading{};
    bool strikethrough = false;
    float character_spacing_pt = 0.0f;
    bool small_caps = false;
    bool all_caps = false;
    model::TextVerticalAlign vertical_align = model::TextVerticalAlign::kBaseline;
    model::Color color{};
    // No highlight is transparent. Color{} is opaque black, which made PDF export and printing paint a black
    // box behind every character.
    model::Color highlight{0, 0, 0, 0};
};

struct ResolvedTabStop {
    int32_t position_twips = 0;
    model::TabAlignment alignment = model::TabAlignment::kLeft;
    model::TabLeader leader = model::TabLeader::kNone;
};

struct ResolvedParagraphFormat {
    model::Indent indent{};
    model::Spacing spacing{};
    model::Alignment alignment = model::Alignment::kLeft;
    bool keep_with_next = false;
    bool keep_lines_together = false;
    bool page_break_before = false;
    uint32_t widow_lines = 2;
    uint32_t orphan_lines = 2;
    std::optional<std::vector<ResolvedTabStop>> tab_stops;
    std::optional<model::BorderSet> borders;
    std::optional<model::Shading> shading;
    // List item label ("1.", "•") drawn in the hanging space before the first line, and how far left of the text
    // it starts (twips). Empty for paragraphs that are not list items.
    std::string list_label;
    uint32_t list_label_indent = 0;
};

struct StyleDiagnostic {
    std::string style_id;
    std::string message;
    bool error = false;
};

class StyleResolver {
public:
    explicit StyleResolver(const model::Styles& styles) : styles_(&styles) {}
    // The resolver stores the address of its argument. Binding a temporary would
    // leave it holding a dangling pointer, so temporaries are rejected at compile time.
    explicit StyleResolver(model::Styles&&) = delete;
    ResolvedRunFormat resolve_run(const model::Paragraph& paragraph, const model::Run& run) const;
    ResolvedRunFormat resolve_run(const model::Paragraph& paragraph,
                                  const std::optional<model::RunProperties>& direct) const;
    ResolvedRunFormat resolve_run(const std::optional<std::string>& style_id, std::nullopt_t) const;
    ResolvedParagraphFormat resolve_paragraph(const model::Paragraph& paragraph) const;
    // Lists: the numbering definitions (for level indents) and each list paragraph's label, keyed by paragraph id.
    // Both are borrowed and must outlive the resolver's use; null turns list layout off.
    void set_lists(const model::NumberingDefinitions* numbering, const std::unordered_map<std::string, std::string>* labels) { numbering_ = numbering; labels_ = labels; }
    std::vector<StyleDiagnostic> validate() const;

private:
    const model::StyleDefinition* find(const std::string& id) const;
    void merge_run(ResolvedRunFormat& out, const model::RunProperties& p) const;
    void merge_para(ResolvedParagraphFormat& out, const model::ParagraphProperties& p) const;
    const model::Styles* styles_;
    const model::NumberingDefinitions* numbering_ = nullptr;
    const std::unordered_map<std::string, std::string>* labels_ = nullptr;
};

} // namespace idoc::resolve
