#pragma once

#include "../Private/Rig/IkRigBoneSource.h"
#include "../Private/Rig/IkRigState.h"
#include "AnimationBlendWindowTestBench.h"
#include "IkRigMeshTestSupport.h"
#include "InspectorRowsTestSupport.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>
#include <UiCore/Geometry.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>

// IK Rig 창의 목록 탭을 화면에 놓고 누르는 장면이다(Docs/Design/IkRig 6.15절).
namespace rocks::editor::ik_rig_lists_test_support {

using namespace ik_rig_edits_test_support;
using namespace inspector_rows_test_support;
using animation_blend_grid_test_support::GridBenchBase;
using animation_blend_window_test_support::BlendWindowBench;

// 메시가 있는 rig와 그 상태다. 파생 장면이 탭의 내용을 만들어 화면에 놓는다.
struct RigListsBench {
    RigListsBench() noexcept
        : rigEdits(rig.Args()), state(rig.env.allocator, TextContextSnapshot::Source()) {
        screen.size = {700, 500};
        auto source = SharedPtr<IkRigBoneSource>::TryMake(screen.allocator, screen.allocator);
        ready = rig.ready && source && UseRigMesh(rig, MannequinBones) &&
                state.Start(rig.Args()).IsOk();
        if (source) {
            bones = source.Value();
        }
    }

    // 창이 탭보다 먼저 하는 일이다.
    void UpdateState() noexcept {
        (void)state.Update();
        bones->Show(state.Mesh());
    }

    static Vec2 CenterOf(const ui::Element& element) noexcept {
        const ui::Geometry& geometry = element.GetGeometry();
        return geometry.render.Apply(geometry.size * 0.5f);
    }

    // 메뉴를 열고 text인 항목을 실행한다. 메뉴나 항목이 꺼졌거나 없으면 거짓이다.
    bool Choose(ui::MenuAnchor* menu, StringView text) noexcept {
        if (menu == nullptr || !IsUsable(*menu) || (!menu->IsOpen() && !menu->Open()) ||
            !screen.Paint()) {
            return false;
        }

        ui::MenuRow* const row = BlendWindowBench::FindRow(menu->MenuContent(), text);
        const bool isEnabled = row != nullptr && row->IsEnabled();
        if (isEnabled) {
            row->Invoke();
        }

        menu->Close();
        return screen.Paint() && isEnabled;
    }

    bool Press(input::Key key) noexcept {
        return screen.Key(key) && screen.Key(key, false);
    }

    RigBench rig;
    GridBenchBase screen;
    IkRigEdits rigEdits;
    IkRigState state;
    SharedPtr<IkRigBoneSource> bones;
    bool ready = false;
};

} // namespace rocks::editor::ik_rig_lists_test_support
