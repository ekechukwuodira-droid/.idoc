# iDoc Architecture

This document describes how the iDoc engine is organised, which layer owns what
state, and where the trust boundaries are. It is written for maintainers and for
engineers deciding whether a change belongs in the engine or in a host.

## 1. Scope and role

iDoc is the canonical document engine. It owns the document model, editing
commands, pagination, typography services, native and OOXML persistence, display
lists for rendering, and publishing output. Hosts (for example the iWord
application) drive it through the C ABI in `include/idoc/capi/idoc_capi.h` or
through the C++ headers under `modules/*/include`.

iDoc is a standalone product. iDoc has no dependency on iUI, the UI
framework, or any host application. Dependencies point one way: hosts depend on
iDoc, and iDoc depends only on the standard library, zstd, and (on Windows) the
platform APIs its typography and file modules use.

## 2. Layers

The engine is split into modules under `modules/`. Each has public headers under
`include/idoc/...` and implementation under `src/`. Dependencies flow downward in
this list; a layer never reaches up into a layer above it.

| Layer | Module(s) | Responsibility |
|-------|-----------|----------------|
| Document model | `document_model` | Plain data types: paragraphs, runs, sections, tables, styles, numbering, fields, annotations, objects, resources, revisions. Also the document index and validator. |
| Typography | `typography` | Unicode text handling, line breaking, hyphenation, text metrics, and the text-service interface. Platform text shaping lives behind `TextMetrics`. |
| Resolution | `resolution` | Turns the model into effective formatting: style inheritance, numbering, semantic and cross-reference resolution, table of contents. |
| Editing | `editing` | `DocumentEditor`: cursor and selection, text and structure commands, change-set based transactions, undo and redo, accessibility text. |
| Layout | `layout` | Pagination, line layout, exclusions, the layout scheduler, and the paragraph layout cache. Produces geometry; never mutates the model. |
| Rendering | `rendering` | Display lists (a binary, versioned draw stream), the display-list cache, and the page canvas. |
| Storage | `storage` | Native container format: file header, TLV records, block directory, CRC-64 integrity, compression, and the recovery journal. |
| Serialization | `serialization` | Converts the model to and from native records (`serde/`) and to and from OOXML (`ooxml/docx.*`), including the bounded ZIP and deflate codec. |
| Publishing | `publishing` | Export of PDF output from the laid-out document. |
| Bridge | `NativeBridge/` | The C ABI. Owns session handles and is the only surface hosts in other languages see. |

## 3. Authority of state

The document model is authoritative. Everything else is derived from it and can
be discarded and rebuilt: resolved styles, layout results, display lists, the
document index, and layout caches. Layout and rendering read the model and
produce output without writing back to it. If derived state disagrees with the
model, the derived state is wrong.

Two consequences follow for contributors. First, a change to presentation
belongs in the model (or in a style) and then flows into layout, not into a
layout result. Second, caches must be keyed so that a model change invalidates
them; the `edit_generation` counter and the layout scheduler exist for this.

## 4. Editing model

All edits go through `DocumentEditor`. A command either runs as a transaction or
inside an explicit edit group. Nested edit groups collapse into one semantic undo
unit. If a transaction's operation reports failure or throws, the editor restores
the state captured before it started, so a failed edit leaves the model unchanged.

The undo history stores change sets, so undo and redo replay only what changed.
Deriving each change set currently takes a full copy of the document before and
after the transaction, which makes the cost of an edit proportional to document
size. This is a known performance limit and is not a correctness issue. Replacing
the before and after copies with targeted capture is the main editor-performance
follow-up.

Tracked changes are represented as revisions in the model. The C bridge records
revisions when track-changes is enabled, and accept and reject operate on those
records.

## 5. Layout and rendering

Layout is a pipeline: resolve formatting, break lines, paginate into columns and
pages, then emit fragments. The scheduler cancels superseded layout work when a
newer edit arrives, so a fast typist does not queue stale pagination. Results are
published as immutable snapshots, which lets a host read the last complete layout
while the next one is being computed.

Rendering emits a display list: a binary stream that begins with a magic number
and a format version. Hosts validate the magic before interpreting the stream. The
display-list cache is keyed by layout generation, so it is reused only while the
layout it was built from is still current.

Several layout and resolution classes (`StyleResolver`, `LayoutEngine`,
`LayoutPipeline`, `LayoutPaginator`, `NumberingResolver`, `SemanticResolver`,
`TextServices`) hold borrowed references to their collaborators and do not own
them. The collaborators must outlive the object that borrows them. Constructors
that would bind a temporary are deleted, so this mistake is a compile error.

## 6. Native container and recovery

Native files use a fixed header, TLV-encoded records, and a block directory. The
whole file carries a CRC-64 (XZ variant), and the integrity report classifies
problems by severity and by block.

Saves are atomic. The new content is written to a temporary sibling file and then
moved over the target, so an interrupted save leaves the previous file intact. A
separate recovery journal holds autosave copies so unsaved work can be recovered
after a crash. The journal is currently implemented for Windows only.

## 7. OOXML and the bounded ZIP codec

DOCX import reads the ZIP central directory, validates every local header,
checks each entry's CRC-32 and declared size, and rejects duplicate names. The
decoder supports the STORE and DEFLATE methods only. Limits are enforced before
and during decoding:

- The package may not exceed 1 GiB.
- A single entry may not declare more than 256 MiB of uncompressed data.
- The uncompressed total across all entries may not exceed 1 GiB.
- Deflate output is refused the moment it would exceed the size declared for the
  entry, so a hostile stream cannot allocate past its declared size.

These limits bound memory. They do not bound CPU time, and the parser runs in the
calling process. See `SECURITY.md` for what is and is not guaranteed.

## 8. The C ABI boundary

`NativeBridge/idoc_capi.cpp` is the only part of the engine that exports a
stable C interface. It owns the session registry: every session is a slot holding
a shared pointer and a generation number, and the handle the host receives
encodes both. Each call pins its session for its duration. Destroying a session
invalidates every copy of its handle, and a call on an invalid handle returns
`IDOC_ERR_ARG` without touching memory.

Exceptions never cross the ABI. Each entry point catches them and reports a
status code, with a human-readable message available from `idoc_last_error` on
the calling thread. Text and path inputs have length-prefixed variants that
validate UTF-8, reject embedded NUL characters, and enforce documented limits.

## 9. Threading

Each session serialises its own calls with an internal mutex. Different sessions
are independent and may run concurrently on different threads. The session
registry has its own lock, held only while looking up or releasing a handle.
Layout runs on a worker thread owned by the scheduler. Each job carries its own
cancellation flag, and starting a newer job cancels the one it supersedes.

## 10. Naming

The suite has three parts, and each name means one thing:

| Name | What it is | Where the name appears |
|------|------------|------------------------|
| iDoc | The document engine and its file format | `idoc::` namespaces, the `.idoc` extension, `idoc_*` C functions, `.idoc-journal` recovery files |
| iUI | The UI framework | root namespace and assembly `iUI`, native library `iUI.Native`, C++ namespace `iui` |
| iWord | The word-processing application built on iDoc and iUI | the `iWord` assembly and its window titles |

The engine does not put the application's name into anything it writes. The one
exception is deliberate: it still recognises recovery journals named
`*.iword-journal` by earlier builds, so work lost to a crash before upgrading
remains recoverable.

## 11. Testing

The regression suite lives in `tests/` and runs as a single executable,
`iDocTests`. It covers the model, editing, layout, typography, storage recovery,
the OOXML codec, publishing, the C bridge, and hostile-input cases for malformed
ZIP and DEFLATE data and for invalid handles and strings. The suite is
`assert()`-based, so the test build always keeps assertions enabled, including in
Release configurations. The repository includes a CI workflow that runs the suite
in Release and under AddressSanitizer and UndefinedBehaviorSanitizer, and runs the
libFuzzer harnesses in `fuzz/` for a bounded time.

## Source layout of the large units

Three formerly monolithic files are split by responsibility (behavior unchanged):

- `modules/editing/src/editor_*.cpp` share `editor_internal.hpp`: core, transactions,
  navigation, text, clipboard, structure, formatting.
- `modules/layout/src/layout_paginator.cpp` holds the per-section loop; tables, notes
  and floating objects live in `paginator_tables.cpp`, `paginator_notes.cpp`,
  `paginator_objects.cpp` with `paginator_internal.hpp` (`PhaseContext`).
- `modules/typography/src/layout/text_metrics.cpp` (base/stub), `text_metrics_glyph.cpp`
  (glyph runs, hit testing), `text_metrics_word.cpp` (cached/DirectWrite metrics),
  shared helpers in `text_metrics_internal.hpp`.
