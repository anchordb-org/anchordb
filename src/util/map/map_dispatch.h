// Copyright 2026 Tassok Imam Wasi

// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except in compliance with the License.
// You may obtain a copy of the License at

//     http://www.apache.org/licenses/LICENSE-2.0

// Unless required by applicable law or agreed to in writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.

#pragma once

#include "anchordb/anchordb_namespace.h"
#include "anchordb/options.h"
#include "util/map/linear.h"
#include "util/map/robinhood.h"
#include "util/map/swiss.h"
#include "util/utility.h"
#include <cstddef>
#include <type_traits>
#include <variant>

namespace ANCHORDB_NAMESPACE {

template <typename Entry> class MapDispatch {
  public:
    MapDispatch() = default;

    MapDispatch(size_t capacity, MapType mt) {
        switch (mt) {
        case MapType::Linear: map_.template emplace<LinearMap<Entry>>(capacity); break;
        case MapType::RobbinHood: map_.template emplace<RobinHoodMap<Entry>>(capacity); break;
        case MapType::Swiss: map_.template emplace<SwissMap<Entry>>(capacity); break;
        default: map_.template emplace<std::monostate>(); break;
        }
    }

    bool has_map() { return !std::holds_alternative<std::monostate>(map_); }

    bool contains(KeyHash hkey) const {
        return std::visit(
            [hkey](const auto &active_map) -> bool {
                using T = std::decay_t<decltype(active_map)>;
                if constexpr (std::is_same_v<T, std::monostate>) {
                    return false;
                } else {
                    return active_map.contains(hkey);
                }
            },
            map_);
    }

    Entry get(KeyHash hkey) const {
        static const Entry empty_entry{};
        return std::visit(
            [hkey](const auto &active_map) -> Entry {
                using T = std::decay_t<decltype(active_map)>;
                if constexpr (std::is_same_v<T, std::monostate>) {
                    return empty_entry;
                } else {
                    return active_map.get(hkey);
                }
            },
            map_);
    }

    void insert(KeyHash hkey, Entry value) {
        std::visit(
            [hkey, value](auto &active_map) {
                using T = std::decay_t<decltype(active_map)>;
                if constexpr (!std::is_same_v<T, std::monostate>) { active_map.insert(hkey, value); }
            },
            map_);
    }

    Entry remove(KeyHash hkey) {
        return std::visit(
            [hkey](auto &active_map) -> Entry {
                using T = std::decay_t<decltype(active_map)>;
                if constexpr (std::is_same_v<T, std::monostate>) {
                    return Entry{};
                } else {
                    return active_map.remove(hkey);
                }
            },
            map_);
    }

    void clear() {
        std::visit(
            [](auto &active_map) {
                using T = std::decay_t<decltype(active_map)>;
                if constexpr (!std::is_same_v<T, std::monostate>) { active_map.clear(); }
            },
            map_);
    }

    size_t size() const {
        return std::visit(
            [](const auto &active_map) -> size_t {
                using T = std::decay_t<decltype(active_map)>;
                if constexpr (std::is_same_v<T, std::monostate>) {
                    return 0;
                } else {
                    return active_map.size();
                }
            },
            map_);
    }

    size_t capacity() const {
        return std::visit(
            [](const auto &active_map) -> size_t {
                using T = std::decay_t<decltype(active_map)>;
                if constexpr (std::is_same_v<T, std::monostate>) {
                    return 0;
                } else {
                    return active_map.capacity();
                }
            },
            map_);
    }

  private:
    std::variant<std::monostate, LinearMap<Entry>, RobinHoodMap<Entry>, SwissMap<Entry>> map_;
};

} // namespace ANCHORDB_NAMESPACE
