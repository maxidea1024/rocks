#pragma once

#include <IgnisCore/Estimate/BakeLighting.h>
#include <IgnisCore/Estimate/BakePathSample.h>
#include <IgnisCore/Estimate/BakePathStart.h>
#include <IgnisCore/Estimate/BakeRayQuery.h>
#include <IgnisCore/Estimate/BakeSequence.h>
#include <IgnisCore/Estimate/BakeTraceScene.h>

namespace rocks::ignis {

// 경로 하나를 추적해 texel 표본 하나를 낸다(Docs/Design/Ignis 7.4·14.10.9절 — UE GPU Lightmass
// LightmapPathTracing.usf). 정점마다 광원 표본과 방향 표본을 power heuristic으로 합친다.
//
// 예:
//   const BakePathEstimator estimator(trace, lighting, query);
//   const BakePathSample sample = estimator.Estimate(start, BakeSequence(seed, sampleIndex));
//   accumulator.Add(sample);
//
// 수명: 인자 셋이 더 오래 살아야 한다.
// 스레드: 상태가 없어 여러 스레드가 함께 부른다. platform::RunWithDeterministicFloatingPoint 안에서
// 부른다.
class BakePathEstimator {
public:
    BakePathEstimator(const BakeTraceScene& trace, const BakeLighting& lighting,
                      const BakeRayQuery& query) noexcept
        : trace_(&trace), lighting_(&lighting), query_(&query) {
    }

    ROCKS_IGNISCORE_API BakePathSample Estimate(const BakePathStart& start,
                                                BakeSequence sequence) const noexcept;

private:
    struct Path;

    // 다음 정점으로 광선을 쏘고 발광을 더한다. 경로가 끝났으면 거짓이다.
    bool Advance(Path& path) const noexcept;
    // 광원 하나를 골라 그 위의 점에서 오는 빛을 더한다.
    void AddLightSample(Path& path, const BakeSample4& random) const noexcept;
    // 고른 방향에 있는 광원·하늘·환경색의 빛을 더한다.
    void AddDirectionSample(Path& path) const noexcept;
    // 그림자 광선의 투과율이다.
    Vec3 TraceLight(Path& path, uint32 emitter, const Vec3& direction,
                    float distance) const noexcept;
    // 가려진 뒤의 가중 휘도(휘도 / pdf × MIS 가중) 하나를 제 칸에 더한다.
    void AddLight(Path& path, uint32 emitter, const Vec3& direction,
                  const Vec3& weightedRadiance) const noexcept;

    const BakeTraceScene* trace_;
    const BakeLighting* lighting_;
    const BakeRayQuery* query_;
};

} // namespace rocks::ignis
