#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Plume/PlumeCurveIssueKind.h>
#include <Plume/PlumePortIssueKindDesc.h>

namespace rocks {

struct PlumePortIssue;
struct PlumePortIssueContext;

namespace detail {

#if ROCKS_WITH_EDITOR_DATA

// 커브 포트 다섯의 문제 수집과 고침이다(Docs/Design/Plume/08-Simulation/
// 08.28-Pu9g1PortGpuFunctions.ko.md 8.28.4절). 판정: useLut이 거짓이고, 문맥 compiled의 GPU
// kernel 포트 칸 (쪽, slot) 가운데 그 쪽 입자 스크립트 ports[slot].source가 context.source인 것이
// 있다. 근원이 없으면(PlumePortIssueNoSource) 판정하지 않는다. 오류: 포트 빌리기 오류, 근원이
// 있는데 compiled가 null이거나 근원 번호가 범위 밖이면 InvalidArgument.
Result<void> CollectCurvePortIssues(const PlumePortIssueContext& context,
                                    Array<PlumePortIssue>& out) noexcept;
// LutRequiredForGpu 고침: 포트 객체의 useLut을 켠다(UE는 고침 없음 — Plume 추가).
Result<void> FixCurveUseLut(const PlumePortIssueContext& context,
                            const PlumePortIssue& issue) noexcept;

inline constexpr PlumePortIssueFixFunction CurveUseLutFix = &FixCurveUseLut;

#else

inline constexpr PlumePortIssueFixFunction CurveUseLutFix = nullptr;

#endif

// 종류 테이블이다. 글은 UE GetErrors 글(용어만 Rocks — Data Interface → port, bUseLUT → useLut).
inline constexpr PlumePortIssueKindDesc CurveIssueKinds[] = {
    {static_cast<uint32>(PlumeCurveIssueKind::LutRequiredForGpu),
     PlumePortIssueSeverity::Error,
     {"Plume.CurvePort.LUTsNeededForGPUSimsSummary", "useLut Required"},
     {"Plume.CurvePort.LUTsNeededForGPUSims",
      "This port must have useLut set to true for GPU sims."},
     CurveUseLutFix},
};

} // namespace detail

} // namespace rocks
