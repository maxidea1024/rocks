#pragma once

#include <Base/Types.h>
#include <Config/CVarCommand.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

// 치트 명령·객체 콘솔이 함께 쓰는 콘솔 출력·객체 지정 도구다
// (Docs/Design/CVarSystem/24-CheatSetDesign.ko.md 24.4·24.5절). World 모듈 안에서만 쓴다.
namespace rocks {

class ObjectRegistry;

namespace cheat_console {

// 치트 허용 상태가 꺼졌을 때의 사유다(핸들 명령과 같은 문구 — 24.4절 1단계).
inline constexpr StringView CheatsDisabledProblem =
    "is a cheat and cheats are disabled (cheat.enabled is false)";

constexpr bool IsSpace(char letter) noexcept {
    return letter == ' ' || letter == '\t' || letter == '\r' || letter == '\n';
}

inline StringView ToView(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

// 형식 문자열 한 줄(끝에 줄바꿈)을 그 입력의 콘솔 출력에 쓴다. 오류: 할당 실패, sink 쓰기 실패.
template <class... Args>
Result<void> WriteLine(const cvar::CommandContext& context, Allocator& allocator,
                       const char* format, const Args&... args) noexcept {
    StringBuilder<256> line(allocator);
    static_cast<void>(line.TryAppendFormat(format, args...));
    static_cast<void>(line.TryAppend("\n"));
    if (auto status = line.Status(); !status) {
        return status;
    }

    return context.Write(line.View());
}

// 객체 지정 텍스트(24.5절 CV8-D4)를 그 Registry의 handle로 푼다. 형식:
// - `#<slot>:<generation>`: handle 그대로(살아 있거나 파괴 요청된 객체).
// - `<outermost 이름>`: Outer 없는 이름 있는 객체(FindChild(null, 이름)).
// - `<outermost 이름>:<경로>`: FindObject(outermost, 경로)(빈 경로는 대표 자식).
// 오류: 없거나 사라졌거나 형식이 틀리면 NotFound, 그 밖의 Registry 오류(WrongThread·Busy 등).
Result<ObjectHandle> FindConsoleObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                                       StringView text) noexcept;

// object의 이름 지정(`<outermost 이름>` 또는 `<outermost 이름>:<경로>`)을 out 뒤에 붙인다.
// FindConsoleObject로 다시 풀어 같은 객체가 나올 때만 쓰고, 아니면(이름 없는 outermost, 이름 없는
// 중간 객체 등) `-`를 쓴다. 오류: 할당 실패.
Result<void> AppendConsoleDesignation(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle object, Allocator& allocator,
                                      String& out) noexcept;

} // namespace cheat_console

} // namespace rocks
