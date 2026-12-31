#pragma once

// 식생 모드의 패널을 만든 편집기 장면이다(Docs/Design/Foliage 11.11절, 11.14절 FL3a6).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../../../../../Source/Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/Details/FoliageTypeLayouts.h"
#include "../Private/Panel/FoliageDetailsPane.h"
#include "../Private/Panel/FoliageEditorPanel.h"
#include "../Private/Panel/FoliagePanelText.h"
#include "../Private/Panel/FoliageToolOptions.h"
#include "../Private/Panel/FoliageTypesArea.h"
#include "FoliageModeTestSupport.h"

#include <Base/InitializerList.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/ShellContentSaving.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Localization/TextContext.h>
#include <ToolElements/Controls/NoticeBox.h>
#include <ToolElements/ToolBars/ToolBar.h>
#include <ToolElements/ToolBars/ToolBarBlock.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/SpinBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/ExpandableArea.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Text/TextLabel.h>

namespace rocks::test::foliage_panel_support {

using namespace rocks::test::foliage_mode_support;

inline constexpr uint32 PanelUser = 0;

inline bool SaysText(const Text& text, StringView expected) noexcept {
    SourceTextContextProvider source;
    auto shown = ResolveText(text, source.Acquire());
    return shown && shown.Value().value.View() == expected;
}

// 부모까지 모두 보이는지다.
inline bool IsShown(const ui::Element* element) noexcept {
    for (; element != nullptr; element = element->Parent()) {
        if (element->GetVisibility() == ui::Visibility::Collapsed) {
            return false;
        }
    }

    return true;
}

// 확인 키로 누른다.
inline void PressKey(ui::Element& element) noexcept {
    input::InputEvent event;
    event.key = input::Key::Space;
    for (const auto type : {input::InputEventType::KeyDown, input::InputEventType::KeyUp}) {
        event.type = type;
        (void)element.OnKeyEvent(
            {.user = PanelUser, .input = event, .action = ui::NavigationAction::Accept});
    }
}

// 수 칸에 text를 쳐서 초점을 잃으며 확정한다.
inline bool TypeNumber(ui::NumericEntryBox& box, StringView text) noexcept {
    ui::SpinBox* const spin = box.Spin();
    if (spin == nullptr || spin->Editor() == nullptr) {
        return false;
    }

    input::InputEvent event;
    event.type = input::InputEventType::KeyDown;
    event.key = input::Key::Enter;
    (void)spin->OnKeyEvent({.user = PanelUser, .input = event});
    spin->Editor()->OnFocusReceived(PanelUser);
    const bool isTyped = spin->Editor()->SetText(text).IsOk();
    spin->Editor()->OnFocusLost(PanelUser);
    return isTyped;
}

struct PanelScene : ModeScene {
    explicit PanelScene(AssetEnv& env) noexcept
        : ModeScene(env), allocator(env.allocator), editors(env.allocator),
          classLayouts(env.allocator) {
        REQUIRE(typeLayouts.Register(classLayouts, service, notifications));
    }

    ~PanelScene() {
        panel = {};
    }

    // 켜진 모드의 패널을 만들어 viewport 옆에 붙인다. 시험에는 모듈이 없어 세부 정보의 값 칸은
    // 장면의 것을 준다.
    bool Open() noexcept {
        auto madeShaper =
            SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        if (!madeShaper || !Mode()->HasPanel() ||
            (!hasEditors && !editor::RegisterDefaultValueEditors(editors))) {
            return false;
        }

        hasEditors = true;
        shaper = madeShaper.Value();
        auto made = SharedPtr<FoliageEditorPanel>::TryMake(allocator, allocator, shaper);
        const FoliagePaletteServices palette{.shaper = shaper,
                                             .assets = &level.base.session,
                                             .saving = saving,
                                             .commands = &commands};
        if (!made ||
            !made.Value()->Initialize({.mode = Mode(),
                                       .modes = &modes,
                                       .services = palette,
                                       .details = {.editors = &editors,
                                                   .layouts = &classLayouts,
                                                   .notifications = &notifications,
                                                   .assets = {.assets = &level.base.session}}}) ||
            !view->Parent()->TryAddChild(made.Value())) {
            return false;
        }

        panel = made.Value();
        return Show();
    }

    // 화면 한 프레임이다. 미룬 맞춤과 묶인 상태가 여기서 돈다.
    bool Show() noexcept {
        Panel().FlushPending();
        if (FoliageDetailsPane* const details = Panel().Types()->Details(); details != nullptr) {
            details->Inspector()->FlushPending();
        }

        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(ModeViewport, {}), 1).IsOk();
    }

    FoliageEditorPanel& Panel() noexcept {
        return static_cast<FoliageEditorPanel&>(*panel);
    }

    FoliageToolOptions& Options() noexcept {
        return *Panel().Options();
    }

    const FoliageToolValues& Values() noexcept {
        return Mode()->Session().Values();
    }

    // 이름이 name인 도구 단추다.
    const ui::ToolBarBlock& Button(StringView name) noexcept {
        ui::WrapStack& row = *Panel().Tools();
        for (usize bar = 0; bar < row.ChildCount(); ++bar) {
            const auto& tools = static_cast<const ui::ToolBar&>(*row.ChildAt(bar));
            for (usize index = 0; index < tools.BlockCount(); ++index) {
                if (SaysText(tools.BlockAt(index)->label, name)) {
                    return *tools.BlockAt(index);
                }
            }
        }

        platform::Fatal("There is no such foliage button");
    }

    bool CanPress(StringView name) noexcept {
        return Button(name).canExecute.Execute();
    }

    bool IsChecked(StringView name) noexcept {
        return Button(name).isChecked.Execute();
    }

    // 도구 단추를 누르고 화면을 맞춘다.
    bool PressTool(StringView name) noexcept {
        return CanPress(name) && Button(name).execute.ExecuteIfBound() && Show();
    }

    Allocator& allocator;
    // 팔레트의 저장이다. Open 전에 준다.
    editor::ShellContentSaving* saving = nullptr;
    SharedPtr<ui::TextShaper> shaper;
    editor::InspectorValueEditors editors;
    bool hasEditors = false;
    editor::EditorNotifications notifications;
    editor::InspectorClassLayouts classLayouts;
    FoliageTypeLayouts typeLayouts;
    SharedPtr<ui::Element> panel;
};

} // namespace rocks::test::foliage_panel_support
#endif
