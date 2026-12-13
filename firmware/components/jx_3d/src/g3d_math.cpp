// jx_3d math: quaternions and 3x4 affine matrices.
#include "jx_3d.h"

namespace jx::g3d {

Quat quat_axis_angle(Vec3 axis, float radians)
{
    Vec3 a = normalize(axis);
    float s = sinf(radians * 0.5f);
    return Quat{a.x * s, a.y * s, a.z * s, cosf(radians * 0.5f)};
}

Quat operator*(Quat a, Quat b)
{
    return Quat{a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
                a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
                a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
                a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

Quat quat_euler(float yaw, float pitch, float roll)
{
    Quat qy{0, sinf(yaw * 0.5f), 0, cosf(yaw * 0.5f)};
    Quat qx{sinf(pitch * 0.5f), 0, 0, cosf(pitch * 0.5f)};
    Quat qz{0, 0, sinf(roll * 0.5f), cosf(roll * 0.5f)};
    return qy * qx * qz;
}

Quat normalize(Quat q)
{
    float l = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (!(l > 1e-20f)) return Quat{};
    float k = 1.0f / l;
    return Quat{q.x * k, q.y * k, q.z * k, q.w * k};
}

Quat conjugate(Quat q) { return Quat{-q.x, -q.y, -q.z, q.w}; }

Vec3 rotate(Quat q, Vec3 v)
{
    // v + 2w(u x v) + 2 u x (u x v), u = q.xyz
    Vec3 u{q.x, q.y, q.z};
    Vec3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}

static Quat quat_from_basis(Vec3 X, Vec3 Y, Vec3 Z)
{
    // columns X, Y, Z of a rotation matrix
    float m00 = X.x, m11 = Y.y, m22 = Z.z;
    float tr = m00 + m11 + m22;
    Quat q;
    if (tr > 0) {
        float s = sqrtf(tr + 1.0f) * 2;
        q.w = 0.25f * s;
        q.x = (Y.z - Z.y) / s;
        q.y = (Z.x - X.z) / s;
        q.z = (X.y - Y.x) / s;
    } else if (m00 > m11 && m00 > m22) {
        float s = sqrtf(1.0f + m00 - m11 - m22) * 2;
        q.w = (Y.z - Z.y) / s;
        q.x = 0.25f * s;
        q.y = (Y.x + X.y) / s;
        q.z = (Z.x + X.z) / s;
    } else if (m11 > m22) {
        float s = sqrtf(1.0f + m11 - m00 - m22) * 2;
        q.w = (Z.x - X.z) / s;
        q.x = (Y.x + X.y) / s;
        q.y = 0.25f * s;
        q.z = (Z.y + Y.z) / s;
    } else {
        float s = sqrtf(1.0f + m22 - m00 - m11) * 2;
        q.w = (X.y - Y.x) / s;
        q.x = (Z.x + X.z) / s;
        q.y = (Z.y + Y.z) / s;
        q.z = 0.25f * s;
    }
    return normalize(q);
}

Quat quat_look(Vec3 forward, Vec3 up)
{
    Vec3 Z = normalize(-forward);
    if (dot(Z, Z) == 0) return Quat{};
    Vec3 X = cross(up, Z);
    if (dot(X, X) < 1e-12f) X = cross(Vec3{0, 0, 1}, Z);   // forward parallel to up
    if (dot(X, X) < 1e-12f) X = cross(Vec3{1, 0, 0}, Z);
    X = normalize(X);
    Vec3 Y = cross(Z, X);
    return quat_from_basis(X, Y, Z);
}

Quat slerp(Quat a, Quat b, float t)
{
    float d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (d < 0) {
        d = -d;
        b = Quat{-b.x, -b.y, -b.z, -b.w};
    }
    float wa, wb;
    if (d > 0.9995f) {
        wa = 1 - t;
        wb = t;
    } else {
        float th = acosf(d), s = sinf(th);
        wa = sinf((1 - t) * th) / s;
        wb = sinf(t * th) / s;
    }
    return normalize(Quat{a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb});
}

Mat34 mat_trs(Vec3 t, Quat q, Vec3 s)
{
    float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    Mat34 M;
    M.m[0][0] = (1 - 2 * (yy + zz)) * s.x;
    M.m[0][1] = (2 * (xy - wz)) * s.y;
    M.m[0][2] = (2 * (xz + wy)) * s.z;
    M.m[0][3] = t.x;
    M.m[1][0] = (2 * (xy + wz)) * s.x;
    M.m[1][1] = (1 - 2 * (xx + zz)) * s.y;
    M.m[1][2] = (2 * (yz - wx)) * s.z;
    M.m[1][3] = t.y;
    M.m[2][0] = (2 * (xz - wy)) * s.x;
    M.m[2][1] = (2 * (yz + wx)) * s.y;
    M.m[2][2] = (1 - 2 * (xx + yy)) * s.z;
    M.m[2][3] = t.z;
    return M;
}

Mat34 operator*(const Mat34 &a, const Mat34 &b)
{
    Mat34 r;
    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 4; ++j)
            r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j];
        r.m[i][3] += a.m[i][3];
    }
    return r;
}

}  // namespace jx::g3d
