#pragma once

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeBackendKind.h>
#include <IgnisCore/Backend/BakeRowRange.h>
#include <IgnisCore/Backend/BakeUnitData.h>
#include <IgnisCore/Estimate/BakeBuriedProbe.h>
#include <IgnisCore/Estimate/BakeRay.h>
#include <IgnisCore/Estimate/BakeTraceScene.h>
#include <IgnisCore/Scene/BakeScene.h>
#include <IgnisCore/Sky/BakeSkyMedium.h>
#include <IgnisCore/Sky/BakeSkyRay.h>
#include <IgnisCore/Sky/BakeSkySample.h>
#include <IgnisCore/Volume/BakeVolumeAccumulator.h>
#include <IgnisCore/Volume/BakeVolumePoint.h>

namespace rocks::ignis {

// TraceOccluders와 FindBuriedPoints에 한 번에 넘기는 수의 상한이다.
inline constexpr usize BakeMaxRayBatch = 4096;
inline constexpr usize BakeMaxProbeBatch = 512;

// 굽기 백엔드 하나다(Docs/Design/Ignis 3.3·14.10.11절). worker가 만들고 장면 하나를 굽는 동안
// 쓴다. 표본을 항마다 더하기만 하고 인코딩·후처리는 하지 않는다.
//
// 예:
//   if (auto prepared = backend.Prepare(scene, cancel); !prepared) { return prepared; }
//   auto data = MakeBakeUnitData(scene, unit, allocator);
//   auto done = backend.Accumulate(BakeRowRange{0, unit.rect.height}, 0, samples, data.Value(),
//                                  cancel);
class BakeBackend {
public:
    virtual ~BakeBackend() = default;

    virtual BakeBackendKind Kind() const noexcept = 0;

    // 계산이 달라지는 변경마다 올리는 판이다. 단위 파일이 담는다.
    virtual uint32 Version() const noexcept = 0;

    // 광원·하늘 테이블과 가속 구조를 만든다. 한 번만 부른다(다시 부르면 AlreadyExists). scene은
    // ValidateBakeScene을 통과한 장면이고 백엔드보다 오래 살아야 한다.
    //
    // 실패: Cancelled, OutOfMemory(메모리 상한 포함), UnsupportedCapability(장치·CPU가 모자람).
    virtual Result<void> Prepare(const BakeScene& scene, const CancelToken& cancel) noexcept = 0;

    // data의 줄 구간에 표본 [firstSample, firstSample + sampleCount)를 더한다. 표본점이 없는
    // texel은 지나간다. 표본 구간을 나눠 불러도 결과 bit가 같다.
    //
    // 실패: InvalidArgument(줄이 범위 밖이거나 앞 표본을 건너뜀), NotReady(Prepare 전),
    // Cancelled(그 줄의 누적은 버려야 한다).
    // 스레드: 줄 구간이 겹치지 않으면 여러 스레드가 함께 부른다.
    virtual Result<void> Accumulate(BakeRowRange rows, uint32 firstSample, uint32 sampleCount,
                                    BakeUnitData& data, const CancelToken& cancel) noexcept = 0;

    // 점마다 표본 [firstSample, firstSample + sampleCount)를 accumulators의 같은 번호에 더한다(볼륨
    // 라이트맵 — 14.18.5절). 표본 구간이나 점을 나눠 불러도 결과 bit가 같다.
    //
    // 실패: InvalidArgument(두 수가 다르거나 앞 표본을 건너뜀), NotReady(Prepare 전),
    // Cancelled(그 점들의 누적은 버려야 한다).
    // 스레드: accumulators가 겹치지 않으면 여러 스레드가 함께 부른다.
    virtual Result<void> AccumulateVolume(Span<const BakeVolumePoint> points, uint32 firstSample,
                                          uint32 sampleCount,
                                          Span<BakeVolumeAccumulator> accumulators,
                                          const CancelToken& cancel) noexcept = 0;

    // Prepare가 만든 장면 테이블이다(컴포넌트 번호·광선 길이 상한·표면). Prepare를 마친 뒤에만
    // 부른다.
    virtual const BakeTraceScene& TraceScene() const noexcept = 0;

    // 광선마다 막는 가장 가까운 표면의 거리를 distances에 쓴다. 없으면 BakeNoOccluder(−1)다.
    // DirectShadow 규칙이고 반투명은 막지 않는다(14.11.5절). 정적 그림자의 식은 IgnisCore에 있고
    // 백엔드는 가림만 답한다.
    //
    // 실패: InvalidArgument(수가 다르거나 BakeMaxRayBatch를 넘음), NotReady(Prepare 전), Cancelled.
    // 스레드: 여러 스레드가 함께 부른다.
    virtual Result<void> TraceOccluders(Span<const BakeRay> rays, Span<float> distances,
                                        const CancelToken& cancel) noexcept = 0;

    // 점마다 다른 물체 안에 묻혔으면 1, 아니면 0을 isBuried에 쓴다(IsBakePointBuried와 같은 판정).
    //
    // 실패와 스레드: TraceOccluders와 같다. 수의 상한은 BakeMaxProbeBatch다.
    virtual Result<void> FindBuriedPoints(Span<const BakeBuriedProbe> probes, Span<uint8> isBuried,
                                          const CancelToken& cancel) noexcept = 0;

    // 하늘 광선마다 먼 표면의 휘도와 뒤의 하늘이 남는 몫을 samples에 쓴다(TraceBakeSky
    // — 14.12.5절). 추출이 하늘 capture용으로 바꾼 장면에만 쓴다.
    //
    // 실패와 스레드: TraceOccluders와 같다. medium은 여러 스레드에서 불린다.
    virtual Result<void> CaptureSky(Span<const BakeSkyRay> rays, const BakeSkyMedium& medium,
                                    Span<BakeSkySample> samples,
                                    const CancelToken& cancel) noexcept = 0;
};

} // namespace rocks::ignis
