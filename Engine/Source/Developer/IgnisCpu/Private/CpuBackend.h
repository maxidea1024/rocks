#pragma once

#include <Core/Optional.h>
#include <IgnisCore/Backend/BakeBackend.h>
#include <IgnisCore/Estimate/BakeLighting.h>
#include <IgnisCore/Estimate/BakePathEstimator.h>
#include <IgnisCore/Estimate/BakeTraceScene.h>
#include <IgnisCpu/CpuBackendOptions.h>

#include "CpuRayScene.h"

namespace rocks::ignis {

// Embree로 광선을 쏘는 백엔드다(Docs/Design/Ignis 14.10.11절). MakeCpuBackend가 만든다.
class CpuBackend final : public BakeBackend {
public:
    CpuBackend(const CpuBackendOptions& options, Allocator& allocator) noexcept
        : options_(options), allocator_(&allocator) {
    }

    BakeBackendKind Kind() const noexcept override {
        return BakeBackendKind::Cpu;
    }

    uint32 Version() const noexcept override;
    Result<void> Prepare(const BakeScene& scene, const CancelToken& cancel) noexcept override;
    Result<void> Accumulate(BakeRowRange rows, uint32 firstSample, uint32 sampleCount,
                            BakeUnitData& data, const CancelToken& cancel) noexcept override;

    Result<void> AccumulateVolume(Span<const BakeVolumePoint> points, uint32 firstSample,
                                  uint32 sampleCount, Span<BakeVolumeAccumulator> accumulators,
                                  const CancelToken& cancel) noexcept override;

    const BakeTraceScene& TraceScene() const noexcept override {
        return trace_.Value();
    }

    Result<void> TraceOccluders(Span<const BakeRay> rays, Span<float> distances,
                                const CancelToken& cancel) noexcept override;
    Result<void> FindBuriedPoints(Span<const BakeBuriedProbe> probes, Span<uint8> isBuried,
                                  const CancelToken& cancel) noexcept override;
    Result<void> CaptureSky(Span<const BakeSkyRay> rays, const BakeSkyMedium& medium,
                            Span<BakeSkySample> samples,
                            const CancelToken& cancel) noexcept override;

private:
    ErrorCode PrepareTables(const BakeScene& scene, const CancelToken& cancel) noexcept;
    ErrorCode AccumulateRows(BakeRowRange rows, uint32 firstSample, uint32 sampleCount,
                             BakeUnitData& data, const CancelToken& cancel) const noexcept;

    ErrorCode AccumulatePoints(Span<const BakeVolumePoint> points, uint32 firstSample,
                               uint32 sampleCount, Span<BakeVolumeAccumulator> accumulators,
                               const CancelToken& cancel) const noexcept;

    CpuBackendOptions options_;
    Allocator* allocator_;
    // rays_가 trace_를 가리키므로 먼저 두고 만든 뒤에는 옮기지 않는다.
    Optional<BakeTraceScene> trace_;
    Optional<BakeLighting> lighting_;
    Optional<CpuRayScene> rays_;
};

} // namespace rocks::ignis
