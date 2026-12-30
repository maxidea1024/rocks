#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <ShaderCore/ShaderParameterTypes.h>

namespace rocks::render {

// 휜 메시의 한 자리 둘레를 옮기는 affine 변환이다. 휘지 않으면 옮기지 않는다.
struct SplineMeshPlacement {
    // 메시 local의 가운데와, 그 점이 놓이는 인스턴스 local 자리다.
    Vec3d center;
    Vec3d origin;
    // 메시 x, y, z축으로 1 cm 갈 때의 변화다.
    Vec3d axes[3] = {Vec3d(1.0, 0.0, 0.0), Vec3d(0.0, 1.0, 0.0), Vec3d(0.0, 0.0, 1.0)};

    Vec3d Point(const Vec3d& at) const noexcept {
        const Vec3d offset = at - center;
        return origin + axes[0] * offset.x + axes[1] * offset.y + axes[2] * offset.z;
    }
};

// 스플라인 메시를 휘는 셰이더의 CPU 기준이다(Docs/Design/Renderer 56.10.5절 — 셰이더는
// VertexInput/SplineMeshFormula.rsh와 Polyte/PolyteCullBend.rsh). InstanceCustomData에 올린 행을
// 읽어 배정밀도로 계산한다. 시험과 진단에만 쓴다.
//
// 사용 예:
//   shader::ShaderFloat4 rows[SplineMeshFloat4Count];
//   PackSplineMesh(desc, rows);
//   const Vec3d bent = SplineMeshReference(rows).DeformPoint(Vec3d(50.0, 0.0, 10.0));
class ROCKS_RENDERER_API SplineMeshReference {
public:
    // 휘지 않는 메시다. 점과 상자를 그대로 돌려준다.
    SplineMeshReference() noexcept = default;

    // rows는 PackSplineMesh가 채운 SplineMeshFloat4Count개다.
    explicit SplineMeshReference(const shader::ShaderFloat4* rows) noexcept;

    // 메시 local 점이 놓이는 인스턴스 local 자리(cm)다.
    Vec3d DeformPoint(const Vec3d& point) const noexcept;

    // 작은 상자(가운데와 반 크기, 메시 local cm)를 옮기는 변환이다. 단면은 가운데의 것이고, 진행
    // 축은 상자의 양 끝이 놓이는 두 자리를 잇는다. 그래서 이어진 상자는 휘어도 끝이 맞닿는다.
    // Polyte의 voxel brick이 쓴다(Docs/Design/Polyte 10.6.1절, 셰이더는 PolyteVoxel.rsh).
    SplineMeshPlacement PlaceAround(const Vec3d& center, const Vec3d& extent) const noexcept;

    // 메시 local 상자를 휜 상자로 바꾼다. 단면 여덟 개를 감싸고 사이로 부푸는 만큼 넓힌다.
    void BendBox(Vec3d& center, Vec3d& extent) const noexcept;

    // 앞뒤를 뒤집어 그리는가다(IsSplineMeshStartMirrored와 같다).
    bool IsMirrored() const noexcept;

    // Polyte LOD 구의 반지름과 메시 오차에 곱하는 값이다. 휘지 않으면 1이다.
    double MaxStretch() const noexcept {
        return maxStretch_;
    }

    double ErrorScale() const noexcept {
        return errorScale_;
    }

private:
    struct Slice {
        Vec3d origin;
        // 메시 x, y, z축이 향하는 방향과 그 배율이다.
        Vec3d axes[3];
        Vec3d scale;
    };

    double RatioAt(double distance) const noexcept;
    Slice SliceAt(double ratio) const noexcept;

    bool bends_ = false;
    bool isSmooth_ = false;
    uint32 axis_ = 0;
    Vec3d positions_[2];
    Vec3d tangents_[2];
    Vec3d up_;
    Vec2d scales_[2];
    Vec2d offsets_[2];
    double rolls_[2] = {};
    double meshLow_ = 0.0;
    double meshRange_ = 0.0;
    double minRatio_ = 0.0;
    double maxRatio_ = 1.0;
    double maxStretch_ = 1.0;
    double errorScale_ = 1.0;
    double bulge_ = 0.0;
    double boundsScale_ = 1.0;
};

} // namespace rocks::render
