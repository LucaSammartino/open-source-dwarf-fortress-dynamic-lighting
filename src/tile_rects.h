#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace tile_rects {

// Cover nonzero cells in grid (w * h) with disjoint axis-aligned rectangles.
// Uses the mask as scratch storage.
template <typename Rect, typename Visit>
inline void rectangles(const Rect &area, std::vector<std::uint8_t> &grid, const Visit &visit) {
    if (area.w <= 0 || area.h <= 0)
        return;
    const std::size_t stride = static_cast<std::size_t>(area.w);
    for (int y = 0; y < area.h; ++y) {
        std::uint8_t *row = grid.data() + static_cast<std::size_t>(y) * stride;
        for (int x = 0; x < area.w;) {
            const std::uint8_t value = row[x];
            if (!value) {
                ++x;
                continue;
            }
            int end = x + 1;
            while (end < area.w && row[end] == value)
                ++end;
            int bottom = y + 1;
            while (bottom < area.h) {
                const std::uint8_t *next =
                    row + static_cast<std::size_t>(bottom - y) * stride;
                if (!std::all_of(next + x, next + end,
                                 [value](std::uint8_t v) { return v == value; }))
                    break;
                ++bottom;
            }
            for (int row_i = y + 1; row_i < bottom; ++row_i) {
                std::fill_n(row + static_cast<std::size_t>(row_i - y) * stride + x,
                            end - x, std::uint8_t{0});
            }
            visit(Rect{area.x + x, area.y + y, end - x, bottom - y}, value);
            x = end;
        }
    }
}

} // namespace tile_rects
