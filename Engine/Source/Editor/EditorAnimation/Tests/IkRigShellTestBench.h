#pragma once

#include "../Private/Preview/AnimationSkeletonPreferences.h"
#include "../Private/Rig/IkRigRegistration.h"
#include "AnimationEditorShellTestBench.h"
#include "IkRigEditsTestBench.h"

#include <EditorBackend/GraphEditing/GraphEditing.h>

// 등록을 거쳐 IK Rig 창을 여는 시험들이 함께 쓰는 셸이다.
namespace rocks::editor::ik_rig_shell_test_support {

using namespace animation_editor_shell_test_support;
using namespace ik_rig_edits_test_support;

// viewport와 그 모듈 없이 여는 창이다.
struct RigShell : EditorShellBench<RigBench, RigId> {
    RigShell() noexcept
        : graphs(screen.allocator, *assets.editing, assets.documents),
          registration(screen.allocator) {
        ready = ready && registration.Register(Shell(), {});
    }

    IkRigRegistration::Shell Shell() noexcept {
        return {.extensions = extensions,
                .kinds = kinds,
                .commands = shell.commands,
                .menus = menus,
                .notifications = notifications,
                .skeletons = preferences,
                .platform = BlendWindowBench::Clipboard()};
    }

    AssetEditorArgs Args() noexcept {
        AssetEditorArgs args = EditorArgs();
        args.graphs = &graphs;
        return args;
    }

    AnimationSkeletonPreferences preferences;
    GraphEditing graphs;
    IkRigRegistration registration;
};

} // namespace rocks::editor::ik_rig_shell_test_support
