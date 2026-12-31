// ビルボード (3D空間の板をカメラへ向ける計算)
//
// 座標はXが右、Yが上、Zが奥に向かって増える左手系です。板の正面はForward (Zの正の向き) です。
#pragma once

#include <array>
#include <cmath>
#include <optional>

namespace Math3D
{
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

    inline float Length(const Vector3& v)
    {
        return std::sqrt(Dot(v, v));
    }

    // 長さが0のベクトルは渡さないこと
    inline Vector3 Normalize(const Vector3& v)
    {
        return v * (1.0f / Length(v));
    }

    constexpr Vector3 kWorldUp = { 0.0f, 1.0f, 0.0f };
    constexpr float kMinDistance = 0.001f; // これより近いカメラは、同じ位置にあるとみなす
    constexpr float kMinCross = 0.01f;     // 外積がこれより短いときは、平行とみなす (約0.6度)

    // 姿勢を表す、直交する3つの軸 (どれも長さは1)
    struct Basis
    {
        Vector3 right = { 1.0f, 0.0f, 0.0f };
        Vector3 up = { 0.0f, 1.0f, 0.0f };
        Vector3 forward = { 0.0f, 0.0f, 1.0f };
    };

    // オブジェクトから見た座標を、ワールドの向きに回転する
    inline Vector3 Rotate(const Basis& basis, const Vector3& v)
    {
        return basis.right * v.x + basis.up * v.y + basis.forward * v.z;
    }

    // ------------------------------------------------------------
    // ビルボードの姿勢
    // ------------------------------------------------------------
    // 球面ビルボード: 上下左右を含めて、positionからcameraPositionを向く。
    // カメラが真上や真下にあるとWorldUpとForwardが平行になるので、代わりにhelperUpを使う。
    // helperUpにはカメラの上方向を渡すとよい。姿勢が決まらないときは値を返さない。
    inline std::optional<Basis> SphericalBillboard(const Vector3& position, const Vector3& cameraPosition,
        const std::optional<Vector3>& helperUp)
    {
        const Vector3 direction = cameraPosition - position; // D = C - P
        if (Length(direction) < kMinDistance)
        {
            return std::nullopt;
        }

        Basis basis;
        basis.forward = Normalize(direction);

        Vector3 right = Cross(kWorldUp, basis.forward);
        if (Length(right) < kMinCross && helperUp)
        {
            right = Cross(*helperUp, basis.forward);
        }
        if (Length(right) < kMinCross)
        {
            return std::nullopt;
        }
        basis.right = Normalize(right);
        basis.up = Cross(basis.forward, basis.right);
        return basis;
    }

    // 円筒ビルボード: Y軸を固定して、水平方向だけカメラへ向ける。
    // カメラが真上や真下にあるときは向きが決まらないので、値を返さない。
    inline std::optional<Basis> CylindricalBillboard(const Vector3& position, const Vector3& cameraPosition)
    {
        Vector3 direction = cameraPosition - position;
        direction.y = 0.0f; // 高さの差を無視する
        if (Length(direction) < kMinDistance)
        {
            return std::nullopt;
        }
        const Vector3 forward = Normalize(direction);
        return Basis{ Cross(kWorldUp, forward), kWorldUp, forward };
    }

    // ------------------------------------------------------------
    // 板の頂点
    // ------------------------------------------------------------
    // 絵の右方向と上方向
    struct BoardAxes
    {
        Vector3 right = { 1.0f, 0.0f, 0.0f };
        Vector3 up = { 0.0f, 1.0f, 0.0f };
    };

    // 板の姿勢から求める。向かい合った人の右手が自分の左側に見えるように、
    // 板のRightはカメラから見て左を向く。絵が左右反対にならないように、符号を反対にする。
    inline BoardAxes ToBoardAxes(const Basis& billboard)
    {
        return { billboard.right * -1.0f, billboard.up };
    }

    // カメラの右方向と上方向をそのまま使う。どの板にも同じ軸を使える。
    inline BoardAxes CameraBoardAxes(const Basis& camera)
    {
        return { camera.right, camera.up };
    }

    // 板の正面の向き
    inline Vector3 BoardFront(const BoardAxes& axes)
    {
        return Cross(axes.up, axes.right);
    }

    // Vertex = P + Right * x + Up * y
    inline Vector3 BoardVertex(const Vector3& position, const BoardAxes& axes, float localX, float localY)
    {
        return position + axes.right * localX + axes.up * localY;
    }

    // 四角形の4頂点 (左下、右下、右上、左上)
    inline std::array<Vector3, 4> BoardCorners(const Vector3& position, const BoardAxes& axes, float halfWidth, float halfHeight)
    {
        return {
            BoardVertex(position, axes, -halfWidth, -halfHeight),
            BoardVertex(position, axes, halfWidth, -halfHeight),
            BoardVertex(position, axes, halfWidth, halfHeight),
            BoardVertex(position, axes, -halfWidth, halfHeight) };
    }

    // ------------------------------------------------------------
    // カメラ
    // ------------------------------------------------------------
    // カメラをtargetへ向ける。positionとtargetは離しておくこと。
    inline Basis LookAt(const Vector3& position, const Vector3& target)
    {
        Basis basis;
        basis.forward = Normalize(target - position);

        Vector3 right = Cross(kWorldUp, basis.forward);
        if (Length(right) < kMinCross)
        {
            // 真下や真上を見るときは、Zの正の向き (真上なら負の向き) を画面の上にする
            right = Cross(Vector3{ 0.0f, 0.0f, basis.forward.y > 0.0f ? -1.0f : 1.0f }, basis.forward);
        }
        basis.right = Normalize(right);
        basis.up = Cross(basis.forward, basis.right);
        return basis;
    }

    // ワールド座標をカメラ座標に変換する (Zがカメラからの奥行きになる)
    inline Vector3 ToViewSpace(const Vector3& p, const Vector3& cameraPosition, const Basis& camera)
    {
        const Vector3 offset = p - cameraPosition;
        return { Dot(offset, camera.right), Dot(offset, camera.up), Dot(offset, camera.forward) };
    }
}
