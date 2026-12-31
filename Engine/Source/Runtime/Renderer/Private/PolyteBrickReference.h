#pragma once

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <PolyteData/PolytePageView.h>
#include <Renderer/PolyteCullView.h>
#include <Renderer/SplineMeshReference.h>

#include "PolyteReferenceTransform.h"
#include "PolyteSkinReference.h"

// Polyte voxel의 brick 하나를 픽셀 광선으로 보는 배정밀도 기준이다(Docs/Design/Polyte 10.6.3절 —
// 셰이더는 Polyte/PolyteVoxel.rsh). 셰이더는 칸을 차례로 걷지만 여기서는 채운 칸을 모두 본다.
namespace rocks::render::polyte_reference {

// 가림이 coverage(255가 전부)인 칸을 광선이 맞는가다. cell은 brick 번호 × 64 + 칸 번호, frame은
// PolyteCullView::noiseFrame이다. 셰이더의 IsPolyteVoxelHit와 같은 정수 식이다.
bool IsVoxelHit(IntVec2 pixel, uint32 frame, uint32 place, uint32 cell, uint32 coverage) noexcept;

// 픽셀 광선이 지나는 칸 하나다.
struct BrickCell {
    // 지나는 구간의 가운데의 device Z와, float 계산이 달라질 수 있는 폭이다.
    double depth = 0.0;
    double tolerance = 0.0;
    // 지나는 길이(voxel)다. 0이면 겉면을 스치므로 맞아도 되고 아니어도 된다.
    double chord = 0.0;
};

// 화면에 놓은 brick이다. 광선의 좌표는 brick 가운데가 원점이고 voxel 한 변이 1이다.
class BrickReference {
public:
    // brick을 놓는 데 쓰는 인스턴스의 값이다.
    struct Placement {
        const PolyteCullView& view;
        const Transform& transform;
        const SkinPose& pose;
        const SplineMeshReference& bend;
        // 조립 메시의 부품이면 붙임의 변환(AttachmentReference::Posed)이고, 아니면 null이다. 있으면
        // pose를 쓰지 않는다.
        const SkinMatrix* attachment = nullptr;
    };

    // index는 cluster.brickCount보다 작아야 한다. place는 목록 항목의 cluster 자리다. 오류: 본
    // 번호가 pose의 본 수 이상이면 CorruptData.
    static Result<BrickReference> Open(const Placement& placement, const PolytePageView& page,
                                       const PolytePageCluster& cluster, uint32 index,
                                       uint32 place) noexcept;

    // brick이 덮을 수 있는 픽셀 범위다(끝은 포함하지 않는다). 그리지 않는 brick이면 비었다.
    IntVec2 First() const noexcept {
        return first_;
    }

    IntVec2 End() const noexcept {
        return end_;
    }

    // 픽셀 중심의 광선이 지나는 칸마다 visit(const BrickCell&)를 부른다.
    template <typename Visit>
    void VisitCells(IntVec2 pixel, const Visit& visit) const noexcept {
        const Ray ray = MakeRay(pixel);
        for (uint32 cell = 0; cell < CellCount; ++cell) {
            BrickCell result;
            if (IsFilled(pixel, cell)) {
                if (CrossCell(ray, cell, 0.0, result)) {
                    visit(result);
                }

                // 반올림이 옆 칸의 면을 넘게 할 수 있다.
                if (CrossCell(ray, cell, FaceSlack, result)) {
                    result.chord = 0.0;
                    visit(result);
                }
            }
        }
    }

private:
    static constexpr uint32 CellCount = 64;
    static constexpr double FaceSlack = 0.01;

    // 점 = origin + direction × (view 깊이 − 가운데의 view 깊이)다.
    struct Ray {
        Vec3d origin;
        Vec3d direction;
    };

    void Project(const PolyteCullView& view, const Vec3d& center, const Vec3d (&axes)[3]) noexcept;
    void MeasureRect(IntVec2 size) noexcept;
    Vec3d ToVoxels(const Vec3d& projected) const noexcept;
    Ray MakeRay(IntVec2 pixel) const noexcept;
    bool IsFilled(IntVec2 pixel, uint32 cell) const noexcept;
    bool CrossCell(const Ray& ray, uint32 cell, double slack, BrickCell& out) const noexcept;

    PolytePageBrick brick_;
    uint8 coverage_[CellCount] = {};
    uint32 place_ = 0;
    uint32 firstCell_ = 0;
    uint32 frame_ = 0;
    IntVec2 viewSize_;
    IntVec2 first_;
    IntVec2 end_;
    bool orthographic_ = false;
    // device Z = scale + offset ÷ 깊이(원근) 또는 scale × 깊이 + offset(직교)이다.
    double depthScale_ = 0.0;
    double depthOffset_ = 0.0;
    // 가운데에서 센 가까운 평면이다. 자르지 않으면 음의 큰 값이다.
    double nearest_ = 0.0;
    // 가운데의 (clip x, clip y, view 깊이)와, voxel 축마다의 변화다.
    Vec3d center_;
    Vec3d axes_[3];
    // (clip x, clip y, view 깊이)를 voxel로 되돌리는 행렬의 열이다.
    Vec3d inverse_[3];
};

} // namespace rocks::render::polyte_reference
