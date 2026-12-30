#pragma once

#include <Core/Commandlet/Commandlet.h>
#include <Core/Result.h>
#include <EditorShellApi/ShellCommandletArgs.h>

namespace rocks::editor {

class EditorNotifications;
class EditorWorldServices;
class ShellExtensions;

// 기능 모듈의 명령 하나를 창 없이 돌린다(Docs/Design/RocksStrata 55.3절). 창을 띄우는 셸과 같은
// 재료로 에셋 세션과 레벨 세션을 열어 명령에 주고, 끝나면 열린 레벨을 버리고 닫는다. 결과와 오류는
// EditorShell::RunCommandlet과 같다. notifications에는 창이 없어 알림이 뜨지 않는다(까닭은 로그에
// 남는다).
Result<int32> RunShellCommandlet(const ShellCommandletArgs& args, CommandletOutput& output,
                                 ShellExtensions& extensions, EditorNotifications& notifications,
                                 EditorWorldServices& worldServices) noexcept;

} // namespace rocks::editor
