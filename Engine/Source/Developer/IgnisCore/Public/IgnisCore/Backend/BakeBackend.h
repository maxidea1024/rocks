#pragma once

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeBackendKind.h>
#include <IgnisCore/Backend/BakeRowRange.h>
#include <IgnisCore/Backend/BakeUnitData.h>
#include <IgnisCore/Scene/BakeScene.h>

namespace rocks::ignis {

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
};

} // namespace rocks::ignis
