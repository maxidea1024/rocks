#pragma once

#include "../Private/Members/SoundGraphMemberDragOperation.h"
#include "../Private/Members/SoundGraphMemberRow.h"
#include "../Private/Members/SoundGraphMembersView.h"
#include "SoundGraphEditorTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Text/String.h>
#include <GraphView/GraphCanvasClipboard.h>
#include <ToolElements/Controls/InlineEditableText.h>
#include <UiCore/DragEvent.h>

// Members 탭이 있는 SoundGraph 창 장면이다(Docs/Design/AudioSystem 3.60a.7절). Members 시험과
// Details 시험이 함께 쓴다.
#if ROCKS_WITH_EDITOR_DATA

namespace rocks::sound_graph_editor_test {

using editor::NoSoundGraphMemberKey;
using editor::SoundGraphMemberDragOperation;
using editor::SoundGraphMembersModel;
using editor::SoundGraphMembersView;
using soundgraph::SoundDocumentRole;
using soundgraph::SoundGraphMemberKind;

inline constexpr SoundGraphMemberKind Kinds[] = {
    SoundGraphMemberKind::Input, SoundGraphMemberKind::Output, SoundGraphMemberKind::Variable};
inline constexpr usize ClipboardCapacity = 64 * 1024;

// 메모리 클립보드다(함수가 함수 포인터라 정적 버퍼다). 다른 시험 프로세스의 OS 클립보드와
// 섞이지 않는다.
inline char ClipboardBytes[ClipboardCapacity];
inline usize ClipboardSize = 0;

inline Result<void> ReadMemory(String& output) noexcept {
    output.Clear();
    return output.TryAppend(StringView(ClipboardBytes, ClipboardSize));
}

inline Result<void> WriteMemory(StringView text) noexcept {
    if (text.ByteCount() > ClipboardCapacity) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize at = 0; at < text.ByteCount(); ++at) {
        ClipboardBytes[at] = text.Data()[at];
    }

    ClipboardSize = text.ByteCount();
    return Result<void>::Success();
}

// Members 탭을 연 창이다.
struct MembersScene : WindowScene {
    using WindowScene::WindowScene;

    bool OpenMembers(StringView path, TypeId type = ObjectTypeIdOf<SoundGraph>()) noexcept {
        if (!ready || !Register() || !OpenNew(path, type)) {
            return false;
        }

        ClipboardSize = 0;
        editor::GraphCanvasClipboard clipboard = Canvas().Clipboard();
        clipboard.platform = {.readClipboardText = &ReadMemory, .writeClipboardText = &WriteMemory};
        Canvas().SetClipboard(clipboard);
        return Settle();
    }

    SoundGraphMembersView& Members() noexcept {
        return *window->Members();
    }

    const SoundGraphMembersModel& Model() noexcept {
        return Members().Model();
    }

    uint64 KeyOf(StringView name) noexcept {
        for (const SoundGraphMemberKind kind : Kinds) {
            for (uint32 at = 0; at < Model().Count(kind); ++at) {
                const uint64 key = Model().KeyAt(kind, at);
                if (Model().Find(key)->name.View() == name) {
                    return key;
                }
            }
        }

        return NoSoundGraphMemberKey;
    }

    // 새 멤버를 만들고 name으로 이름을 확정한다. 돌려주는 값은 그 키다.
    uint64 Add(SoundGraphMemberKind kind, StringView name) noexcept {
        Members().AddMember(kind, 0);
        const uint64 key = Members().SelectedKey();
        if (!Settle() || key == NoSoundGraphMemberKey) {
            return NoSoundGraphMemberKey;
        }

        editor::SoundGraphMemberRow* row = Members().RowFor(key);
        if (row == nullptr || !row->Label()->IsInEditMode()) {
            return NoSoundGraphMemberKey;
        }

        row->Label()->CancelEditMode();
        Members().CommitName(key, name);
        return Settle() && Model().Find(key)->name.View() == name ? key : NoSoundGraphMemberKey;
    }

    bool Key(input::Key key, bool control = false) noexcept {
        ui::KeyChord chord;
        chord.key = key;
        chord.control = control;
        return Members().SendKey(0, input::InputEvent::KeyDown(key), chord).IsHandled() && Settle();
    }

    SharedPtr<SoundGraphMemberDragOperation> Drag(uint64 key, AssetId from) noexcept {
        auto drag = SharedPtr<SoundGraphMemberDragOperation>::TryMake(
            allocator, SharedPtr<ui::TextShaper>(shaper), from, Model().NodesOf(key)[0].node);
        return drag ? drag.Value() : SharedPtr<SoundGraphMemberDragOperation>();
    }

    // 그래프 점을 가리키는 끌기 사건이다.
    ui::DragEvent EventAt(const SharedPtr<SoundGraphMemberDragOperation>& drag, Vec2 graph,
                          ui::KeyChord modifiers) noexcept {
        const Vec2 local = Canvas().View().GraphToPanel(graph);
        ui::PointerEvent pointer{ui::PointerEventType::Move,
                                 Canvas().GetGeometry().render.Apply(local)};
        return {.pointer = pointer, .modifiers = modifiers, .operation = drag};
    }

    // key를 graph 점에 놓는다. 판정이 Accept이고 처리됐으면 참이다.
    bool Drop(uint64 key, Vec2 graph, ui::KeyChord modifiers = {}) noexcept {
        const auto drag = Drag(key, asset);
        if (!drag) {
            return false;
        }

        const ui::DragEvent event = EventAt(drag, graph, modifiers);
        return Canvas().OnDragOver(event) == ui::DragOverReply::Accept && Canvas().OnDrop(event) &&
               Settle();
    }

    // role을 가진 key의 노드 수다.
    usize RoleCount(uint64 key, SoundDocumentRole role) noexcept {
        usize count = 0;
        for (const soundgraph::SoundGraphMemberNode& node : Model().NodesOf(key)) {
            count += node.role == role ? 1 : 0;
        }

        return count;
    }
};

} // namespace rocks::sound_graph_editor_test

#endif // ROCKS_WITH_EDITOR_DATA
