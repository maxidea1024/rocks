#pragma once

#include "TerrainCommandUsage.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Commandlet/Commandlet.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>

namespace rocks {

class Text;

// 지형 명령의 출력과 종료 코드다(Docs/Design/Terrain 8.9.8절 명령줄). 줄마다 명령 이름으로
// 시작하고, 까닭은 표준 오류에 한 줄로 쓴다. 돌려주는 값은 그대로 명령의 결과가 된다. 오류는 출력
// 실패와 할당 실패다.
//
// 사용 예:
//   const TerrainCommandReport report(context, "terrain-export");
//   if (levels.IsReadOnly()) { return report.Failed("the level {} is read-only", path); }
class TerrainCommandReport final {
public:
    static constexpr int32 Success = 0;
    static constexpr int32 Failure = 1;
    static constexpr int32 WrongUsage = 2;

    // context와 command는 이 객체보다 오래 산다.
    TerrainCommandReport(editor::ShellCommandletContext& context, StringView command) noexcept
        : TerrainCommandReport(context.allocator, context.output, command) {
    }

    // 명령줄이 아닌 곳(콘솔 명령 — 17.7절)의 출력이다. allocator, output의 context, command는 이
    // 객체보다 오래 산다.
    TerrainCommandReport(Allocator& allocator, const CommandletOutput& output,
                         StringView command) noexcept
        : allocator_(allocator), output_(output), command_(command) {
    }

    StringView Command() const noexcept {
        return command_;
    }

    // 한 줄을 쓴다. format은 명령 이름과 줄바꿈을 뺀 글이다.
    template <typename... Args>
    Result<void> Line(CommandletStream stream, StringView format,
                      const Args&... args) const noexcept {
        constexpr usize LineBytes = 256;
        StringBuilder<LineBytes> line(allocator_);
        auto made = line.TryAppendFormat("{}: ", command_);
        if (made) {
            made = line.TryAppendFormat(format, args...);
        }

        if (made) {
            made = line.TryAppend("\n");
        }

        return made ? output_.write(output_.context, stream, line.View()) : Move(made);
    }

    // 결과를 표준 출력에 쓰고 성공으로 끝낸다.
    template <typename... Args>
    Result<int32> Done(StringView format, const Args&... args) const noexcept {
        return Ended(Line(CommandletStream::Output, format, args...), Success);
    }

    // 까닭을 표준 오류에 쓰고 실패로 끝낸다.
    template <typename... Args>
    Result<int32> Failed(StringView format, const Args&... args) const noexcept {
        return Ended(Line(CommandletStream::Error, format, args...), Failure);
    }

    // 화면에 보이는 글이 까닭이다. 원문(영어)으로 쓴다.
    Result<int32> FailedText(const Text& text) const noexcept;
    // 멈추지 않고 알린다.
    Result<void> NoteText(const Text& text) const noexcept;

    // 틀린 인자와 사용법을 쓰고 사용법 오류로 끝낸다.
    Result<int32> Misused(const TerrainCommandUsage& wrong, StringView usage) const noexcept;

private:
    static Result<int32> Ended(Result<void>&& printed, int32 code) noexcept {
        return printed ? Result<int32>::Success(code) : Result<int32>::Failure(printed.Error());
    }

    Allocator& allocator_;
    CommandletOutput output_;
    StringView command_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
