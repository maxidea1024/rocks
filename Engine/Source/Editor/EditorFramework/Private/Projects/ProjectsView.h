#pragma once

#include "ProjectsRow.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class Button;
class ListView;
class TextLabel;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class ProjectsRowSource;
class RecentProjects;
class ShellProjectSwitch;

// Open Project 창 본체다(Docs/Design/RocksStrata 30장 STD126 개정 17·30.4절 8 ST7c4 — UE
// SProjectDialog 열기 모드). 위는 최근 목록(ProjectsRow), 아래 단추 줄은 [Remove from List] …
// [Browse...] [Open] [Cancel]이다. 두 번 누르기와 Enter는 Open, Escape는 Cancel과 같다. 처음 고른
// 행은 첫 행이다(키보드만으로 열 수 있다). 지금 프로젝트와 없는 경로의 행은 Open이 꺼진다. 목록이
// 비면 안내 한 줄을 보인다.
//
// 목록 값(경로 있음 여부 포함)은 Refresh가 다시 읽는다. 저장소가 창 밖에서 바뀌면 바꾼 쪽이
// Refresh를 부른다.
//
// 수명: recent·projects는 본체보다 오래 산다(셸 RunWindows 수명). UI 스레드 전용이다.
class ProjectsView final : public ui::Element {
    ROCKS_UI_ELEMENT(ProjectsView, ui::Element)

public:
    ProjectsView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper, RecentProjects& recent,
                 ShellProjectSwitch& projects) noexcept;
    ~ProjectsView() noexcept override;

    // 목록·단추를 짓고 첫 Refresh를 한다. 오류: 두 번 부르면 AlreadyExists, 빈 shaper
    // InvalidArgument, 할당·셰이핑 오류.
    Result<void> Initialize() noexcept;

    // 저장소를 다시 읽어 행을 다시 묶는다(경로 있음 여부도 다시 본다). 고른 행이 없으면 첫 행을
    // 고른다.
    void Refresh() noexcept;

    // 보이는 항목 수(저장소 항목 수)다.
    usize Count() const noexcept {
        return states_.Size();
    }

    // index 항목의 행 값이다. index < Count()여야 한다.
    ProjectsRow::Content RowContent(usize index) const noexcept;

    bool IsMissing(usize index) const noexcept;
    bool IsCurrent(usize index) const noexcept;

    // 고른 항목 자리다(없으면 Count()).
    usize SelectedIndex() const noexcept;
    // index를 고른다(self-test·단추 뒤).
    Result<void> Select(usize index) noexcept;

    // 단추 켜짐 규칙이다.
    bool CanOpenSelected() const noexcept;
    bool CanRemoveSelected() const noexcept;

    // 고른 프로젝트로 바꾼다(ShellProjectSwitch::SwitchTo). 꺼져 있으면 아무것도 하지 않는다.
    void OpenSelected() noexcept;
    // 고른 항목을 목록에서 빼고 저장한다(저장 실패는 Warning).
    void RemoveSelected() noexcept;

    // Cancel·Escape가 부르는 닫기다(창이 단다 — 비우면 아무것도 하지 않는다).
    void SetOnCancel(Delegate<void()>&& onCancel) noexcept {
        onCancel_ = Move(onCancel);
    }

    void Cancel() noexcept {
        onCancel_.ExecuteIfBound();
    }

    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    ui::ListView* List() const noexcept {
        return list_.Get();
    }

    ui::Button* OpenButton() const noexcept {
        return open_.Get();
    }

    ui::Button* BrowseButton() const noexcept {
        return browse_.Get();
    }

    ui::Button* RemoveButton() const noexcept {
        return remove_.Get();
    }

    ui::Button* CancelButton() const noexcept {
        return cancel_.Get();
    }

    // 빈 목록 안내가 보이는가(self-test).
    bool IsEmptyHintShown() const noexcept;

    // 행 키와 항목 자리의 변환이다(키 0은 행 없음).
    static uint64 KeyOf(usize index) noexcept {
        return static_cast<uint64>(index) + 1;
    }

    static usize IndexOf(uint64 key) noexcept {
        return key == 0 ? NumericLimits<usize>::Max() : static_cast<usize>(key - 1);
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;

private:
    struct EntryState {
        bool missing = false;
        bool current = false;
    };

    Result<void> BuildButtons() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    RecentProjects& recent_;
    ShellProjectSwitch& projects_;
    Array<EntryState> states_;
    SharedPtr<ProjectsRowSource> source_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::TextLabel> emptyHint_;
    SharedPtr<ui::ListView> list_;
    SharedPtr<ui::Button> open_;
    SharedPtr<ui::Button> browse_;
    SharedPtr<ui::Button> remove_;
    SharedPtr<ui::Button> cancel_;
    Delegate<void()> onCancel_;
    bool initialized_ = false;
};

} // namespace rocks::editor
