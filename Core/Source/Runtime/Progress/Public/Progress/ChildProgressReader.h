#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Platform/Process.h>
#include <Progress/ProgressTaskHandle.h>

namespace rocks {

class ChildControlSender;

// 제어 줄의 byte를 자식에게 쓴다. 기다리지 않고 받아들인 byte 수를 돌려준다. 더 받을 자리가 없으면
// NoProgress, 더 쓸 수 없으면 그 밖의 오류다(platform::Process::WriteInput과 같다).
using ChildControlWriter = platform::FileTransfer (*)(void* context, const void* data,
                                                      usize bytes) noexcept;

struct ChildProgressReaderDesc {
    // 자식의 최상위 작업을 붙일 부모 작업이다(필수 — 살아 있어야 한다).
    ProgressTaskId parent = NoProgressTask;
    // 보는 취소다(보통 부모 작업의 Token). 취소되면 자식 stdin에 "cancel" 줄을 한 번 쓴다.
    CancelToken cancel;
    // cancel 줄을 보낸 뒤 자식이 끝나기를 기다리는 시간(밀리초)이다. 넘으면 강제 종료한다.
    uint32 cancelGraceMilliseconds = DefaultChildCancelGraceMilliseconds;
    // 일이 나아가지 않아도 기다리는 시간(밀리초)이다. 넘으면 강제 종료한다. 0이면 재지 않는다.
    // 자식이 alive 줄을 낼 때만 쓴다(ProgressJsonlWriterDesc::workCounter).
    uint32 stallLimitMilliseconds = 0;
    // 자식의 확장 사건(10.4절) 처리기다(선택). Run을 부른 스레드에서 받은 순서로 부른다. null이면
    // 버린다.
    ProgressExtensionHandler extension = nullptr;
    void* extensionContext = nullptr;
    // 자식에게 보낼 확장 명령이다(선택). Run이 읽기 반복마다 한 줄씩 자식의 표준 입력에 쓴다.
    // 자식의 입력이 Pipe이고 자식이 --parent-control일 때만 준다.
    ChildControlSender* control = nullptr;
};

// 자식 프로세스의 JSONL 진행(9.3절)을 부모 작업 아래 하위 작업으로 다시 만든다(Docs/Design/
// ProgressReporting 10.1절). 자식 작업 id → 부모 쪽 하위 작업 대응표는 MaxChildProgressTasks까지다.
// 하위 작업은 취소 불가(NotCancellable)로 만들고 부모 작업 token을 물려받는다 — 취소는 부모 쪽에서
// cancel 줄로 자식에게 간다.
//
// 사용 예(자식을 소유한 스레드):
//   platform::ProcessStartInfo info = ...;      // "--progress=jsonl" "--parent-control"
//   info.input = platform::ProcessStreamMode::Pipe;
//   info.output = platform::ProcessStreamMode::Pipe;   // stderr는 상속(10.1절 — 교착 방지)
//   platform::Process child;
//   if (auto started = child.Start(info); !started) { ... }
//   ChildProgressReaderDesc desc;
//   desc.parent = task.Id();
//   desc.cancel = task.Token();
//   ChildProgressReader reader(allocator, desc);
//   auto exit = reader.Run(child);              // 자식이 끝날 때까지
//
// 하위 작업은 begin의 weight·selfWeight로 만들고, progress의 self(자기 진행)가 있을 때만 자기
// 진행을 싣는다 — 부모 쪽 합성이 자식 쪽과 같다(자식의 합성 비율 frac은 표시용). 대응표에 없는
// 부모(상한으로 만들지 않은 작업)의 자식은 만들지 않는다. 깨진 줄은 Warning 한 번 뒤 무시한다. v가
// 다른 줄은 Unsupported로 그 자식의 진행을 끊는다(자식 프로세스는 계속 — 남은 하위 작업은
// Abandoned). 자식이 끝나면 남은 하위 작업을 비정상 종료면 Failed, 정상 종료면 Abandoned로 닫는다.
//
// 스레드: Process를 소유한 한 스레드가 Run(또는 FeedLine·Finish)을 부른다.
class ROCKS_PROGRESS_API ChildProgressReader {
public:
    ChildProgressReader(Allocator& allocator, const ChildProgressReaderDesc& desc) noexcept;
    ~ChildProgressReader() noexcept;
    ChildProgressReader(const ChildProgressReader&) = delete;
    ChildProgressReader& operator=(const ChildProgressReader&) = delete;

    // 자식이 끝날 때까지 stdout을 줄로 읽어 FeedLine하고, 반복 사이 취소를 본다(ChildControl
    // PollMilliseconds마다). 끝나면 Finish로 남은 하위 작업을 닫고 종료 결과를 돌려준다.
    // 오류: 출력이 Pipe가 아니면 InvalidArgument, Process 읽기·기다리기 오류는 그 오류(남은 하위
    // 작업은 Failed로 닫는다).
    Result<platform::ProcessExit> Run(platform::Process& child) noexcept;

    // 자식 출력 byte를 받아 줄로 나눠 FeedLine한다(Run이 쓴다 — 줄 경계는 호출 사이에 이어진다).
    // MaxProgressJsonlLineBytes를 넘는 줄은 다음 줄바꿈까지 버린다. 시험·다른 전송은 직접 부른다.
    void FeedBytes(const char* bytes, usize count) noexcept;

    // 줄 하나를 처리한다(끝 줄바꿈 없이). 오류: 깨진 줄 CorruptData(무시하고 계속해도 된다), 버전
    // 불일치 Unsupported(그 뒤 줄은 모두 무시), 대응표 초과 CapacityExceeded(그 하위 작업은 안
    // 보임).
    Result<void> FeedLine(StringView line) noexcept;

    // 취소되었는지 보고, 쓰다 만 제어 줄을 이어 쓴 뒤 다음 줄을 쓴다. cancel이 확장 명령보다
    // 먼저이고, 새 확장 명령은 한 번에 하나까지다. Run이 반복마다 부른다. 시험·다른 전송은 직접
    // 부른다.
    void WriteControl(ChildControlWriter write, void* context) noexcept;

    // 자식이 끝났다: 남은 하위 작업을 exitedNormally면 Abandoned, 아니면 Failed로 닫는다.
    void Finish(bool exitedNormally) noexcept;

    // 멈춤 시계에 흐른 시간을 더하고 한도를 넘었는지 돌려준다(Run이 반복마다 부른다 — 시험·다른
    // 전송은 직접 부른다). 한 번에 MaxChildStallStepNanoseconds까지만 더한다. FeedLine이 받은
    // 소식이 시계를 0으로 돌린다. 한도가 0이거나 cancel 줄을 보냈으면 늘 거짓이다.
    bool AddStallTime(uint64 nanoseconds) noexcept;

    // 지금 살아 있는 하위 작업 수다(시험·진단).
    usize LiveSubtasks() const noexcept;

    // 취소를 보았는지(그때부터 cancel 줄을 쓴다)·강제 종료했는지다(시험·진단).
    bool SentCancel() const noexcept {
        return sentCancel_;
    }

    bool Terminated() const noexcept {
        return terminated_;
    }

    // 일이 멈춰 강제 종료했는지다.
    bool Stalled() const noexcept {
        return stalled_;
    }

private:
    struct Mirror {
        uint64 childId = 0;
        // 자식 쪽 부모 작업 id다(0이면 자식의 최상위).
        uint64 parentChildId = 0;
        ProgressTaskHandle task;
    };

    usize FindMirror(uint64 childId) const noexcept;
    Result<void> HandleBegin(const void* object) noexcept;
    Result<void> HandleProgress(const void* object) noexcept;
    Result<void> HandleEnd(const void* object) noexcept;
    void WarnOnce(uint32 bit, const char* message) noexcept;
    Result<void> HandleAlive(const void* object) noexcept;
    Result<void> HandleExtension(const void* object) noexcept;
    // 제어 줄을 쓰고, 취소 유예가 지났으면 강제 종료한다.
    void CheckCancel(platform::Process& child) noexcept;
    // 다음에 쓸 제어 줄을 controlLine_에 놓는다. 없으면 false다.
    bool NextControlLine() noexcept;
    // 흐른 시간을 재고 한도를 넘었으면 강제 종료한다.
    void CheckStall(platform::Process& child) noexcept;

    Allocator& allocator_;
    ChildProgressReaderDesc desc_;
    Array<Mirror> mirrors_;
    Array<char> pending_;
    uint32 warned_ = 0;
    bool unsupported_ = false;
    // 줄 상한을 넘은 줄을 다음 줄바꿈까지 버리는 중이다.
    bool discarding_ = false;
    bool sentCancel_ = false;
    bool terminated_ = false;
    uint64 cancelSentNanoseconds_ = 0;
    // 지금 쓰는 제어 줄과 이미 쓴 byte 수다. 확장 명령의 글자는 controlText_가 쥔다.
    StringView controlLine_;
    usize controlWritten_ = 0;
    String controlText_;
    // cancel 줄을 controlLine_에 놓았다.
    bool isCancelQueued_ = false;
    // 자식의 입력에 더 쓸 수 없다(자식이 닫았거나 Pipe가 아니다).
    bool isInputClosed_ = false;
    bool stalled_ = false;
    // 마지막 소식 뒤로 흐른 시간과 마지막으로 잰 시각이다(0이면 아직 재지 않음).
    uint64 stallNanoseconds_ = 0;
    uint64 stallCheckedNanoseconds_ = 0;
    // 마지막 alive 줄의 수다.
    bool hasWork_ = false;
    uint64 lastWork_ = 0;
};

} // namespace rocks
