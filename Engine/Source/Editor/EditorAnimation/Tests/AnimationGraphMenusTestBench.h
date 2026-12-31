#pragma once

#include "AnimationBlendWindowTestBench.h"
#include "AnimationEditsTestSupport.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorFramework/Menus/MenuFillContext.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/AssetEditorMenuContext.h>
#include <EditorViewport/EditorPreviewViewport.h>
#include <Localization/Loc.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <ToolElements/ToolBars/ToolBarBuilder.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiFramework/Menus/MenuContext.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Text/PlainLabel.h>

#include <Base/InitializerList.h>

// 그래프 창의 툴바와 메뉴를 여는 시험이 함께 쓰는 장면이다. Base는 GraphPreviewBench나 거기서 나온
// 것이다.
namespace rocks::editor::animation_graph_editor_test_support {

// 메뉴의 host와 메뉴를 채우는 화면이 있는 창이다.
template <class Base>
struct GraphMenusBench : Base {
    // 셸처럼 두 툴바의 메뉴를 등록한다. 편집기의 항목은 먼저 더해져 있다.
    bool RegisterHost() noexcept {
        auto made = this->menus.CreateOwner("Test.Host", {});
        if (!made) {
            return false;
        }

        host_ = Move(made.Value());
        return this->menus.RegisterMenu(host_, AnimationGraphEditorToolBarName,
                                        {.kind = MenuKind::ToolBar}) &&
               this->menus.RegisterMenu(host_, EditorPreviewToolbarMenuName,
                                        {.kind = MenuKind::ToolBar}) &&
               this->menus.AddEntry(
                   host_, EditorPreviewToolbarMenuName, EditorPreviewToolbarViewSection,
                   {.kind = MenuEntryKind::Action,
                    .name = "Show",
                    .label = Text(Invariant("Show")),
                    .action = {.execute = Delegate<void()>::CreateLambda([]() noexcept {})}});
    }

    template <class Context>
    SharedPtr<ui::ToolBar> MakeBar(StringView menu, Context& context) noexcept {
        MenuFillContext fill;
        ui::ToolBarBuilder builder(this->screen.allocator, this->screen.MakeShaper(), {},
                                   ui::ToolBarKind::Slim);
        if (!fill.Add(context) || !this->menus.FillToolBar(menu, builder, fill)) {
            return {};
        }

        auto made = builder.MakeToolBar();
        return made ? made.Value() : SharedPtr<ui::ToolBar>();
    }

    SharedPtr<ui::ToolBar> WindowBar() noexcept {
        AssetEditorMenuContext context{.docks = this->content.docks.Get()};
        return MakeBar(AnimationGraphEditorToolBarName, context);
    }

    SharedPtr<ui::ToolBar> ViewportBar(EditorPreviewViewport* viewport) noexcept {
        EditorPreviewViewportContext context{.viewport = viewport};
        return MakeBar(EditorPreviewToolbarMenuName, context);
    }

    // fill이 채운 메뉴다. 만들지 못하면 비었다.
    SharedPtr<ui::Element> MakeMenu(const ui::MenuFill& fill) noexcept {
        auto context = SharedPtr<ui::MenuContext>::TryMake(
            this->screen.allocator, this->screen.allocator, this->screen.app,
            ui::MenuLabelFactory::CreateLambda(
                [memory = &this->screen.allocator, shaper = this->screen.MakeShaper()](
                    const Text& text, const ui::FontStyle& style) noexcept {
                    return ui::MakeStyledLabel(*memory, shaper, text, style);
                }));
        if (!context || !fill.IsBound()) {
            return {};
        }

        ui::MenuBuilder builder(context.Value(), nullptr);
        if (!fill.Execute(builder)) {
            return {};
        }

        auto panel = builder.MakePanel();
        return panel ? SharedPtr<ui::Element>(panel.Value()) : SharedPtr<ui::Element>();
    }

private:
    MenuOwnerToken host_;
};

// index번째 콤보 블록이다. 없으면 null이다.
inline const ui::ToolBarBlock* ComboOf(const ui::ToolBar& bar, usize index) noexcept {
    for (usize at = 0; at < bar.BlockCount(); ++at) {
        const ui::ToolBarBlock* const block = bar.BlockAt(at);
        if (block != nullptr && block->kind == ui::ToolBarBlockKind::ComboButton && block->fill &&
            index-- == 0) {
            return block;
        }
    }

    return nullptr;
}

// 글이 label인 콤보 블록이다. 없으면 null이다.
inline const ui::ToolBarBlock* ComboNamed(const ui::ToolBar& bar, StringView label) noexcept {
    const ui::ToolBarBlock* block = nullptr;
    for (usize index = 0; (block = ComboOf(bar, index)) != nullptr; ++index) {
        if (animation_edits_test_support::ShowsAs(block->label, label)) {
            return block;
        }
    }

    return nullptr;
}

inline ui::MenuRow* RowOf(const SharedPtr<ui::Element>& menu, StringView label) noexcept {
    return animation_blend_window_test_support::BlendWindowBench::FindRow(menu.Get(), label);
}

} // namespace rocks::editor::animation_graph_editor_test_support
