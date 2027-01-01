// LOD（Level of Detail、詳細度）の選択
//
// LOD0が最も詳細で、番号が大きくなるほど形状を簡略化したモデルになる。
#pragma once

#include <array>
#include <cstddef>

#include "Math3D.h"

namespace Lod
{
    using Math3D::Vector3;

    constexpr std::size_t kLodCount = 3;

    // ------------------------------------------------------------
    // 1. カメラとの距離で選ぶ
    // ------------------------------------------------------------
    constexpr float kLod1Distance = 15.0f; // この距離からLOD1
    constexpr float kLod2Distance = 40.0f; // この距離からLOD2

    inline std::size_t SelectLod(const Vector3& camera, const Vector3& object)
    {
        // 二乗した値どうしで比べると、平方根の計算を省ける
        const float distanceSquared = Math3D::DistanceSquared(camera, object);
        if (distanceSquared < kLod1Distance * kLod1Distance)
        {
            return 0;
        }
        if (distanceSquared < kLod2Distance * kLod2Distance)
        {
            return 1;
        }
        return 2;
    }

    // ------------------------------------------------------------
    // 2. 画面上の大きさで選ぶ
    // ------------------------------------------------------------
    constexpr float kLod0ScreenSize = 0.40f; // 画面の高さの40%以上ならLOD0
    constexpr float kLod1ScreenSize = 0.15f; // 画面の高さの15%以上ならLOD1

    // 画面の高さを1としたときの、物体の高さ
    // tanHalfFovは、縦の視野角の半分のタンジェント。ズームすると小さくなる。
    inline float GetScreenSize(float objectHeight, float distance, float tanHalfFov)
    {
        return objectHeight / (2.0f * distance * tanHalfFov);
    }

    inline std::size_t SelectLodByScreenSize(float screenSize)
    {
        if (screenSize >= kLod0ScreenSize)
        {
            return 0;
        }
        if (screenSize >= kLod1ScreenSize)
        {
            return 1;
        }
        return 2;
    }

    // ------------------------------------------------------------
    // 3. ヒステリシスで切り替えを安定させる
    // ------------------------------------------------------------
    // i番目は、LOD iとLOD i+1の境界。離れるときと近づくときで、しきい値を変える。
    constexpr std::array<float, kLodCount - 1> kFarThresholds = { 16.0f, 42.0f };  // 遠ざかるとき
    constexpr std::array<float, kLodCount - 1> kNearThresholds = { 14.0f, 38.0f }; // 近づくとき

    // currentLodは、オブジェクトごとに覚えておいた現在のLOD
    inline std::size_t SelectLodWithHysteresis(std::size_t currentLod, const Vector3& camera, const Vector3& object)
    {
        const float distanceSquared = Math3D::DistanceSquared(camera, object);
        std::size_t lod = currentLod;
        while (lod + 1 < kLodCount && distanceSquared >= kFarThresholds[lod] * kFarThresholds[lod])
        {
            ++lod;
        }
        while (lod > 0 && distanceSquared < kNearThresholds[lod - 1] * kNearThresholds[lod - 1])
        {
            --lod;
        }
        return lod;
    }
}
