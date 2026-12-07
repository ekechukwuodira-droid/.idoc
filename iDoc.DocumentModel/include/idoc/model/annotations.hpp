// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
#include "idoc/model/paragraph.hpp"
#include "idoc/model/numbering.hpp"
#include "idoc/model/content_ref.hpp"
#include <optional>
#include <string>
#include <vector>
namespace idoc::model {
enum class NoteRestartRule:uint8_t{kContinuous=0,kPerPage=1,kPerSection=2};
struct Note{std::string note_id;std::vector<ContentRef> content;std::optional<NumberFormat> number_format;NoteRestartRule restart_rule=NoteRestartRule::kContinuous;bool operator==(const Note&o)const{return note_id==o.note_id&&content==o.content&&number_format==o.number_format&&restart_rule==o.restart_rule;}};
struct FootnotesEndnotes{std::vector<Note> footnotes,endnotes;bool operator==(const FootnotesEndnotes&o)const{return footnotes==o.footnotes&&endnotes==o.endnotes;}};
struct Comment{std::string comment_id,author,created_at;std::vector<ContentRef> content;std::string anchor_run_id;std::optional<std::string> anchor_end_run_id,parent_comment_id;bool resolved=false;bool operator==(const Comment&o)const{return comment_id==o.comment_id&&author==o.author&&created_at==o.created_at&&content==o.content&&anchor_run_id==o.anchor_run_id&&anchor_end_run_id==o.anchor_end_run_id&&parent_comment_id==o.parent_comment_id&&resolved==o.resolved;}};
struct Comments{std::vector<Comment> comments;DocumentContent content;bool operator==(const Comments&o)const{return comments==o.comments&&content==o.content;}};
struct Bookmark{std::string bookmark_id,name,start_run_id,end_run_id;bool operator==(const Bookmark&o)const{return bookmark_id==o.bookmark_id&&name==o.name&&start_run_id==o.start_run_id&&end_run_id==o.end_run_id;}};
struct Hyperlink{std::string hyperlink_id,target;std::optional<std::string> tooltip,anchor_start_run_id,anchor_end_run_id;bool operator==(const Hyperlink&o)const{return hyperlink_id==o.hyperlink_id&&target==o.target&&tooltip==o.tooltip&&anchor_start_run_id==o.anchor_start_run_id&&anchor_end_run_id==o.anchor_end_run_id;}};
struct BookmarksHyperlinks{std::vector<Bookmark> bookmarks;std::vector<Hyperlink> hyperlinks;bool operator==(const BookmarksHyperlinks&o)const{return bookmarks==o.bookmarks&&hyperlinks==o.hyperlinks;}};
}
