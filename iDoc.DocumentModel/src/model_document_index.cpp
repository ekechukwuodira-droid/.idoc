// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#include "idoc/model/document_index.hpp"
#include "idoc/model/story_registry.hpp"
#include "idoc/model/utf8.hpp"

#include <algorithm>
#include <limits>
#include <utility>
#include <string_view>

namespace idoc::model {

namespace {
constexpr std::size_t kNpos = std::numeric_limits<std::size_t>::max();

bool contains(const std::vector<const Table*>& v, const Table* t) {
    return std::find(v.begin(), v.end(), t) != v.end();
}

void hash_bytes(uint64_t& h, std::string_view value) {
    // FNV-1a is deterministic and deliberately cheap; this is an invalidation
    // fingerprint, not a security hash.
    for (unsigned char c : value) {
        h ^= c;
        h *= 1099511628211ull;
    }
    h ^= 0xffu;
    h *= 1099511628211ull;
}

void hash_id(uint64_t& h, const char* domain, const std::string& id) {
    hash_bytes(h, domain);
    hash_bytes(h, id);
}

void hash_refs(uint64_t& h, const char* domain, const std::vector<ContentRef>& refs) {
    hash_id(h, domain, std::to_string(refs.size()));
    for (const auto& ref : refs) {
        hash_id(h, domain, ref.content_id);
        h ^= static_cast<uint8_t>(ref.type);
        h *= 1099511628211ull;
    }
}
} // namespace

template <typename T>
bool DocumentIndex::put(PtrMap<T>& map, const char* domain, const std::string& id, const T* ptr) {
    if (id.empty()) return false; // empty IDs are never identities (see validator)
    if (!map.emplace(id, ptr).second) {
        duplicates_.push_back(DuplicateId{domain, id}); // first occurrence wins
        return false;
    }
    return true;
}

void DocumentIndex::clear() {
    paragraphs_.clear(); runs_.clear(); run_paragraphs_.clear(); tables_by_id_.clear();
    rows_.clear(); cells_.clear(); sections_by_id_.clear(); styles_by_id_.clear();
    abstract_nums_by_id_.clear(); numbering_instances_by_id_.clear(); fields_by_id_.clear();
    footnotes_by_id_.clear(); endnotes_by_id_.clear(); comments_by_id_.clear();
    bookmarks_by_id_.clear(); hyperlinks_by_id_.clear(); resources_by_id_.clear();
    revisions_by_id_.clear(); objects_by_id_.clear(); objects_by_paragraph_.clear();
    paragraph_locations_.clear(); table_locations_.clear();
    paragraph_sections_.clear(); table_sections_.clear();
    duplicates_.clear();
    built_counts_ = Counts{};
    built_identity_hash_ = 0;
}

DocumentIndex::Counts DocumentIndex::current_counts() const {
    Counts c;
    if (document_content) c.paragraphs = document_content->paragraphs.size();
    if (comments) c.comment_paragraphs = comments->content.paragraphs.size();
    if (tables) c.tables = tables->tables.size();
    if (sections) c.sections = sections->sections.size();
    if (notes) { c.footnotes = notes->footnotes.size(); c.endnotes = notes->endnotes.size(); }
    if (comments) c.comments = comments->comments.size();
    if (styles) c.styles = styles->definitions.size();
    if (fields) c.fields = fields->fields.size();
    if (objects) c.objects = objects->objects.size();
    return c;
}

uint64_t DocumentIndex::current_identity_hash() const {
    uint64_t h = 1469598103934665603ull;
    if (document_content) {
        for (const auto& p : document_content->paragraphs) {
            hash_id(h, "paragraph", p.paragraph_id);
            for (const auto& r : p.runs) hash_id(h, "run", r.run_id);
        }
    }
    if (comments) {
        for (const auto& p : comments->content.paragraphs) {
            hash_id(h, "comment-paragraph", p.paragraph_id);
            for (const auto& r : p.runs) hash_id(h, "comment-run", r.run_id);
        }
        for (const auto& c : comments->comments) { hash_id(h, "comment", c.comment_id); hash_refs(h, "comment-content", c.content); }
    }
    if (tables) {
        for (const auto& t : tables->tables) {
            hash_id(h, "table", t.table_id);
            for (const auto& row : t.rows) {
                hash_id(h, "row", row.row_id);
                for (const auto& cell : row.cells) {
                    hash_id(h, "cell", cell.cell_id);
                    hash_refs(h, "cell-content", cell.content);
                }
            }
        }
    }
    if (sections) {
        for (const auto& s : sections->sections) {
            hash_id(h, "section", s.section_id);
            hash_refs(h, "section-content", s.content);
            const auto hash_hf = [&](const std::optional<HeaderFooterContent>& hf, const char* domain) {
                if (hf) hash_refs(h, domain, hf->content);
                else hash_id(h, domain, "<none>");
            };
            hash_hf(s.headers.default_, "header-default"); hash_hf(s.headers.first, "header-first"); hash_hf(s.headers.even, "header-even");
            hash_hf(s.footers.default_, "footer-default"); hash_hf(s.footers.first, "footer-first"); hash_hf(s.footers.even, "footer-even");
        }
    }
    if (styles) for (const auto& x : styles->definitions) hash_id(h, "style", x.style_id);
    if (numbering) {
        for (const auto& x : numbering->abstract_nums) hash_id(h, "abstract-num", x.abstract_num_id);
        for (const auto& x : numbering->instances) hash_id(h, "numbering-instance", x.instance_id);
    }
    if (fields) for (const auto& x : fields->fields) hash_id(h, "field", x.field_id);
    if (notes) {
        for (const auto& x : notes->footnotes) { hash_id(h, "footnote", x.note_id); hash_refs(h, "footnote-content", x.content); }
        for (const auto& x : notes->endnotes) { hash_id(h, "endnote", x.note_id); hash_refs(h, "endnote-content", x.content); }
    }
    if (bookmarks_hyperlinks) {
        for (const auto& x : bookmarks_hyperlinks->bookmarks) hash_id(h, "bookmark", x.bookmark_id);
        for (const auto& x : bookmarks_hyperlinks->hyperlinks) hash_id(h, "hyperlink", x.hyperlink_id);
    }
    if (resources) for (const auto& x : resources->entries) hash_id(h, "resource", x.resource_id);
    if (revisions) for (const auto& x : revisions->revisions) hash_id(h, "revision", x.revision_id);
    if (objects) for (const auto& x : objects->objects) hash_id(h, "object", x.object_id);
    return h;
}

bool DocumentIndex::looks_stale() const {
    return !(current_counts() == built_counts_) || current_identity_hash() != built_identity_hash_;
}

void DocumentIndex::ensure_fresh() const {
    if (!looks_stale()) return;
    const_cast<DocumentIndex*>(this)->rebuild();
}

void DocumentIndex::reset(const Sources& s) {
    document_content = s.document_content; tables = s.tables; notes = s.notes;
    numbering = s.numbering; styles = s.styles; fields = s.fields; comments = s.comments;
    bookmarks_hyperlinks = s.bookmarks_hyperlinks; resources = s.resources;
    revisions = s.revisions; sections = s.sections; objects = s.objects;
    rebuild();
}

void DocumentIndex::reset(const DocumentContent* dc, const Tables* ts, const FootnotesEndnotes* ns,
                          const NumberingDefinitions* nums, const Styles* st, const Fields* fs,
                          const Comments* cs, const BookmarksHyperlinks* bh,
                          const ResourceIndex* rs, const RevisionLog* revs, const Sections* secs) {
    Sources s;
    s.document_content = dc; s.tables = ts; s.notes = ns; s.numbering = nums; s.styles = st;
    s.fields = fs; s.comments = cs; s.bookmarks_hyperlinks = bh; s.resources = rs;
    s.revisions = revs; s.sections = secs;
    s.objects = objects; // keep any previously attached objects block
    reset(s);
}

void DocumentIndex::rebuild() {
    clear();
    ++generation_;

    if (document_content) {
        for (const auto& p : document_content->paragraphs) {
            put(paragraphs_, "paragraph", p.paragraph_id, &p);
            for (const auto& r : p.runs) {
                if (put(runs_, "run", r.run_id, &r)) run_paragraphs_[r.run_id] = &p;
            }
        }
    }
    // Annotation-story paragraphs are indexed in the same identity maps so
    // references remain resolvable, but they are never traversed as body
    // content and therefore cannot affect pagination/word count.
    if (comments) {
        for (const auto& p : comments->content.paragraphs) {
            put(paragraphs_, "comment-paragraph", p.paragraph_id, &p);
            for (const auto& r : p.runs) {
                if (put(runs_, "comment-run", r.run_id, &r)) run_paragraphs_[r.run_id] = &p;
            }
        }
    }
    if (tables) {
        for (const auto& t : tables->tables) {
            put(tables_by_id_, "table", t.table_id, &t);
            for (const auto& row : t.rows) {
                put(rows_, "row", row.row_id, &row);
                for (const auto& cell : row.cells) put(cells_, "cell", cell.cell_id, &cell);
            }
        }
    }
    if (sections) for (const auto& s : sections->sections) put(sections_by_id_, "section", s.section_id, &s);
    if (styles) for (const auto& s : styles->definitions) put(styles_by_id_, "style", s.style_id, &s);
    if (numbering) {
        for (const auto& a : numbering->abstract_nums) put(abstract_nums_by_id_, "abstract_num", a.abstract_num_id, &a);
        for (const auto& i : numbering->instances) put(numbering_instances_by_id_, "numbering_instance", i.instance_id, &i);
    }
    if (fields) for (const auto& f : fields->fields) put(fields_by_id_, "field", f.field_id, &f);
    if (notes) {
        for (const auto& n : notes->footnotes) put(footnotes_by_id_, "footnote", n.note_id, &n);
        for (const auto& n : notes->endnotes) put(endnotes_by_id_, "endnote", n.note_id, &n);
    }
    if (comments) for (const auto& c : comments->comments) put(comments_by_id_, "comment", c.comment_id, &c);
    if (bookmarks_hyperlinks) {
        for (const auto& b : bookmarks_hyperlinks->bookmarks) put(bookmarks_by_id_, "bookmark", b.bookmark_id, &b);
        for (const auto& h : bookmarks_hyperlinks->hyperlinks) put(hyperlinks_by_id_, "hyperlink", h.hyperlink_id, &h);
    }
    if (resources) for (const auto& r : resources->entries) put(resources_by_id_, "resource", r.resource_id, &r);
    if (revisions) for (const auto& r : revisions->revisions) put(revisions_by_id_, "revision", r.revision_id, &r);
    if (objects) {
        for (const auto& o : objects->objects) {
            put(objects_by_id_, "object", o.object_id, &o);
            if (!o.anchor_paragraph_id.empty()) objects_by_paragraph_[o.anchor_paragraph_id].push_back(&o);
        }
    }

    // ---- content locations -------------------------------------------------
    // Every container is indexed independently. (Previously an early
    // `if (!sections) return;` silently dropped table-cell, note and comment
    // locations whenever no Sections block was supplied.)
    auto index_content = [&](const std::vector<ContentRef>& refs, ContentLocation::Container container,
                             const std::string& owner, std::size_t outer, std::size_t inner,
                             const std::string& parent) {
        for (std::size_t i = 0; i < refs.size(); ++i) {
            const auto& ref = refs[i];
            if (ref.content_id.empty()) continue;
            ContentLocation loc{container, owner, outer, inner, i, parent};
            auto& target = ref.type == ContentType::kParagraph ? paragraph_locations_ : table_locations_;
            target[ref.content_id].push_back(std::move(loc));
        }
    };

    if (sections) {
        for (const auto& s : sections->sections) {
            index_content(s.content, ContentLocation::Container::kSection, s.section_id, 0, 0, {});
            auto index_hf = [&](const HeaderFooterSet& set, bool header) {
                const auto add = [&](const std::optional<HeaderFooterContent>& c, ContentLocation::Container kind) {
                    if (c) index_content(c->content, kind, s.section_id, 0, 0, {});
                };
                add(set.default_, header ? StoryContainer::kHeaderDefault : StoryContainer::kFooterDefault);
                add(set.first,    header ? StoryContainer::kHeaderFirst   : StoryContainer::kFooterFirst);
                add(set.even,     header ? StoryContainer::kHeaderEven    : StoryContainer::kFooterEven);
            };
            index_hf(s.headers, true);
            index_hf(s.footers, false);

            std::vector<const Table*> active;
            propagate_section(s.content, &s, active);
        }
    }
    if (tables) {
        for (const auto& t : tables->tables) {
            for (std::size_t ri = 0; ri < t.rows.size(); ++ri) {
                const auto& row = t.rows[ri];
                for (std::size_t ci = 0; ci < row.cells.size(); ++ci) {
                    const auto& cell = row.cells[ci];
                    index_content(cell.content, ContentLocation::Container::kTableCell,
                                  cell.cell_id, ri, ci, t.table_id);
                }
            }
        }
    }
    if (notes) {
        for (const auto& n : notes->footnotes)
            index_content(n.content, ContentLocation::Container::kFootnote, n.note_id, 0, 0, {});
        for (const auto& n : notes->endnotes)
            index_content(n.content, ContentLocation::Container::kEndnote, n.note_id, 0, 0, {});
    }
    if (comments) {
        for (const auto& c : comments->comments)
            index_content(c.content, ContentLocation::Container::kComment, c.comment_id, 0, 0, {});
    }

    built_counts_ = current_counts();
    built_identity_hash_ = current_identity_hash();
}

// Marks refs (and, transitively, everything inside body tables) as belonging
// to `section`. `active` is the current table recursion path: a table that
// (illegally) contains itself is skipped instead of recursing forever.
void DocumentIndex::propagate_section(const std::vector<ContentRef>& refs, const Section* section,
                                      std::vector<const Table*>& active) {
    for (const auto& ref : refs) {
        if (ref.content_id.empty()) continue;
        if (ref.type == ContentType::kParagraph) {
            paragraph_sections_.emplace(ref.content_id, section); // first section wins
        } else {
            table_sections_.emplace(ref.content_id, section);
            // Rebuild-time traversal must not call the public lookup path: find_table()
            // invokes ensure_fresh(), which would recursively rebuild this index while
            // it is already rebuilding. Resolve directly against the map populated above.
            const auto table_it = tables_by_id_.find(ref.content_id);
            const Table* t = table_it == tables_by_id_.end() ? nullptr : table_it->second;
            if (!t || contains(active, t)) continue;
            active.push_back(t);
            for (const auto& row : t->rows)
                for (const auto& cell : row.cells) propagate_section(cell.content, section, active);
            active.pop_back();
        }
    }
}

void DocumentIndex::collect_deep(const std::vector<ContentRef>& refs, std::vector<const Paragraph*>& out,
                                 std::vector<const Table*>& active) const {
    for (const auto& ref : refs) {
        if (ref.type == ContentType::kParagraph) {
            if (const Paragraph* p = find_paragraph(ref.content_id)) out.push_back(p);
        } else {
            const Table* t = find_table(ref.content_id);
            if (!t || contains(active, t)) continue;
            active.push_back(t);
            for (const auto& row : t->rows)
                for (const auto& cell : row.cells) collect_deep(cell.content, out, active);
            active.pop_back();
        }
    }
}

// ---- lookups ---------------------------------------------------------------
namespace {
template <typename Map>
auto lookup(const Map& m, const std::string& id) -> typename Map::mapped_type {
    auto i = m.find(id);
    return i == m.end() ? nullptr : i->second;
}
} // namespace

const Paragraph* DocumentIndex::find_paragraph(const std::string& id) const { ensure_fresh(); return lookup(paragraphs_, id); }
const Run* DocumentIndex::find_run(const std::string& id) const { ensure_fresh(); return lookup(runs_, id); }
const Paragraph* DocumentIndex::paragraph_of_run(const std::string& id) const { ensure_fresh(); return lookup(run_paragraphs_, id); }
const Table* DocumentIndex::find_table(const std::string& id) const { ensure_fresh(); return lookup(tables_by_id_, id); }
const Row* DocumentIndex::find_row(const std::string& id) const { ensure_fresh(); return lookup(rows_, id); }
const Cell* DocumentIndex::find_cell(const std::string& id) const { ensure_fresh(); return lookup(cells_, id); }
const Section* DocumentIndex::find_section(const std::string& id) const { ensure_fresh(); return lookup(sections_by_id_, id); }
const StyleDefinition* DocumentIndex::find_style(const std::string& id) const { ensure_fresh(); return lookup(styles_by_id_, id); }
const AbstractNum* DocumentIndex::find_abstract_num(const std::string& id) const { ensure_fresh(); return lookup(abstract_nums_by_id_, id); }
const NumberingInstance* DocumentIndex::find_numbering_instance(const std::string& id) const { ensure_fresh(); return lookup(numbering_instances_by_id_, id); }
const Field* DocumentIndex::find_field(const std::string& id) const { ensure_fresh(); return lookup(fields_by_id_, id); }
const Note* DocumentIndex::find_note(NoteKind kind, const std::string& id) const {
    ensure_fresh();
    return lookup(kind == NoteKind::kFootnote ? footnotes_by_id_ : endnotes_by_id_, id);
}
const Comment* DocumentIndex::find_comment(const std::string& id) const { ensure_fresh(); return lookup(comments_by_id_, id); }
const Bookmark* DocumentIndex::find_bookmark(const std::string& id) const { ensure_fresh(); return lookup(bookmarks_by_id_, id); }
const Hyperlink* DocumentIndex::find_hyperlink(const std::string& id) const { ensure_fresh(); return lookup(hyperlinks_by_id_, id); }
const ResourceEntry* DocumentIndex::find_resource(const std::string& id) const { ensure_fresh(); return lookup(resources_by_id_, id); }
const Revision* DocumentIndex::find_revision(const std::string& id) const { ensure_fresh(); return lookup(revisions_by_id_, id); }
const DocumentObject* DocumentIndex::find_object(const std::string& id) const { ensure_fresh(); return lookup(objects_by_id_, id); }

const std::vector<const DocumentObject*>& DocumentIndex::objects_anchored_to(const std::string& id) const {
    ensure_fresh();
    static const std::vector<const DocumentObject*> empty;
    auto i = objects_by_paragraph_.find(id);
    return i == objects_by_paragraph_.end() ? empty : i->second;
}

const std::vector<DocumentIndex::ContentLocation>& DocumentIndex::locations_of(const ContentRef& ref) const {
    ensure_fresh();
    return locations_of(ref.type, ref.content_id);
}
const std::vector<DocumentIndex::ContentLocation>& DocumentIndex::locations_of(ContentType type, const std::string& id) const {
    ensure_fresh();
    static const std::vector<ContentLocation> empty;
    const auto& m = type == ContentType::kParagraph ? paragraph_locations_ : table_locations_;
    auto i = m.find(id);
    return i == m.end() ? empty : i->second;
}
const std::vector<DocumentIndex::ContentLocation>& DocumentIndex::locations_of_paragraph(const std::string& id) const {
    return locations_of(ContentType::kParagraph, id);
}
const std::vector<DocumentIndex::ContentLocation>& DocumentIndex::locations_of_table(const std::string& id) const {
    return locations_of(ContentType::kTable, id);
}

const Section* DocumentIndex::section_of_paragraph(const std::string& id) const {
    ensure_fresh(); return lookup(paragraph_sections_, id); }
const Section* DocumentIndex::section_of_table(const std::string& id) const {
    ensure_fresh(); return lookup(table_sections_, id); }

const DocumentIndex::ContentLocation* DocumentIndex::find_location(const StoryLocation& story,
                                                                   const std::string& paragraph_id) const {
    auto it = paragraph_locations_.find(paragraph_id);
    if (it == paragraph_locations_.end()) return nullptr;
    for (const auto& loc : it->second)
        if (loc.container == story.container && loc.owner_id == story.owner_id) return &loc;
    return nullptr;
}

// ---- stories & traversal ---------------------------------------------------
const std::vector<ContentRef>* DocumentIndex::story_refs(const StoryLocation& story) const {
    ensure_fresh();
    StoryRegistry registry(*this);
    return registry.content(StoryId{story.container, story.owner_id});
}

std::vector<const Paragraph*> DocumentIndex::body_paragraphs_in_order() const {
    ensure_fresh();
    std::vector<const Paragraph*> out;
    if (!sections) return out;
    for (const auto& s : sections->sections)
        for (const auto& ref : s.content)
            if (ref.type == ContentType::kParagraph)
                if (const Paragraph* p = find_paragraph(ref.content_id)) out.push_back(p);
    return out;
}

std::vector<const Table*> DocumentIndex::body_tables_in_order() const {
    ensure_fresh();
    std::vector<const Table*> out;
    if (!sections) return out;
    for (const auto& s : sections->sections)
        for (const auto& ref : s.content)
            if (ref.type == ContentType::kTable)
                if (const Table* t = find_table(ref.content_id)) out.push_back(t);
    return out;
}

std::vector<const Paragraph*> DocumentIndex::body_paragraphs_deep_in_order() const {
    ensure_fresh();
    std::vector<const Paragraph*> out;
    if (!sections) return out;
    std::vector<const Table*> active;
    for (const auto& s : sections->sections) collect_deep(s.content, out, active);
    return out;
}

std::vector<const Paragraph*> DocumentIndex::paragraphs_in_story(const StoryLocation& story, bool deep) const {
    ensure_fresh();
    std::vector<const Paragraph*> out;
    const auto* refs = story_refs(story);
    if (!refs) return out;
    if (deep) {
        std::vector<const Table*> active;
        collect_deep(*refs, out, active);
    } else {
        for (const auto& ref : *refs)
            if (ref.type == ContentType::kParagraph)
                if (const Paragraph* p = find_paragraph(ref.content_id)) out.push_back(p);
    }
    return out;
}

bool DocumentIndex::has_any_id(const std::string& id) const {
    ensure_fresh();
    if (id.empty()) return false;
    return paragraphs_.count(id) || runs_.count(id) || tables_by_id_.count(id) || rows_.count(id) ||
           cells_.count(id) || sections_by_id_.count(id) || styles_by_id_.count(id) ||
           abstract_nums_by_id_.count(id) || numbering_instances_by_id_.count(id) ||
           fields_by_id_.count(id) || footnotes_by_id_.count(id) || endnotes_by_id_.count(id) ||
           comments_by_id_.count(id) || bookmarks_by_id_.count(id) || hyperlinks_by_id_.count(id) ||
           resources_by_id_.count(id) || revisions_by_id_.count(id) || objects_by_id_.count(id);
}

// ---- editor positions ------------------------------------------------------
bool DocumentIndex::is_valid_position(const DocumentPosition& position) const {
    ensure_fresh();
    const Paragraph* p = find_paragraph(position.paragraph_id);
    if (!p || !find_location(position.story, position.paragraph_id)) return false;
    if (!position.run_id) return true;
    const Run* r = find_run(*position.run_id);
    if (!r || paragraph_of_run(*position.run_id) != p) return false;
    return position.offset <= utf8_codepoint_length(r->text);
}

const Paragraph* DocumentIndex::paragraph_for_position(const DocumentPosition& position) const {
    ensure_fresh();
    return is_valid_position(position) ? find_paragraph(position.paragraph_id) : nullptr;
}

const Run* DocumentIndex::run_for_position(const DocumentPosition& position) const {
    ensure_fresh();
    if (!is_valid_position(position) || !position.run_id) return nullptr;
    return find_run(*position.run_id);
}

std::size_t DocumentIndex::run_codepoint_length(const DocumentPosition& position) const {
    const Run* r = run_for_position(position);
    return r ? utf8_codepoint_length(r->text) : 0;
}

DocumentPosition DocumentIndex::clamp_position(const DocumentPosition& position) const {
    ensure_fresh();
    DocumentPosition out = position;
    const Paragraph* p = find_paragraph(out.paragraph_id);
    if (!p) return out;

    if (!find_location(out.story, out.paragraph_id)) {
        // The ID is still meaningful, but the supplied story is stale. Use the
        // first indexed occurrence as a deterministic recovery location.
        auto locs = paragraph_locations_.find(out.paragraph_id);
        if (locs != paragraph_locations_.end() && !locs->second.empty()) {
            out.story.container = locs->second.front().container;
            out.story.owner_id = locs->second.front().owner_id;
        }
    }

    if (out.run_id) {
        const Run* r = find_run(*out.run_id);
        if (!r || paragraph_of_run(*out.run_id) != p) {
            out.run_id.reset();
            out.offset = 0;
            out.affinity = PositionAffinity::kDownstream;
        } else {
            out.offset = std::min(out.offset, utf8_codepoint_length(r->text));
        }
    }
    return out;
}

namespace {
std::size_t paragraph_offset(const Paragraph& p, const DocumentPosition& pos) {
    if (!pos.run_id) {
        if (pos.affinity == PositionAffinity::kUpstream) {
            std::size_t total = 0;
            for (const auto& r : p.runs) total += utf8_codepoint_length(r.text);
            return total;
        }
        return 0;
    }
    std::size_t total = 0;
    for (const auto& r : p.runs) {
        const std::size_t len = utf8_codepoint_length(r.text);
        if (r.run_id == *pos.run_id) return total + std::min(pos.offset, len);
        total += len;
    }
    return total;
}
} // namespace

bool DocumentIndex::same_story(const DocumentPosition& a, const DocumentPosition& b) const {
    return a.story == b.story;
}

int DocumentIndex::compare_positions(const DocumentPosition& a, const DocumentPosition& b) const {
    ensure_fresh();
    if (!same_story(a, b)) {
        // Cross-story selections are not meaningful. Return a deterministic
        // ordering only so callers can sort diagnostics; editing code should
        // check same_story() first.
        if (a.story.container != b.story.container) return a.story.container < b.story.container ? -1 : 1;
        return a.story.owner_id < b.story.owner_id ? -1 : (a.story.owner_id == b.story.owner_id ? 0 : 1);
    }
    if (a.paragraph_id == b.paragraph_id) {
        const Paragraph* p = find_paragraph(a.paragraph_id);
        if (!p) return 0;
        const std::size_t ao = paragraph_offset(*p, a);
        const std::size_t bo = paragraph_offset(*p, b);
        if (ao != bo) return ao < bo ? -1 : 1;
        // Equivalent insertion points compare equal regardless of affinity.
        return 0;
    }
    // O(1) via the location table instead of scanning the story's ref list.
    const ContentLocation* la = find_location(a.story, a.paragraph_id);
    const ContentLocation* lb = find_location(b.story, b.paragraph_id);
    const std::size_t ai = la ? la->content_index : kNpos;
    const std::size_t bi = lb ? lb->content_index : kNpos;
    if (ai != bi) return ai < bi ? -1 : 1;
    return a.paragraph_id < b.paragraph_id ? -1 : 1; // unresolved: stable tie-break
}

NormalizedSelection DocumentIndex::normalize_selection(const DocumentSelection& selection) const {
    ensure_fresh();
    NormalizedSelection out{selection.anchor, selection.active, true};
    if (!same_story(selection.anchor, selection.active)) {
        // Keep the caller's anchor/active pair intact; a command layer should
        // reject cross-story editing rather than silently joining two stories.
        return out;
    }
    if (compare_positions(selection.anchor, selection.active) <= 0) {
        out.start = selection.anchor; out.end = selection.active; out.forward = true;
    } else {
        out.start = selection.active; out.end = selection.anchor; out.forward = false;
    }
    return out;
}

} // namespace idoc::model
