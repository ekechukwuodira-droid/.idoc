// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// Resolves layout-dependent fields from the current layout, including PAGE,
// NUMPAGES, DATE, TOC, cross-references, sequence fields and STYLEREF.
#include "idoc/model/document_index.hpp"
#include "idoc/model/fields.hpp"
#include "idoc/model/layout_cache.hpp"
#include "idoc/resolve/style_resolver.hpp"

namespace idoc::resolve {

// `cache.pages[i].page_number` must already be the displayed number. Only
// Field::cached_result is written. Returns true if any result changed.
bool resolve_toc_and_references(model::Fields& fields, const model::LayoutCache& cache,
                                const model::DocumentIndex& index, const StyleResolver& resolver);

} // namespace idoc::resolve
