#pragma once

#include "imgui.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace panel::nav_lens {

inline constexpr float kMagnification = 1.11f;

struct Polygon {
    std::array<ImDrawVert, 40> vertices;
    int count = 0;

    void Add(const ImDrawVert& vertex) {
        IM_ASSERT(count < static_cast<int>(vertices.size()));
        if (count < static_cast<int>(vertices.size())) vertices[count++] = vertex;
    }
};

inline float Side(ImVec2 a, ImVec2 b, ImVec2 p) {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

inline ImDrawVert Interpolate(const ImDrawVert& a, const ImDrawVert& b, float t) {
    ImDrawVert vertex{
        {a.pos.x + (b.pos.x - a.pos.x) * t, a.pos.y + (b.pos.y - a.pos.y) * t},
        {a.uv.x + (b.uv.x - a.uv.x) * t, a.uv.y + (b.uv.y - a.uv.y) * t},
        0,
    };
    for (unsigned shift = 0; shift < 32; shift += 8) {
        const float low = static_cast<float>((a.col >> shift) & 255);
        const float high = static_cast<float>((b.col >> shift) & 255);
        vertex.col |= static_cast<ImU32>(low + (high - low) * t + .5f) << shift;
    }
    return vertex;
}

inline void Clip(const Polygon& input, const float* distances, Polygon& inside, Polygon* outside) {
    inside.count = 0;
    if (outside) outside->count = 0;
    auto previous = input.vertices[input.count - 1];
    float previousDistance = distances[input.count - 1];
    for (int i = 0; i < input.count; ++i) {
        const auto& vertex = input.vertices[i];
        const float distance = distances[i];
        const bool insideNow = distance >= 0.f;
        if (insideNow != (previousDistance >= 0.f)) {
            const ImDrawVert cut = Interpolate(previous, vertex, previousDistance / (previousDistance - distance));
            inside.Add(cut);
            if (outside) outside->Add(cut);
        }
        if (insideNow) inside.Add(vertex);
        else if (outside) outside->Add(vertex);
        previous = vertex;
        previousDistance = distance;
    }
}

inline void Emit(ImDrawList& target, const Polygon& polygon) {
    if (polygon.count < 3) return;
    if (polygon.count == 3) {
        const auto& first = polygon.vertices[0];
        const auto& second = polygon.vertices[1];
        const auto& third = polygon.vertices[2];
        if (std::abs(Side(first.pos, second.pos, third.pos)) < .001f) return;
        target.PrimReserve(3, 3);
        const auto index = static_cast<ImDrawIdx>(target._VtxCurrentIdx);
        target.PrimWriteIdx(index);
        target.PrimWriteIdx(index + 1);
        target.PrimWriteIdx(index + 2);
        target.PrimWriteVtx(first.pos, first.uv, first.col);
        target.PrimWriteVtx(second.pos, second.uv, second.col);
        target.PrimWriteVtx(third.pos, third.uv, third.col);
        return;
    }
    int validTriangles = 0;
    const auto& first = polygon.vertices[0];
    for (int i = 1; i + 1 < polygon.count; ++i) {
        if (std::abs(Side(first.pos, polygon.vertices[i].pos, polygon.vertices[i + 1].pos)) >= .001f) ++validTriangles;
    }
    if (validTriangles == 0) return;
    target.PrimReserve(3 * validTriangles, polygon.count);
    const auto base = static_cast<ImDrawIdx>(target._VtxCurrentIdx);
    for (int i = 0; i < polygon.count; ++i) {
        const auto& v = polygon.vertices[i];
        target.PrimWriteVtx(v.pos, v.uv, v.col);
    }
    for (int i = 1; i + 1 < polygon.count; ++i) {
        if (std::abs(Side(first.pos, polygon.vertices[i].pos, polygon.vertices[i + 1].pos)) < .001f) continue;
        target.PrimWriteIdx(base);
        target.PrimWriteIdx(static_cast<ImDrawIdx>(base + i));
        target.PrimWriteIdx(static_cast<ImDrawIdx>(base + i + 1));
    }
}

inline bool Outside(const Polygon& triangle, ImVec2 min, ImVec2 max) {
    const auto a = triangle.vertices[0].pos, b = triangle.vertices[1].pos, c = triangle.vertices[2].pos;
    return std::max({a.x, b.x, c.x}) < min.x || std::min({a.x, b.x, c.x}) > max.x ||
        std::max({a.y, b.y, c.y}) < min.y || std::min({a.y, b.y, c.y}) > max.y;
}

inline bool PointInCapsule(ImVec2 p, float leftX, float rightX, float cy, float innerRadiusSq) {
    const float clampedX = std::clamp(p.x, leftX, rightX);
    const float dx = p.x - clampedX, dy = p.y - cy;
    return dx * dx + dy * dy <= innerRadiusSq;
}

// Use the same atlas inside and outside the moving lens. Splitting triangles
// at the capsule boundary prevents the underlying text from showing through twice.
inline void Draw(ImDrawList& target, const ImDrawList& source, ImVec2 min, ImVec2 max,
                 const std::array<ImVec2, 32>& contour) {
    const ImVec2 center((min.x + max.x) * .5f, (min.y + max.y) * .5f);
    const float halfH = (max.y - min.y) * .5f;
    // The 32-gon uses 7 arc steps per quadrant; its inscribed apothem is radius * cos(pi / 28).
    const float innerR = std::max(0.f, halfH - 1.f) * .993f;
    const float innerRSq = innerR * innerR;
    const float capLeft = std::min(center.x, min.x + halfH);
    const float capRight = std::max(center.x, max.x - halfH);
    auto insideCapsule = [&](const Polygon& tri) {
        return PointInCapsule(tri.vertices[0].pos, capLeft, capRight, center.y, innerRSq) &&
            PointInCapsule(tri.vertices[1].pos, capLeft, capRight, center.y, innerRSq) &&
            PointInCapsule(tri.vertices[2].pos, capLeft, capRight, center.y, innerRSq);
    };
    Polygon triangle, cuts[2], outside;
    std::array<float, 40> distances;
    auto partition = [&](bool magnified) {
        Polygon* inside = &cuts[0];
        Polygon* clipped = &cuts[1];
        inside->count = 3;
        std::copy_n(triangle.vertices.begin(), 3, inside->vertices.begin());
        for (size_t i = 0; i < contour.size() && inside->count >= 3; ++i) {
            const ImVec2 a = contour[i], b = contour[(i + 1) % contour.size()];
            bool allInside = true, anyInside = false;
            for (int v = 0; v < inside->count; ++v) {
                const float d = Side(a, b, inside->vertices[v].pos);
                distances[v] = d;
                if (d >= 0.f) anyInside = true;
                else allInside = false;
            }
            if (allInside) continue;
            if (!anyInside) {
                if (!magnified) Emit(target, *inside);
                return;
            }
            Clip(*inside, distances.data(), *clipped, magnified ? nullptr : &outside);
            if (!magnified) Emit(target, outside);
            std::swap(inside, clipped);
        }
        if (magnified) Emit(target, *inside);
    };
    const ImDrawVert* verts = source.VtxBuffer.Data;
    const ImDrawIdx* indices = source.IdxBuffer.Data;
    for (int i = 0; i + 2 < source.IdxBuffer.Size; i += 3) {
        triangle.count = 3;
        triangle.vertices[0] = verts[indices[i]];
        triangle.vertices[1] = verts[indices[i + 1]];
        triangle.vertices[2] = verts[indices[i + 2]];
        if (Outside(triangle, min, max)) Emit(target, triangle);
        else if (!insideCapsule(triangle)) partition(false);
        for (int v = 0; v < 3; ++v) {
            auto& p = triangle.vertices[v].pos;
            p = {center.x + (p.x - center.x) * kMagnification, center.y + (p.y - center.y) * kMagnification};
        }
        if (Outside(triangle, min, max)) continue;
        if (insideCapsule(triangle)) Emit(target, triangle);
        else partition(true);
    }
}

} // namespace panel::nav_lens
