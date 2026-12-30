#pragma once

#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Result.h>
#include <Platform/Sync.h>
#include <RenderData/RenderStreamSource.h>

namespace rocks::render {

// 스트리밍 읽기 하나의 완료 자리다(Docs/Design/Renderer 48.9절, 37.5b절). 소스가 아무 스레드에서
// 오류를 두고 event를 켠 뒤 completed를 마지막으로 발행한다(Signal은 잠금을 푼 뒤에도 event를
// 건드리므로 completed를 본 뒤에야 칸을 다시 쓴다).
//
// 사용 예(렌더 lane):
//   bool inFlight = false;
//   auto started = StartStreamRead(source, read, signal, false, inFlight);
//   ...
//   if (inFlight && IsStreamReadComplete(signal)) { inFlight = false; use(signal.error); }
struct StreamReadSignal {
    platform::ManualResetEvent done;
    uint32 completed = 0;
    ErrorCode error = ErrorCode::None;
};

// 읽기를 시작한다. 즉시 실패면 inFlight는 거짓이고 그 오류다(complete가 오지 않는다). read와
// signal은 complete가 올 때까지 옮기지 않는다.
Result<void> StartStreamRead(RenderStreamSource& source, RenderStreamRead& read,
                             StreamReadSignal& signal, bool critical, bool& inFlight) noexcept;

bool IsStreamReadComplete(const StreamReadSignal& signal) noexcept;

// complete를 기다린다. event 뒤 completed 발행까지는 소스 스레드의 몇 명령이다.
void WaitStreamRead(StreamReadSignal& signal) noexcept;

} // namespace rocks::render
