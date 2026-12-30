#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <TraceAnalysis/TraceModel.h>

namespace rocks::ui::budget {

// 렌더 lane 프레임 번호의 닫힌 범위 [first, last]다(GpuTrace 프레임 번호 = RenderLane FrameTicket
// 번호, 1부터). 측정 앞뒤의 LaneUiRenderer::LastFrameNumber가 before·after면 {before + 1, after}다.
struct BudgetFrameRange {
    uint64 first = 0;
    uint64 last = 0;
};

// 렌더 lane 프레임 하나의 GPU 값이다(Docs/Design/UiToolkit 50.2절 "GPU 측정").
struct BudgetGpuFrame {
    // 그 프레임 번호의 깊이 0 GPU 구간 길이의 합(ms)이다. GPU가 UI를 실제로 그린 바쁜 시간이다
    // (판정 값). 한 프레임에 그래프가 여럿이면(대상마다 하나) 모두 더한다.
    double busy = 0.0;
    // 그 프레임 번호의 GPU 프레임 기록 가운데 처음 시작에서 마지막 끝까지(ms)다. pass 사이 빈틈(CPU
    // 기록 대기)이 들어가므로 참고로만 쓴다.
    double span = 0.0;
    // 깊이 0 GPU 구간 수와 GPU 프레임 기록 수(그래프 수)다.
    uint32 passes = 0;
    uint32 records = 0;
    // span의 시작·끝 trace tick이다(records가 0이면 의미 없다).
    uint64 beginTick = 0;
    uint64 endTick = 0;
};

// range의 프레임마다 queue의 GPU 값을 frames에 담는다(frames를 먼저 비운다 — frames[i]가 프레임
// range.first + i).
//
// 사용 예:
//   Array<BudgetGpuFrame> frames(allocator);
//   auto read = ReadBudgetGpuFrames(model.GpuScopes().View(), model.GpuFrames().View(), 0,
//                                   {before + 1, after}, frequency, frames);
//
// 인자: scopes·gpuFrames는 TraceModel::GpuScopes·GpuFrames(tick은 trace tick), queue는 GpuTrace
// queue id, tickFrequency는 trace의 초당 tick.
// 오류: range.first가 0이거나 first > last면 InvalidArgument. tick 빈도가 0이거나 범위 안 구간·
// 프레임의 끝이 시작보다 앞이면 CorruptData. 범위 안에 GPU 프레임 기록이 없는 프레임이 있으면
// NotFound(값을 추정하지 않는다). 할당 실패 OutOfMemory.
// 수명: frames만 쓴다. 입력은 호출 동안만 읽는다.
ROCKS_UIBUDGETANALYSIS_API Result<void>
ReadBudgetGpuFrames(Span<const TraceModelGpuScope> scopes, Span<const TraceModelGpuFrame> gpuFrames,
                    uint16 queue, BudgetFrameRange range, uint64 tickFrequency,
                    Array<BudgetGpuFrame>& frames) noexcept;

// range의 프레임마다 queue에서 이름 id가 nameId인 GPU 구간(깊이 상관없이) 길이의 합(ms)을
// milliseconds에 담는다(먼저 비운다 — milliseconds[i]가 프레임 range.first + i, 없으면 0). pass별
// p95(원인 찾기)에 쓴다.
//
// 사용 예:
//   ReadBudgetGpuPassFrames(model.GpuScopes().View(), 0, passId, range, frequency, times);
//
// 오류: ReadBudgetGpuFrames와 같다(InvalidArgument·CorruptData·OutOfMemory). 빠진 프레임은 0이다.
ROCKS_UIBUDGETANALYSIS_API Result<void>
ReadBudgetGpuPassFrames(Span<const TraceModelGpuScope> scopes, uint16 queue, uint32 nameId,
                        BudgetFrameRange range, uint64 tickFrequency,
                        Array<double>& milliseconds) noexcept;

// range 안 queue의 깊이 0 GPU 구간 이름 id를 처음 나온 순서로 nameIds에 담는다(먼저 비운다 — 같은
// id는 한 번).
//
// 오류: range가 잘못되면 InvalidArgument, 할당 실패 OutOfMemory.
ROCKS_UIBUDGETANALYSIS_API Result<void>
ListBudgetGpuPassNames(Span<const TraceModelGpuScope> scopes, uint16 queue, BudgetFrameRange range,
                       Array<uint32>& nameIds) noexcept;

} // namespace rocks::ui::budget
