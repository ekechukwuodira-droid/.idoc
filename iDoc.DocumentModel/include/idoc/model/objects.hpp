// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// Document objects — Batch 4. Framework-independent floating objects/shapes.
// Objects are anchored to a stable paragraph ID and reference resources by ID.

#include "idoc/model/theme.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace idoc::model {

enum class ObjectType : uint8_t { kImage = 0, kShape = 1, kTextBox = 2 };
enum class WrapMode : uint8_t { kInline = 0, kSquare = 1, kTight = 2, kThrough = 3, kTopBottom = 4, kBehindText = 5, kInFrontOfText = 6 };
enum class HorizontalAnchor : uint8_t { kPage = 0, kMargin = 1, kColumn = 2, kParagraph = 3 };
enum class VerticalAnchor : uint8_t { kPage = 0, kMargin = 1, kParagraph = 2, kLine = 3 };

enum class ShapeType : uint8_t { kRectangle = 0, kRoundedRectangle = 1, kEllipse = 2, kLine = 3, kArrow = 4, kPolygon = 5, kCallout = 6 };

struct ObjectPosition {
    HorizontalAnchor horizontal_anchor = HorizontalAnchor::kParagraph;
    VerticalAnchor vertical_anchor = VerticalAnchor::kParagraph;
    int32_t x_twips = 0;
    int32_t y_twips = 0;
    int32_t rotation_tenths_degree = 0;

    bool operator==(const ObjectPosition& o) const {
        return horizontal_anchor == o.horizontal_anchor && vertical_anchor == o.vertical_anchor &&
               x_twips == o.x_twips && y_twips == o.y_twips && rotation_tenths_degree == o.rotation_tenths_degree;
    }
};

struct ObjectSize {
    uint32_t width_twips = 0;
    uint32_t height_twips = 0;
    bool lock_aspect_ratio = false;

    bool operator==(const ObjectSize& o) const {
        return width_twips == o.width_twips && height_twips == o.height_twips && lock_aspect_ratio == o.lock_aspect_ratio;
    }
};

struct DocumentObject {
    std::string object_id;
    ObjectType type = ObjectType::kImage;
    std::optional<std::string> resource_id;
    std::optional<ShapeType> shape_type;
    std::optional<std::string> text;
    std::string anchor_paragraph_id;
    ObjectPosition position;
    ObjectSize size;
    WrapMode wrap = WrapMode::kSquare;
    std::optional<Color> fill;
    std::optional<Color> line;
    uint32_t line_width_eighth_pt = 0;
    std::optional<std::string> alt_text;
    bool locked = false;
    bool hidden = false;

    bool operator==(const DocumentObject& o) const {
        return object_id == o.object_id && type == o.type && resource_id == o.resource_id &&
               shape_type == o.shape_type && text == o.text && anchor_paragraph_id == o.anchor_paragraph_id &&
               position == o.position && size == o.size && wrap == o.wrap && fill == o.fill && line == o.line &&
               line_width_eighth_pt == o.line_width_eighth_pt && alt_text == o.alt_text && locked == o.locked && hidden == o.hidden;
    }
};

struct DocumentObjects {
    std::vector<DocumentObject> objects;
    bool operator==(const DocumentObjects& o) const { return objects == o.objects; }
};

} // namespace idoc::model
