#pragma once

#include "../Progress/ProgressDisplayModel.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Text.h>
#include <UiCore/Styles/StyleBrush.h>

namespace rocks::ui {
class Button;
class Element;
class ProgressBar;
class TextLabel;
class TextShaper;
class VerticalStack;
} // namespace rocks::ui

namespace rocks::editor {

// 펼침 목록 모양이다(메뉴 패널 바탕·여백과 진행 영역 치수 — Docs/Design/RocksStrata 28장 28.5절 4).
struct StatusBarProgressListStyle {
    ui::StyleBrush background{};
    Vec4 padding{};
    // 목록 폭이다(진행 영역 폭과 같다 — UE 영역 폭 − 8).
    float width = 0.0f;
    float barHeight = 0.0f;
    // 줄 사이 간격이다(UE 메뉴 줄 아래 8).
    float rowSpacing = 0.0f;
};

// 상태 표시줄 진행 영역을 누르면 위로 펼치는 Background 작업 목록이다(28장 28.5절 4 — UE
// SStatusBar::OnGetProgressBarMenuContent). 줄마다 제목·문구·막대와, 취소할 수 있으면 Cancel
// 단추(누르면 onCancel, 취소 요청 뒤 비활성)다. 작업 id 차례가 같으면 줄을 그대로 두고 값만
// 바꾸고, 다르면 줄을 다시 짓는다. 목록은 펼칠 때마다 새로 만든다(MenuAnchor 생성기). UI
// 스레드에서만 쓴다.
//
// 사용 예(MenuAnchor 생성기 안):
//   auto list = SharedPtr<StatusBarProgressList>::TryMake(allocator, allocator, shaper, style,
//                                                         cancelText, Move(onCancel));
//   if (auto root = list.Value()->Build(); root) { list.Value()->Update(model.BackgroundTasks()); }
class StatusBarProgressList {
public:
    using CancelAction = Delegate<void(ProgressTaskId)>;

    // cancelText는 단추 글자다(복제해 쥐고 단추 레이블에 묶는다 — 그 창의 언어로 보인다).
    StatusBarProgressList(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                          const StatusBarProgressListStyle& style, const Text& cancelText,
                          CancelAction&& onCancel) noexcept;

    StatusBarProgressList(const StatusBarProgressList&) = delete;
    StatusBarProgressList& operator=(const StatusBarProgressList&) = delete;

    // 빈 목록 뿌리를 만든다(메뉴 내용). 오류: 잘못된 모양(폭·막대 높이가 양수가 아님)
    // InvalidArgument, 할당 오류.
    Result<SharedPtr<ui::Element>> Build() noexcept;

    // rows를 보인다. 줄을 짓지 못하면 Warning이고 그 뒤 줄은 빠진다(다음 Update가 다시 짓는다).
    void Update(Span<const BackgroundTaskRow> rows) noexcept;

    usize RowCount() const noexcept {
        return rows_.Size();
    }

    // Build가 만든 뿌리다(self-test 캡처 범위 — Build 전이면 빈 포인터).
    const SharedPtr<ui::Element>& Root() const noexcept {
        return root_;
    }

    // 줄의 작업 id다(self-test — 범위 밖이면 NoProgressTask).
    ProgressTaskId RowTask(usize index) const noexcept;
    // 줄의 Cancel 단추를 누른 것과 같다(self-test — 단추가 없거나 비활성이면 거짓).
    bool PressCancel(usize index) noexcept;
    // 줄의 Cancel 단추가 있고 활성인지다(self-test).
    bool CanCancel(usize index) const noexcept;

private:
    struct RowParts {
        ProgressTaskId id = NoProgressTask;
        SharedPtr<ui::Element> root;
        SharedPtr<ui::TextLabel> title;
        SharedPtr<ui::TextLabel> message;
        SharedPtr<ui::ProgressBar> bar;
        // 취소할 수 없는 작업이면 비었다.
        SharedPtr<ui::Button> cancel;
    };

    bool SameTasks(Span<const BackgroundTaskRow> rows) const noexcept;
    Result<void> Rebuild(Span<const BackgroundTaskRow> rows) noexcept;
    Result<RowParts> MakeRow(const BackgroundTaskRow& row) noexcept;
    void Refresh(RowParts& parts, const BackgroundTaskRow& row) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    StatusBarProgressListStyle style_;
    Text cancelText_;
    CancelAction onCancel_;
    SharedPtr<ui::Element> root_;
    SharedPtr<ui::VerticalStack> stack_;
    Array<RowParts> rows_;
};

} // namespace rocks::editor
