// ベクトルの計算
//
// 座標はXが右、Yが上、Zが奥の左手系です。単位はメートルです。
#pragma once

#include <cmath>

namespace Math3D
{
    constexpr float kPi = 3.14159265f;

    struct Vector3
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
    };

    inline Vector3 operator+(const Vector3& a, const Vector3& b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
    inline Vector3 operator-(const Vector3& a, const Vector3& b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
    inline Vector3 operator*(const Vector3& v, float s) { return { v.x * s, v.y * s, v.z * s }; }

    inline float Dot(const Vector3& a, const Vector3& b)
    {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    }

    inline Vector3 Cross(const Vector3& a, const Vector3& b)
    {
        return {
            a.y * b.z - a.z * b.y,
            a.z * b.x - a.x * b.z,
            a.x * b.y - a.y * b.x };
    }

    // 長さが0のベクトルは渡さないこと
    inline Vector3 Normalize(const Vector3& v)
    {
        return v * (1.0f / std::sqrt(Dot(v, v)));
    }

    inline float DistanceSquared(const Vector3& a, const Vector3& b)
    {
        const Vector3 d = a - b;
        return Dot(d, d);
    }

    // 0～1の範囲で、なめらかに始まりなめらかに終わる補間
    inline float SmoothStep(float t)
    {
        t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        return t * t * (3.0f - 2.0f * t);
    }
}
