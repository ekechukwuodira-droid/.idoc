// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/publishing/publishing.hpp"
#include <cstdint>
#include <string>
#include <vector>

namespace idoc::publishing {

enum class PrintRangeKind : uint8_t { kDocument=0, kSelection=1, kPageRange=2 };
enum class ImpositionKind : uint8_t { kNone=0, kBooklet=1 };
enum class ColorChannel : uint8_t { kComposite=0, kCyan=1, kMagenta=2, kYellow=3, kBlack=4 };

struct PrinterCapabilities {
    bool available=false;
    bool duplex=false;
    bool color=false;
    bool collate=false;
    bool supports_mirror=false;
    bool supports_inverse=false;
    int32_t dpi_x=0, dpi_y=0;
    int32_t printable_width_px=0, printable_height_px=0;
    std::string printer_name;
    std::string diagnostic;
};

struct CropMark { float x1=0, y1=0, x2=0, y2=0; };
struct PagePlacement {
    uint32_t source_page=0;
    bool blank=false;
    bool mirrored=false;
    float x=0, y=0, width=0, height=0;
    float rotation_degrees=0;
    float scale=1.0f;
};
struct PrintSheet {
    uint32_t sheet_number=1;
    bool front=true;
    std::vector<PagePlacement> placements;
    std::vector<CropMark> crop_marks;
};
struct SeparationPlate { ColorChannel channel=ColorChannel::kComposite; std::string name; };

struct PrepressSettings {
    PrintRangeKind range_kind=PrintRangeKind::kDocument;
    uint32_t first_page=1, last_page=0;
    bool selection_only=false;
    float scale=1.0f;
    bool fit_to_page=false;
    bool mirror=false;
    bool inverse=false;
    bool crop_marks=false;
    int32_t bleed_twips=0;
    int32_t crop_mark_length_twips=360;
    int32_t crop_mark_offset_twips=180;
    ImpositionKind imposition=ImpositionKind::kNone;
    uint32_t signature_pages=0;
    bool duplex=true;
    bool color_separations=false;
    bool include_blank_pages=true;
    int32_t sheet_width_twips=12240;
    int32_t sheet_height_twips=15840;
    int32_t printable_width_twips=0;
    int32_t printable_height_twips=0;
    int32_t dpi_x=300, dpi_y=300;
};

struct PrepressPlan {
    bool valid=false;
    std::string error;
    std::vector<uint32_t> source_pages;
    std::vector<PrintSheet> sheets;
    std::vector<SeparationPlate> separations;
    float effective_scale=1.0f;
    int32_t dpi_x=300, dpi_y=300;
    bool mirrored=false, inverted=false;
};

class PrepressPlanner final {
public:
    static bool validate(const PrepressSettings& settings, std::string* error=nullptr);
    static std::vector<uint32_t> select_pages(const render::DisplayList& list, const PrepressSettings& settings);
    static bool build_plan(const render::DisplayList& list, const PrepressSettings& settings,
                           PrepressPlan& plan, std::string* error=nullptr);
    static std::vector<CropMark> make_crop_marks(float x, float y, float width, float height,
                                                   int32_t length_twips, int32_t offset_twips);
    static std::vector<SeparationPlate> make_separations(bool enabled);
};

class PrinterCapabilityQuery final {
public:
    static PrinterCapabilities query(const std::string& printer_name={});
};

} // namespace idoc::publishing
