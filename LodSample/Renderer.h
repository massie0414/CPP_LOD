// 三角形を1枚ずつ塗る、CPUだけの3D描画
//
// 三角形の数が処理時間に表れる様子を見るためのもので、実際のゲームではGPUが行う処理です。
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "Math3D.h"
#include "TreeMesh.h"

namespace Renderer
{
    using Math3D::Vector3;

    struct Camera
    {
        Vector3 position;
        Vector3 right;
        Vector3 up;
        Vector3 forward;
        float tanHalfFov = 1.0f; // 縦の視野角の半分のタンジェント

        static Camera LookAt(const Vector3& position, const Vector3& target, float fovDegrees)
        {
            Camera camera;
            camera.position = position;
            camera.forward = Math3D::Normalize(target - position);
            camera.right = Math3D::Normalize(Math3D::Cross({ 0.0f, 1.0f, 0.0f }, camera.forward));
            camera.up = Math3D::Cross(camera.forward, camera.right);
            camera.tanHalfFov = std::tan(fovDegrees * 0.5f * Math3D::kPi / 180.0f);
            return camera;
        }

        // カメラから見た座標。zが奥行き。
        Vector3 ToView(const Vector3& world) const
        {
            const Vector3 d = world - position;
            return { Math3D::Dot(d, right), Math3D::Dot(d, up), Math3D::Dot(d, forward) };
        }
    };

    // モデルの置き方と塗り方
    struct Instance
    {
        Vector3 position;
        float scale = 1.0f;
        float yaw = 0.0f;
        const Vector3* tint = nullptr; // 指定すると、この色で塗る
        bool isWireframe = false;      // 三角形の辺を重ねて描く
    };

    class View
    {
    public:
        View(int width, int height)
            : width_(width), height_(height),
            samples_(static_cast<std::size_t>(width * kSamples) * static_cast<std::size_t>(height * kSamples)),
            depths_(samples_.size()),
            pixels_(static_cast<std::size_t>(width) * static_cast<std::size_t>(height))
        {
        }

        int GetWidth() const { return width_; }
        int GetHeight() const { return height_; }
        std::uint32_t* GetPixels() { return pixels_.data(); } // 0xAARRGGBB

        void SetCamera(const Camera& camera)
        {
            camera_ = camera;
            focal_ = static_cast<float>(SampleHeight()) * 0.5f / camera.tanHalfFov;
        }

        void Clear(const Vector3& color)
        {
            hasFog_ = false;
            std::fill(samples_.begin(), samples_.end(), Pack(color));
            std::fill(depths_.begin(), depths_.end(), 0.0f);
        }

        // 空と地面（y = 0）で塗りつぶす
        void ClearWithGround()
        {
            hasFog_ = true;
            std::fill(depths_.begin(), depths_.end(), 0.0f);
            const float centerX = static_cast<float>(SampleWidth()) * 0.5f;
            const float centerY = static_cast<float>(SampleHeight()) * 0.5f;
            for (int y = 0; y < SampleHeight(); ++y)
            {
                std::uint32_t* const row = &samples_[Index(0, y)];
                const float viewY = (centerY - static_cast<float>(y) - 0.5f) / focal_;
                const float slope = camera_.forward.y + camera_.up.y * viewY; // 奥行き1mあたりの高さの変化
                if (slope > -0.0005f)
                {
                    const float t = std::min(slope * 2.5f, 1.0f);
                    std::fill(row, row + SampleWidth(), Pack(Mix(kHorizonColor, kSkyColor, std::max(t, 0.0f))));
                    continue;
                }

                const float depth = -camera_.position.y / slope;
                const Vector3 center = camera_.position + (camera_.forward + camera_.up * viewY) * depth;
                const float fog = GetFog(depth);
                const std::uint32_t light = Pack(Mix({ 0.31f, 0.43f, 0.27f }, kHorizonColor, fog));
                // 遠くの模様は細かくちらつくので、だんだん消す
                const float contrast = std::max(0.0f, 1.0f - depth / 60.0f);
                const std::uint32_t dark = Pack(Mix({ 0.31f - 0.03f * contrast, 0.43f - 0.04f * contrast, 0.27f - 0.03f * contrast },
                    kHorizonColor, fog));
                for (int x = 0; x < SampleWidth(); ++x)
                {
                    const float viewX = (static_cast<float>(x) + 0.5f - centerX) / focal_ * depth;
                    const int tileX = static_cast<int>(std::floor((center.x + camera_.right.x * viewX) * 0.5f));
                    const int tileZ = static_cast<int>(std::floor((center.z + camera_.right.z * viewX) * 0.5f));
                    row[x] = ((tileX + tileZ) & 1) != 0 ? dark : light;
                }
            }
        }

        void DrawMesh(const TreeMesh::Mesh& mesh, const Instance& instance)
        {
            const float cosYaw = std::cos(instance.yaw);
            const float sinYaw = std::sin(instance.yaw);
            const auto rotate = [cosYaw, sinYaw](const Vector3& v)
            {
                return Vector3{ v.x * cosYaw + v.z * sinYaw, v.y, v.z * cosYaw - v.x * sinYaw };
            };

            // すべての頂点を画面の座標に変換する
            projected_.clear();
            for (const Vector3& vertex : mesh.vertices)
            {
                projected_.push_back(Project(instance.position + rotate(vertex) * instance.scale));
            }

            const float fog = hasFog_ ? GetFog(camera_.ToView(instance.position).z) : 0.0f;
            for (const TreeMesh::Triangle& triangle : mesh.triangles)
            {
                const ScreenVertex& a = projected_[static_cast<std::size_t>(triangle.indices[0])];
                const ScreenVertex& b = projected_[static_cast<std::size_t>(triangle.indices[1])];
                const ScreenVertex& c = projected_[static_cast<std::size_t>(triangle.indices[2])];
                if (!IsFront(a, b, c))
                {
                    continue;
                }
                const float light = 0.45f + 0.65f * std::max(0.0f, Math3D::Dot(rotate(triangle.normal), kLightDirection));
                const Vector3 base = instance.tint ? *instance.tint : triangle.color;
                const Vector3 color = Mix(base * light, kHorizonColor, fog);
                FillTriangle(a, b, c, Pack(color), instance.isWireframe ? Pack(color * 0.35f) : Pack(color));
            }
        }

        // 木の足元の影。地面に置いた円を、三角形で描く。
        void DrawShadow(const Vector3& center, float radius)
        {
            constexpr int kSides = 20;
            const Vector3 color = Mix({ 0.19f, 0.28f, 0.17f }, kHorizonColor, GetFog(camera_.ToView(center).z));
            const ScreenVertex origin = Project(center);
            for (int i = 0; i < kSides; ++i)
            {
                const auto edge = [&](int side)
                {
                    const float angle = 2.0f * Math3D::kPi * static_cast<float>(side) / static_cast<float>(kSides);
                    return Project(center + Vector3{ std::cos(angle), 0.0f, std::sin(angle) } * radius);
                };
                const ScreenVertex a = edge(i);
                const ScreenVertex b = edge(i + 1);
                if (IsFront(origin, b, a))
                {
                    FillTriangle(origin, b, a, Pack(color), Pack(color));
                }
            }
        }

        // 2x2個の点の平均を1画素にして、輪郭をなめらかにする
        void Resolve()
        {
            for (int y = 0; y < height_; ++y)
            {
                const std::uint32_t* const row0 = &samples_[Index(0, y * kSamples)];
                const std::uint32_t* const row1 = &samples_[Index(0, y * kSamples + 1)];
                std::uint32_t* const output = &pixels_[static_cast<std::size_t>(y) * static_cast<std::size_t>(width_)];
                for (int x = 0; x < width_; ++x)
                {
                    const std::array<std::uint32_t, 4> s = { row0[x * 2], row0[x * 2 + 1], row1[x * 2], row1[x * 2 + 1] };
                    std::uint32_t redBlue = 0;
                    std::uint32_t green = 0;
                    for (const std::uint32_t value : s)
                    {
                        redBlue += value & 0x00FF00FFu;
                        green += value & 0x0000FF00u;
                    }
                    output[x] = 0xFF000000u | ((redBlue >> 2) & 0x00FF00FFu) | ((green >> 2) & 0x0000FF00u);
                }
            }
        }

    private:
        static constexpr int kSamples = 2;
        static constexpr float kNear = 0.3f;
        static constexpr Vector3 kSkyColor = { 0.36f, 0.56f, 0.80f };
        static constexpr Vector3 kHorizonColor = { 0.70f, 0.80f, 0.88f };
        static constexpr Vector3 kLightDirection = { -0.48f, 0.72f, -0.50f };

        struct ScreenVertex
        {
            float x;
            float y;
            float inverseDepth; // 奥行きの逆数。0ならカメラに近すぎるか後ろ側。
        };

        int SampleWidth() const { return width_ * kSamples; }
        int SampleHeight() const { return height_ * kSamples; }

        std::size_t Index(int x, int y) const
        {
            return static_cast<std::size_t>(y) * static_cast<std::size_t>(SampleWidth()) + static_cast<std::size_t>(x);
        }

        static float GetFog(float depth)
        {
            return std::clamp((depth - 20.0f) / 160.0f, 0.0f, 1.0f);
        }

        static Vector3 Mix(const Vector3& a, const Vector3& b, float t)
        {
            return a + (b - a) * t;
        }

        static std::uint32_t Pack(const Vector3& color)
        {
            const auto toByte = [](float value) { return static_cast<std::uint32_t>(std::clamp(value, 0.0f, 1.0f) * 255.0f + 0.5f); };
            return 0xFF000000u | (toByte(color.x) << 16) | (toByte(color.y) << 8) | toByte(color.z);
        }

        ScreenVertex Project(const Vector3& world) const
        {
            const Vector3 view = camera_.ToView(world);
            if (view.z < kNear)
            {
                return { 0.0f, 0.0f, 0.0f };
            }
            const float inverseDepth = 1.0f / view.z;
            return {
                static_cast<float>(SampleWidth()) * 0.5f + view.x * inverseDepth * focal_,
                static_cast<float>(SampleHeight()) * 0.5f - view.y * inverseDepth * focal_,
                inverseDepth };
        }

        static float GetArea(const ScreenVertex& a, const ScreenVertex& b, const ScreenVertex& c)
        {
            return (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        }

        // カメラの方を向いた三角形か
        static bool IsFront(const ScreenVertex& a, const ScreenVertex& b, const ScreenVertex& c)
        {
            return a.inverseDepth > 0.0f && b.inverseDepth > 0.0f && c.inverseDepth > 0.0f && GetArea(a, b, c) > 0.0f;
        }

        void FillTriangle(const ScreenVertex& a, const ScreenVertex& b, const ScreenVertex& c,
            std::uint32_t color, std::uint32_t edgeColor)
        {
            // 先に実数のまま画面内に収めてから、整数にする
            const float maxX = static_cast<float>(SampleWidth());
            const float maxY = static_cast<float>(SampleHeight());
            const int left = static_cast<int>(std::clamp(std::min({ a.x, b.x, c.x }), 0.0f, maxX));
            const int top = static_cast<int>(std::clamp(std::min({ a.y, b.y, c.y }), 0.0f, maxY));
            const int right = std::min(static_cast<int>(std::clamp(std::max({ a.x, b.x, c.x }), -1.0f, maxX)), SampleWidth() - 1);
            const int bottom = std::min(static_cast<int>(std::clamp(std::max({ a.y, b.y, c.y }), -1.0f, maxY)), SampleHeight() - 1);

            const float scale = 1.0f / GetArea(a, b, c);
            const bool hasEdge = color != edgeColor;
            const auto edgeWidth = [scale](const ScreenVertex& p, const ScreenVertex& q)
            {
                return 0.9f * std::hypot(q.x - p.x, q.y - p.y) * scale; // 辺から0.9点分の幅
            };
            const float widthA = hasEdge ? edgeWidth(b, c) : 0.0f;
            const float widthB = hasEdge ? edgeWidth(c, a) : 0.0f;
            const float widthC = hasEdge ? edgeWidth(a, b) : 0.0f;

            // 3つの頂点の重み。すべて0以上なら三角形の内側。右へ1点進むごとに、一定の値だけ変わる。
            const float stepA = (b.y - c.y) * scale;
            const float stepB = (c.y - a.y) * scale;
            for (int y = top; y <= bottom; ++y)
            {
                const ScreenVertex start = { static_cast<float>(left) + 0.5f, static_cast<float>(y) + 0.5f, 0.0f };
                const float startA = GetArea(b, c, start) * scale;
                const float startB = GetArea(c, a, start) * scale;
                for (int x = left; x <= right; ++x)
                {
                    const float weightA = startA + stepA * static_cast<float>(x - left);
                    const float weightB = startB + stepB * static_cast<float>(x - left);
                    const float weightC = 1.0f - weightA - weightB;
                    if (weightA < 0.0f || weightB < 0.0f || weightC < 0.0f)
                    {
                        continue;
                    }
                    const float inverseDepth = a.inverseDepth * weightA + b.inverseDepth * weightB + c.inverseDepth * weightC;
                    const std::size_t index = Index(x, y);
                    if (inverseDepth > depths_[index])
                    {
                        depths_[index] = inverseDepth;
                        const bool isEdge = hasEdge && (weightA < widthA || weightB < widthB || weightC < widthC);
                        samples_[index] = isEdge ? edgeColor : color;
                    }
                }
            }
        }

        int width_;
        int height_;
        std::vector<std::uint32_t> samples_;
        std::vector<float> depths_;
        std::vector<std::uint32_t> pixels_;
        std::vector<ScreenVertex> projected_;
        Camera camera_;
        float focal_ = 1.0f;
        bool hasFog_ = false;
    };
}
