#pragma once

#include "PlantTable.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class HeaderRow;
class ListView;
class TextComboBox;
class TextLabel;
class TextShaper;

} // namespace rocks::ui

namespace rocks::plant {

// 계산한 식물을 숫자로 보이는 탭의 내용이다(Docs/Design/Foliage 21.8절). 위에 표를 고르는 콤보와
// 줄의 수, 아래에 표가 있다.
//
// 사용 예:
//   auto view = SharedPtr<PlantTableView>::TryMake(allocator, allocator, shaper);
//   if (!view || !view.Value()->Initialize(Move(callbacks))) { ... }
//   if (docks->IsActive(tab)) { view.Value()->Show(outcome->value, outcome->job); }
//
// UI 스레드 전용이다.
class PlantTableView final : public ui::Element {
    ROCKS_UI_ELEMENT(PlantTableView, ui::Element)

public:
    // 이보다 많은 줄을 고르면 앞의 것만 밝힌다.
    static constexpr usize MaxMarks = 2000;

    struct Callbacks {
        // 고른 줄이 바뀌었다. 미리보기에서 밝힐 것이고 부르는 동안만 유효하다.
        Delegate<void(Span<const PlantTableMark>)> onMarked;
        // 고른 줄의 글을 클립보드에 적는다.
        Delegate<Result<void>(StringView)> writeClipboardText;
    };

    PlantTableView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~PlantTableView() noexcept override;

    PlantTableView(const PlantTableView&) = delete;
    PlantTableView& operator=(const PlantTableView&) = delete;

    // 다른 함수보다 먼저 한 번 부른다. 오류: 두 번 부르면 AlreadyExists, 할당과 셰이핑 실패.
    Result<void> Initialize(Callbacks&& callbacks) noexcept;

    // 식물을 보인다. job이 앞과 같으면 아무 일도 없다. 고른 줄은 푼다. 실패는 로그로 알리고 표를
    // 비운다.
    void Show(const PlantValue& value, uint64 job) noexcept;

    // 표를 비우고 식물을 놓는다.
    void Clear() noexcept;

    // 부르는 것을 모두 끊고 식물을 놓는다. 요소는 탭이 더 오래 쥘 수 있다.
    void Release() noexcept;

    const PlantTable& Table() const noexcept {
        return table_;
    }

    // 고른 줄을 탭으로 나눈 글로 복사한다. 고른 것이 없으면 아무 일도 없다. 오류: 클립보드의 오류,
    // 할당 실패.
    Result<void> CopySelection() noexcept;

    // 아래는 부품이다. 보일 것이 없으면 null이다.
    ui::HeaderRow* Header() const noexcept {
        return header_.Get();
    }

    ui::ListView* List() const noexcept {
        return list_.Get();
    }

    ui::TextComboBox* KindBox() const noexcept {
        return kinds_.Get();
    }

    SharedPtr<ui::Element> FocusDelegate() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

private:
    class Rows;

    // 표의 내용이 바뀌었다. 열이 다르면 머리글과 목록을 새로 만든다.
    Result<void> Refresh() noexcept;
    Result<void> BuildList() noexcept;
    void RemoveList() noexcept;
    Result<void> ShowKinds() noexcept;
    void ShowCount() noexcept;
    void ChooseKind(StringView id) noexcept;
    void Sort(usize column, bool isDescending) noexcept;
    void FollowSelection() noexcept;
    // 지금 고른 줄의 번호를 보이는 차례로 적는다. 오류: 할당 실패.
    Result<void> SelectedRows(Array<uint32>& rows) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    Callbacks callbacks_;
    PlantTable table_;
    SharedPtr<ui::TextComboBox> kinds_;
    SharedPtr<ui::TextLabel> count_;
    SharedPtr<ui::TextLabel> hint_;
    SharedPtr<ui::HeaderRow> header_;
    SharedPtr<Rows> rows_;
    SharedPtr<ui::ListView> list_;
    // 지금 머리글을 만든 열이다.
    Span<const PlantTableColumn> shownColumns_;
    uint64 job_ = 0;
    // 콤보를 코드가 고치는 중이다.
    bool isSettingKinds_ = false;
};

} // namespace rocks::plant
