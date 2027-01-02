#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::editor {

struct ShellCommandletContext;

inline constexpr StringView NavigationBuildCommandName = "build-navigation";

// 레벨들의 navmesh를 한꺼번에 다시 지어 저장하는 셸 명령이다(Docs/Design/Navigation 14.12절).
// 메시를 읽어야 하므로 needsScene으로 등록한다. 한 레벨이 실패해도 나머지를 계속한다.
//
// 성공 값은 종료 코드다: 0(모두 됨), 1(실패한 레벨이 있음, --check에서는 다시 지을 레벨이 있음),
// 2(틀린 인자). 오류: 출력 실패, 할당 실패.
//
// 사용 예: RocksStrata <프로젝트> --run=build-navigation --level=/Game/Maps/Alps
Result<int32> RunNavigationBuildCommand(ShellCommandletContext& context,
                                        Span<const StringView> args) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
