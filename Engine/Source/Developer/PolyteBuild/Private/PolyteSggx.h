#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

// 법선이 흩어진 모양(SGGX)이다(Docs/Design/Polyte 10.3.3–10.3.5절, UE NaniteUtilities SGGX.h).
namespace rocks::polyte_build {

// 법선 n마다 n·nᵀ를 더한 대칭 행렬이다. 부호가 없으므로 서로 반대인 법선이 지워지지 않는다.
struct SggxMatrix {
    double xx = 0.0;
    double yy = 0.0;
    double zz = 0.0;
    double xy = 0.0;
    double xz = 0.0;
    double yz = 0.0;

    void AddNormal(const Vec3d& normal) noexcept {
        xx += normal.x * normal.x;
        yy += normal.y * normal.y;
        zz += normal.z * normal.z;
        xy += normal.x * normal.y;
        xz += normal.x * normal.z;
        yz += normal.y * normal.z;
    }

    void AddScaled(const SggxMatrix& other, double scale) noexcept {
        xx += other.xx * scale;
        yy += other.yy * scale;
        zz += other.zz * scale;
        xy += other.xy * scale;
        xz += other.xz * scale;
        yz += other.yz * scale;
    }

    // direction(길이 1) 쪽에서 본 넓이다.
    ROCKS_POLYTEBUILD_API double ProjectedArea(const Vec3d& direction) const noexcept;
};

// 축 하나에 대칭인 모양으로 어림한 것이다.
struct SggxLobe {
    // 길이는 1이고 부호에는 뜻이 없다.
    Vec3d axis = Vec3d::UnitZ();
    // axis에 수직인 쪽과 axis 쪽의 투영 넓이의 비다. 0이면 평면(법선이 모두 axis), 1이면 고름,
    // 1보다 크면 줄기(법선이 axis에 수직)다. 유한하다.
    double roughness = 1.0;
};

// 행렬이 0이면 고른 모양이다. 고정한 부동소수점 상태에서 부르면 결과가 기계와 상관없이 같다.
ROCKS_POLYTEBUILD_API SggxLobe FitSggxLobe(const SggxMatrix& matrix) noexcept;

// roughness를 8 bit로 바꾸고 되돌린다. 0은 0, 1은 가운데(128), 무한대는 255다.
ROCKS_POLYTEBUILD_API uint8 EncodeSggxRoughness(double roughness) noexcept;
ROCKS_POLYTEBUILD_API double DecodeSggxRoughness(uint8 value) noexcept;

} // namespace rocks::polyte_build
