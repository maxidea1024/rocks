#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderInstanceLods.h>
#include <Renderer/SceneInstanceLods.h>

namespace rocks::render {

// LOD를 고르는 카메라 하나다.
struct InstanceLodCamera {
    Vec3d location{};
    // 투영의 배수다: max(M00, M11) ÷ 2.
    double screenScale = 0.0;
    // 원근 투영이면 1, 직교 투영이면 0이다(거리를 보지 않는다).
    double perspective = 1.0;
    // RenderView::lodDistanceFactor다.
    double lodDistanceFactor = 1.0;

    static InstanceLodCamera Of(const Vec3d& location, const Mat4d& viewToClip,
                                double lodDistanceFactor) noexcept {
        return InstanceLodCamera{location,
                                 0.5 * math::Max(viewToClip.At(0, 0), viewToClip.At(1, 1)),
                                 viewToClip.At(2, 3), lodDistanceFactor};
    }
};

// 카메라 하나가 묶음 하나의 LOD를 고르는 식이다(Docs/Design/Renderer 55.6절). 정적 메시의 식
// (SelectStaticMeshLod)과 같다: 문턱이 구의 화면 크기보다 큰 LOD 가운데 가장 거친 것이고, 없으면 첫
// LOD다. 답은 반지름이 크거나 거리가 가까울수록 같거나 자세하다. chunk를 먼저 보는 판정이 이 성질을
// 쓴다.
//
// 사용 예:
//   const render::InstanceLodRule rule(camera, scene.InstanceLods().Lods(row),
//   values.lodScreenScale); const uint32 order = rule.Choose(radius, (center -
//   camera.location).LengthSquared());
class InstanceLodRule {
public:
    InstanceLodRule() noexcept = default;

    // lods는 RenderMaxInstanceLods개 이하다. screenScale은 RenderInstanceGroupValues의 것이다.
    InstanceLodRule(const InstanceLodCamera& camera, Span<const SceneInstanceLod> lods,
                    float lodScreenScale) noexcept
        : screenScale_(camera.screenScale), perspective_(camera.perspective),
          count_(static_cast<uint32>(lods.Size())) {
        const double scale = static_cast<double>(lodScreenScale) * camera.lodDistanceFactor;
        for (uint32 order = 0; order < count_; ++order) {
            const double radius = static_cast<double>(lods[order].screenSize) * scale * 0.5;
            thresholds_[order] = radius * radius;
        }
    }

    // 목록의 순번이다. radius는 world 경계 구의 반지름(cm), distanceSquared는 카메라에서 구
    // 중심까지 거리의 제곱(cm²)이다.
    uint32 Choose(double radius, double distanceSquared) const noexcept {
        const double projected = screenScale_ * radius;
        const double size =
            projected * projected / math::Max(MinDistanceSquared, distanceSquared * perspective_);
        for (uint32 order = count_; order > 1; --order) {
            if (thresholds_[order - 1] > size) {
                return order - 1;
            }
        }

        return 0;
    }

private:
    // 이보다 가까운 거리는 이 거리로 본다(cm² — UE ComputeBoundsScreenRadiusSquared).
    static constexpr double MinDistanceSquared = 1.0;

    // LOD마다 화면 반지름의 제곱이다.
    double thresholds_[RenderMaxInstanceLods] = {};
    double screenScale_ = 0.0;
    double perspective_ = 1.0;
    uint32 count_ = 0;
};

} // namespace rocks::render
