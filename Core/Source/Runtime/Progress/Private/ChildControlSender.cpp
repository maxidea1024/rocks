#include "ProgressInternal.h"

#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Progress/ChildControlSender.h>

namespace rocks {

namespace ChildControlSender_cpp {

bool HasLineBreak(StringView data) noexcept {
    for (usize index = 0; index < data.ByteCount(); ++index) {
        const char c = data.Data()[index];
        if (c == '\n' || c == '\r' || c == '\0') {
            return true;
        }
    }

    return false;
}

} // namespace ChildControlSender_cpp

StringView ChildControlSender::Command::Name() const noexcept {
    return line.View().SliceBytes(detail::ChildExtensionPrefix.ByteCount(), nameBytes);
}

ChildControlSender::ChildControlSender(Allocator& allocator) noexcept
    : allocator_(allocator), commands_(allocator) {
}

Result<void> ChildControlSender::Send(StringView name, StringView data) noexcept {
    if (!detail::IsProgressExtensionName(name) || ChildControlSender_cpp::HasLineBreak(data) ||
        !data.ValidateUtf8()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 이름 뒤의 빈칸 하나와 줄바꿈 하나를 더한다.
    const usize lineBytes =
        detail::ChildExtensionPrefix.ByteCount() + name.ByteCount() + data.ByteCount() + 2;
    if (lineBytes > MaxChildControlLineBytes) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    auto line = TryFormat(allocator_, "{}{} {}\n", detail::ChildExtensionPrefix, name, data);
    if (!line) {
        return Result<void>::Failure(line.Error());
    }

    platform::LockGuard lock(gate_);
    for (Command& command : commands_) {
        if (command.Name() == name) {
            command.line = Move(line.Value());
            return Result<void>::Success();
        }
    }

    auto added = commands_.TryEmplaceBack(allocator_);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    added.Value()->line = Move(line.Value());
    added.Value()->nameBytes = name.ByteCount();
    return Result<void>::Success();
}

bool ChildControlSender::TakeLine(String& line) noexcept {
    platform::LockGuard lock(gate_);
    if (commands_.IsEmpty()) {
        return false;
    }

    line = Move(commands_[0].line);
    (void)commands_.TryRemoveAt(0);
    return true;
}

} // namespace rocks
