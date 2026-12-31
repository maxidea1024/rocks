#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <IgnisCore/IgnisDiagnosticCode.h>
#include <IgnisCore/IgnisDiagnosticSeverity.h>

namespace rocks::ignis {

// 할당을 가리키지 않는 진단의 할당 번호다.
inline constexpr uint32 NoBakeAllocation = NumericLimits<uint32>::Max();

// worker가 낸 진단 하나다(Docs/Design/Ignis 14.10.12절). worker는 World를 모르므로 객체 대신 할당
// 번호를 담고, 부모가 객체로 바꾼다.
//
//   코드     detail                      values
//   IGN013   무효 texel 수               덮인 texel 수
//   IGN014   0                           -
//   IGN017   BakeWorkerFailure           사유마다 다르다
//   IGN018   0                           -
//   IGN019   거절한 때의 사용량(byte)    더 달라고 한 양, 상한(byte)
//   IGN020   버린 표본 수                끝낸 표본 수, BakeSampleSource
//   IGN022   층이 넘친 광선 수           0, BakeSampleSource
//   IGN024   거둔 벽돌 수                남은 벽돌 수, 상한(byte)
//   IGN025   BakeUnitFileField           다시 계산하는 단위 수
//   IGN042   BakeVolumeGrowth            설정한 셀 크기, 쓴 셀 크기(0.001 cm)
//   IGN045   ErrorCode                   볼륨만 멈췄으면 1
struct BakeRunDiagnostic {
    friend constexpr bool operator==(const BakeRunDiagnostic&,
                                     const BakeRunDiagnostic&) noexcept = default;

    IgnisDiagnosticCode code = IgnisDiagnosticCode::WorkerFailed;
    IgnisDiagnosticSeverity severity = IgnisDiagnosticSeverity::Info;
    // BakeScene::allocations 번호다.
    uint32 allocation = NoBakeAllocation;
    uint64 detail = 0;
    uint64 values[2] = {};
};

} // namespace rocks::ignis
