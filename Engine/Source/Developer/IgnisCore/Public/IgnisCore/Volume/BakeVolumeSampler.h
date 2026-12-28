#pragma once

#include <IgnisCore/Estimate/BakeLighting.h>
#include <IgnisCore/Estimate/BakePathEstimator.h>
#include <IgnisCore/Estimate/BakeRayQuery.h>
#include <IgnisCore/Estimate/BakeTraceScene.h>
#include <IgnisCore/Volume/BakeVolumeAccumulator.h>
#include <IgnisCore/Volume/BakeVolumePoint.h>

namespace rocks::ignis {

// 표본점 하나에서 directional 광원의 가림을 묻는 수의 상한이다. 경로 표본의 처음 몇 개의 자리를
// 함께 쓴다.
inline constexpr uint32 BakeVolumeShadowSamples = 32;

// 볼륨 라이트맵의 표본점에 표본을 더한다(Docs/Design/Ignis 14.18.5절). 표본마다 자리를 흔들고, 위와
// 아래 반구에 경로를 하나씩 쏘고, Stationary directional 광원의 가림을 묻는다. 백엔드가 쓴다.
//
// 예:
//   const BakeVolumeSampler sampler(trace, lighting, query);
//   for (uint32 sample = 0; sample < count; ++sample) { sampler.Add(point, sample, accumulator); }
//
// 수명: 인자 셋이 더 오래 살아야 한다.
// 스레드: 상태가 없어 여러 스레드가 함께 부른다. RunDeterministicBody 안에서 부른다.
class BakeVolumeSampler {
public:
    ROCKS_IGNISCORE_API BakeVolumeSampler(const BakeTraceScene& trace, const BakeLighting& lighting,
                                          const BakeRayQuery& query) noexcept;

    // 표본 번호 sample을 더한다. 번호 순서로 부른다.
    ROCKS_IGNISCORE_API void Add(const BakeVolumePoint& point, uint32 sample,
                                 BakeVolumeAccumulator& out) const noexcept;

private:
    // 흔든 자리다. 흔든 선이 표면에 닿으면 표본점 그대로다.
    Vec3 PositionOf(const BakeVolumePoint& point, const BakeSample4& random,
                    BakeVolumeAccumulator& out) const noexcept;
    void AddShadow(const Vec3& position, const BakeSample4& random,
                   BakeVolumeAccumulator& out) const noexcept;

    const BakeTraceScene* trace_;
    const BakeLighting* lighting_;
    const BakeRayQuery* query_;
    BakePathEstimator estimator_;
    // 가림을 구울 광원의 번호다. 없으면 BakeLighting::EmitterCount다.
    uint32 shadowLight_ = 0;
};

} // namespace rocks::ignis
