// 3段階の木のモデルを、計算で作る
//
// 実際のゲームでは、モデリングソフトなどで作ったモデルを読み込む部分です。
// 幹は筒、葉は10個のでこぼこした球で、分割の細かさだけを変えています。
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

#include "Lod.h"
#include "Math3D.h"

namespace TreeMesh
{
    using Math3D::Vector3;

    constexpr float kHeight = 6.0f; // 木の高さ。根元が原点。

    struct Triangle
    {
        std::array<int, 3> indices{};
        Vector3 normal;
        Vector3 color; // 0～1のRGB
    };

    struct Mesh
    {
        std::vector<Vector3> vertices;
        std::vector<Triangle> triangles;
    };

    // モデルの細かさ
    struct Detail
    {
        int trunkSides;  // 幹を囲む面の数
        int trunkRings;  // 幹の縦の分割数
        int leafSlices;  // 葉の球の横の分割数
        int leafStacks;  // 葉の球の縦の分割数
        float leafScale; // 粗い球は小さく見えるので、半径を補う
    };

    // 三角形の数は、幹が 2 * sides * rings、葉の球1個が 2 * slices * (stacks - 1)
    constexpr std::array<Detail, Lod::kLodCount> kDetails = { {
        { 16, 30, 24, 24, 1.00f }, // LOD0: 960 + 1104 * 10 = 12000
        { 12, 15, 12, 12, 1.02f }, // LOD1: 360 +  264 * 10 =  3000
        { 10,  7,  6,  4, 1.10f }, // LOD2: 140 +   36 * 10 =   500
    } };

    inline void AddTriangle(Mesh& mesh, int a, int b, int c, const Vector3& color)
    {
        const auto at = [&mesh](int index) { return mesh.vertices[static_cast<std::size_t>(index)]; };
        const Vector3 normal = Math3D::Normalize(Math3D::Cross(at(b) - at(a), at(c) - at(a)));
        mesh.triangles.push_back({ { a, b, c }, normal, color });
    }

    inline void AddTrunk(Mesh& mesh, const Detail& detail)
    {
        constexpr float kTrunkHeight = 3.6f;
        const int base = static_cast<int>(mesh.vertices.size());
        for (int ring = 0; ring <= detail.trunkRings; ++ring)
        {
            const float t = static_cast<float>(ring) / static_cast<float>(detail.trunkRings);
            const float radius = 0.26f - 0.12f * t + 0.22f * std::exp(-t * 14.0f); // 根元を広げる
            for (int side = 0; side < detail.trunkSides; ++side)
            {
                const float angle = 2.0f * Math3D::kPi * static_cast<float>(side) / static_cast<float>(detail.trunkSides);
                const float bump = 1.0f + 0.08f * std::sin(angle * 5.0f + t * 4.0f);
                mesh.vertices.push_back({ std::cos(angle) * radius * bump, t * kTrunkHeight, std::sin(angle) * radius * bump });
            }
        }
        const Vector3 color = { 0.52f, 0.36f, 0.24f };
        for (int ring = 0; ring < detail.trunkRings; ++ring)
        {
            for (int side = 0; side < detail.trunkSides; ++side)
            {
                const int next = (side + 1) % detail.trunkSides;
                const int a = base + ring * detail.trunkSides + side;
                const int b = base + ring * detail.trunkSides + next;
                AddTriangle(mesh, a, a + detail.trunkSides, b, color);
                AddTriangle(mesh, b, a + detail.trunkSides, b + detail.trunkSides, color);
            }
        }
    }

    inline void AddLeaves(Mesh& mesh, const Detail& detail, const Vector3& center, float radius, int number)
    {
        const float seed = static_cast<float>(number) * 1.7f;
        const auto addVertex = [&](float theta, float phi)
        {
            const Vector3 direction = { std::sin(theta) * std::cos(phi), std::cos(theta), std::sin(theta) * std::sin(phi) };
            const float bump = 1.0f
                + 0.06f * std::sin(direction.x * 9.0f + seed) * std::sin(direction.y * 8.0f + seed * 2.0f)
                + 0.05f * std::sin(direction.z * 11.0f + seed * 3.0f);
            mesh.vertices.push_back(center + direction * (radius * detail.leafScale * bump));
        };

        const int top = static_cast<int>(mesh.vertices.size());
        addVertex(0.0f, 0.0f);
        for (int stack = 1; stack < detail.leafStacks; ++stack)
        {
            for (int slice = 0; slice < detail.leafSlices; ++slice)
            {
                addVertex(Math3D::kPi * static_cast<float>(stack) / static_cast<float>(detail.leafStacks),
                    2.0f * Math3D::kPi * static_cast<float>(slice) / static_cast<float>(detail.leafSlices));
            }
        }
        const int bottom = static_cast<int>(mesh.vertices.size());
        addVertex(Math3D::kPi, 0.0f);

        const float tone = 0.05f * static_cast<float>(number % 3);
        const Vector3 color = { 0.30f + tone, 0.62f + tone, 0.28f };
        for (int slice = 0; slice < detail.leafSlices; ++slice)
        {
            const int next = (slice + 1) % detail.leafSlices;
            AddTriangle(mesh, top, top + 1 + next, top + 1 + slice, color);
            for (int stack = 0; stack + 2 < detail.leafStacks; ++stack)
            {
                const int a = top + 1 + stack * detail.leafSlices + slice;
                const int b = top + 1 + stack * detail.leafSlices + next;
                AddTriangle(mesh, a, b, a + detail.leafSlices, color);
                AddTriangle(mesh, b, b + detail.leafSlices, a + detail.leafSlices, color);
            }
            const int last = top + 1 + (detail.leafStacks - 2) * detail.leafSlices;
            AddTriangle(mesh, last + slice, last + next, bottom, color);
        }
    }

    inline Mesh Create(const Detail& detail)
    {
        Mesh mesh;
        AddTrunk(mesh, detail);

        int number = 0;
        AddLeaves(mesh, detail, { 0.0f, 4.0f, 0.0f }, 1.25f, number++);
        for (int i = 0; i < 5; ++i)
        {
            const float angle = 2.0f * Math3D::kPi * static_cast<float>(i) / 5.0f;
            AddLeaves(mesh, detail, { std::cos(angle) * 1.1f, 3.2f + 0.15f * static_cast<float>(i % 2), std::sin(angle) * 1.1f },
                0.95f, number++);
        }
        for (int i = 0; i < 3; ++i)
        {
            const float angle = 2.0f * Math3D::kPi * static_cast<float>(i) / 3.0f + 0.5f;
            AddLeaves(mesh, detail, { std::cos(angle) * 0.65f, 4.55f, std::sin(angle) * 0.65f }, 0.80f, number++);
        }
        AddLeaves(mesh, detail, { 0.0f, 5.25f, 0.0f }, 0.72f, number++);
        return mesh;
    }

    inline std::array<Mesh, Lod::kLodCount> CreateAll()
    {
        return { Create(kDetails[0]), Create(kDetails[1]), Create(kDetails[2]) };
    }
}
