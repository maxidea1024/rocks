#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <TestSupport/Test.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>
#include <UiCore/Element.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Menus/MenuRow.h>
#include <UiFramework/Popups/MenuAnchor.h>
#include <UiFramework/Text/TextLabel.h>

#include "TerrainPaintLayersTestSupport.h"
#include "TerrainPanelTestSupport.h"

namespace rocks::test::terrain_editor::layer_rows_support {

using namespace paint_layers_support;
using namespace panel_support;

// 패널의 layer 목록 하나(Target Layers나 Edit Layers)를 화면에 붙이고 줄과 메뉴를 실제 입력으로
// 다루는 장면이다.
struct LayerRowsScene : PanelSceneOf<LayersScene> {
    using PanelSceneOf::PanelSceneOf;

    ~LayerRowsScene() {
        app.SetRoot({});
        list.Reset();
        header.Reset();
        host.Reset();
    }

    // 지금 도구의 헤더 줄과 목록 줄의 칸을 새로 만들어 화면에 붙인다.
    bool ShowRows(StringView headerTag, StringView listTag) noexcept {
        header = MakeCell(headerTag);
        list = MakeCell(listTag);
        return header && list && host->TryAddChild(header) && host->TryAddChild(list) && Frame();
    }

    bool Frame() noexcept {
        clock.Advance(1.0 / 60.0);
        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(ModeTestViewport, {}), 1).IsOk();
    }

    // 할 일을 끝내고 화면을 두 번 그린다. 이름 고치기는 배치된 다음 프레임에 시작한다.
    bool Show() noexcept {
        return Update() && Frame() && Frame();
    }

    StringView HeaderText() noexcept {
        auto* label = Part<ui::TextLabel>(header);
        CHECK(label != nullptr);
        return label != nullptr ? label->GetText() : StringView();
    }

    // anchor의 메뉴를 열어 text 줄을 고른다. 켜진 줄이 없으면 거짓이다.
    bool Choose(ui::MenuAnchor& anchor, StringView text) noexcept {
        if (!anchor.IsOpen() && !anchor.Open()) {
            return false;
        }

        ui::MenuRow* row = MenuRowOf(anchor, text);
        const bool isEnabled = row != nullptr && row->IsEnabled();
        if (isEnabled) {
            row->Invoke();
        }

        anchor.Close();
        return isEnabled && Show();
    }

    static ui::MenuRow* MenuRowOf(ui::MenuAnchor& anchor, StringView text) noexcept {
        for (usize index = 0;; ++index) {
            usize skip = index;
            ui::MenuRow* row = FindPart<ui::MenuRow>(anchor.MenuContent(), skip);
            if (row == nullptr || row->LabelText() == text) {
                return row;
            }
        }
    }

    // element의 가운데를 가리키는 포인터다.
    static ui::PointerEvent PointerAt(const ui::Element& element, ui::PointerEventType type,
                                      input::MouseButton button) noexcept {
        ui::PointerEvent event;
        event.type = type;
        event.button = button;
        const ui::Geometry& geometry = element.GetGeometry();
        event.position = geometry.render.Apply(geometry.size * 0.5f);
        return event;
    }

    // 줄 가운데를 누르고 뗀다.
    static void Click(ui::Element& row, input::MouseButton button) noexcept {
        CHECK(row.OnPointerEvent(PointerAt(row, ui::PointerEventType::Down, button)).handled);
        CHECK(row.OnPointerEvent(PointerAt(row, ui::PointerEventType::Up, button)).handled);
    }

    // from 줄을 끌어 to 줄 위에 둔다. 놓지는 않는다.
    static ui::DragEvent DragOver(ui::Element& from, ui::Element& to) noexcept {
        ui::DragEvent event;
        event.pointer = PointerAt(from, ui::PointerEventType::Down, input::MouseButton::Left);
        CHECK(from.OnPointerEvent(event.pointer).detectDrag);
        event.operation = from.OnDragDetected(event.pointer).beginDrag;
        CHECK(event.operation);
        CHECK(to.OnDragOver(event) == ui::DragOverReply::Accept);
        return event;
    }

    // 이름 칸에 text를 쳐서 확정한다.
    bool TypeName(ui::InlineEditableText& name, StringView text) noexcept {
        if (!name.IsInEditMode() || !name.Box()->Editor().SetText(text)) {
            return false;
        }

        input::InputEvent event;
        event.type = input::InputEventType::KeyDown;
        event.key = input::Key::Enter;
        (void)name.Box()->Editor().OnKeyEvent({.user = PanelTestUser, .input = event});
        return Show();
    }

    SharedPtr<ui::Element> header;
    SharedPtr<ui::Element> list;
};

} // namespace rocks::test::terrain_editor::layer_rows_support

#endif // ROCKS_WITH_EDITOR_DATA
