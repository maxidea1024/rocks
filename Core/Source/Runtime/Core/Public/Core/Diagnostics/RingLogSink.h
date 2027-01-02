#pragma once

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/LogRecord.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/String.h>
#include <Platform/Sync.h>

namespace rocks {

// 고리 로그 sink가 큰 메시지 뒤에 자리 버퍼를 줄이는 기준이다(이보다 큰 버퍼는 덮어쓸 때 새로
// 만든다).
inline constexpr usize RingLogRetainedMessageBytes = 64 * 1024;

// 고리 로그 sink의 항목 하나다(수준·분류·렌더된 메시지와 받은 순서 번호).
struct RingLogEntry {
    explicit RingLogEntry(Allocator& allocator) noexcept : category(allocator), message(allocator) {
    }

    LogLevel level = LogLevel::Info;
    String category;
    // 렌더된 메시지다(여러 줄일 수 있다 — 문맥은 붙이지 않는다).
    String message;
    // 받은 순서 번호다(1부터 — Clear해도 이어진다).
    uint64 sequence = 0;
    // 기록 시각이다(LogEvent의 값 그대로 — 모르면 0).
    int64 utcTicks = 0;
    // 기록한 엔진 프레임 번호다.
    uint64 frame = 0;
    uint64 monotonicNanoseconds = 0;
    // 가장 오래된 자리를 덮어쓰다 글자 복사가 실패한 항목이다(분류·메시지가 비어 있다 — 화면은
    // 잃었음을 알리는 고정 문구로 보인다, 37.2절).
    bool lost = false;
};

// RingLogSink::ReadSince 결과다.
struct RingLogReadSince {
    // 읽는 쪽 기준(clearEpoch)과 sink의 Clear 횟수가 달랐다. out은 앞 내용 대신 sink의 모든
    // 항목이다 — 읽는 쪽은 쥔 줄을 모두 버리고 다시 짓는다(처음 읽기 포함).
    bool reset = false;
    // sink가 지금 쥔 가장 오래된 순서 번호다(비었으면 다음에 받을 번호). 읽는 쪽은 이보다 작은
    // 항목을 버린다(가득 차서 덮어쓴 항목).
    uint64 oldestSequence = 0;
    // out에 넣은 항목 수다.
    usize added = 0;
};

// 최근 로그만 고리로 쥐는 sink다(Docs/Design/UiToolkit 37.2절 — UE FOutputLogHistory). Output Log
// 같은 화면이 읽는다. 모든 함수는 어느 스레드에서든 부를 수 있다(안쪽 잠금 하나). LogSystem이
// 출력 스레드(Async)·로그를 남긴 스레드(Sync)에서 Write를 부르고, 화면은 LogSystem을 거치지 않고
// 직접 Write해도 된다(명령 답 — 로그 파일에는 남지 않는다). 가득 차면 가장 오래된 항목을 덮고, 꽉
// 찬 뒤에는 그 자리의 문자열 버퍼를 다시 쓴다(RingLogRetainedMessageBytes보다 큰 버퍼는 새로
// 만든다).
//
// 수명: RuntimeLogSink 규칙 그대로다(AddSink부터 RemoveSink가 끝날 때까지 산다). 공유 포인터로 쥔
// 쪽이 RemoveSink 뒤에 Write하면 그 줄은 읽는 화면에만 남는다.
//
// 사용 예:
//   auto sink = RingLogSink::Create(allocator, 1000);
//   if (!sink) { return sink.Error(); }
//   if (auto added = logSystem.AddSink(*sink.Value()); !added) { return added.Error(); }
//   uint64 seen = 0;
//   Array<RingLogEntry> lines(allocator);
//   if (auto read = sink.Value()->Read(seen, lines); read && read.Value()) { /* 다시 그린다 */ }
class ROCKS_CORE_API RingLogSink final : public RuntimeLogSink {
public:
    // capacity가 0이면 InvalidArgument, 할당 실패는 OutOfMemory다(항목 자리를 미리 잡는다).
    static Result<SharedPtr<RingLogSink>> Create(Allocator& allocator, usize capacity) noexcept;
    // Create를 쓴다(capacity는 0보다 커야 한다 — 0이면 Write가 InvalidArgument다).
    RingLogSink(Allocator& allocator, usize capacity) noexcept;

    // 기록 한 건을 복사한다. 할당 실패는 OutOfMemory다(LogSystem이 sink 실패로 센다). 새 자리면
    // 넣지 않은 것으로 되돌리고(판 그대로), 덮어쓴 자리면 그 자리를 lost 항목으로 남긴다(가장
    // 오래된 기록은 이미 사라졌다).
    Result<void> Write(const LogEvent& event) noexcept override;
    // revision이 지금 판과 다르면 모든 항목을 오래된 순으로 out에 복사하고(앞 내용을 바꾼다)
    // revision을 갱신해 참이다. 같으면 아무것도 하지 않고 거짓이다. 할당 실패는 OutOfMemory이고
    // out·revision은 그대로다.
    Result<bool> Read(uint64& revision, Array<RingLogEntry>& out) noexcept;
    // 새 항목만 읽는다(Docs/Design/UiToolkit 50.6절 — UE SOutputLog가 새 메시지만 덧붙이듯).
    // 순서 번호가 afterSequence보다 큰 항목을 오래된 순으로 out 끝에 덧붙인다. clearEpoch가 sink의
    // Clear 횟수와 다르면(처음 읽는 쪽의 0 포함) reset이고 out을 모든 항목으로 바꾼 뒤 clearEpoch를
    // 맞춘다. 할당 실패는 OutOfMemory이고 out·clearEpoch는 그대로다. 찾기는 O(log 항목 수), 복사는
    // 새 항목 수만큼이다.
    //
    // 사용 예:
    //   uint64 epoch = 0;
    //   uint64 last = 0;
    //   auto read = sink.ReadSince(last, epoch, entries);
    //   if (read && read.Value().reset) { /* 모두 다시 짓는다 */ }
    //   if (!entries.IsEmpty()) { last = entries[entries.Size() - 1].sequence; }
    Result<RingLogReadSince> ReadSince(uint64 afterSequence, uint64& clearEpoch,
                                       Array<RingLogEntry>& out) noexcept;
    // 항목을 모두 지우고 판을 올린다(같은 sink를 읽는 모든 화면이 비워진다 — 한 화면만 비우려면
    // 그 화면의 기준선을 쓴다, OutputLog::ClearLog).
    void Clear() noexcept;
    usize Capacity() const noexcept;
    // 이 고리를 만든 단조 시각이다(ns). 화면이 기록 시각을 그 뒤 지난 시간으로 보일 때 기준이다
    // (호스트는 프로세스를 시작하자마자 고리를 단다).
    uint64 CreatedNanoseconds() const noexcept;

private:
    Allocator& allocator_;
    usize capacity_ = 0;
    uint64 createdNanoseconds_ = 0;
    mutable platform::Mutex mutex_;
    Array<RingLogEntry> entries_;
    // 가득 찼을 때 가장 오래된 항목 자리다.
    usize first_ = 0;
    // 판은 1부터다(처음 읽는 쪽의 0과 다르다).
    uint64 revision_ = 1;
    uint64 nextSequence_ = 1;
    // Clear 횟수다(1부터 — ReadSince를 처음 읽는 쪽의 0과 다르다).
    uint64 clearEpoch_ = 1;
};

} // namespace rocks
