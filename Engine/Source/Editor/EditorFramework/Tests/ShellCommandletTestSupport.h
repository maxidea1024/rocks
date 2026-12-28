#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

// 셸 명령 시험이 함께 쓰는 출력 받이다(Docs/Design/RocksStrata 55.5절).
namespace rocks::shell_commandlet_test {

// 명령의 출력을 모은다.
struct CommandletCapture {
    explicit CommandletCapture(Allocator& allocator) noexcept
        : out(allocator), err(allocator), output{&CommandletCapture::Write, this} {
    }

    CommandletCapture(const CommandletCapture&) = delete;
    CommandletCapture& operator=(const CommandletCapture&) = delete;

    static Result<void> Write(void* context, CommandletStream stream, StringView text) noexcept {
        auto& capture = *static_cast<CommandletCapture*>(context);
        return (stream == CommandletStream::Error ? capture.err : capture.out).TryAppend(text);
    }

    void Clear() noexcept {
        out.Clear();
        err.Clear();
    }

    String out;
    String err;
    CommandletOutput output;
};

} // namespace rocks::shell_commandlet_test
