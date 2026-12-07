// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// iDoc public umbrella header.
// Consumers should prefer this header for the stable top-level API surface.
#include "idoc/idoc_version.hpp"
#include "idoc/model/document_state.hpp"
#include "idoc/model/document_index.hpp"
#include "idoc/model/document_graph.hpp"
#include "idoc/model/document_validator.hpp"
#include "idoc/model/document_position.hpp"
#include "idoc/model/metadata.hpp"
#include "idoc/model/sections.hpp"
#include "idoc/model/styles.hpp"
#include "idoc/model/paragraph.hpp"
#include "idoc/model/tables.hpp"
#include "idoc/model/fields.hpp"
#include "idoc/model/annotations.hpp"
#include "idoc/model/objects.hpp"
#include "idoc/model/resources.hpp"
#include "idoc/model/revision_log.hpp"
#include "idoc/model/theme.hpp"
#include "idoc/model/editor.hpp"
#include "idoc/layout/layout_engine.hpp"
#include "idoc/layout/layout_paginator.hpp"
#include "idoc/layout/layout_scheduler.hpp"
#include "idoc/render/display_list.hpp"
#include "idoc/publishing/publishing.hpp"
#include "idoc/publishing/pdf_publisher.hpp"
#include "idoc/publishing/prepress.hpp"
#include "idoc/publishing/preflight.hpp"
#include "idoc/ooxml/docx.hpp"
#include "idoc/container/native_file.hpp"

// Stable C ABI for native/managed hosts.
#include "idoc/capi/idoc_capi.h"
