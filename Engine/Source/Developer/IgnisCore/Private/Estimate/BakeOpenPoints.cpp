#include <IgnisCore/Estimate/BakeOpenPoints.h>

#include <IgnisCore/Estimate/BakePathStart.h>
#include <IgnisCore/Estimate/BakeRayOffset.h>
#include <IgnisCore/Estimate/BakeSampling.h>
#include <IgnisCore/Estimate/BakeSequence.h>

namespace rocks::ignis {

namespace BakeOpenPoints_cpp {

// 점마다 쏘는 광선 수다. 닫힌 물체 안이면 거의 모두, 밖이면 거의 하나도 뒷면에 닿지 않는다.
constexpr uint32 ProbeCount = 8;
// 경로 표본과 다른 열을 쓰게 하는 값이다(ASCII "OPEN").
constexpr uint32 ProbeSalt = 0x4f50454eu;

} // namespace BakeOpenPoints_cpp

bool IsBakePointBuried(const BakeTraceScene& trace, const BakeRayQuery& query,
                       const BakePathStart& start, uint32 seed) noexcept {
    using namespace BakeOpenPoints_cpp;
    uint32 backfaces = 0;
    for (uint32 probe = 0; probe < ProbeCount; ++probe) {
        BakeSequence sequence(seed, probe);
        const BakeSample4 random = sequence.Next4D();
        const BakeDirectionSample next =
            SampleBakeCosineHemisphere(random.x, random.y, start.shadingNormal);
        const BakeRay ray{.origin =
                              OffsetBakeRayOrigin(start.position, 0.0f, start.geometricNormal),
                          .direction = next.direction,
                          .maxDistance = trace.MaxDistance(),
                          .component = start.component,
                          .lod = start.lod};
        const BakeRayHit hit = query.TraceClosest(ray);
        if (hit.IsHit() && trace.EvaluateHit(hit, ray.direction).isInvalidBackface) {
            ++backfaces;
        }
    }

    return backfaces * 2 > ProbeCount;
}

uint32 BakeOpenPointSeed(uint32 texelSeed, uint32 index) noexcept {
    return bake_sequence::HashCombine(
        bake_sequence::HashCombine(texelSeed, BakeOpenPoints_cpp::ProbeSalt), index);
}

BakeOpenPoints FindOpenTexelPoints(const BakeTraceScene& trace, const BakeRayQuery& query,
                                   Span<const BakeTexelPoint> points, uint32 component, uint32 lod,
                                   bool isFlipped, uint32 texelSeed) noexcept {
    const uint32 pointCount = static_cast<uint32>(points.Size());
    BakeOpenPoints out;
    // 점이 하나면 묻혔는지와 관계없이 그 점을 쓴다.
    for (uint32 index = 0; index < pointCount && pointCount > 1; ++index) {
        const BakePathStart front = BakePathStartOf(points[index], component, lod);
        if (!IsBakePointBuried(trace, query, isFlipped ? FlippedBakePathStart(front) : front,
                               BakeOpenPointSeed(texelSeed, index))) {
            out.indices[out.count] = index;
            ++out.count;
        }
    }

    for (uint32 index = 0; index < pointCount && out.count == 0; ++index) {
        out.indices[index] = index;
    }

    out.count = out.count == 0 ? pointCount : out.count;
    return out;
}

} // namespace rocks::ignis
