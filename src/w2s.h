#pragma once
#include <cmath>

struct Vec2 { float x = 0, y = 0; };
struct Vec3 { float x = 0, y = 0, z = 0; };

// Up axis is assumed +Z. Both layouts treat the point as the column vector (x, y, z, 1).
//   ColumnVector: clip_i = m[i*4+0]*x + m[i*4+1]*y + m[i*4+2]*z + m[i*4+3]
//   RowVector   : clip_i = m[0*4+i]*x + m[1*4+i]*y + m[2*4+i]*z + m[3*4+i]
// Output is in pixels, origin top-left. Returns false for points behind the camera
// or for non-finite results. Assumes clip.w > 0 means "in front of the camera".
enum class MatrixLayout { ColumnVector, RowVector };

inline bool WorldToScreen(const float m[16], MatrixLayout layout, const Vec3& p,
                          float width, float height, Vec2& out) {
    float c[4];
    for (int i = 0; i < 4; ++i) {
        c[i] = (layout == MatrixLayout::ColumnVector)
                   ? m[i * 4 + 0] * p.x + m[i * 4 + 1] * p.y + m[i * 4 + 2] * p.z + m[i * 4 + 3]
                   : m[0 * 4 + i] * p.x + m[1 * 4 + i] * p.y + m[2 * 4 + i] * p.z + m[3 * 4 + i];
    }
    if (!(c[3] > 0.001f)) return false;  // also rejects NaN
    const float inv = 1.0f / c[3];
    const float nx = c[0] * inv, ny = c[1] * inv;
    out.x = (nx + 1.0f) * 0.5f * width;
    out.y = (1.0f - ny) * 0.5f * height;
    return std::isfinite(out.x) && std::isfinite(out.y);
}
