#pragma once

#include "../Private/Details/AnimationNamePicker.h"
#include "../Private/Events/AnimationEventCommands.h"
#include "../Private/Events/AnimationEventText.h"
#include "AnimationCompositionCommandsTestBench.h"

#include <Animation/ClipSource.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <EditorFramework/Commands/GenericCommandIds.h>
#include <UiFramework/Controls/SpinBox.h>

// 이벤트의 명령, 메뉴, 속성 시험이 함께 쓰는 장면이다(Docs/Design/AnimationComposition
// 13.16.7·13.16.8절).
namespace rocks::editor::animation_event_commands_test_support {

using namespace animation_composition_commands_test_support;

// 트랙 Combat와 Sounds가 있다. 시간의 순서로 Combat의 Hit(1.5초), Sounds의 구간 Swing(1.75–2초)과
// Step(2.25초, 즉시)이다. 컴포지션은 2.5초다.
struct EventCommandsBench : CommandsBench {
    EventCommandsBench() noexcept {
        ready = ready && assets.Modify([this](AnimationComposition& composition) noexcept {
            ClipEvent swing;
            swing.name = assets.N("Swing");
            swing.time = 1.75f;
            swing.duration = 0.25f;
            swing.track = 1;
            swing.linkMethod = AnimationLinkMethod::Relative;
            swing.linkSlot = assets.N("UpperBody");
            ClipEvent step;
            step.name = assets.N("Step");
            step.time = 2.25f;
            step.track = 1;
            step.immediate = true;
            return composition.eventTracks.TryPushBack(assets.N("Sounds")).IsOk() &&
                   composition.events.TryPushBack(Move(swing)).IsOk() &&
                   composition.events.TryPushBack(Move(step)).IsOk();
        }) && Refresh();
        steps = ready ? Steps() : 0;
    }

    AnimationEventCommands& Commands() const noexcept {
        return *commands->Events();
    }

    Span<const ClipEvent> List() noexcept {
        return Draft().Events().Events();
    }

    Span<const Name> Tracks() noexcept {
        return Draft().Events().Tracks();
    }

    uint32 Number(uint32 event) noexcept {
        (void)assets.edits.Revision();
        return assets.edits.EventNumber(event);
    }

    uint32 TrackNumber(uint32 track) noexcept {
        (void)assets.edits.Revision();
        return assets.edits.EventTrackNumber(track);
    }

    // 고른 이벤트가 하나이고 그것이 이 값인지다.
    bool PicksEvent(StringView name, double time, int32 track, double tolerance = 1.0e-5) noexcept {
        for (uint32 index = 0; index < List().Size(); ++index) {
            const ClipEvent& event = List()[index];
            if (Picks(Event(index))) {
                return event.name == assets.N(name) && event.track == track &&
                       math::Abs(static_cast<double>(event.time) - time) <= tolerance;
            }
        }

        return false;
    }

    // 이 글을 클립보드에 두고 붙인다.
    bool PasteText(StringView text) noexcept {
        if (!TestClipboard::Write(text)) {
            return false;
        }

        commands->Run(GenericPasteCommand, false);
        return view == nullptr || Refresh();
    }

    // event를 source의 것으로 클립보드에 둔다.
    bool PutOnClipboard(AssetId source, std::initializer_list<const ClipEvent*> events) noexcept {
        AnimationCopiedEvents copied(screen.allocator);
        copied.source = source;
        for (const ClipEvent* const event : events) {
            auto copy = CloneClipEvent(*event, screen.allocator);
            if (!copy || !copied.events.TryPushBack(Move(copy.Value()))) {
                return false;
            }
        }

        StringBuilder<> text(screen.allocator);
        return WriteAnimationEventText(assets.Packages(), copied, text) &&
               TestClipboard::Write(text.View());
    }

    bool SelectAnd(ui::TrackItemId first, ui::TrackItemId second = ui::TrackItemId::None) noexcept {
        return Select(first, second) && OpenMenu(PlaceOf(first));
    }

    // 메뉴의 field번째 숫자 칸에 text를 친다.
    bool TypeField(usize field, StringView text) noexcept {
        auto* const box = Find<ui::SpinBox>(Menu().MenuContent(), field);
        if (box == nullptr) {
            return false;
        }

        const ui::Geometry& geometry = box->GetGeometry();
        return screen.Click(geometry.render.Apply(geometry.size * 0.5f)) && box->IsEditing() &&
               Type(text);
    }

    // 하위 메뉴 row를 열고 그 안의 이름 목록을 찾는다.
    AnimationNamePicker* OpenPicker(StringView row) noexcept {
        ui::MenuRow* const found = Row(row);
        if (found == nullptr || !found->IsEnabled() || !found->HasSubMenu() ||
            !found->OpenSubMenuFocused(0) || !screen.Paint()) {
            return nullptr;
        }

        return Find<AnimationNamePicker>(view->Parent());
    }

    usize steps = 0;
};

} // namespace rocks::editor::animation_event_commands_test_support
