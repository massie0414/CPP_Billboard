// ビルボード (3D空間の板をカメラへ向ける技術) のサンプル (Win32 + GDI+)
//
// 次の5つを確認できます。
//   1: ビルボードの基本  2: 球面と円筒の違い  3: 外積で姿勢を作る
//   4: 頂点を直接計算する (パーティクル)  5: LODとの組み合わせ
// ビルボードの計算は Billboard.h にあります。
//
// 座標はXが右、Yが上、Zが奥に向かって増える左手系です。床の高さは0です。

#define NOMINMAX
#include <windows.h>
#include <windowsx.h>
#include <objidl.h>
#include <dwmapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>
#include <functional>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// NOMINMAXを定義するとGDI+のヘッダーがmin/maxを見つけられないため補う
namespace Gdiplus
{
    using std::max;
    using std::min;
}
#include <gdiplus.h>

#include "Billboard.h"

#pragma comment(lib, "gdiplus.lib")
#pragma comment(lib, "dwmapi.lib")

using namespace Gdiplus;
using Math3D::Basis;
using Math3D::BoardAxes;
using Math3D::Vector3;

namespace
{
    // 画面はこの大きさを基準に設計し、ウィンドウサイズに合わせて拡大縮小する
    constexpr float kCanvasWidth = 1280.0f;
    constexpr float kCanvasHeight = 720.0f;

    // 左側の3D表示
    constexpr float kFieldLeft = 40.0f;
    constexpr float kFieldTop = 104.0f;
    constexpr float kFieldWidth = 640.0f;
    constexpr float kFieldHeight = 548.0f;

    // 右側のパネル
    constexpr float kPanelLeft = 700.0f;
    constexpr float kPanelWidth = 540.0f;
    constexpr float kValuePanelHeight = 282.0f;
    constexpr float kGraphPanelTop = kFieldTop + kValuePanelHeight + 12.0f;
    constexpr float kGraphPanelHeight = kFieldHeight - kValuePanelHeight - 12.0f;

    constexpr float kToRadians = std::numbers::pi_v<float> / 180.0f;

    // ------------------------------------------------------------
    // モード
    // ------------------------------------------------------------
    enum class Mode
    {
        Basic,     // ビルボードの基本
        Types,     // 球面ビルボードと円筒ビルボード
        Axes,      // 外積で姿勢を作る
        Particles, // 頂点を直接計算する
        Lod,       // LODとの組み合わせ
    };

    // どのモードも、進み具合 (0～1) と条件だけで画面が決まる
    struct ModeInfo
    {
        float duration;            // 1周にかかる秒数
        const wchar_t* optionText; // Cキーで切り替わる条件
    };
    constexpr ModeInfo kModeInfos[] = {
        { 8.0f, L"ビルボード あり / なし" },
        { 8.0f, L"板の絵 木 / 煙" },
        { 10.0f, L"別の基準軸 あり / なし" },
        { 8.0f, L"板の軸 カメラと共有 / 1枚ずつ計算" },
        { 10.0f, L"LOD あり / なし" },
    };
    constexpr float kProgressStep = 0.02f; // ← → キーで動かす量

    // 外から見る視点
    constexpr float kStartYaw = -25.0f;
    constexpr float kStartPitch = 28.0f;

    // 状態
    Mode g_mode = Mode::Basic;
    float g_progress = 0.0f; // 0～1
    bool g_paused = false;
    bool g_options[std::size(kModeInfos)] = { true, true, true, true, true }; // Cキーの条件 (trueが1つ目)
    float g_yaw = kStartYaw;     // 視点 (度)
    float g_pitch = kStartPitch; // 視点 (度)
    bool g_dragging = false;
    POINT g_dragPosition = {};

    const Color kBackgroundColor(255, 24, 27, 36);
    const Color kTextColor(255, 235, 238, 245);
    const Color kSubTextColor(255, 160, 168, 185);
    const Color kPanelColor(255, 36, 41, 54);
    const Color kLineColor(255, 74, 82, 102);
    const Color kRightColor(255, 255, 122, 105);  // Right (X軸)
    const Color kUpColor(255, 120, 220, 130);     // Up (Y軸)
    const Color kForwardColor(255, 84, 190, 255); // Forward (Z軸)
    const Color kTargetColor(255, 255, 214, 92);
    const Color kPurpleColor(255, 214, 150, 255);
    const Color kWhiteColor(255, 225, 230, 240);

    Color WithAlpha(const Color& color, BYTE alpha)
    {
        return Color(alpha, color.GetR(), color.GetG(), color.GetB());
    }

    // ------------------------------------------------------------
    // 更新
    // ------------------------------------------------------------
    const ModeInfo& CurrentModeInfo()
    {
        return kModeInfos[static_cast<int>(g_mode)];
    }

    bool& CurrentOption()
    {
        return g_options[static_cast<int>(g_mode)];
    }

    void Update(float deltaTime)
    {
        if (!g_paused)
        {
            g_progress = std::fmod(g_progress + deltaTime / CurrentModeInfo().duration, 1.0f);
        }
    }

    void ChangeMode(Mode mode)
    {
        g_mode = mode;
        g_progress = 0.0f;
        g_paused = false;
    }

    // キーで動かしたときは、その状態を確認できるように止めておく。
    // きりのよい値で止まるように、kProgressStepの倍数にそろえる。
    void StepProgress(int direction)
    {
        g_progress = std::clamp((std::round(g_progress / kProgressStep) + direction) * kProgressStep, 0.0f, 1.0f);
        g_paused = true;
    }

    void Reset()
    {
        ChangeMode(g_mode);
        std::ranges::fill(g_options, true);
        g_yaw = kStartYaw;
        g_pitch = kStartPitch;
    }

    void RotateView(float yaw, float pitch)
    {
        g_yaw = std::remainder(g_yaw + yaw, 360.0f);
        g_pitch = std::clamp(g_pitch + pitch, -10.0f, 85.0f);
    }

    void OnKeyDown(HWND hwnd, WPARAM key)
    {
        switch (key)
        {
        case '1': case '2': case '3': case '4': case '5':
            ChangeMode(static_cast<Mode>(key - '1'));
            break;
        case 'C':       CurrentOption() = !CurrentOption(); break;
        case VK_LEFT:   StepProgress(-1); break;
        case VK_RIGHT:  StepProgress(1); break;
        case VK_SPACE:  g_paused = !g_paused; break;
        case 'R':       Reset(); break;
        case VK_ESCAPE: DestroyWindow(hwnd); break;
        }
    }

    // なめらかに0から1へ変わる値
    float SmoothStep(float from, float to, float x)
    {
        const float t = std::clamp((x - from) / (to - from), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    }

    // 0から1へ行って、0に戻る値
    float RoundTrip(float progress)
    {
        return 0.5f - 0.5f * std::cos(progress * 360.0f * kToRadians);
    }

    // ------------------------------------------------------------
    // 画面の拡大縮小 (縦横比を保って中央に表示)
    // ------------------------------------------------------------
    struct ViewTransform
    {
        float scale = 1.0f;
        float offsetX = 0.0f;
        float offsetY = 0.0f;

        PointF ToCanvas(POINT position) const
        {
            return PointF((position.x - offsetX) / scale, (position.y - offsetY) / scale);
        }
    };

    ViewTransform GetViewTransform(HWND hwnd)
    {
        RECT rect;
        GetClientRect(hwnd, &rect);
        const float width = static_cast<float>(rect.right);
        const float height = static_cast<float>(rect.bottom);

        ViewTransform view;
        view.scale = std::max(std::min(width / kCanvasWidth, height / kCanvasHeight), 0.001f);
        view.offsetX = (width - kCanvasWidth * view.scale) * 0.5f;
        view.offsetY = (height - kCanvasHeight * view.scale) * 0.5f;
        return view;
    }

    // ------------------------------------------------------------
    // カメラ (3Dの座標を画面の座標に変換する)
    // ------------------------------------------------------------
    constexpr float kNearDistance = 0.1f; // これより手前にあるものは描かない

    struct Camera
    {
        Vector3 position;
        Basis basis;
        PointF center; // カメラの正面を表示する位置
        float focalLength;

        Vector3 ToView(const Vector3& p) const
        {
            return Math3D::ToViewSpace(p, position, basis);
        }

        // 奥にあるものほど中央に寄せる (透視投影)
        PointF ToScreen(const Vector3& viewPosition) const
        {
            const float scale = focalLength / std::max(viewPosition.z, kNearDistance);
            return PointF(center.X + viewPosition.x * scale, center.Y - viewPosition.y * scale);
        }

        PointF Project(const Vector3& p) const
        {
            return ToScreen(ToView(p));
        }

        bool IsInFront(const Vector3& p) const
        {
            return ToView(p).z > kNearDistance;
        }
    };

    // targetを中心に、左右の角度と上下の角度 (度) で決めた位置。角度が0ならZの負の側になる。
    Vector3 OrbitPosition(const Vector3& target, float yawDegrees, float pitchDegrees, float distance)
    {
        const float yaw = yawDegrees * kToRadians;
        const float pitch = pitchDegrees * kToRadians;
        return target + Vector3{
            std::sin(yaw) * std::cos(pitch), std::sin(pitch), -std::cos(yaw) * std::cos(pitch) } * distance;
    }

    Camera MakeCamera(const RectF& field, const Vector3& position, const Vector3& target, float focalLength)
    {
        return { position, Math3D::LookAt(position, target),
            PointF(field.X + field.Width * 0.5f, field.Y + field.Height * 0.5f), focalLength };
    }

    // ------------------------------------------------------------
    // 描画の部品
    // ------------------------------------------------------------
    void DrawTextAt(Graphics& g, const std::wstring& text, float x, float y, float size,
        const Color& color, StringAlignment align = StringAlignmentNear, INT style = FontStyleRegular)
    {
        const Font font(L"Yu Gothic UI", size, style, UnitPixel);
        const SolidBrush brush(color);
        StringFormat format(StringFormat::GenericTypographic());
        format.SetAlignment(align);
        g.DrawString(text.c_str(), -1, &font, PointF(x, y), &format, &brush);
    }

    // -0.00と表示されないように、丸めると0になる値は0にする
    float Clean(float value)
    {
        return std::abs(value) < 0.005f ? 0.0f : value;
    }

    std::wstring ToText(const Vector3& v)
    {
        return std::format(L"({:.2f}, {:.2f}, {:.2f})", Clean(v.x), Clean(v.y), Clean(v.z));
    }

    std::wstring ToDegreesText(float degrees)
    {
        return std::format(L"{:.0f}°", std::abs(degrees) < 0.5f ? 0.0f : degrees);
    }

    void DrawDot(Graphics& g, const PointF& center, float radius, const Color& color)
    {
        const SolidBrush brush(color);
        g.FillEllipse(&brush, center.X - radius, center.Y - radius, radius * 2.0f, radius * 2.0f);
    }

    void DrawArrow(Graphics& g, const PointF& from, const PointF& to, const Color& color)
    {
        Pen pen(color, 3.5f);
        AdjustableArrowCap arrow(4.0f, 4.0f);
        pen.SetCustomEndCap(&arrow);
        g.DrawLine(&pen, from, to);
    }

    void DrawLine3D(Graphics& g, const Pen& pen, const Camera& camera, const Vector3& from, const Vector3& to)
    {
        Vector3 a = camera.ToView(from);
        Vector3 b = camera.ToView(to);
        if (a.z < kNearDistance && b.z < kNearDistance)
        {
            return;
        }
        // カメラより後ろにはみ出した部分を切り取る
        if (a.z < kNearDistance)
        {
            a = a + (b - a) * ((kNearDistance - a.z) / (b.z - a.z));
        }
        else if (b.z < kNearDistance)
        {
            b = b + (a - b) * ((kNearDistance - b.z) / (a.z - b.z));
        }
        g.DrawLine(&pen, camera.ToScreen(a), camera.ToScreen(b));
    }

    void DrawFloor(Graphics& g, const Camera& camera, const Vector3& center, float halfX, float halfZ)
    {
        const Pen grid(WithAlpha(kLineColor, 130), 1.0f);
        for (float x = -halfX; x <= halfX; x += 0.5f)
        {
            DrawLine3D(g, grid, camera, center + Vector3{ x, 0.0f, -halfZ }, center + Vector3{ x, 0.0f, halfZ });
        }
        for (float z = -halfZ; z <= halfZ; z += 0.5f)
        {
            DrawLine3D(g, grid, camera, center + Vector3{ -halfX, 0.0f, z }, center + Vector3{ halfX, 0.0f, z });
        }
    }

    void DrawDashedLine3D(Graphics& g, const Camera& camera, const Vector3& from, const Vector3& to, const Color& color)
    {
        Pen pen(WithAlpha(color, 170), 2.0f);
        pen.SetDashStyle(DashStyleDash);
        DrawLine3D(g, pen, camera, from, to);
    }

    // ------------------------------------------------------------
    // モデル
    // ------------------------------------------------------------
    struct Face
    {
        std::vector<Vector3> corners;
        Color color;
    };
    using Model = std::vector<Face>;

    void AddBox(Model& faces, const Vector3& center, const Vector3& half, const Color& color)
    {
        const Vector3 x = { half.x, 0.0f, 0.0f };
        const Vector3 y = { 0.0f, half.y, 0.0f };
        const Vector3 z = { 0.0f, 0.0f, half.z };
        const auto addSides = [&](const Vector3& n, const Vector3& u, const Vector3& v)
        {
            for (const float side : { 1.0f, -1.0f })
            {
                const Vector3 c = center + n * side;
                faces.push_back({ { c - u - v, c + u - v, c + u + v, c - u + v }, color });
            }
        };
        addSides(x, y, z);
        addSides(y, z, x);
        addSides(z, x, y);
    }

    // 箱を組み合わせた人型。黄色い目が付いている方が正面。
    Model MakeCharacter(const Color& color)
    {
        Model faces;
        AddBox(faces, { 0.0f, -0.1f, 0.0f }, { 0.28f, 0.36f, 0.18f }, color);
        AddBox(faces, { 0.0f, 0.46f, 0.0f }, { 0.2f, 0.18f, 0.18f }, kWhiteColor);
        AddBox(faces, { 0.0f, 0.48f, 0.2f }, { 0.15f, 0.05f, 0.02f }, kTargetColor);
        return faces;
    }

    Model MakeCameraModel()
    {
        Model faces;
        AddBox(faces, { 0.0f, 0.0f, -0.15f }, { 0.16f, 0.14f, 0.24f }, kPurpleColor);
        AddBox(faces, { 0.0f, 0.0f, 0.14f }, { 0.09f, 0.09f, 0.07f }, kWhiteColor);
        AddBox(faces, { 0.0f, 0.2f, -0.15f }, { 0.05f, 0.06f, 0.14f }, kWhiteColor);
        return faces;
    }

    // 木の形 (3Dモデルと板の絵で共通)。高さは幹の根元からの値。
    constexpr float kTreeHalfWidth = 0.5f;
    constexpr float kTreeHalfHeight = 0.9f;
    constexpr float kTrunkRadius = 0.07f;
    constexpr float kTrunkHeight = 0.35f;
    struct TreeTier { float bottom, top, radius; };
    constexpr TreeTier kTreeTiers[] = { { 0.3f, 1.0f, 0.48f }, { 0.7f, 1.4f, 0.38f }, { 1.1f, 1.8f, 0.27f } };
    const Color kTrunkColor(255, 150, 108, 76);
    const Color kLeafColor(255, 86, 178, 104);
    const Color kLeafShadeColor(255, 62, 136, 84);

    // 角柱の幹と、角錐の葉を重ねた木。分割数を増やすほど丸くなり、ポリゴンも増える。
    Model MakeTree(int trunkSides, int leafSides, int tierCount)
    {
        Model faces;
        const auto ring = [](int i, int sides, float radius, float y)
        {
            const float angle = 360.0f * kToRadians * i / sides;
            return Vector3{ std::sin(angle) * radius, y, std::cos(angle) * radius };
        };
        for (int i = 0; i < trunkSides; ++i)
        {
            faces.push_back({ { ring(i, trunkSides, kTrunkRadius, 0.0f), ring(i + 1, trunkSides, kTrunkRadius, 0.0f),
                ring(i + 1, trunkSides, kTrunkRadius, kTrunkHeight), ring(i, trunkSides, kTrunkRadius, kTrunkHeight) }, kTrunkColor });
        }
        for (int tier = 0; tier < tierCount; ++tier)
        {
            // 段を減らすときは、1段を縦に伸ばして全体の高さをそろえる
            const TreeTier shape = tierCount == static_cast<int>(std::size(kTreeTiers))
                ? kTreeTiers[tier] : TreeTier{ 0.3f, 1.8f, 0.45f };
            for (int i = 0; i < leafSides; ++i)
            {
                faces.push_back({ { ring(i, leafSides, shape.radius, shape.bottom), ring(i + 1, leafSides, shape.radius, shape.bottom),
                    { 0.0f, shape.top, 0.0f } }, kLeafColor });
            }
        }
        return faces;
    }

    const Model kEnemy = MakeCharacter(kRightColor);
    const Model kCameraModel = MakeCameraModel();
    const Model kDetailedTree = MakeTree(6, 10, 3);
    const Model kSimpleTree = MakeTree(3, 5, 1);

    // モデルを拡大・回転・移動した面の一覧を作る
    Model PlaceModel(Model model, const Basis& basis, const Vector3& position, float scale = 1.0f)
    {
        for (Face& face : model)
        {
            for (Vector3& corner : face.corners)
            {
                corner = Math3D::Rotate(basis, corner * scale) + position;
            }
        }
        return model;
    }

    void DrawFaces(Graphics& g, const Camera& camera, Model faces, BYTE alpha = 255)
    {
        const Vector3 light = Math3D::Normalize(Vector3{ -0.4f, 1.0f, -0.6f });

        // カメラから遠い面から順に描く
        const auto distance = [&](const Face& face)
        {
            Vector3 sum;
            for (const Vector3& corner : face.corners)
            {
                sum = sum + corner;
            }
            return Math3D::Length(sum * (1.0f / face.corners.size()) - camera.position);
        };
        std::ranges::sort(faces, std::greater{}, distance);

        for (const Face& face : faces)
        {
            const bool isVisible = std::ranges::all_of(face.corners, [&](const Vector3& corner)
                { return camera.ToView(corner).z > kNearDistance; });
            if (!isVisible)
            {
                continue;
            }

            Vector3 normal = Math3D::Normalize(Math3D::Cross(face.corners[1] - face.corners[0], face.corners[2] - face.corners[0]));
            if (Math3D::Dot(normal, camera.position - face.corners[0]) < 0.0f)
            {
                normal = normal * -1.0f; // カメラに見えている側の明るさを求める
            }
            const float brightness = 0.6f + 0.4f * std::max(Math3D::Dot(normal, light), 0.0f);
            const auto shade = [&](BYTE value) { return static_cast<BYTE>(value * brightness); };
            const Color color(alpha, shade(face.color.GetR()), shade(face.color.GetG()), shade(face.color.GetB()));

            std::vector<PointF> points;
            for (const Vector3& corner : face.corners)
            {
                points.push_back(camera.Project(corner));
            }
            const SolidBrush brush(color);
            const Pen edge(WithAlpha(kBackgroundColor, static_cast<BYTE>(alpha / 2)), 1.0f);
            g.FillPolygon(&brush, points.data(), static_cast<INT>(points.size()));
            g.DrawPolygon(&edge, points.data(), static_cast<INT>(points.size()));
        }
    }

    // ------------------------------------------------------------
    // 板 (画像の代わりに、板の上の座標で図形を描く)
    // ------------------------------------------------------------
    struct Shape
    {
        std::vector<PointF> points; // 板の中心を(0, 0)とした座標。Yは上が正。
        Color color;
    };

    struct Picture
    {
        float halfWidth;
        float halfHeight;
        std::vector<Shape> shapes;
    };

    Shape MakeCircle(float x, float y, float radius, const Color& color)
    {
        constexpr int segments = 20;
        Shape shape = { {}, color };
        for (int i = 0; i < segments; ++i)
        {
            const float angle = 360.0f * kToRadians * i / segments;
            shape.points.push_back({ x + std::cos(angle) * radius, y + std::sin(angle) * radius });
        }
        return shape;
    }

    Shape MakeRectangle(float left, float bottom, float right, float top, const Color& color)
    {
        return { { { left, bottom }, { right, bottom }, { right, top }, { left, top } }, color };
    }

    Picture MakeTreePicture()
    {
        Picture picture = { kTreeHalfWidth, kTreeHalfHeight, {} };
        picture.shapes.push_back(MakeRectangle(-kTrunkRadius, -kTreeHalfHeight, kTrunkRadius, kTrunkHeight - kTreeHalfHeight, kTrunkColor));
        for (const TreeTier& tier : kTreeTiers)
        {
            const float bottom = tier.bottom - kTreeHalfHeight;
            const float top = tier.top - kTreeHalfHeight;
            picture.shapes.push_back({ { { -tier.radius, bottom }, { tier.radius, bottom }, { 0.0f, top } }, kLeafColor });
            picture.shapes.push_back({ { { tier.radius * 0.2f, bottom }, { tier.radius, bottom }, { 0.0f, top } }, kLeafShadeColor });
        }
        return picture;
    }

    Picture MakeSmokePicture()
    {
        const Color smoke(150, 190, 198, 214);
        return { 0.7f, 0.7f, {
            MakeCircle(-0.28f, -0.14f, 0.34f, smoke), MakeCircle(0.3f, -0.16f, 0.32f, smoke),
            MakeCircle(0.0f, 0.24f, 0.4f, smoke), MakeCircle(0.0f, -0.24f, 0.36f, smoke),
            MakeCircle(-0.08f, 0.3f, 0.2f, Color(120, 240, 243, 250)) } };
    }

    // 残りの体力を表すバー。文字は板の上に別に描く。
    Picture MakeHpBarPicture()
    {
        return { 0.6f, 0.24f, {
            MakeRectangle(-0.52f, -0.17f, 0.52f, -0.03f, kBackgroundColor),
            MakeRectangle(-0.5f, -0.15f, 0.2f, -0.05f, kUpColor) } };
    }

    const Picture kTreePicture = MakeTreePicture();
    const Picture kSmokePicture = MakeSmokePicture();
    const Picture kHpBarPicture = MakeHpBarPicture();

    void FillShape(Graphics& g, const Camera& camera, const Vector3& position, const BoardAxes& axes, const Shape& shape)
    {
        std::vector<PointF> points;
        for (const PointF& p : shape.points)
        {
            points.push_back(camera.Project(Math3D::BoardVertex(position, axes, p.X, p.Y)));
        }
        const SolidBrush brush(shape.color);
        g.FillPolygon(&brush, points.data(), static_cast<INT>(points.size()));
    }

    bool IsBoardInFront(const Camera& camera, const Vector3& position, const BoardAxes& axes, float halfWidth, float halfHeight)
    {
        return std::ranges::all_of(Math3D::BoardCorners(position, axes, halfWidth, halfHeight),
            [&](const Vector3& corner) { return camera.IsInFront(corner); });
    }

    // 四角形の範囲が分かるように、板そのものも薄く描く
    void DrawBoard(Graphics& g, const Camera& camera, const Vector3& position, const BoardAxes& axes, const Picture& picture, const Color& frameColor)
    {
        if (!IsBoardInFront(camera, position, axes, picture.halfWidth, picture.halfHeight))
        {
            return;
        }
        std::vector<PointF> points;
        for (const Vector3& corner : Math3D::BoardCorners(position, axes, picture.halfWidth, picture.halfHeight))
        {
            points.push_back(camera.Project(corner));
        }
        const SolidBrush fill(WithAlpha(frameColor, 36));
        const Pen frame(WithAlpha(frameColor, 200), 1.5f);
        g.FillPolygon(&fill, points.data(), static_cast<INT>(points.size()));
        for (const Shape& shape : picture.shapes)
        {
            FillShape(g, camera, position, axes, shape);
        }
        g.DrawPolygon(&frame, points.data(), static_cast<INT>(points.size()));
    }

    // 板の上に文字を描く。文字の輪郭の点も、板の頂点と同じ式で3Dの座標にする。
    void DrawBoardText(Graphics& g, const Camera& camera, const Vector3& position, const BoardAxes& axes,
        const wchar_t* text, float centerY, float height, const Color& color)
    {
        const FontFamily family(L"Yu Gothic UI");
        GraphicsPath path;
        path.AddString(text, -1, &family, FontStyleBold, 100.0f, PointF(0.0f, 0.0f), StringFormat::GenericTypographic());
        path.Flatten();
        RectF bounds;
        path.GetBounds(&bounds);

        const int count = path.GetPointCount();
        if (count <= 0 || !IsBoardInFront(camera, position, axes, 0.0f, 0.0f))
        {
            return;
        }
        std::vector<PointF> points(count);
        std::vector<BYTE> types(count);
        path.GetPathPoints(points.data(), count);
        path.GetPathTypes(types.data(), count);

        const float scale = height / bounds.Height;
        for (PointF& p : points)
        {
            const float x = (p.X - bounds.X - bounds.Width * 0.5f) * scale;
            const float y = centerY - (p.Y - bounds.Y - bounds.Height * 0.5f) * scale;
            p = camera.Project(Math3D::BoardVertex(position, axes, x, y));
        }
        const GraphicsPath projected(points.data(), types.data(), count);
        const SolidBrush brush(color);
        g.FillPath(&brush, &projected);
    }

    // ------------------------------------------------------------
    // 右側のパネルの部品
    // ------------------------------------------------------------
    constexpr float kInfoLeft = kPanelLeft + 20.0f;
    constexpr float kInfoRight = kPanelLeft + kPanelWidth - 18.0f;
    constexpr float kRowHeight = 43.0f;

    struct InfoRow
    {
        std::wstring name;
        std::wstring value;
        Color color;
    };

    void DrawRows(Graphics& g, const std::vector<InfoRow>& rows)
    {
        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            const float y = kFieldTop + 14.0f + kRowHeight * i;
            DrawTextAt(g, rows[i].name, kInfoLeft, y + 1.0f, 16.0f, kSubTextColor);
            DrawTextAt(g, rows[i].value, kInfoRight, y, 17.0f, rows[i].color, StringAlignmentFar, FontStyleBold);
        }
    }

    struct GraphLine
    {
        std::vector<PointF> points; // 値のまま渡す (画面の座標ではない)
        Color color;
        const wchar_t* name;
    };

    struct Graph
    {
        std::wstring title;
        std::vector<GraphLine> lines;
        float maxX;
        float minY;
        float maxY;
        float gridX;
        float gridY;
        const wchar_t* unitX;
        const wchar_t* unitY;
        float currentX;
    };

    void DrawGraph(Graphics& g, const Graph& graph)
    {
        const RectF area(kPanelLeft + 60.0f, kGraphPanelTop + 70.0f, kPanelWidth - 90.0f, kGraphPanelHeight - 104.0f);
        const auto toScreen = [&](const PointF& p)
        {
            return PointF(
                area.X + area.Width * p.X / graph.maxX,
                area.GetBottom() - area.Height * (p.Y - graph.minY) / (graph.maxY - graph.minY));
        };

        DrawTextAt(g, graph.title, kPanelLeft + 20.0f, kGraphPanelTop + 10.0f, 17.0f, kTextColor, StringAlignmentNear, FontStyleBold);

        const Pen grid(kLineColor, 1.0f);
        const int countX = static_cast<int>(std::round(graph.maxX / graph.gridX));
        for (int i = 0; i <= countX; ++i)
        {
            const float x = graph.gridX * i;
            const float screenX = toScreen({ x, 0.0f }).X;
            g.DrawLine(&grid, screenX, area.Y, screenX, area.GetBottom());
            DrawTextAt(g, std::format(L"{:g}{}", x, graph.unitX), screenX, area.GetBottom() + 6.0f, 14.0f, kSubTextColor, StringAlignmentCenter);
        }
        const int countY = static_cast<int>(std::round((graph.maxY - graph.minY) / graph.gridY));
        for (int i = 0; i <= countY; ++i)
        {
            const float y = graph.minY + graph.gridY * i;
            const float screenY = toScreen({ 0.0f, y }).Y;
            g.DrawLine(&grid, area.X, screenY, area.GetRight(), screenY);
            DrawTextAt(g, std::format(L"{:g}{}", y, graph.unitY), area.X - 8.0f, screenY - 10.0f, 14.0f, kSubTextColor, StringAlignmentFar);
        }

        // 全体を薄く、いまの位置までを濃く描く
        const float currentScreenX = toScreen({ graph.currentX, 0.0f }).X;
        for (std::size_t i = 0; i < graph.lines.size(); ++i)
        {
            const GraphLine& line = graph.lines[i];
            DrawTextAt(g, std::wstring(L"■ ") + line.name, kPanelLeft + 20.0f + 250.0f * i, kGraphPanelTop + 38.0f, 15.0f, line.color);

            std::vector<PointF> points;
            for (const PointF& p : line.points)
            {
                points.push_back(toScreen(p));
            }
            Pen thin(WithAlpha(line.color, 90), 2.0f);
            Pen thick(line.color, 3.0f);
            thin.SetLineJoin(LineJoinRound);
            thick.SetLineJoin(LineJoinRound);
            g.DrawLines(&thin, points.data(), static_cast<INT>(points.size()));

            const GraphicsState state = g.Save();
            g.SetClip(RectF(area.X, area.Y - 4.0f, currentScreenX - area.X, area.Height + 8.0f), CombineModeIntersect);
            g.DrawLines(&thick, points.data(), static_cast<INT>(points.size()));
            g.Restore(state);
        }
        const Pen current(WithAlpha(kTextColor, 180), 1.5f);
        g.DrawLine(&current, currentScreenX, area.Y, currentScreenX, area.GetBottom());
    }

    // 1周分の値を求めて、グラフの線にする。xは秒数。
    GraphLine MakeGraphLine(const Color& color, const wchar_t* name, const std::function<float(float)>& valueAt)
    {
        constexpr int segments = 240;
        GraphLine line = { {}, color, name };
        for (int i = 0; i <= segments; ++i)
        {
            const float progress = static_cast<float>(i) / segments;
            line.points.push_back({ progress * CurrentModeInfo().duration, valueAt(progress) });
        }
        return line;
    }

    // ------------------------------------------------------------
    // 左側の表示 (上: 外から見た様子、下: カメラに映る画面)
    // ------------------------------------------------------------
    struct SceneInfo
    {
        std::wstring title;
        std::wstring description;
        std::wstring status;
        Color statusColor;
    };

    constexpr float kViewGap = 12.0f;
    constexpr float kObserverHeight = 290.0f;
    const RectF kObserverField(kFieldLeft, kFieldTop, kFieldWidth, kObserverHeight);
    const RectF kCameraField(kFieldLeft, kFieldTop + kObserverHeight + kViewGap, kFieldWidth, kFieldHeight - kObserverHeight - kViewGap);

    // カメラから遠い順に描くもの
    struct DrawItem
    {
        Vector3 center;
        std::function<void(const Camera&)> draw;
    };

    struct Stage
    {
        // カメラに映る画面
        Camera camera;

        // 外から見る視点
        Vector3 observerTarget;
        float observerDistance = 12.0f;
        float observerYaw = 0.0f; // 視点の左右の角度に足す値
        float cameraModelScale = 1.0f;

        // 床
        Vector3 floorCenter;
        float floorHalfX = 2.5f;
        float floorHalfZ = 2.5f;

        std::vector<DrawItem> items;                   // 両方の画面に描くもの
        std::function<void(const Camera&)> annotation; // 外から見た様子だけに重ねるもの
    };

    Camera MakeStageCamera(const Vector3& position, const Vector3& target, float focalLength)
    {
        return MakeCamera(kCameraField, position, target, focalLength);
    }

    void DrawItems(Graphics& g, const RectF& field, const Camera& camera, const Stage& stage, std::vector<DrawItem> items, const wchar_t* name)
    {
        const GraphicsState state = g.Save();
        const SolidBrush panel(kPanelColor);
        g.FillRectangle(&panel, field);
        g.SetClip(field, CombineModeIntersect);

        DrawFloor(g, camera, stage.floorCenter, stage.floorHalfX, stage.floorHalfZ);
        std::ranges::stable_sort(items, std::greater{},
            [&](const DrawItem& item) { return Math3D::Length(item.center - camera.position); });
        for (const DrawItem& item : items)
        {
            item.draw(camera);
        }
        DrawTextAt(g, name, field.X + 14.0f, field.Y + 10.0f, 16.0f, kTextColor, StringAlignmentNear, FontStyleBold);
        g.Restore(state);
    }

    void DrawStage(Graphics& g, const Stage& stage)
    {
        const Vector3 position = OrbitPosition(stage.observerTarget, g_yaw + stage.observerYaw, g_pitch, stage.observerDistance);
        const Camera observer = MakeCamera(kObserverField, position, stage.observerTarget, 850.0f);

        // 外から見るときだけ、カメラの模型も描く
        std::vector<DrawItem> observerItems = stage.items;
        observerItems.push_back({ stage.camera.position, [&](const Camera& view)
            { DrawFaces(g, view, PlaceModel(kCameraModel, stage.camera.basis, stage.camera.position, stage.cameraModelScale)); } });

        DrawItems(g, kObserverField, observer, stage, std::move(observerItems), L"外から見た様子");
        const GraphicsState state = g.Save();
        g.SetClip(kObserverField, CombineModeIntersect);
        if (stage.annotation)
        {
            stage.annotation(observer);
        }
        const PointF label = observer.Project(stage.camera.position);
        DrawTextAt(g, L"カメラ", label.X, label.Y + 22.0f, 15.0f, kPurpleColor, StringAlignmentCenter, FontStyleBold);
        g.Restore(state);

        DrawItems(g, kCameraField, stage.camera, stage, stage.items, L"カメラに映る画面");
    }

    // 位置positionから、directionの向きへ矢印を描く
    void DrawArrow3D(Graphics& g, const Camera& camera, const Vector3& position, const Vector3& direction, const Color& color, const wchar_t* name)
    {
        const PointF from = camera.Project(position);
        const PointF to = camera.Project(position + direction);
        const float length = std::hypot(to.X - from.X, to.Y - from.Y);
        if (length < 6.0f)
        {
            return; // ほぼ真正面から見ていて、矢印にならない
        }
        DrawArrow(g, from, to, color);

        // 名前は矢印の先に置く
        const float x = to.X + (to.X - from.X) / length * 30.0f;
        const float y = to.Y + (to.Y - from.Y) / length * 16.0f;
        DrawTextAt(g, name, x, y - 10.0f, 15.0f, color, StringAlignmentCenter, FontStyleBold);
    }

    // 板の正面が、カメラの方向とどれだけ合っているか。1なら正面、0なら真横から見ている。
    float FacingRatio(const BoardAxes& axes, const Vector3& position, const Vector3& cameraPosition)
    {
        return std::abs(Math3D::Dot(Math3D::BoardFront(axes), Math3D::Normalize(cameraPosition - position)));
    }

    // カメラが真上や真下にあるときは、カメラの上方向を基準にする球面ビルボード
    BoardAxes SphericalAxes(const Vector3& position, const Camera& camera)
    {
        return Math3D::ToBoardAxes(Math3D::SphericalBillboard(position, camera.position, camera.basis.up).value_or(Basis{}));
    }

    BoardAxes CylindricalAxes(const Vector3& position, const Camera& camera)
    {
        return Math3D::ToBoardAxes(Math3D::CylindricalBillboard(position, camera.position).value_or(Basis{}));
    }

    std::wstring ToPercentText(float ratio)
    {
        return std::format(L"{:.0f}%", ratio * 100.0f);
    }

    // ------------------------------------------------------------
    // 1: ビルボードの基本
    // ------------------------------------------------------------
    Camera BasicCamera(float progress)
    {
        return MakeStageCamera(OrbitPosition({ 0.0f, 0.9f, 0.0f }, -360.0f * progress, 8.0f, 3.4f), { 0.0f, 0.9f, 0.0f }, 300.0f);
    }

    SceneInfo DrawBasic(Graphics& g)
    {
        const bool isBillboard = CurrentOption();
        const Vector3 tree = { -0.8f, kTreeHalfHeight, 0.0f };
        const Vector3 enemy = { 0.8f, 0.46f, 0.0f };
        const Vector3 bar = { 0.8f, 1.42f, 0.0f };

        Stage stage = { BasicCamera(g_progress), { 0.0f, 0.75f, 0.0f } };
        const Camera& camera = stage.camera;

        // ビルボードにしない板は、最初の向き (Zの負の側が正面) のまま動かない
        const BoardAxes treeAxes = isBillboard ? CylindricalAxes(tree, camera) : BoardAxes{};
        const BoardAxes barAxes = isBillboard ? SphericalAxes(bar, camera) : BoardAxes{};

        stage.items.push_back({ tree, [&](const Camera& view)
            { DrawBoard(g, view, tree, treeAxes, kTreePicture, kTargetColor); } });
        stage.items.push_back({ enemy, [&](const Camera& view)
            { DrawFaces(g, view, PlaceModel(kEnemy, Basis{ { -1.0f, 0.0f, 0.0f }, Math3D::kWorldUp, { 0.0f, 0.0f, -1.0f } }, enemy)); } });
        stage.items.push_back({ bar, [&](const Camera& view)
            {
                DrawBoard(g, view, bar, barAxes, kHpBarPicture, kTargetColor);
                DrawBoardText(g, view, bar, barAxes, L"ENEMY", 0.1f, 0.13f, kTextColor);
            } });
        stage.annotation = [&](const Camera& view)
        {
            DrawDashedLine3D(g, view, tree, camera.position, kPurpleColor);
            DrawArrow3D(g, view, tree, Math3D::BoardFront(treeAxes) * 1.1f, kForwardColor, L"正面");
        };
        DrawStage(g, stage);

        const Vector3 direction = camera.position - tree;
        DrawRows(g, {
            { L"木の板の位置 P", ToText(tree), kTargetColor },
            { L"カメラの位置 C", ToText(camera.position), kPurpleColor },
            { L"カメラへの方向 D = C － P", ToText(direction), kTextColor },
            { L"Normalize(D)", ToText(Math3D::Normalize(direction)), kTextColor },
            { L"木の板の正面", ToText(Math3D::BoardFront(treeAxes)), kForwardColor },
            { L"木の見かけの幅", ToPercentText(FacingRatio(treeAxes, tree, camera.position)), kUpColor },
            });

        const auto widthPercent = [&](float progress, bool billboard)
        {
            const Camera c = BasicCamera(progress);
            return 100.0f * FacingRatio(billboard ? CylindricalAxes(tree, c) : BoardAxes{}, tree, c.position);
        };
        DrawGraph(g, { L"木の見かけの幅",
            { MakeGraphLine(isBillboard ? kUpColor : kSubTextColor, L"ビルボードあり", [&](float p) { return widthPercent(p, true); }),
              MakeGraphLine(isBillboard ? kSubTextColor : kRightColor, L"ビルボードなし", [&](float p) { return widthPercent(p, false); }) },
            CurrentModeInfo().duration, 0.0f, 100.0f, 1.0f, 50.0f, L"秒", L"%", g_progress * CurrentModeInfo().duration });

        return { L"1. ビルボードの基本",
            isBillboard
                ? L"板の向きを毎フレーム更新するので、カメラがどこへ動いても、木とHPバーが正面から見えます。"
                : L"板の向きが変わらないので、カメラが横へ回ると薄くなり、裏側では文字が左右反対になります。",
            isBillboard ? L"ビルボードあり" : L"ビルボードなし", isBillboard ? kUpColor : kRightColor };
    }

    // ------------------------------------------------------------
    // 2: 球面ビルボードと円筒ビルボード
    // ------------------------------------------------------------
    float TypesElevation(float progress)
    {
        return 5.0f + 50.0f * RoundTrip(progress);
    }

    Camera TypesCamera(float progress)
    {
        const Vector3 target = { 0.0f, 0.9f, 0.0f };
        return MakeStageCamera(OrbitPosition(target, 0.0f, TypesElevation(progress), 4.0f), target, 400.0f);
    }

    float TiltDegrees(const BoardAxes& axes)
    {
        return std::acos(std::clamp(axes.up.y, -1.0f, 1.0f)) / kToRadians;
    }

    SceneInfo DrawTypes(Graphics& g)
    {
        const bool isTree = CurrentOption();
        const Picture& picture = isTree ? kTreePicture : kSmokePicture;
        const Vector3 left = { -0.8f, 0.9f, 0.0f };
        const Vector3 right = { 0.8f, 0.9f, 0.0f };

        Stage stage = { TypesCamera(g_progress), { 0.0f, 1.9f, -0.8f }, 15.0f, -30.0f };
        const Camera& camera = stage.camera;
        const BoardAxes spherical = SphericalAxes(left, camera);
        const BoardAxes cylindrical = CylindricalAxes(right, camera);

        const auto drawLabeled = [&](const Camera& view, const Vector3& position, const BoardAxes& axes, const Color& color, const wchar_t* name)
        {
            DrawBoard(g, view, position, axes, picture, color);
            const PointF top = view.Project(Math3D::BoardVertex(position, axes, 0.0f, picture.halfHeight));
            DrawTextAt(g, name, top.X, top.Y - 22.0f, 15.0f, color, StringAlignmentCenter, FontStyleBold);
        };
        stage.items.push_back({ left, [&](const Camera& view) { drawLabeled(view, left, spherical, kTargetColor, L"球面"); } });
        stage.items.push_back({ right, [&](const Camera& view) { drawLabeled(view, right, cylindrical, kForwardColor, L"円筒"); } });
        stage.annotation = [&](const Camera& view)
        {
            DrawArrow3D(g, view, left, Math3D::BoardFront(spherical) * 1.1f, kTargetColor, L"");
            DrawArrow3D(g, view, right, Math3D::BoardFront(cylindrical) * 1.1f, kForwardColor, L"");
        };
        DrawStage(g, stage);

        DrawRows(g, {
            { L"カメラの高さ", std::format(L"{:.2f}", camera.position.y), kPurpleColor },
            { L"カメラが見下ろす角度", ToDegreesText(TypesElevation(g_progress)), kPurpleColor },
            { L"球面: 板の傾き", ToDegreesText(TiltDegrees(spherical)), kTargetColor },
            { L"球面: 見かけの高さ", ToPercentText(FacingRatio(spherical, left, camera.position)), kTargetColor },
            { L"円筒: 板の傾き", ToDegreesText(TiltDegrees(cylindrical)), kForwardColor },
            { L"円筒: 見かけの高さ", ToPercentText(FacingRatio(cylindrical, right, camera.position)), kForwardColor },
            });

        DrawGraph(g, { L"板の傾き（垂直からの角度）",
            { MakeGraphLine(kTargetColor, L"球面: カメラに合わせて傾く", [&](float p) { return TiltDegrees(SphericalAxes(left, TypesCamera(p))); }),
              MakeGraphLine(kForwardColor, L"円筒: 垂直のまま", [&](float p) { return TiltDegrees(CylindricalAxes(right, TypesCamera(p))); }) },
            CurrentModeInfo().duration, 0.0f, 90.0f, 1.0f, 30.0f, L"秒", L"°", g_progress * CurrentModeInfo().duration });

        return { L"2. 球面ビルボードと円筒ビルボード",
            isTree
                ? L"木は垂直に立っていてほしいので、円筒が向いています。球面では見下ろしたときに木が倒れます。"
                : L"煙には決まった上下がないので、球面が向いています。円筒では見下ろしたときに煙がつぶれます。",
            isTree ? L"木: 円筒が向く" : L"煙: 球面が向く", isTree ? kForwardColor : kTargetColor };
    }

    // ------------------------------------------------------------
    // 3: 外積で姿勢を作る
    // ------------------------------------------------------------
    constexpr Vector3 kAxesBoard = { 0.0f, 0.9f, 0.0f };

    // 周りを動いてから、真上に上がって止まり、元の位置に戻る
    Camera AxesCamera(float progress)
    {
        const float yaw = progress < 0.4f ? 35.0f * std::sin(progress / 0.4f * 360.0f * kToRadians) : 0.0f;
        const float pitch = 20.0f + 70.0f * (SmoothStep(0.25f, 0.55f, progress) - SmoothStep(0.75f, 1.0f, progress));
        return MakeStageCamera(OrbitPosition(kAxesBoard, yaw, pitch, 3.0f), kAxesBoard, 330.0f);
    }

    float AxesCrossLength(const Camera& camera)
    {
        return Math3D::Length(Math3D::Cross(Math3D::kWorldUp, Math3D::Normalize(camera.position - kAxesBoard)));
    }

    SceneInfo DrawAxes(Graphics& g)
    {
        const bool useHelper = CurrentOption();
        Stage stage = { AxesCamera(g_progress), { 0.0f, 1.8f, -0.5f }, 15.0f, -30.0f };
        const Camera& camera = stage.camera;

        const float crossLength = AxesCrossLength(camera);
        const bool isParallel = crossLength < Math3D::kMinCross;
        const std::optional<Basis> basis = Math3D::SphericalBillboard(kAxesBoard, camera.position,
            useHelper ? std::optional(camera.basis.up) : std::nullopt);

        stage.items.push_back({ kAxesBoard, [&](const Camera& view)
            {
                if (basis)
                {
                    DrawBoard(g, view, kAxesBoard, Math3D::ToBoardAxes(*basis), kTreePicture, kTargetColor);
                }
                else
                {
                    const PointF p = view.Project(kAxesBoard);
                    DrawDot(g, p, 6.0f, kRightColor);
                    DrawTextAt(g, L"板の向きが決まらない", p.X, p.Y + 12.0f, 17.0f, kRightColor, StringAlignmentCenter, FontStyleBold);
                }
            } });
        stage.annotation = [&](const Camera& view)
        {
            DrawDashedLine3D(g, view, kAxesBoard, camera.position, kPurpleColor);
            if (basis)
            {
                DrawArrow3D(g, view, kAxesBoard, basis->right * 1.3f, kRightColor, L"Right");
                DrawArrow3D(g, view, kAxesBoard, basis->up * 1.3f, kUpColor, L"Up");
                DrawArrow3D(g, view, kAxesBoard, basis->forward * 1.3f, kForwardColor, L"Forward");
            }
        };
        DrawStage(g, stage);

        const std::wstring none = L"決まらない";
        DrawRows(g, {
            { L"Forward = Normalize(C － P)", ToText(Math3D::Normalize(camera.position - kAxesBoard)), kForwardColor },
            { L"Right = Normalize(Cross(基準軸, Forward))", basis ? ToText(basis->right) : none, kRightColor },
            { L"Up = Cross(Forward, Right)", basis ? ToText(basis->up) : none, basis ? kUpColor : kRightColor },
            { L"Cross(WorldUp, Forward) の長さ", std::format(L"{:.3f}", crossLength), isParallel ? kRightColor : kPurpleColor },
            { L"使っている基準軸", !isParallel ? L"WorldUp (0, 1, 0)" : useHelper ? L"カメラの上方向" : L"なし（平行）", kTextColor },
            { L"カメラの上方向", ToText(camera.basis.up), kSubTextColor },
            });

        DrawGraph(g, { L"Cross(WorldUp, Forward) の長さ",
            { MakeGraphLine(kPurpleColor, L"0になると、Rightが決まらない", [](float p) { return AxesCrossLength(AxesCamera(p)); }) },
            CurrentModeInfo().duration, 0.0f, 1.0f, 1.0f, 0.5f, L"秒", L"", g_progress * CurrentModeInfo().duration });

        return { L"3. 外積で姿勢を作る",
            L"カメラが真上に来るとWorldUpとForwardが平行になり、外積が0になるので、別の基準軸を使います。",
            useHelper ? L"別の基準軸あり" : L"別の基準軸なし", useHelper ? kUpColor : kRightColor };
    }

    // ------------------------------------------------------------
    // 4: 頂点を直接計算する (たき火のパーティクル)
    // ------------------------------------------------------------
    constexpr int kParticleCount = 40;

    struct Particle
    {
        Vector3 position;
        float size;
        Color color;
    };

    // 0～1の、番号ごとに決まったばらつき
    float Scatter(int index, float factor)
    {
        const float value = index * factor;
        return value - std::floor(value);
    }

    // 火の粉から煙へ変わりながら上る。0番だけは、動きを追いやすいようにゆっくり上る。
    Particle MakeParticle(int index, float progress)
    {
        const float cycles = index == 0 ? 1.0f : 3.0f;
        const float start = index == 0 ? 0.0f : Scatter(index, 0.618034f);
        const float age = std::fmod(std::min(progress, 0.9999f) * cycles + start, 1.0f);
        const float angle = 360.0f * kToRadians * Scatter(index, 0.754878f);
        const float spread = index == 0 ? 0.9f : (0.12f + 0.55f * age) * Scatter(index, 0.569840f);

        const float fire = 1.0f - SmoothStep(0.15f, 0.5f, age);
        const auto mix = [&](float smokeValue, float fireValue) { return static_cast<BYTE>(smokeValue + (fireValue - smokeValue) * fire); };
        const float opacity = std::min(age / 0.08f, 1.0f) * (1.0f - SmoothStep(0.6f, 1.0f, age));
        return {
            { std::cos(angle) * spread, 0.3f + 2.0f * age, std::sin(angle) * spread },
            0.16f + 0.24f * age,
            Color(static_cast<BYTE>(75.0f * opacity), mix(176, 255), mix(184, 140), mix(200, 50)) };
    }

    Camera ParticleCamera(float progress)
    {
        const Vector3 target = { 0.0f, 1.25f, 0.0f };
        return MakeStageCamera(OrbitPosition(target, 60.0f * std::sin(progress * 360.0f * kToRadians), 20.0f, 3.2f), target, 250.0f);
    }

    BoardAxes ParticleAxes(const Vector3& position, const Camera& camera, bool isShared)
    {
        return isShared ? Math3D::CameraBoardAxes(camera.basis) : SphericalAxes(position, camera);
    }

    // 板の正面と、カメラの方向の間の角度
    float FacingErrorDegrees(const Vector3& position, const Camera& camera, bool isShared)
    {
        return std::acos(std::min(FacingRatio(ParticleAxes(position, camera, isShared), position, camera.position), 1.0f)) / kToRadians;
    }

    SceneInfo DrawParticles(Graphics& g)
    {
        const bool isShared = CurrentOption();
        Stage stage = { ParticleCamera(g_progress), { 0.0f, 1.2f, 0.0f } };
        const Camera& camera = stage.camera;

        Model logs;
        AddBox(logs, { 0.0f, 0.07f, 0.0f }, { 0.45f, 0.07f, 0.08f }, kTrunkColor);
        AddBox(logs, { 0.0f, 0.2f, 0.0f }, { 0.08f, 0.07f, 0.45f }, kTrunkColor);
        stage.items.push_back({ {}, [&](const Camera& view) { DrawFaces(g, view, logs); } });

        for (int i = 0; i < kParticleCount; ++i)
        {
            const Particle particle = MakeParticle(i, g_progress);
            const BoardAxes axes = ParticleAxes(particle.position, camera, isShared);
            stage.items.push_back({ particle.position, [&g, i, particle, axes](const Camera& view)
                {
                    // 中心ほど濃く見えるように、円を重ねる
                    for (const float radius : { 1.0f, 0.75f, 0.45f })
                    {
                        FillShape(g, view, particle.position, axes, MakeCircle(0.0f, 0.0f, particle.size * radius, particle.color));
                    }
                    // 四角形の範囲と、0番の4つの頂点
                    std::vector<PointF> corners;
                    for (const Vector3& corner : Math3D::BoardCorners(particle.position, axes, particle.size, particle.size))
                    {
                        corners.push_back(view.Project(corner));
                    }
                    const Pen frame(i == 0 ? kUpColor : WithAlpha(kTextColor, 45), i == 0 ? 2.0f : 1.0f);
                    g.DrawPolygon(&frame, corners.data(), static_cast<INT>(corners.size()));
                    if (i == 0)
                    {
                        for (const PointF& corner : corners)
                        {
                            DrawDot(g, corner, 4.0f, kUpColor);
                        }
                    }
                } });
        }
        DrawStage(g, stage);

        const Particle first = MakeParticle(0, g_progress);
        const BoardAxes axes = ParticleAxes(first.position, camera, isShared);
        DrawRows(g, {
            { L"緑の枠の中心 P", ToText(first.position), kUpColor },
            { isShared ? L"カメラのRight（全部で共有）" : L"緑の枠のRight", ToText(axes.right), kRightColor },
            { isShared ? L"カメラのUp（全部で共有）" : L"緑の枠のUp", ToText(axes.up), kUpColor },
            { L"右上の頂点の (x, y)", std::format(L"({:.2f}, {:.2f})", first.size, first.size), kTextColor },
            { L"P + Right × x + Up × y", ToText(Math3D::BoardVertex(first.position, axes, first.size, first.size)), kTargetColor },
            { L"板の軸を求める外積の回数", std::format(L"{}枚で{}回", kParticleCount, isShared ? 0 : kParticleCount * 2), isShared ? kUpColor : kRightColor },
            });

        const auto errorAt = [](float progress, bool shared)
        {
            return FacingErrorDegrees(MakeParticle(0, progress).position, ParticleCamera(progress), shared);
        };
        DrawGraph(g, { L"緑の枠の正面と、カメラの方向とのずれ",
            { MakeGraphLine(isShared ? kUpColor : kSubTextColor, L"共有: 画面と平行になる", [&](float p) { return errorAt(p, true); }),
              MakeGraphLine(isShared ? kSubTextColor : kRightColor, L"1枚ずつ: ずれない", [&](float p) { return errorAt(p, false); }) },
            CurrentModeInfo().duration, 0.0f, 40.0f, 1.0f, 20.0f, L"秒", L"°", g_progress * CurrentModeInfo().duration });

        return { L"4. 頂点を直接計算する",
            isShared
                ? L"カメラの右方向と上方向をどの板にも使い、4つの頂点を求めます。板ごとの外積はいりません。"
                : L"板ごとに外積で軸を求めます。画面の端の板も、正確にカメラの位置を向きます。",
            isShared ? L"カメラの軸を共有" : L"1枚ずつ計算", isShared ? kUpColor : kRightColor };
    }

    // ------------------------------------------------------------
    // 5: LODとの組み合わせ
    // ------------------------------------------------------------
    constexpr float kSimpleDistance = 4.0f;    // これより遠い木は、低ポリゴンのモデルにする
    constexpr float kBillboardDistance = 7.0f; // これより遠い木は、ビルボードにする

    enum class TreeLevel { Detailed, Simple, Billboard };

    const std::vector<Vector3> kForest = []
    {
        std::vector<Vector3> trees;
        for (int row = 0; row < 7; ++row)
        {
            for (const float x : { -2.7f, -1.2f, 1.2f, 2.7f })
            {
                const int index = static_cast<int>(trees.size());
                trees.push_back({ x + 0.5f * Scatter(index, 0.618034f) - 0.25f, 0.0f, 1.75f * row + 0.6f * Scatter(index, 0.754878f) });
            }
        }
        return trees;
    }();

    TreeLevel SelectTreeLevel(const Vector3& tree, const Vector3& cameraPosition, bool useLod)
    {
        const float distance = Math3D::Length(tree - cameraPosition);
        if (!useLod || distance < kSimpleDistance)
        {
            return TreeLevel::Detailed;
        }
        return distance < kBillboardDistance ? TreeLevel::Simple : TreeLevel::Billboard;
    }

    // 三角形の数
    int CountTriangles(const Model& model)
    {
        int count = 0;
        for (const Face& face : model)
        {
            count += static_cast<int>(face.corners.size()) - 2;
        }
        return count;
    }

    int CountTriangles(TreeLevel level)
    {
        switch (level)
        {
        case TreeLevel::Detailed: return CountTriangles(kDetailedTree);
        case TreeLevel::Simple:   return CountTriangles(kSimpleTree);
        default:                  return 2; // 四角形1枚
        }
    }

    int CountForestTriangles(const Vector3& cameraPosition, bool useLod)
    {
        int count = 0;
        for (const Vector3& tree : kForest)
        {
            count += CountTriangles(SelectTreeLevel(tree, cameraPosition, useLod));
        }
        return count;
    }

    Camera LodCamera(float progress)
    {
        const float z = -4.5f + 9.0f * RoundTrip(progress);
        return MakeStageCamera({ 0.0f, 1.3f, z }, { 0.0f, 1.0f, z + 5.0f }, 330.0f);
    }

    SceneInfo DrawLod(Graphics& g)
    {
        const bool useLod = CurrentOption();
        const Color levelColors[] = { kRightColor, kTargetColor, kForwardColor };

        Stage stage = { LodCamera(g_progress), { 0.0f, 0.5f, 3.2f }, 23.0f, -40.0f, 1.8f, { 0.0f, 0.0f, 3.5f }, 3.5f, 8.5f };
        const Camera& camera = stage.camera;

        int counts[3] = {};
        for (const Vector3& tree : kForest)
        {
            const TreeLevel level = SelectTreeLevel(tree, camera.position, useLod);
            const Color color = levelColors[static_cast<int>(level)];
            ++counts[static_cast<int>(level)];

            stage.items.push_back({ tree + Vector3{ 0.0f, kTreeHalfHeight, 0.0f }, [&, tree, level, color](const Camera& view)
                {
                    if (!view.IsInFront(tree))
                    {
                        return;
                    }
                    // 根元の印の色で、使っている形を示す
                    FillShape(g, view, tree, { { 1.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 1.0f } }, MakeCircle(0.0f, 0.0f, 0.4f, WithAlpha(color, 150)));
                    if (level == TreeLevel::Billboard)
                    {
                        const Vector3 center = tree + Vector3{ 0.0f, kTreeHalfHeight, 0.0f };
                        DrawBoard(g, view, center, CylindricalAxes(center, camera), kTreePicture, color);
                    }
                    else
                    {
                        DrawFaces(g, view, PlaceModel(level == TreeLevel::Detailed ? kDetailedTree : kSimpleTree, Basis{}, tree));
                    }
                } });
        }
        DrawStage(g, stage);

        const auto levelText = [&](TreeLevel level)
        {
            return std::format(L"{}本 × {}枚", counts[static_cast<int>(level)], CountTriangles(level));
        };
        const int total = CountForestTriangles(camera.position, useLod);
        const int fullTotal = CountForestTriangles(camera.position, false);
        DrawRows(g, {
            { std::format(L"詳細なモデル（{:g}未満）", kSimpleDistance), levelText(TreeLevel::Detailed), kRightColor },
            { std::format(L"低ポリゴンモデル（{:g}未満）", kBillboardDistance), levelText(TreeLevel::Simple), kTargetColor },
            { std::format(L"ビルボード（{:g}以上）", kBillboardDistance), levelText(TreeLevel::Billboard), kForwardColor },
            { L"三角形の合計", std::format(L"{}", total), kTextColor },
            { L"LODなしの合計", std::format(L"{}", fullTotal), kSubTextColor },
            { L"LODなしとの比", ToPercentText(static_cast<float>(total) / fullTotal), useLod ? kUpColor : kRightColor },
            });

        DrawGraph(g, { L"三角形の合計（木だけ）",
            { MakeGraphLine(useLod ? kUpColor : kSubTextColor, L"LODあり", [](float p) { return static_cast<float>(CountForestTriangles(LodCamera(p).position, true)); }),
              MakeGraphLine(useLod ? kSubTextColor : kRightColor, L"LODなし", [](float p) { return static_cast<float>(CountForestTriangles(LodCamera(p).position, false)); }) },
            CurrentModeInfo().duration, 0.0f, 1500.0f, 1.0f, 500.0f, L"秒", L"", g_progress * CurrentModeInfo().duration });

        return { L"5. LODとの組み合わせ",
            useLod
                ? L"カメラからの距離に応じて、詳細なモデル、低ポリゴンモデル、ビルボードを切り替えます。"
                : L"遠くの小さな木も詳細なモデルで描くので、三角形の数が多いままです。",
            useLod ? L"LODあり" : L"LODなし", useLod ? kUpColor : kRightColor };
    }

    // ------------------------------------------------------------
    // 画面全体
    // ------------------------------------------------------------
    void DrawScene(Graphics& g)
    {
        const SolidBrush panel(kPanelColor);
        g.FillRectangle(&panel, kPanelLeft, kFieldTop, kPanelWidth, kValuePanelHeight);
        g.FillRectangle(&panel, kPanelLeft, kGraphPanelTop, kPanelWidth, kGraphPanelHeight);

        SceneInfo scene;
        switch (g_mode)
        {
        case Mode::Basic:     scene = DrawBasic(g); break;
        case Mode::Types:     scene = DrawTypes(g); break;
        case Mode::Axes:      scene = DrawAxes(g); break;
        case Mode::Particles: scene = DrawParticles(g); break;
        case Mode::Lod:       scene = DrawLod(g); break;
        }

        DrawTextAt(g, scene.title, 40.0f, 18.0f, 30.0f, kTextColor, StringAlignmentNear, FontStyleBold);
        DrawTextAt(g, scene.description, 40.0f, 62.0f, 17.0f, kSubTextColor);
        DrawTextAt(g, scene.status, 1240.0f, 14.0f, 36.0f, scene.statusColor, StringAlignmentFar, FontStyleBold);
        if (g_paused)
        {
            DrawTextAt(g, L"[一時停止中]", 1240.0f, 62.0f, 17.0f, kSubTextColor, StringAlignmentFar);
        }

        DrawTextAt(g, std::format(L"1: 基本　　2: 球面と円筒　　3: 外積　　4: 頂点の計算　　5: LOD　　C: {}", CurrentModeInfo().optionText),
            40.0f, 662.0f, 16.0f, kSubTextColor);
        DrawTextAt(g, L"ドラッグ: 外から見る視点　　←→: 少しずつ動かす　　Space: 一時停止 / 再開　　R: 最初から　　Esc: 終了",
            40.0f, 686.0f, 16.0f, kSubTextColor);
    }

    void OnPaint(HWND hwnd)
    {
        PAINTSTRUCT ps;
        const HDC hdc = BeginPaint(hwnd, &ps);

        RECT rect;
        GetClientRect(hwnd, &rect);
        const int width = rect.right;
        const int height = rect.bottom;

        if (width > 0 && height > 0)
        {
            // ちらつき防止のため、裏画面に描いてからまとめて転送する
            const HDC backDc = CreateCompatibleDC(hdc);
            const HBITMAP backBitmap = CreateCompatibleBitmap(hdc, width, height);
            const HGDIOBJ oldBitmap = SelectObject(backDc, backBitmap);
            {
                Graphics g(backDc);
                g.SetSmoothingMode(SmoothingModeAntiAlias);
                g.SetTextRenderingHint(TextRenderingHintAntiAlias);
                g.Clear(kBackgroundColor);

                const ViewTransform view = GetViewTransform(hwnd);
                g.TranslateTransform(view.offsetX, view.offsetY);
                g.ScaleTransform(view.scale, view.scale);
                DrawScene(g);
            }
            BitBlt(hdc, 0, 0, width, height, backDc, 0, 0, SRCCOPY);

            SelectObject(backDc, oldBitmap);
            DeleteObject(backBitmap);
            DeleteDC(backDc);
        }

        EndPaint(hwnd, &ps);
    }

    // ------------------------------------------------------------
    // ウィンドウ
    // ------------------------------------------------------------
    LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam)
    {
        switch (message)
        {
        case WM_KEYDOWN:
            OnKeyDown(hwnd, wParam);
            return 0;
        case WM_LBUTTONDOWN:
        {
            const POINT position = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
            if (kObserverField.Contains(GetViewTransform(hwnd).ToCanvas(position)))
            {
                g_dragging = true;
                g_dragPosition = position;
                SetCapture(hwnd);
            }
            return 0;
        }
        case WM_MOUSEMOVE:
            if (g_dragging)
            {
                const POINT position = { GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam) };
                const float degreesPerPixel = 0.4f / GetViewTransform(hwnd).scale;
                RotateView((g_dragPosition.x - position.x) * degreesPerPixel, (position.y - g_dragPosition.y) * degreesPerPixel);
                g_dragPosition = position;
            }
            return 0;
        case WM_LBUTTONUP:
            if (g_dragging)
            {
                ReleaseCapture();
            }
            return 0;
        case WM_CAPTURECHANGED:
            g_dragging = false;
            return 0;
        case WM_PAINT:
            OnPaint(hwnd);
            return 0;
        case WM_ERASEBKGND:
            return 1; // 背景も裏画面で描くので消去しない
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
        wc.lpszClassName = L"BillboardSampleWindow";
        if (!RegisterClassExW(&wc))
        {
            return nullptr;
        }

        // 描画領域が1280x720 (画面の拡大率を考慮) になるウィンドウサイズを求める
        const UINT dpi = GetDpiForSystem();
        RECT rect = { 0, 0,
            MulDiv(static_cast<int>(kCanvasWidth), dpi, 96),
            MulDiv(static_cast<int>(kCanvasHeight), dpi, 96) };
        AdjustWindowRectExForDpi(&rect, WS_OVERLAPPEDWINDOW, FALSE, 0, dpi);

        return CreateWindowExW(0, wc.lpszClassName, L"ビルボードのサンプル", WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT, rect.right - rect.left, rect.bottom - rect.top,
            nullptr, nullptr, instance, nullptr);
    }

    int RunMainLoop(HWND hwnd)
    {
        using Clock = std::chrono::steady_clock;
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

            // 前のフレームからの経過秒数。ウィンドウ移動中などで
            // 長く止まったときに値が飛ばないよう、上限を設ける。
            const auto currentTime = Clock::now();
            const float deltaTime = std::chrono::duration<float>(currentTime - previousTime).count();
            previousTime = currentTime;
            Update(std::min(deltaTime, 0.1f));

            InvalidateRect(hwnd, nullptr, FALSE);
            UpdateWindow(hwnd);

            // 画面の更新タイミングまで待つ
            if (FAILED(DwmFlush()))
            {
                Sleep(16);
            }
        }
    }
}

int WINAPI wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ PWSTR, _In_ int showCommand)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    ULONG_PTR gdiplusToken = 0;
    const GdiplusStartupInput startupInput;
    if (GdiplusStartup(&gdiplusToken, &startupInput, nullptr) != Ok)
    {
        return 1;
    }

    int result = 1;
    if (const HWND hwnd = CreateMainWindow(instance))
    {
        ShowWindow(hwnd, showCommand);
        result = RunMainLoop(hwnd);
    }

    GdiplusShutdown(gdiplusToken);
    return result;
}

