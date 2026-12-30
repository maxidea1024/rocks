#pragma once

#include <Core/CancelToken.h>
#include <Core/Result.h>
#include <IgnisCore/Estimate/BakeRayQuery.h>
#include <IgnisCore/Estimate/BakeTraceScene.h>
#include <IgnisCpu/CpuBackendOptions.h>

// Embree 핸들이 가리키는 형이다. 이 헤더를 쓰는 시험이 Embree 헤더 없이 컴파일되도록 선언만 한다.
struct RTCDeviceTy;
struct RTCSceneTy;

namespace rocks::ignis {

// 굽기 장면의 Embree 질의다(Docs/Design/Ignis 14.10.11절). 메시마다 BVH 하나를 만들고 인스턴스로
// 놓는다. 그림자도 만들지 않고 하늘 capture에도 안 보이는 인스턴스는 모든 광선이 지나가므로 넣지
// 않는다.
//
// 수명: trace와 options의 두 포인터가 더 오래 살아야 한다.
// 스레드: 만든 뒤에는 바뀌지 않아 여러 스레드가 함께 질의한다.
class CpuRayScene final : public BakeRayQuery {
public:
    // 실패: Cancelled, OutOfMemory(메모리 상한 포함), UnsupportedCapability(CPU가 모자람),
    // DependencyFailed(그 밖의 Embree 오류).
    ROCKS_IGNISCPU_API static Result<CpuRayScene> TryMake(const BakeTraceScene& trace,
                                                          const CpuBackendOptions& options,
                                                          const CancelToken& cancel,
                                                          Allocator& allocator) noexcept;

    ROCKS_IGNISCPU_API ~CpuRayScene() override;
    ROCKS_IGNISCPU_API CpuRayScene(CpuRayScene&& other) noexcept;
    CpuRayScene& operator=(CpuRayScene&&) = delete;
    CpuRayScene(const CpuRayScene&) = delete;
    CpuRayScene& operator=(const CpuRayScene&) = delete;

    ROCKS_IGNISCPU_API BakeRayHit TraceClosest(const BakeRay& ray) const noexcept override;
    ROCKS_IGNISCPU_API BakeShadow TraceShadow(const BakeRay& ray,
                                              BakeRayKind kind) const noexcept override;
    ROCKS_IGNISCPU_API float TraceOccluder(const BakeRay& ray) const noexcept override;
    ROCKS_IGNISCPU_API BakeRayHit
    TraceVisible(const BakeRay& ray, const BakeRayCandidate* after) const noexcept override;

private:
    // 가까운 표면을 찾는 질의다. Collector는 BakeClosestCollector, BakeOccluderCollector,
    // BakeVisibleCollector 가운데 하나다. start보다 가까운 후보는 오지 않을 수 있다.
    template <class Collector>
    void FindNearest(const BakeRay& ray, Collector& collector, float start = 0.0f) const noexcept;

    // 두 핸들의 소유권을 받는다.
    CpuRayScene(const BakeTraceScene& trace, RTCDeviceTy* device, RTCSceneTy* scene) noexcept;

    const BakeTraceScene* trace_;
    // 인스턴스 이동 성분의 가장 큰 절댓값(cm)이다. 상자 거리의 반올림 여유를 정한다.
    double largestTranslation_ = 0.0;
    RTCDeviceTy* device_;
    RTCSceneTy* scene_;
};

} // namespace rocks::ignis
