// SPDX-License-Identifier: LicenseRef-LOEL-1.0-or-later
// Copyright (c) 2026 Luminiz Technologies Limited.
#pragma once
// Internal: reads an optional language tag from the document model without
// requiring the model to have one. If a model type has a `language` (or `lang`)
// member that is a std::string or std::optional<std::string>, it is used;
// otherwise the hint is empty. Lets the breaker pick up per-run / per-paragraph
// languages automatically the day the model grows such a field.
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace idoc::layout::detail {

inline std::string_view lang_value(const std::string& s) { return s; }
inline std::string_view lang_value(const std::optional<std::string>& s) {
    return s ? std::string_view(*s) : std::string_view{};
}

template <class T, class = void> struct has_language_member : std::false_type {};
template <class T>
struct has_language_member<T, std::void_t<decltype(lang_value(std::declval<const T&>().language))>>
    : std::true_type {};

template <class T, class = void> struct has_lang_member : std::false_type {};
template <class T>
struct has_lang_member<T, std::void_t<decltype(lang_value(std::declval<const T&>().lang))>> : std::true_type {};

template <class T>
std::string_view language_hint(const T& obj) {
    if constexpr (has_language_member<T>::value) return lang_value(obj.language);
    else if constexpr (has_lang_member<T>::value) return lang_value(obj.lang);
    else { (void)obj; return {}; }
}

} // namespace idoc::layout::detail
