// SPDX-License-Identifier: GPL-3.0-or-later
#include <zen/core/Selection.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace zen::core {

namespace {

const std::vector<Span> kNoSpans;

/// Sorts and merges overlapping or adjacent spans.
void normalize(std::vector<Span>& spans) {
    std::erase_if(spans, [](const Span& s) { return s.x1 <= s.x0; });
    if (spans.size() < 2) {
        return;
    }
    std::sort(spans.begin(), spans.end(), [](const Span& a, const Span& b) { return a.x0 < b.x0; });
    std::size_t out = 0;
    for (std::size_t i = 1; i < spans.size(); ++i) {
        if (spans[i].x0 <= spans[out].x1) {
            spans[out].x1 = std::max(spans[out].x1, spans[i].x1);
        } else {
            spans[++out] = spans[i];
        }
    }
    spans.resize(out + 1);
}

bool apply(SelectionMode mode, bool a, bool b) {
    switch (mode) {
    case SelectionMode::Replace:
        return b;
    case SelectionMode::Union:
        return a || b;
    case SelectionMode::Exclude:
        return a && !b;
    case SelectionMode::Intersect:
        return a && b;
    case SelectionMode::Xor:
        return a != b;
    }
    return false;
}

/// Boolean combination of two rows.
std::vector<Span> combineRow(const std::vector<Span>& a, const std::vector<Span>& b, SelectionMode mode) {
    std::vector<int> xs;
    xs.reserve(2 * (a.size() + b.size()));
    for (const Span& s : a) {
        xs.push_back(s.x0);
        xs.push_back(s.x1);
    }
    for (const Span& s : b) {
        xs.push_back(s.x0);
        xs.push_back(s.x1);
    }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    std::vector<Span> out;
    std::size_t ia = 0;
    std::size_t ib = 0;
    for (std::size_t i = 0; i + 1 < xs.size(); ++i) {
        const int x = xs[i];
        while (ia < a.size() && a[ia].x1 <= x) {
            ++ia;
        }
        while (ib < b.size() && b[ib].x1 <= x) {
            ++ib;
        }
        const bool inA = ia < a.size() && a[ia].x0 <= x;
        const bool inB = ib < b.size() && b[ib].x0 <= x;
        if (apply(mode, inA, inB)) {
            if (!out.empty() && out.back().x1 == x) {
                out.back().x1 = xs[i + 1];
            } else {
                out.push_back({x, xs[i + 1]});
            }
        }
    }
    return out;
}

std::uint64_t key(Point p) {
    return (static_cast<std::uint64_t>(static_cast<std::uint32_t>(p.x)) << 32) | static_cast<std::uint32_t>(p.y);
}

} // namespace

Selection Selection::fromRows(int top, Rows rows) {
    std::size_t first = 0;
    while (first < rows.size() && rows[first].empty()) {
        ++first;
    }
    std::size_t last = rows.size();
    while (last > first && rows[last - 1].empty()) {
        --last;
    }
    if (first == last) {
        return {};
    }
    auto data = std::make_shared<Data>();
    data->top = top + static_cast<int>(first);
    data->rows.assign(std::make_move_iterator(rows.begin() + static_cast<std::ptrdiff_t>(first)),
                      std::make_move_iterator(rows.begin() + static_cast<std::ptrdiff_t>(last)));
    int left = data->rows.front().front().x0;
    int right = data->rows.front().back().x1;
    for (const auto& r : data->rows) {
        if (!r.empty()) {
            left = std::min(left, r.front().x0);
            right = std::max(right, r.back().x1);
        }
    }
    data->bounds = {left, data->top, right - left, static_cast<int>(data->rows.size())};
    Selection s;
    s.m_data = std::move(data);
    return s;
}

Selection Selection::fromRect(const Rect& rect) {
    if (rect.isEmpty()) {
        return {};
    }
    return fromRows(rect.top(), Rows(static_cast<std::size_t>(rect.height), {{rect.left(), rect.right()}}));
}

Selection Selection::fromEllipse(double x0, double y0, double x1, double y1) {
    const double cx = (x0 + x1) / 2.0;
    const double cy = (y0 + y1) / 2.0;
    const double rx = std::abs(x1 - x0) / 2.0;
    const double ry = std::abs(y1 - y0) / 2.0;
    if (rx <= 0 || ry <= 0) {
        return {};
    }
    const int top = static_cast<int>(std::floor(cy - ry));
    const int bottom = static_cast<int>(std::ceil(cy + ry));
    Rows rows(static_cast<std::size_t>(bottom - top));
    for (int y = top; y < bottom; ++y) {
        const double dy = (y + 0.5 - cy) / ry;
        if (std::abs(dy) >= 1.0) {
            continue;
        }
        const double half = rx * std::sqrt(1.0 - dy * dy);
        const int a = static_cast<int>(std::ceil(cx - half - 0.5));
        const int b = static_cast<int>(std::floor(cx + half - 0.5)) + 1;
        if (b > a) {
            rows[static_cast<std::size_t>(y - top)].push_back({a, b});
        }
    }
    return fromRows(top, std::move(rows));
}

Selection Selection::fromPolygon(const std::vector<PointF>& points) {
    if (points.size() < 3) {
        return {};
    }
    double minY = points.front().y;
    double maxY = minY;
    for (const PointF& p : points) {
        minY = std::min(minY, p.y);
        maxY = std::max(maxY, p.y);
    }
    const int top = static_cast<int>(std::floor(minY));
    const int bottom = static_cast<int>(std::ceil(maxY));
    Rows rows(static_cast<std::size_t>(std::max(0, bottom - top)));
    std::vector<double> xs;
    for (int y = top; y < bottom; ++y) {
        const double py = y + 0.5;
        xs.clear();
        for (std::size_t i = 0; i < points.size(); ++i) {
            const PointF& a = points[i];
            const PointF& b = points[(i + 1) % points.size()];
            if ((a.y <= py) != (b.y <= py)) {
                xs.push_back(a.x + (py - a.y) * (b.x - a.x) / (b.y - a.y));
            }
        }
        std::sort(xs.begin(), xs.end());
        auto& row = rows[static_cast<std::size_t>(y - top)];
        for (std::size_t i = 0; i + 1 < xs.size(); i += 2) {
            row.push_back({static_cast<int>(std::ceil(xs[i] - 0.5)), static_cast<int>(std::ceil(xs[i + 1] - 0.5))});
        }
        normalize(row);
    }
    return fromRows(top, std::move(rows));
}

Selection Selection::fromMask(const std::vector<std::uint8_t>& mask, Size size) {
    Rows rows(static_cast<std::size_t>(std::max(0, size.height)));
    for (int y = 0; y < size.height; ++y) {
        const std::uint8_t* line = mask.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(size.width);
        auto& row = rows[static_cast<std::size_t>(y)];
        int x = 0;
        while (x < size.width) {
            while (x < size.width && !line[x]) {
                ++x;
            }
            const int start = x;
            while (x < size.width && line[x]) {
                ++x;
            }
            if (x > start) {
                row.push_back({start, x});
            }
        }
    }
    return fromRows(0, std::move(rows));
}

const std::vector<Span>& Selection::row(int y) const {
    if (!m_data || y < m_data->top || y >= m_data->top + static_cast<int>(m_data->rows.size())) {
        return kNoSpans;
    }
    return m_data->rows[static_cast<std::size_t>(y - m_data->top)];
}

bool Selection::contains(int x, int y) const {
    const auto& spans = row(y);
    const auto it = std::upper_bound(spans.begin(), spans.end(), x, [](int v, const Span& s) { return v < s.x0; });
    return it != spans.begin() && x < std::prev(it)->x1;
}

bool Selection::isRectangle() const {
    if (!m_data) {
        return false;
    }
    const Rect b = m_data->bounds;
    return std::all_of(m_data->rows.begin(), m_data->rows.end(), [&](const std::vector<Span>& r) {
        return r.size() == 1 && r.front().x0 == b.left() && r.front().x1 == b.right();
    });
}

Selection Selection::combined(const Selection& other, SelectionMode mode) const {
    if (mode == SelectionMode::Replace) {
        return other;
    }
    if (!m_data && !other.m_data) {
        return {};
    }
    if (!other.m_data) {
        return (mode == SelectionMode::Intersect) ? Selection{} : *this;
    }
    if (!m_data) {
        return (mode == SelectionMode::Union || mode == SelectionMode::Xor) ? other : Selection{};
    }
    const int top = std::min(m_data->top, other.m_data->top);
    const int bottom = std::max(m_data->bounds.bottom(), other.m_data->bounds.bottom());
    Rows rows(static_cast<std::size_t>(bottom - top));
    for (int y = top; y < bottom; ++y) {
        rows[static_cast<std::size_t>(y - top)] = combineRow(row(y), other.row(y), mode);
    }
    return fromRows(top, std::move(rows));
}

Selection Selection::inverted(Size imageSize) const { return all(imageSize).combined(*this, SelectionMode::Exclude); }

Selection Selection::translated(int dx, int dy) const {
    if (!m_data || (dx == 0 && dy == 0)) {
        return *this;
    }
    Rows rows = m_data->rows;
    for (auto& r : rows) {
        for (Span& s : r) {
            s.x0 += dx;
            s.x1 += dx;
        }
    }
    return fromRows(m_data->top + dy, std::move(rows));
}

Selection Selection::clipped(const Rect& rect) const { return combined(fromRect(rect), SelectionMode::Intersect); }

std::vector<std::vector<Point>> Selection::outline() const {
    std::vector<std::vector<Point>> loops;
    if (!m_data) {
        return loops;
    }
    struct Edge {
        Point a;
        Point b;
        bool used = false;
    };
    std::vector<Edge> edges;
    const int top = m_data->top;
    const int bottom = m_data->bounds.bottom();
    for (int y = top; y <= bottom; ++y) {
        const auto& above = row(y - 1);
        const auto& current = row(y);
        // Horizontal edges on line y: top edges (in this row, not above) run
        // to the right, bottom edges of the row above run to the left.
        for (const Span& s : combineRow(above, current, SelectionMode::Exclude)) {
            edges.push_back({{s.x1, y}, {s.x0, y}});
        }
        for (const Span& s : combineRow(current, above, SelectionMode::Exclude)) {
            edges.push_back({{s.x0, y}, {s.x1, y}});
        }
        for (const Span& s : current) {
            edges.push_back({{s.x0, y + 1}, {s.x0, y}});
            edges.push_back({{s.x1, y}, {s.x1, y + 1}});
        }
    }

    std::unordered_multimap<std::uint64_t, std::size_t> byStart;
    byStart.reserve(edges.size());
    for (std::size_t i = 0; i < edges.size(); ++i) {
        byStart.emplace(key(edges[i].a), i);
    }
    auto direction = [](const Edge& e) {
        return Point{(e.b.x > e.a.x) - (e.b.x < e.a.x), (e.b.y > e.a.y) - (e.b.y < e.a.y)};
    };

    for (std::size_t start = 0; start < edges.size(); ++start) {
        if (edges[start].used) {
            continue;
        }
        std::vector<Point> loop;
        std::size_t current = start;
        while (!edges[current].used) {
            Edge& e = edges[current];
            e.used = true;
            loop.push_back(e.a);
            const Point d = direction(e);
            // At corners where two areas touch diagonally, turn right: this way
            // every area stays a separate outline.
            const Point right{-d.y, d.x};
            std::size_t next = start;
            bool found = false;
            auto [lo, hi] = byStart.equal_range(key(e.b));
            for (auto it = lo; it != hi; ++it) {
                const Edge& candidate = edges[it->second];
                if (candidate.used && it->second != start) {
                    continue;
                }
                if (!found || direction(candidate) == right) {
                    next = it->second;
                    found = true;
                }
            }
            if (!found) {
                break;
            }
            current = next;
        }
        // Remove points on straight segments.
        std::vector<Point> simplified;
        const std::size_t n = loop.size();
        for (std::size_t i = 0; i < n; ++i) {
            const Point& prev = loop[(i + n - 1) % n];
            const Point& cur = loop[i];
            const Point& nxt = loop[(i + 1) % n];
            const long cross = static_cast<long>(cur.x - prev.x) * (nxt.y - cur.y) -
                               static_cast<long>(cur.y - prev.y) * (nxt.x - cur.x);
            if (cross != 0) {
                simplified.push_back(cur);
            }
        }
        if (simplified.size() >= 4) {
            loops.push_back(std::move(simplified));
        }
    }
    return loops;
}

bool operator==(const Selection& a, const Selection& b) {
    if (a.m_data == b.m_data) {
        return true;
    }
    if (!a.m_data || !b.m_data) {
        return false;
    }
    return a.m_data->top == b.m_data->top && a.m_data->rows == b.m_data->rows;
}

} // namespace zen::core
