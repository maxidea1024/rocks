#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <IgnisCore/Estimate/BakeRay.h>
#include <IgnisCore/Estimate/BakeRayAction.h>
#include <IgnisCore/Estimate/BakeRayCandidate.h>
#include <IgnisCore/Estimate/BakeRayHit.h>
#include <IgnisCore/Estimate/BakeRayKind.h>
#include <IgnisCore/Estimate/BakeSurfacePoint.h>
#include <IgnisCore/Estimate/BakeSurfaceView.h>
#include <IgnisCore/Estimate/BakeVisibleLayer.h>
#include <IgnisCore/Scene/BakeScene.h>

namespace rocks::ignis {

// 광선 계산이 장면에서 읽는 것을 번호로 바로 찾게 준비한 값이다(Docs/Design/Ignis 14.10.8절):
// 컴포넌트 번호, (인스턴스, section)의 표면, 광선 길이 상한. 광선 규칙(8.1.1절)도 여기 하나에만
// 있다.
//
// 수명: 장면을 복사하지 않으므로 scene이 더 오래 살아야 한다.
// 스레드: 만든 뒤에는 바뀌지 않아 여러 스레드가 함께 읽는다.
//
// 예:
//   auto trace = BakeTraceScene::TryMake(scene, allocator);
//   ray.component = trace.Value().ComponentOf(allocation.instance);
//   ray.maxDistance = trace.Value().MaxDistance();
class BakeTraceScene {
public:
    // scene은 ValidateBakeScene을 통과한 장면이다. 실패: OutOfMemory.
    ROCKS_IGNISCORE_API static Result<BakeTraceScene> TryMake(const BakeScene& scene,
                                                              Allocator& allocator) noexcept;

    const BakeScene& Scene() const noexcept {
        return *scene_;
    }

    // (key, subIndex)가 같은 인스턴스는 번호가 같다.
    uint32 ComponentOf(uint32 instance) const noexcept {
        return components_[instance];
    }

    // 광선 길이 상한(cm)이다. 설정 maxRayDistance이고, 0이면 장면 경계 상자의 대각선이다.
    float MaxDistance() const noexcept {
        return maxDistance_;
    }

    // 후보 하나를 다루는 법이다(6.6·8.1.1절 테이블).
    ROCKS_IGNISCORE_API BakeRayAction Classify(const BakeRay& ray,
                                               const BakeRayCandidate& candidate,
                                               BakeRayKind kind) const noexcept;

    // Transmit 후보의 투과율과 발광이다. 발광은 useEmissiveForStaticLighting인 인스턴스만 있다.
    ROCKS_IGNISCORE_API Vec3 LayerTransmittance(const BakeRayCandidate& candidate) const noexcept;
    ROCKS_IGNISCORE_API Vec3 LayerEmission(const BakeRayCandidate& candidate) const noexcept;

    // 막는 표면에 닿은 자리의 위치·법선·반사율·발광이다. hit.IsHit()이어야 한다. direction은
    // 광선 방향이다.
    ROCKS_IGNISCORE_API BakeSurfacePoint
    EvaluateHit(const BakeRayHit& hit, const Vec3& direction,
                BakeSurfaceView view = BakeSurfaceView::Baked) const noexcept;

    // 화면에 보이는 반투명 층의 합성 값이다. 후보의 표면이 Translucent 계열이어야 한다.
    ROCKS_IGNISCORE_API BakeVisibleLayer
    VisibleLayer(const BakeRayCandidate& candidate) const noexcept;

    // 삼각형의 머티리얼 조합 번호(BakeScene::materialCombos)다. 삼각형이 section에 들어 있어야
    // 한다(BakeRayQuery가 답한 표면은 늘 그렇다).
    ROCKS_IGNISCORE_API uint32 ComboOf(uint32 instance, uint32 triangle) const noexcept;

    // 그림자 계산에서 양면으로 보는 삼각형인지다: 양면 머티리얼이거나 인스턴스가 양면 조명을
    // 받는다(UE LightingMesh.h IsTwoSided).
    ROCKS_IGNISCORE_API bool IsTwoSided(uint32 instance, uint32 triangle) const noexcept;

    // 장면 공간의 앞면 쪽 벡터다(길이는 삼각형 넓이의 두 배).
    ROCKS_IGNISCORE_API Vec3d FrontOf(uint32 instance, uint32 triangle) const noexcept;

    // 두 후보가 한 표면의 같은 자리를 지났는지다. 같은 삼각형이거나, 두 삼각형이 함께 쓰는 변이나
    // 꼭짓점을 지난 경우다. 광선이 변을 정확히 지나면 교차 검사는 양쪽 삼각형을 모두 준다. 판
    // 하나의 대각선에서 유리가 두 번 곱해지지 않게 한다. UV가 갈라진 곳은 정점 번호가 달라 위치로
    // 견준다.
    ROCKS_IGNISCORE_API bool IsSameCrossing(const BakeRayCandidate& a,
                                            const BakeRayCandidate& b) const noexcept;

private:
    // (인스턴스, section) 하나의 표면이다. instance에 있는 채널은 거기서, 나머지는
    // material에서 읽는다.
    struct Surface {
        const BakeMaterialSurface* material = nullptr;
        const BakeInstanceSurface* instance = nullptr;
    };

    static constexpr uint32 NoSlot = NumericLimits<uint32>::Max();

    explicit BakeTraceScene(const BakeScene& scene, Allocator& allocator) noexcept
        : scene_(&scene), components_(allocator), surfaces_(allocator) {
    }

    Result<void> BuildComponents() noexcept;
    Result<void> BuildSurfaces() noexcept;
    // maxDistance_를 정한다. 실패: OutOfMemory.
    Result<void> MeasureMaxDistance(Allocator& allocator) noexcept;

    // 삼각형의 BakeScene::instanceMaterials 번호다. 어느 section에도 없으면 NoSlot이다.
    uint32 SlotOf(uint32 instance, uint32 triangle) const noexcept;
    // 삼각형이 어느 section에도 없으면 material이 nullptr이다.
    Surface SurfaceOf(uint32 instance, uint32 triangle) const noexcept;
    Vec3 SampleChannel(const Surface& surface, BakeSurfaceImage BakeSurfaceChannels::* channel,
                       const BakeRayCandidate& at) const noexcept;
    Vec3 SampleEmission(const Surface& surface, const BakeRayCandidate& at,
                        BakeSurfaceView view) const noexcept;
    Vec3 MapNormal(const Surface& surface, const BakeRayCandidate& at,
                   const Vec3& normal) const noexcept;

    const BakeScene* scene_;
    Array<uint32> components_;
    // BakeScene::instanceMaterials와 같은 번호다.
    Array<Surface> surfaces_;
    float maxDistance_ = 0.0f;
};

} // namespace rocks::ignis
