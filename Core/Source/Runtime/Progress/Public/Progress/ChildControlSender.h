#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Platform/Sync.h>
#include <Progress/ProgressTypes.h>

namespace rocks {

// 부모가 자식 명령에 보내는 확장 명령의 대기열이다(Docs/Design/ProgressReporting 10.4절). 이름마다
// 아직 쓰지 않은 것은 마지막 하나만 남긴다. 카메라가 보는 물체의 목록처럼 새것이 옛것을 대신하는
// 값에 쓴다.
//
// 사용 예:
//   ChildControlSender control(allocator);
//   ChildProgressReaderDesc desc;
//   desc.control = &control;                 // Run이 자식의 표준 입력에 쓴다
//   ...
//   (void)control.Send("ignis.priority", "12 7 3");   // 다른 스레드에서
//
// ChildProgressReader보다 오래 살아야 한다. 보내지 못한 명령은 남아 있으므로 자식마다 새로 만든다.
//
// 스레드: 어느 스레드에서 불러도 된다. allocator는 여러 스레드의 할당을 받아야 한다.
class ROCKS_PROGRESS_API ChildControlSender {
public:
    explicit ChildControlSender(Allocator& allocator) noexcept;
    ChildControlSender(const ChildControlSender&) = delete;
    ChildControlSender& operator=(const ChildControlSender&) = delete;

    // 명령 하나를 넣는다. 자식을 기다리지 않는다. 자식이 받았는지는 알 수 없다. data는 비어도 된다.
    // 오류: 이름이 확장 이름의 규칙에 맞지 않거나 data에 줄바꿈·CR·NUL이 있거나 UTF-8이 아니면
    // InvalidArgument, 줄이 MaxChildControlLineBytes를 넘으면 CapacityExceeded, 할당 실패. 실패하면
    // 앞서 넣은 것이 그대로 남는다.
    Result<void> Send(StringView name, StringView data) noexcept;

    // 먼저 넣은 이름의 줄(끝 줄바꿈 포함)을 line으로 옮기고 뺀다. 없으면 false이고 line은 그대로다.
    // ChildProgressReader가 쓴다.
    bool TakeLine(String& line) noexcept;

private:
    struct Command {
        explicit Command(Allocator& allocator) noexcept : line(allocator) {
        }

        StringView Name() const noexcept;

        String line;
        usize nameBytes = 0;
    };

    Allocator& allocator_;
    platform::Mutex gate_;
    Array<Command> commands_;
};

} // namespace rocks
