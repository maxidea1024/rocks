#pragma once

#include "../Private/MeshEditorCommands.h"
#include "StaticMeshViewTestSupport.h"

#include <Core/Move.h>
#include <UiCore/KeyChord.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>

// 정적 메시 창의 보기 명령과 메뉴를 부르는 시험의 공용 재료다(Docs/Design/MeshEditor 16.6절 —
// StaticMeshViewCommandsTests·StaticMeshUvRemovalTests).
namespace static_mesh_view_test {

// 창의 도구가 시험 메시를 읽는 창과 그 명령 목록이다.
struct CommandBench : ViewBench {
    explicit CommandBench(Allocator* sessionAllocator = nullptr) noexcept
        : ViewBench(sessionAllocator), shortcuts(scene.allocator) {
        if (!ready) {
            return;
        }

        ready = false;
        tool.Release();
        auto made = SharedPtr<ui::CommandSet>::TryMake(scene.allocator, scene.allocator);
        if (!Own().Start(Args()) || !made ||
            !editor::DefineMeshEditorCommands(MeshEditorKind::Static, *made.Value())) {
            return;
        }

        commands = Move(made.Value());
        auto madeList = editor::MakeMeshEditorCommandList(scene.allocator, MeshEditorKind::Static,
                                                          commands, shortcuts, Window());
        if (madeList) {
            list = Move(madeList.Value());
            ready = true;
        }
    }

    const SharedPtr<MeshEditorWindow>& Window() noexcept {
        return screen->window->window;
    }

    StaticMeshViewTool& Own() noexcept {
        return *Window()->ViewTool();
    }

    ui::BindingManager shortcuts;
    SharedPtr<ui::CommandSet> commands;
    SharedPtr<ui::CommandList> list;
};

// fill로 채운 메뉴 하나다.
struct FilledMenu {
    FilledMenu(CommandBench& bench, const ui::MenuFill& fill) noexcept
        : allocator(bench.scene.allocator) {
        Allocator* labels = &allocator;
        auto context = SharedPtr<ui::MenuContext>::TryMake(
            allocator, allocator, bench.screen->app,
            ui::MenuLabelFactory::CreateLambda(
                [labels, shaper = bench.scene.shaper](const Text& text,
                                                      const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*labels, shaper, text, style);
                }));
        if (!context) {
            return;
        }

        ui::MenuBuilder builder(context.Value(), nullptr);
        if (!fill.IsBound() || !fill.Execute(builder)) {
            return;
        }

        if (auto made = builder.MakePanel()) {
            panel = made.Value();
        }
    }

    ui::MenuRow* Row(usize index) const noexcept {
        for (usize at = 0; panel && at < panel->ChildCount(); ++at) {
            auto* row = ui::ElementCast<ui::MenuRow>(panel->ChildAt(at));
            if (row != nullptr && index-- == 0) {
                return row;
            }
        }

        return nullptr;
    }

    Allocator& allocator;
    SharedPtr<ui::MenuPanel> panel;
};

} // namespace static_mesh_view_test
