#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

// build-navigation의 인자다(Docs/Design/Navigation 14.12절). 경로는 명령줄의 글을 가리키므로
// 명령줄보다 오래 쓰지 않는다.
//
// 사용 예:
//   NavigationBuildOptions options(allocator);
//   auto wrong = options.Read(args);
//   if (wrong && !wrong.Value().IsEmpty()) { /* wrong.Value()가 모르는 인자다 */ }
struct NavigationBuildOptions {
    static constexpr StringView Usage =
        "usage: --run=build-navigation [--level=/Game/<folder>/<name>]... [--check]";

    explicit NavigationBuildOptions(Allocator& allocator) noexcept : levels(allocator) {
    }

    // args를 읽는다. 읽지 못한 첫 인자를 돌려준다. 모두 읽었으면 빈 글이다. 오류: 할당 실패.
    Result<StringView> Read(Span<const StringView> args) noexcept;

    // 준 순서의 레벨 경로다. 비면 프로젝트의 모든 레벨이다.
    Array<StringView> levels;
    // 짓거나 저장하지 않고 다시 지어야 할 레벨만 적는다.
    bool isCheck = false;
};

} // namespace rocks::editor
