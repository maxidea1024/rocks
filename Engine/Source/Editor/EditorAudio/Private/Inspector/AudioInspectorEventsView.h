#pragma once

#include "AudioInspectorTableRow.h"
#include "AudioInspectorViewArgs.h"

#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class HeaderRow;
class ListView;
class MenuAnchor;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

struct AudioInspectorEvent;

// Audio Inspector의 Events 탭이다(Docs/Design/AudioSystem 3.61.5절). 재생에 일어난 일을 차례로
// 보인다. 끝을 보고 있으면 새 줄을 따라가고, 위로 올리면 그 자리에 머문다. 비우기는 줄의 메뉴에
// 있다. UI 스레드 전용이다.
class AudioInspectorEventsView final : public ui::Element {
    ROCKS_UI_ELEMENT(AudioInspectorEventsView, ui::Element)

public:
    AudioInspectorEventsView(Allocator& allocator, const AudioInspectorViewArgs& args) noexcept;
    ~AudioInspectorEventsView() noexcept override;

    // 화면을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    // 모델의 이벤트를 다시 보인다.
    void Refresh() noexcept;
    // 기록을 비운다.
    void Clear() noexcept;

    ui::ListView* List() const noexcept {
        return list_.Get();
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;

private:
    class RowSource;

    Result<void> BindRow(AudioInspectorTableRow& row) noexcept;
    Result<SharedPtr<ui::Element>> MakeMenu() noexcept;

    Allocator& allocator_;
    AudioInspectorSession& session_;
    AudioInspectorPreferences& preferences_;
    SharedPtr<ui::TextShaper> shaper_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<RowSource> source_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::MenuAnchor> menu_;
    // 마지막으로 보인 이벤트의 serial과 수다.
    uint64 shownLast_ = 0;
    usize shownCount_ = 0;
};

} // namespace rocks::editor
