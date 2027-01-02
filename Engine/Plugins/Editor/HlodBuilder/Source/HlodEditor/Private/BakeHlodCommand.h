#pragma once

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks {

struct BakeHlodInputs;

namespace editor {

struct ShellCommandletContext;

} // namespace editor

inline constexpr StringView BakeHlodCommandName = "bake-hlod";

// bake-hlod의 종료 코드다(Docs/Design/Hlod 3.7절). 0, 1, 2는 `--run=` 명령의 공통 뜻이고, 멈추면
// CommandletCancelledExitCode다.
inline constexpr int32 BakeHlodRefused = 1;
inline constexpr int32 BakeHlodMisused = 2;
inline constexpr int32 BakeHlodBakeFailed = 3;
inline constexpr int32 BakeHlodSaveFailed = 4;
// --check가 달라질 것을 찾았다.
inline constexpr int32 BakeHlodOutOfDate = 5;

// 저장된 레벨 하나의 HLOD를 굽고 게시한다. 오류: 할당 실패, 출력 실패.
//
// 사용 예:
//   auto code = RunBakeHlodCommand(inputs, context, args);
Result<int32> RunBakeHlodCommand(const BakeHlodInputs& inputs,
                                 editor::ShellCommandletContext& context,
                                 Span<const StringView> args) noexcept;

} // namespace rocks
