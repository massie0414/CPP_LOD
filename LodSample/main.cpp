// LOD（Level of Detail）のサンプル (Win32 + GDI+)
//
// 1: カメラとの距離で、3段階の木のモデルを切り替える
// 2: 森を描画して、LODの有無による三角形の数と処理時間を比べる
// 3: 距離で選ぶ場合と、画面上の大きさで選ぶ場合を比べる
// 4: しきい値の近くでの切り替えを、ヒステリシスで安定させる
//
// Lod.h      : LODの選択
// TreeMesh.h : 3段階の木のモデル
// Renderer.h : 三角形を塗る3D描画
// Math3D.h   : ベクトルの計算

#define NOMINMAX
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "Lod.h"
#include "Math3D.h"
#include "Renderer.h"
#include "TreeMesh.h"

#pragma comment(lib, "gdiplus.lib")

using Gdiplus::Color;
using Gdiplus::Graphics;
using Gdiplus::RectF;
using Math3D::Vector3;
using Renderer::Camera;

namespace
{
    // 画面はこの大きさを基準に設計し、ウィンドウサイズに合わせて拡大縮小する
    constexpr int kCanvasWidth = 1280;
    constexpr int kCanvasHeight = 720;

    // 左側: カメラに映る画面と、その下の説明欄
    constexpr int kViewWidth = 770;
    constexpr int kViewHeight = 420;
    const RectF kViewRect(40.0f, 104.0f, static_cast<float>(kViewWidth), static_cast<float>(kViewHeight));
    const RectF kStripRect(40.0f, 534.0f, 770.0f, 118.0f);

    // 右側: モデルの拡大表示か地図と、数値
    constexpr int kZoomWidth = 420;
    constexpr int kZoomHeight = 262;
    const RectF kSideRect(820.0f, 104.0f, 420.0f, 300.0f);
    const RectF kInfoRect(820.0f, 414.0f, 420.0f, 238.0f);

    const Color kBackgroundColor(24, 27, 36);
    const Color kTextColor(235, 238, 245);
    const Color kSubTextColor(160, 168, 185);
    const Color kPanelColor(36, 41, 54);
    const Color kGridColor(70, 78, 98);
    const Color kWhite(255, 255, 255);
    const Color kGreen(120, 220, 130);
    const Color kPurple(206, 150, 255);

    // LODごとの色
    const std::array<Color, Lod::kLodCount> kLodColors = { Color(255, 122, 105), Color(255, 214, 92), Color(84, 190, 255) };
    constexpr std::array<Vector3, Lod::kLodCount> kLodTints = { {
        { 1.00f, 0.48f, 0.41f }, { 1.00f, 0.84f, 0.36f }, { 0.33f, 0.75f, 1.00f } } };

    enum class Mode
    {
        Distance,
        Forest,
        ScreenSize,
        Hysteresis,
    };

    enum class Style
    {
        Normal,
        LodColor,
        Wireframe,
    };

    enum class Align
    {
        Left,
        Center,
        Right,
    };

    struct ModeInfo
    {
        const wchar_t* title;
        const wchar_t* description;
        float duration; // 動きが1周する秒数
        const wchar_t* conditionOn;
        const wchar_t* conditionOff;
    };

    const std::array<ModeInfo, 4> kModes = { {
        { L"1. 距離でLODを選ぶ", L"カメラが木から離れるほど、三角形の少ないモデルに切り替えます。", 16.0f, L"カメラを動かす", L"カメラを25 mで止める" },
        { L"2. 森を描画する", L"遠くの木を簡略化したモデルにすると、描画する三角形が減って処理が軽くなります。", 24.0f, L"LODあり", L"すべてLOD0" },
        { L"3. 画面上の大きさでLODを選ぶ", L"同じ距離でも、木の大きさやカメラのズームによって、画面での見え方は変わります。", 16.0f, L"画面上の大きさ", L"カメラとの距離" },
        { L"4. 境界での切り替えを安定させる", L"カメラが15 m付近で揺れても、切り替えに幅を持たせるとLODが何度も入れ替わりません。", 16.0f, L"ヒステリシスあり", L"しきい値が1つ" },
    } };

    struct Tree
    {
        Vector3 position;
        float scale = 1.0f;
        float yaw = 0.0f;

        float GetHeight() const { return TreeMesh::kHeight * scale; }
        Vector3 GetCenter() const { return position + Vector3{ 0.0f, GetHeight() * 0.5f, 0.0f }; }
    };

    // ------------------------------------------------------------
    // アプリの状態
    // ------------------------------------------------------------
    Mode g_mode = Mode::Distance;
    Style g_style = Style::Normal;
    bool g_condition = true; // Cキーで切り替える条件
    bool g_paused = false;
    float g_time = 0.0f;
    double g_treeMs = 0.0; // 木の描画にかかった時間（ならした値）

    std::array<TreeMesh::Mesh, Lod::kLodCount> g_meshes;
    std::vector<Tree> g_forest;
    std::unique_ptr<Renderer::View> g_view;
    std::unique_ptr<Renderer::View> g_zoomView;
    std::unique_ptr<Renderer::View> g_halfZoomView;

    const ModeInfo& GetModeInfo()
    {
        return kModes[static_cast<std::size_t>(g_mode)];
    }

    void Restart()
    {
        g_time = 0.0f;
        g_treeMs = 0.0;
    }

    void SetMode(Mode mode)
    {
        g_mode = mode;
        g_condition = true;
        g_paused = false;
        Restart();
    }

    void StepTime(float seconds)
    {
        const float duration = GetModeInfo().duration;
        g_time = std::fmod(g_time + seconds + duration, duration);
    }

    std::size_t GetTriangleCount(std::size_t lod)
    {
        return g_meshes[lod].triangles.size();
    }

    // ------------------------------------------------------------
    // 文字と図形
    // ------------------------------------------------------------
    void DrawString(Graphics& g, const std::wstring& text, float x, float y, float size, const Color& color,
        Align align = Align::Left, bool isBold = false)
    {
        const Gdiplus::Font font(L"Yu Gothic UI", size, isBold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        const Gdiplus::SolidBrush brush(color);
        Gdiplus::StringFormat format(Gdiplus::StringFormat::GenericTypographic());
        format.SetFormatFlags(format.GetFormatFlags() | Gdiplus::StringFormatFlagsNoWrap | Gdiplus::StringFormatFlagsMeasureTrailingSpaces);
        format.SetAlignment(align == Align::Left ? Gdiplus::StringAlignmentNear
            : align == Align::Center ? Gdiplus::StringAlignmentCenter : Gdiplus::StringAlignmentFar);
        g.DrawString(text.c_str(), static_cast<INT>(text.size()), &font, Gdiplus::PointF(x, y), &format, &brush);
    }

    void FillRect(Graphics& g, const Color& color, const RectF& rect)
    {
        const Gdiplus::SolidBrush brush(color);
        g.FillRectangle(&brush, rect);
    }

    void DrawLine(Graphics& g, const Color& color, float x0, float y0, float x1, float y1, float thickness)
    {
        const Gdiplus::Pen pen(color, thickness);
        g.DrawLine(&pen, x0, y0, x1, y1);
    }

    void DrawPanel(Graphics& g, const RectF& rect, const std::wstring& title)
    {
        FillRect(g, kPanelColor, rect);
        DrawString(g, title, rect.X + 16.0f, rect.Y + 8.0f, 17.0f, kTextColor, Align::Left, true);
    }

    Color WithAlpha(const Color& color, int alpha)
    {
        return Color(static_cast<BYTE>(alpha), color.GetR(), color.GetG(), color.GetB());
    }

    std::wstring GetLodName(std::size_t lod)
    {
        return std::format(L"LOD{}", lod);
    }

    // 1234567 → 1,234,567
    std::wstring WithCommas(std::size_t value)
    {
        std::wstring text = std::to_wstring(value);
        for (std::size_t i = text.size(); i > 3; i -= 3)
        {
            text.insert(i - 3, L",");
        }
        return text;
    }

    // 「LOD1」のような札。xは中央の位置。
    void DrawLodLabel(Graphics& g, std::size_t lod, float x, float y)
    {
        FillRect(g, kLodColors[lod], RectF(x - 36.0f, y, 72.0f, 28.0f));
        DrawString(g, GetLodName(lod), x, y + 1.0f, 20.0f, kBackgroundColor, Align::Center, true);
    }

    void DrawRow(Graphics& g, int row, const std::wstring& name, const std::wstring& value, const Color& color = kTextColor)
    {
        const float y = kInfoRect.Y + 44.0f + static_cast<float>(row) * 31.0f;
        DrawString(g, name, kInfoRect.X + 16.0f, y, 16.0f, kSubTextColor);
        DrawString(g, value, kInfoRect.GetRight() - 16.0f, y, 16.0f, color, Align::Right, true);
    }

    // 3D描画の結果を画面に置く
    void DrawView(Graphics& g, Renderer::View& view, float x, float y)
    {
        view.Resolve();
        Gdiplus::Bitmap bitmap(view.GetWidth(), view.GetHeight(), view.GetWidth() * 4, PixelFormat32bppRGB,
            reinterpret_cast<BYTE*>(view.GetPixels()));
        g.DrawImage(&bitmap, RectF(x, y, static_cast<float>(view.GetWidth()), static_cast<float>(view.GetHeight())),
            0.0f, 0.0f, static_cast<float>(view.GetWidth()), static_cast<float>(view.GetHeight()), Gdiplus::UnitPixel);
    }

    // ------------------------------------------------------------
    // 木の描画
    // ------------------------------------------------------------
    void DrawTree(const Tree& tree, std::size_t lod)
    {
        Renderer::Instance instance;
        instance.position = tree.position;
        instance.scale = tree.scale;
        instance.yaw = tree.yaw;
        instance.tint = g_style == Style::LodColor ? &kLodTints[lod] : nullptr;
        instance.isWireframe = g_style == Style::Wireframe;
        g_view->DrawMesh(g_meshes[lod], instance);
    }

    // 選ばれたモデルを、いつも同じ大きさで表示する
    void DrawZoom(Graphics& g, Renderer::View& view, std::size_t lod, float x, float y)
    {
        const float angle = g_time * 2.0f * Math3D::kPi / GetModeInfo().duration;
        view.SetCamera(Camera::LookAt({ 0.0f, 3.6f, -9.0f }, { 0.0f, 3.0f, 0.0f }, 41.0f));
        view.Clear({ 36.0f / 255.0f, 41.0f / 255.0f, 54.0f / 255.0f });
        Renderer::Instance instance;
        instance.yaw = angle;
        instance.isWireframe = true;
        view.DrawMesh(g_meshes[lod], instance);
        DrawView(g, view, x, y);
    }

    void DrawZoomPanel(Graphics& g, std::size_t lod)
    {
        DrawPanel(g, kSideRect, L"選ばれたモデルを拡大");
        DrawZoom(g, *g_zoomView, lod, kSideRect.X, kSideRect.Y + 36.0f);
        DrawLodLabel(g, lod, kSideRect.X + 56.0f, kSideRect.Y + 46.0f);
        DrawString(g, std::format(L"三角形 {}", WithCommas(GetTriangleCount(lod))),
            kSideRect.GetRight() - 16.0f, kSideRect.Y + 9.0f, 16.0f, kLodColors[lod], Align::Right, true);
    }

    // 1本の木を、distanceだけ離れた同じ高さのカメラから見る
    Camera LookAtTree(const Tree& tree, float distance)
    {
        return Camera::LookAt(tree.GetCenter() + Vector3{ 0.0f, 0.0f, -distance }, tree.GetCenter(), 50.0f);
    }

    void DrawSingleTreeView(Graphics& g, const Camera& camera, const Tree& tree, std::size_t lod)
    {
        g_view->SetCamera(camera);
        g_view->ClearWithGround();
        g_view->DrawShadow(tree.position, 1.9f * tree.scale);
        DrawTree(tree, lod);
        DrawView(g, *g_view, kViewRect.X, kViewRect.Y);
        DrawLodLabel(g, lod, kViewRect.X + 52.0f, kViewRect.Y + 14.0f);
    }

    // 右上の大きな文字
    void DrawHeadline(Graphics& g, const std::wstring& text, const Color& color)
    {
        DrawString(g, text, 1240.0f, 16.0f, 34.0f, color, Align::Right, true);
    }

    // ------------------------------------------------------------
    // 1. 距離
    // ------------------------------------------------------------
    void DrawDistanceMode(Graphics& g)
    {
        const Tree tree;
        // 5 m～60 mを往復する
        const float distance = g_condition
            ? 32.5f - 27.5f * std::cos(g_time * 2.0f * Math3D::kPi / GetModeInfo().duration) : 25.0f;
        const Camera camera = LookAtTree(tree, distance);
        const std::size_t lod = Lod::SelectLod(camera.position, tree.GetCenter());

        DrawHeadline(g, std::format(L"{:.1f} m → {}", distance, GetLodName(lod)), kLodColors[lod]);
        DrawSingleTreeView(g, camera, tree, lod);
        DrawZoomPanel(g, lod);

        // 木を左端に置いた、距離の目盛り
        DrawPanel(g, kStripRect, L"カメラと木の距離");
        const auto toX = [](float meters) { return kStripRect.X + 40.0f + meters * 10.6f; };
        const float y = kStripRect.Y + 62.0f;
        const std::array<float, 4> borders = { 0.0f, Lod::kLod1Distance, Lod::kLod2Distance, 65.0f };
        for (std::size_t i = 0; i < Lod::kLodCount; ++i)
        {
            const float left = toX(borders[i]);
            const float right = toX(borders[i + 1]);
            FillRect(g, WithAlpha(kLodColors[i], i == lod ? 255 : 90), RectF(left, y, right - left, 20.0f));
            DrawString(g, GetLodName(i), (left + right) * 0.5f, y, 15.0f, i == lod ? kBackgroundColor : kTextColor, Align::Center, true);
            DrawString(g, i == 0 ? L"0 m（木）" : std::format(L"{:.0f} m", borders[i]), left, y + 25.0f, 15.0f, kSubTextColor, Align::Center);
        }
        const float markerX = toX(distance);
        const Gdiplus::SolidBrush markerBrush(kWhite);
        const std::array<Gdiplus::PointF, 3> marker = { {
            { markerX - 9.0f, y - 16.0f }, { markerX + 9.0f, y - 16.0f }, { markerX, y - 2.0f } } };
        g.FillPolygon(&markerBrush, marker.data(), static_cast<INT>(marker.size()));
        DrawLine(g, kWhite, markerX, y - 4.0f, markerX, y + 20.0f, 2.0f);
        DrawString(g, L"カメラ", markerX, y - 36.0f, 15.0f, kWhite, Align::Center, true);

        DrawPanel(g, kInfoRect, L"二乗した値で比べる");
        const float squared = Math3D::DistanceSquared(camera.position, tree.GetCenter());
        DrawRow(g, 0, L"カメラと木の距離の二乗", std::format(L"{:.0f}", squared), kWhite);
        const auto describe = [](float threshold) { return std::format(L"{:.0f}² = {:.0f} 未満", threshold, threshold * threshold); };
        DrawRow(g, 1, describe(Lod::kLod1Distance), lod == 0 ? L"はい → LOD0" : L"いいえ", lod == 0 ? kLodColors[0] : kSubTextColor);
        DrawRow(g, 2, describe(Lod::kLod2Distance), lod == 0 ? L"調べない" : lod == 1 ? L"はい → LOD1" : L"いいえ → LOD2",
            lod == 0 ? kSubTextColor : kLodColors[lod]);
        DrawRow(g, 4, L"描画する三角形", WithCommas(GetTriangleCount(lod)), kLodColors[lod]);
        DrawRow(g, 5, L"LOD0との比", std::format(L"{:.0f}%",
            100.0 * static_cast<double>(GetTriangleCount(lod)) / static_cast<double>(GetTriangleCount(0))), kLodColors[lod]);
    }

    // ------------------------------------------------------------
    // 2. 森
    // ------------------------------------------------------------
    constexpr float kForestHalfSize = 60.0f;
    constexpr float kPathRadius = 20.0f; // カメラは、この半径の円に沿って進む
    constexpr float kForestFov = 55.0f;

    void CreateForest()
    {
        constexpr int kCount = 20;
        constexpr float kSpacing = 2.0f * kForestHalfSize / static_cast<float>(kCount);
        for (int i = 0; i < kCount * kCount; ++i)
        {
            // 並びが規則的に見えないように、位置、大きさ、向きをずらす
            const float n = static_cast<float>(i);
            const auto noise = [n](float seed)
            {
                const float value = std::sin(n * 12.9898f + seed) * 437.585f;
                return value - std::floor(value);
            };
            Tree tree;
            tree.position.x = (static_cast<float>(i % kCount) + 0.15f + 0.7f * noise(1.0f)) * kSpacing - kForestHalfSize;
            tree.position.z = (static_cast<float>(i / kCount) + 0.15f + 0.7f * noise(2.0f)) * kSpacing - kForestHalfSize;
            tree.scale = 0.75f + 0.5f * noise(3.0f);
            tree.yaw = 2.0f * Math3D::kPi * noise(4.0f);

            // カメラの通り道は空ける
            if (std::abs(std::hypot(tree.position.x, tree.position.z) - kPathRadius) > 3.5f)
            {
                g_forest.push_back(tree);
            }
        }
    }

    // 画面に映る可能性がある木か（左右だけを調べる簡単な判定）
    bool IsInView(const Camera& camera, const Tree& tree)
    {
        const Vector3 view = camera.ToView(tree.GetCenter());
        const float tanHalfWidth = camera.tanHalfFov * static_cast<float>(kViewWidth) / static_cast<float>(kViewHeight);
        const float radius = tree.GetHeight() * 0.5f * std::sqrt(1.0f + tanHalfWidth * tanHalfWidth);
        return view.z > 0.0f && std::abs(view.x) < view.z * tanHalfWidth + radius;
    }

    void DrawForestMap(Graphics& g, const Camera& camera, const std::vector<const Tree*>& visibleTrees)
    {
        DrawPanel(g, kSideRect, L"上から見た森");
        for (std::size_t i = 0; i < Lod::kLodCount; ++i)
        {
            const float y = kSideRect.Y + 44.0f + static_cast<float>(i) * 25.0f;
            FillRect(g, kLodColors[i], RectF(kSideRect.X + 16.0f, y + 5.0f, 12.0f, 12.0f));
            DrawString(g, GetLodName(i), kSideRect.X + 34.0f, y, 15.0f, kTextColor);
        }
        FillRect(g, kGridColor, RectF(kSideRect.X + 16.0f, kSideRect.Y + 124.0f, 12.0f, 12.0f));
        DrawString(g, L"映らない木", kSideRect.X + 34.0f, kSideRect.Y + 119.0f, 15.0f, kTextColor);

        constexpr float kScale = 2.3f;
        const float centerX = kSideRect.X + 266.0f;
        const float centerY = kSideRect.Y + 150.0f;
        const auto toPoint = [=](const Vector3& v) { return Gdiplus::PointF(centerX + v.x * kScale, centerY - v.z * kScale); };
        const auto drawDot = [&](const Vector3& position, float radius, const Color& color)
        {
            const Gdiplus::PointF p = toPoint(position);
            const Gdiplus::SolidBrush brush(color);
            g.FillEllipse(&brush, p.X - radius, p.Y - radius, radius * 2.0f, radius * 2.0f);
        };

        g.SetClip(kSideRect);
        for (const Tree& tree : g_forest)
        {
            drawDot(tree.position, 2.0f, kGridColor);
        }
        for (const Tree* tree : visibleTrees)
        {
            drawDot(tree->position, 3.2f, kLodColors[g_condition ? Lod::SelectLod(camera.position, tree->GetCenter()) : 0]);
        }

        // カメラの視野と、LODが切り替わる距離
        const float tanHalfWidth = camera.tanHalfFov * static_cast<float>(kViewWidth) / static_cast<float>(kViewHeight);
        const Gdiplus::PointF origin = toPoint(camera.position);
        for (const float side : { -1.0f, 1.0f })
        {
            const Vector3 direction = Math3D::Normalize(camera.forward + camera.right * (tanHalfWidth * side));
            const Gdiplus::PointF end = toPoint(camera.position + direction * 60.0f);
            DrawLine(g, kPurple, origin.X, origin.Y, end.X, end.Y, 1.5f);
        }
        if (g_condition)
        {
            for (const float radius : { Lod::kLod1Distance, Lod::kLod2Distance })
            {
                const Gdiplus::Pen pen(WithAlpha(kWhite, 130), 1.0f);
                const float r = radius * kScale;
                g.DrawEllipse(&pen, origin.X - r, origin.Y - r, r * 2.0f, r * 2.0f);
            }
        }
        drawDot(camera.position, 5.0f, kPurple);
        g.ResetClip();
    }

    void DrawForestMode(Graphics& g)
    {
        const float angle = g_time * 2.0f * Math3D::kPi / GetModeInfo().duration;
        const Vector3 position = { std::cos(angle) * kPathRadius, 2.6f, std::sin(angle) * kPathRadius };
        const Vector3 direction = { -std::sin(angle), 0.02f, std::cos(angle) };
        const Camera camera = Camera::LookAt(position, position + direction, kForestFov);

        std::vector<const Tree*> visibleTrees;
        for (const Tree& tree : g_forest)
        {
            if (IsInView(camera, tree))
            {
                visibleTrees.push_back(&tree);
            }
        }

        g_view->SetCamera(camera);
        g_view->ClearWithGround();
        for (const Tree* tree : visibleTrees)
        {
            g_view->DrawShadow(tree->position, 1.9f * tree->scale);
        }

        // LODの選択と木の描画だけを計測する
        std::array<std::size_t, Lod::kLodCount> counts{};
        const auto startTime = std::chrono::steady_clock::now();
        for (const Tree* tree : visibleTrees)
        {
            const std::size_t lod = g_condition ? Lod::SelectLod(camera.position, tree->GetCenter()) : 0;
            DrawTree(*tree, lod);
            ++counts[lod];
        }
        const double elapsedMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - startTime).count();
        g_treeMs = g_treeMs == 0.0 ? elapsedMs : g_treeMs + (elapsedMs - g_treeMs) * 0.1;

        std::size_t triangles = 0;
        for (std::size_t i = 0; i < Lod::kLodCount; ++i)
        {
            triangles += counts[i] * GetTriangleCount(i);
        }
        const std::size_t fullTriangles = visibleTrees.size() * GetTriangleCount(0);
        const Color resultColor = g_condition ? kGreen : kLodColors[0];

        DrawHeadline(g, std::format(L"三角形 {}", WithCommas(triangles)), resultColor);
        DrawView(g, *g_view, kViewRect.X, kViewRect.Y);
        DrawForestMap(g, camera, visibleTrees);

        // 描画した三角形の数を、すべてLOD0の場合と比べる
        DrawPanel(g, kStripRect, L"描画する三角形の数");
        const auto drawBar = [&](int row, const wchar_t* name, std::size_t value, bool isActive)
        {
            constexpr float kBarWidth = 500.0f;
            constexpr float kMaxTriangles = 1'400'000.0f;
            const float y = kStripRect.Y + 42.0f + static_cast<float>(row) * 34.0f;
            const float width = std::min(static_cast<float>(value) / kMaxTriangles, 1.0f) * kBarWidth;
            DrawString(g, name, kStripRect.X + 16.0f, y, 16.0f, isActive ? kTextColor : kSubTextColor, Align::Left, isActive);
            FillRect(g, WithAlpha(row == 0 ? kGreen : kLodColors[0], isActive ? 255 : 90), RectF(kStripRect.X + 126.0f, y + 1.0f, width, 22.0f));
            DrawString(g, WithCommas(value), kStripRect.GetRight() - 16.0f, y, 16.0f, isActive ? kTextColor : kSubTextColor, Align::Right, isActive);
        };
        std::size_t lodTriangles = 0;
        for (const Tree* tree : visibleTrees)
        {
            lodTriangles += GetTriangleCount(Lod::SelectLod(camera.position, tree->GetCenter()));
        }
        drawBar(0, L"LODあり", lodTriangles, g_condition);
        drawBar(1, L"すべてLOD0", fullTriangles, !g_condition);

        DrawPanel(g, kInfoRect, g_condition ? L"LODあり" : L"すべてLOD0");
        for (std::size_t i = 0; i < Lod::kLodCount; ++i)
        {
            DrawRow(g, static_cast<int>(i), std::format(L"{}（三角形 {}）", GetLodName(i), WithCommas(GetTriangleCount(i))),
                std::format(L"{}本", counts[i]), counts[i] > 0 ? kLodColors[i] : kSubTextColor);
        }
        DrawRow(g, 3, L"画面に入る木の合計", std::format(L"{}本", visibleTrees.size()));
        DrawRow(g, 4, L"すべてLOD0の場合との比", std::format(L"{:.0f}%",
            100.0 * static_cast<double>(triangles) / static_cast<double>(std::max<std::size_t>(fullTriangles, 1))), resultColor);
        DrawRow(g, 5, L"木の描画にかかった時間（CPU）", std::format(L"{:.1f} ms", g_treeMs), resultColor);
    }

    // ------------------------------------------------------------
    // 3. 画面上の大きさ
    // ------------------------------------------------------------
    void DrawScreenSizeMode(Graphics& g)
    {
        // 0～6秒で遠ざかり、8～11秒でズームし、13～16秒で最初に戻る
        const float back = Math3D::SmoothStep((g_time - 13.0f) / 3.0f);
        const float distance = 12.0f + 33.0f * (Math3D::SmoothStep(g_time / 6.0f) - back);
        const float fov = 50.0f - 34.0f * (Math3D::SmoothStep((g_time - 8.0f) / 3.0f) - back);

        const std::array<Tree, 2> trees = { {
            { { -2.6f, 0.0f, 0.0f }, 1.8f, 0.0f },
            { { 5.2f, 0.0f, 0.0f }, 0.35f, 0.0f } } };
        const std::array<const wchar_t*, 2> names = { L"大きい木（10.8 m）", L"小さい木（2.1 m）" };

        // 2本の木の中心までの距離が同じになる位置に、カメラを置く
        const float cameraY = (trees[0].GetCenter().y + trees[1].GetCenter().y) * 0.5f;
        const float centerX = (trees[0].position.x + trees[1].position.x) * 0.5f;
        const Vector3 target = { centerX, 4.9f, 0.0f };
        const Camera camera = Camera::LookAt({ centerX, cameraY, -distance }, target, fov);

        std::array<float, 2> sizes{};
        std::array<std::size_t, 2> lods{};
        float treeDistance = 0.0f;
        g_view->SetCamera(camera);
        g_view->ClearWithGround();
        for (std::size_t i = 0; i < trees.size(); ++i)
        {
            treeDistance = std::sqrt(Math3D::DistanceSquared(camera.position, trees[i].GetCenter()));
            sizes[i] = Lod::GetScreenSize(trees[i].GetHeight(), treeDistance, camera.tanHalfFov);
            lods[i] = g_condition ? Lod::SelectLodByScreenSize(sizes[i]) : Lod::SelectLod(camera.position, trees[i].GetCenter());
            g_view->DrawShadow(trees[i].position, 1.9f * trees[i].scale);
            DrawTree(trees[i], lods[i]);
        }

        DrawHeadline(g, std::format(L"{:.0f} m ／ 視野角 {:.0f}°", treeDistance, fov), kTextColor);
        DrawView(g, *g_view, kViewRect.X, kViewRect.Y);
        DrawString(g, g_condition ? L"画面上の大きさで選択中" : L"カメラとの距離で選択中",
            kViewRect.X + 16.0f, kViewRect.Y + 10.0f, 16.0f, kBackgroundColor, Align::Left, true);

        // 木の根元の下に札を付ける
        for (std::size_t i = 0; i < trees.size(); ++i)
        {
            const Vector3 view = camera.ToView(trees[i].position);
            const float focal = static_cast<float>(kViewHeight) * 0.5f / camera.tanHalfFov;
            const float x = kViewRect.X + static_cast<float>(kViewWidth) * 0.5f + view.x / view.z * focal;
            const float y = kViewRect.Y + static_cast<float>(kViewHeight) * 0.5f - view.y / view.z * focal;
            DrawLodLabel(g, lods[i], x, std::min(y + 10.0f, kViewRect.GetBottom() - 36.0f));
        }

        DrawPanel(g, kSideRect, L"選ばれたモデルを拡大");
        for (std::size_t i = 0; i < trees.size(); ++i)
        {
            const float x = kSideRect.X + 210.0f * static_cast<float>(i);
            DrawZoom(g, *g_halfZoomView, lods[i], x, kSideRect.Y + 36.0f);
            DrawString(g, std::format(L"{} {}", i == 0 ? L"大きい木" : L"小さい木", GetLodName(lods[i])),
                x + 105.0f, kSideRect.GetBottom() - 30.0f, 16.0f, kLodColors[lods[i]], Align::Center, true);
        }

        // 画面の高さに対する割合
        DrawPanel(g, kStripRect, L"画面の高さに対する木の高さ");
        constexpr float kBarWidth = 540.0f;
        const float barLeft = kStripRect.X + 156.0f;
        for (std::size_t i = 0; i < trees.size(); ++i)
        {
            const float y = kStripRect.Y + 42.0f + static_cast<float>(i) * 29.0f;
            const std::size_t sizeLod = Lod::SelectLodByScreenSize(sizes[i]);
            DrawString(g, names[i], kStripRect.X + 16.0f, y, 15.0f, kTextColor);
            FillRect(g, kBackgroundColor, RectF(barLeft, y + 1.0f, kBarWidth, 20.0f));
            FillRect(g, kLodColors[sizeLod], RectF(barLeft, y + 1.0f, std::min(sizes[i], 1.0f) * kBarWidth, 20.0f));
            DrawString(g, std::format(L"{:.0f}%", sizes[i] * 100.0f), kStripRect.GetRight() - 14.0f, y, 16.0f, kTextColor, Align::Right, true);
        }
        for (const float border : { Lod::kLod1ScreenSize, Lod::kLod0ScreenSize })
        {
            const float x = barLeft + border * kBarWidth;
            DrawLine(g, kWhite, x, kStripRect.Y + 38.0f, x, kStripRect.Y + 98.0f, 1.5f);
            DrawString(g, std::format(L"{:.0f}%", border * 100.0f), x, kStripRect.Y + 97.0f, 14.0f, kSubTextColor, Align::Center);
        }

        DrawPanel(g, kInfoRect, L"選び方による違い");
        const std::size_t distanceLod = Lod::SelectLod(camera.position, trees[0].GetCenter());
        const std::size_t largeLod = Lod::SelectLodByScreenSize(sizes[0]);
        const std::size_t smallLod = Lod::SelectLodByScreenSize(sizes[1]);
        DrawRow(g, 0, L"カメラとの距離（2本とも同じ）", std::format(L"{:.1f} m", treeDistance));
        DrawRow(g, 1, L"縦の視野角（小さいほどズーム）", std::format(L"{:.0f}°", fov));
        DrawRow(g, 2, L"距離で選ぶ：大きい木", GetLodName(distanceLod), kLodColors[distanceLod]);
        DrawRow(g, 3, L"距離で選ぶ：小さい木", GetLodName(distanceLod), kLodColors[distanceLod]);
        DrawRow(g, 4, L"画面上の大きさで選ぶ：大きい木", GetLodName(largeLod), kLodColors[largeLod]);
        DrawRow(g, 5, L"画面上の大きさで選ぶ：小さい木", GetLodName(smallLod), kLodColors[smallLod]);
    }

    // ------------------------------------------------------------
    // 4. ヒステリシス
    // ------------------------------------------------------------
    // 0～8秒は15 m付近で揺れ、そのあと一度離れてから近づく
    float GetShakingDistance(float time)
    {
        const float shake = 0.55f * std::sin(2.0f * Math3D::kPi * 0.875f * time) + 0.25f * std::sin(2.0f * Math3D::kPi * 2.375f * time);
        return 15.0f + shake
            + 2.5f * Math3D::SmoothStep((time - 8.0f) / 2.0f)
            - 5.0f * Math3D::SmoothStep((time - 10.5f) / 2.0f)
            + 2.5f * Math3D::SmoothStep((time - 14.0f) / 2.0f);
    }

    // 1/60秒ごとの記録。現在のLODは前のフレームのLODに左右されるので、最初から順に求めておく。
    struct LodHistory
    {
        std::vector<float> distances;
        std::vector<std::size_t> singleLods;     // しきい値が1つ
        std::vector<std::size_t> hysteresisLods; // ヒステリシスあり
    };
    constexpr float kHistoryRate = 60.0f;

    LodHistory CreateLodHistory()
    {
        LodHistory history;
        const Vector3 object;
        const int count = static_cast<int>(kModes[static_cast<std::size_t>(Mode::Hysteresis)].duration * kHistoryRate);
        std::size_t lod = 0;
        for (int i = 0; i < count; ++i)
        {
            const float distance = GetShakingDistance(static_cast<float>(i) / kHistoryRate);
            const Vector3 camera = { 0.0f, 0.0f, -distance };
            lod = Lod::SelectLodWithHysteresis(lod, camera, object);
            history.distances.push_back(distance);
            history.singleLods.push_back(Lod::SelectLod(camera, object));
            history.hysteresisLods.push_back(lod);
        }
        return history;
    }

    // 最初からlastまでに、LODが変わった回数
    int CountSwitches(const std::vector<std::size_t>& lods, std::size_t last)
    {
        int count = 0;
        for (std::size_t i = 1; i <= last; ++i)
        {
            count += lods[i] != lods[i - 1] ? 1 : 0;
        }
        return count;
    }

    void DrawHysteresisGraph(Graphics& g, const LodHistory& history, std::size_t current)
    {
        constexpr float kLeft = 110.0f;
        constexpr float kWidth = 680.0f;
        constexpr float kTop = 542.0f;
        constexpr float kHeight = 70.0f;
        FillRect(g, kPanelColor, kStripRect);
        const auto toX = [&](std::size_t i) { return kLeft + kWidth * static_cast<float>(i) / static_cast<float>(history.distances.size()); };
        const auto toY = [](float distance) { return kTop + kHeight * (18.5f - distance) / 7.0f; };

        // 14～16 mでは、現在のLODを維持する
        FillRect(g, Color(60, 255, 255, 255), RectF(kLeft, toY(16.0f), kWidth, toY(14.0f) - toY(16.0f)));
        for (const float border : { 14.0f, 15.0f, 16.0f })
        {
            DrawLine(g, kGridColor, kLeft, toY(border), kLeft + kWidth, toY(border), 1.0f);
        }
        DrawString(g, L"16 m", kLeft - 8.0f, toY(16.0f) - 11.0f, 14.0f, kSubTextColor, Align::Right);
        DrawString(g, L"14 m", kLeft - 8.0f, toY(14.0f) - 9.0f, 14.0f, kSubTextColor, Align::Right);

        std::vector<Gdiplus::PointF> points;
        for (std::size_t i = 0; i < history.distances.size(); i += 4)
        {
            points.push_back({ toX(i), toY(history.distances[i]) });
        }
        const Gdiplus::Pen pen(kWhite, 1.5f);
        g.DrawLines(&pen, points.data(), static_cast<INT>(points.size()));

        // それぞれの方法で選んだLODの帯
        const auto drawBand = [&](const wchar_t* name, const std::vector<std::size_t>& lods, float y)
        {
            DrawString(g, name, kLeft - 8.0f, y - 3.0f, 12.0f, kSubTextColor, Align::Right);
            for (std::size_t begin = 0; begin < lods.size();)
            {
                std::size_t end = begin;
                while (end < lods.size() && lods[end] == lods[begin])
                {
                    ++end;
                }
                FillRect(g, kLodColors[lods[begin]], RectF(toX(begin), y, toX(end) - toX(begin), 12.0f));
                begin = end;
            }
        };
        drawBand(L"1つ", history.singleLods, 617.0f);
        drawBand(L"幅あり", history.hysteresisLods, 634.0f);

        // まだ再生していない部分を暗くする
        const float currentX = toX(current);
        FillRect(g, WithAlpha(kPanelColor, 170), RectF(currentX, kTop, kLeft + kWidth - currentX, 106.0f));
        DrawLine(g, kWhite, currentX, kTop, currentX, 648.0f, 2.0f);
    }

    void DrawHysteresisMode(Graphics& g)
    {
        static const LodHistory history = CreateLodHistory();
        const std::size_t current = std::min(static_cast<std::size_t>(g_time * kHistoryRate), history.distances.size() - 1);
        const std::size_t lod = (g_condition ? history.hysteresisLods : history.singleLods)[current];
        const int singleCount = CountSwitches(history.singleLods, current);
        const int hysteresisCount = CountSwitches(history.hysteresisLods, current);

        const Tree tree;
        const float distance = history.distances[current];
        DrawHeadline(g, std::format(L"切り替え {}回", g_condition ? hysteresisCount : singleCount), g_condition ? kGreen : kLodColors[0]);
        DrawSingleTreeView(g, LookAtTree(tree, distance), tree, lod);
        DrawZoomPanel(g, lod);
        DrawHysteresisGraph(g, history, current);

        DrawPanel(g, kInfoRect, g_condition ? L"ヒステリシスあり" : L"しきい値が1つ");
        DrawRow(g, 0, L"カメラと木の距離", std::format(L"{:.1f} m", distance), kWhite);
        DrawRow(g, 1, L"遠ざかるとき、LOD1にする距離", g_condition ? L"16 m" : L"15 m");
        DrawRow(g, 2, L"近づくとき、LOD0に戻す距離", g_condition ? L"14 m" : L"15 m");
        DrawRow(g, 3, L"現在のLOD", GetLodName(lod), kLodColors[lod]);
        DrawRow(g, 4, L"切り替えた回数（しきい値が1つ）", std::format(L"{}回", singleCount), kLodColors[0]);
        DrawRow(g, 5, L"切り替えた回数（ヒステリシス）", std::format(L"{}回", hysteresisCount), kGreen);
    }

    // ------------------------------------------------------------
    // 画面全体
    // ------------------------------------------------------------
    void DrawScene(Graphics& g)
    {
        const ModeInfo& info = GetModeInfo();
        DrawString(g, info.title, 40.0f, 18.0f, 30.0f, kTextColor, Align::Left, true);
        DrawString(g, info.description, 40.0f, 64.0f, 17.0f, kSubTextColor);
        if (g_paused)
        {
            DrawString(g, L"[一時停止中]", 1240.0f, 64.0f, 17.0f, kSubTextColor, Align::Right);
        }

        switch (g_mode)
        {
        case Mode::Distance: DrawDistanceMode(g); break;
        case Mode::Forest: DrawForestMode(g); break;
        case Mode::ScreenSize: DrawScreenSizeMode(g); break;
        case Mode::Hysteresis: DrawHysteresisMode(g); break;
        }

        const wchar_t* const styleName = g_style == Style::Normal ? L"通常" : g_style == Style::LodColor ? L"LODで色分け" : L"ワイヤーフレーム";
        DrawString(g, L"1: 距離　　2: 森　　3: 画面上の大きさ　　4: ヒステリシス", 40.0f, 662.0f, 16.0f, kSubTextColor);
        DrawString(g, std::format(L"C: {}", g_condition ? info.conditionOn : info.conditionOff), 600.0f, 662.0f, 16.0f, kTextColor, Align::Left, true);
        DrawString(g, std::format(L"V: 表示 {}", styleName), 820.0f, 662.0f, 16.0f, kTextColor, Align::Left, true);
        DrawString(g, L"← →: 少しずつ動かす　　Space: 一時停止 / 再開　　R: 最初から　　Esc: 終了", 40.0f, 686.0f, 16.0f, kSubTextColor);
    }

    void OnKeyDown(HWND hwnd, WPARAM key, bool isRepeat)
    {
        if (key == VK_LEFT || key == VK_RIGHT)
        {
            g_paused = true;
            StepTime(key == VK_LEFT ? -0.05f : 0.05f);
            return;
        }
        if (isRepeat)
        {
            return;
        }
        switch (key)
        {
        case '1': SetMode(Mode::Distance); break;
        case '2': SetMode(Mode::Forest); break;
        case '3': SetMode(Mode::ScreenSize); break;
        case '4': SetMode(Mode::Hysteresis); break;
        case 'C':
            g_condition = !g_condition;
            g_treeMs = 0.0;
            break;
        case 'V':
            g_style = g_style == Style::Normal ? Style::LodColor : g_style == Style::LodColor ? Style::Wireframe : Style::Normal;
            break;
        case VK_SPACE: g_paused = !g_paused; break;
        case 'R': Restart(); break;
        case VK_ESCAPE: DestroyWindow(hwnd); break;
        }
    }

    void OnPaint(HWND hwnd)
    {
        PAINTSTRUCT ps;
        const HDC dc = BeginPaint(hwnd, &ps);
        RECT rect;
        GetClientRect(hwnd, &rect);
        if (rect.right > 0 && rect.bottom > 0)
        {
            // 裏の画面に描いてから、まとめて表示する
            Gdiplus::Bitmap buffer(rect.right, rect.bottom, PixelFormat32bppRGB);
            {
                Graphics g(&buffer);
                g.Clear(kBackgroundColor);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAlias);
                g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);

                // 縦横比を保って中央に表示する
                const float width = static_cast<float>(rect.right);
                const float height = static_cast<float>(rect.bottom);
                const float scale = std::min(width / kCanvasWidth, height / kCanvasHeight);
                g.TranslateTransform((width - kCanvasWidth * scale) * 0.5f, (height - kCanvasHeight * scale) * 0.5f);
                g.ScaleTransform(scale, scale);
                DrawScene(g);
            }
            Graphics screen(dc);
            screen.DrawImage(&buffer, 0, 0, rect.right, rect.bottom);
        }
        EndPaint(hwnd, &ps);
    }

    LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        switch (message)
        {
        case WM_KEYDOWN:
            OnKeyDown(hwnd, wParam, (HIWORD(lParam) & KF_REPEAT) != 0);
            return 0;
        case WM_PAINT:
            OnPaint(hwnd);
            return 0;
        case WM_ERASEBKGND:
            return 1; // 背景もOnPaintで描くので消去しない
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    HWND CreateMainWindow(HINSTANCE instance)
    {
        WNDCLASSEXW wc = { sizeof(wc) };
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = WindowProc;
        wc.hInstance = instance;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"LodSampleWindow";
        if (!RegisterClassExW(&wc))
        {
            return nullptr;
        }

        // 描画領域が1280x720 (画面の拡大率を考慮) になるウィンドウサイズを求める
        const UINT dpi = GetDpiForSystem();
        RECT rect = { 0, 0, MulDiv(kCanvasWidth, static_cast<int>(dpi), 96), MulDiv(kCanvasHeight, static_cast<int>(dpi), 96) };
        AdjustWindowRectExForDpi(&rect, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);

        return CreateWindowExW(0, wc.lpszClassName, L"LODのサンプル", WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
            nullptr, nullptr, instance, nullptr);
    }

    int RunMainLoop(HWND hwnd)
    {
        using Clock = std::chrono::steady_clock;
        constexpr std::chrono::duration<float> kFrameTime(1.0f / 60.0f);
        auto previousTime = Clock::now();

        while (true)
        {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                if (msg.message == WM_QUIT)
                {
                    return static_cast<int>(msg.wParam);
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }

            // 前のフレームからの経過秒数だけ進める
            const auto currentTime = Clock::now();
            const float deltaTime = std::chrono::duration<float>(currentTime - previousTime).count();
            previousTime = currentTime;
            if (!g_paused)
            {
                StepTime(std::min(deltaTime, 0.25f));
            }

            InvalidateRect(hwnd, nullptr, FALSE);
            UpdateWindow(hwnd);

            // 最大で約60 FPSになるように待つ
            while (Clock::now() - currentTime < kFrameTime)
            {
                Sleep(1);
            }
        }
    }
}

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int showCommand)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    Gdiplus::GdiplusStartupInput startupInput;
    ULONG_PTR token = 0;
    if (Gdiplus::GdiplusStartup(&token, &startupInput, nullptr) != Gdiplus::Ok)
    {
        return 1;
    }

    g_meshes = TreeMesh::CreateAll();
    CreateForest();
    g_view = std::make_unique<Renderer::View>(kViewWidth, kViewHeight);
    g_zoomView = std::make_unique<Renderer::View>(kZoomWidth, kZoomHeight);
    g_halfZoomView = std::make_unique<Renderer::View>(kZoomWidth / 2, kZoomHeight - 30);

    int result = 1;
    if (const HWND hwnd = CreateMainWindow(instance))
    {
        ShowWindow(hwnd, showCommand);
        result = RunMainLoop(hwnd);
    }

    Gdiplus::GdiplusShutdown(token);
    return result;
}
