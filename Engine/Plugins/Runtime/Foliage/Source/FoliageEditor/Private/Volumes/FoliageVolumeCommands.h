#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <EditorFramework/Shell/ShellExtensionToken.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class FoliageEditorWorldService;

namespace editor {

class EditorCommands;
class ShellExtensions;

} // namespace editor

namespace ui {

class CommandList;
class CommandSet;

} // namespace ui

// 고른 식생 볼륨을 다시 뿌리고 지우는 명령이다(Docs/Design/Foliage 13.9절). 식생 모드가 아니어도
// 주 창에서 듣는다. 처음에는 단축키가 없다.
//
// 사용 예(모듈 Startup과 Shutdown):
//   volumeCommands_.Register(shell->Extensions(), shell->Commands(), commandSet_, service_, lease);
//   ...
//   volumeCommands_.Release();
//
// 수명: 준 것보다 먼저 Release하거나 부순다. UI 스레드 전용이다.
class FoliageVolumeCommands {
public:
    FoliageVolumeCommands() noexcept = default;
    ~FoliageVolumeCommands() noexcept;

    FoliageVolumeCommands(const FoliageVolumeCommands&) = delete;
    FoliageVolumeCommands& operator=(const FoliageVolumeCommands&) = delete;

    // set은 DefineFoliageEditCommands가 채운 것이다. 오류: 두 번 AlreadyExists, CommandList::Map과
    // ShellExtensions::RegisterWindowCommands의 오류.
    Result<void> Register(editor::ShellExtensions& extensions, editor::EditorCommands& commands,
                          const ui::CommandSet& set, FoliageEditorWorldService& service,
                          ModuleLease lease) noexcept;
    // 두 번 불러도 된다.
    void Release() noexcept;

    // 등록한 명령이다. 등록하지 않았으면 null이다.
    const ui::CommandList* Commands() const noexcept {
        return list_.Get();
    }

private:
    SharedPtr<ui::CommandList> list_;
    editor::ShellExtensionToken token_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
