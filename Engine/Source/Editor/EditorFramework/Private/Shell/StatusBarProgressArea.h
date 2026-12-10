#pragma once

#include "StatusBarProgressList.h"

#include "../Progress/ProgressDisplayModel.h"

#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

namespace rocks::ui {
class MenuAnchor;
class ProgressBar;
class SizeBox;
class TextLabel;
class TextShaper;
} // namespace rocks::ui

namespace rocks::editor {

// 진행 영역 치수다(StrataStyle 값 — Docs/Design/RocksStrata 28장 STD100).
struct StatusBarProgressMetrics {
    // 영역 폭이다(UE SStatusBarProgressArea WidthOverride 300).
    float width = 0.0f;
    // 막대 높이다(UE SStatusBarProgressWidget HeightOverride 8).
    float barHeight = 0.0f;
    // 글과 막대 사이다(UE 4).
    float spacing = 0.0f;
};

// 셸 상태 표시줄 오른쪽 진행 영역이다(28장 STD100 — UE SStatusBarProgressArea): 미완 Background
// 작업 글과 막대를 한 줄로 보이고 보일 작업이 없으면 접힌다. 상태 표시줄이 한 줄이라 UE처럼 글
// 아래 막대를 두지 않고 옆에 둔다. 누르면 위로 작업 목록을 펼친다(28.5절 4 — UE SimpleComboButton,
// MenuPlacement_AboveAnchor). UI 스레드에서만 쓴다.
//
// 사용 예:
//   StatusBarProgressArea area(allocator, shaper);
//   if (auto built = area.Build(metrics, listStyle, cancelText); built) {
//       row->TryAddSlot(area.Root(), ...);
//   }
//   area.SetTaskSource(rowsDelegate, cancelDelegate);
//   area.Apply(model.StatusBar(), moreFormat);   // MakeLocalizedText(ProgressMoreFormatText)
//   area.UpdateList(model.BackgroundTasks());
class StatusBarProgressArea {
public:
    using TaskSource = Delegate<Span<const BackgroundTaskRow>()>;

    // allocator는 영역보다 오래 산다(펼칠 때마다 목록을 만든다).
    StatusBarProgressArea(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;

    StatusBarProgressArea(const StatusBarProgressArea&) = delete;
    StatusBarProgressArea& operator=(const StatusBarProgressArea&) = delete;

    // 영역 부품을 만든다(접힌 채). cancelText는 목록 Cancel 단추 글자(셸 문자열 — 영역보다 오래
    // 산다)다. 오류: 잘못된 치수(양수가 아님) InvalidArgument, 할당·레이블 오류는 그 오류.
    Result<void> Build(const StatusBarProgressMetrics& metrics,
                       const StatusBarProgressListStyle& listStyle, StringView cancelText) noexcept;

    // 목록이 읽을 작업 줄과 Cancel 동작을 단다(셸 진행 소비자 — 영역보다 먼저 부서지면 Clear).
    void SetTaskSource(TaskSource&& rows, StatusBarProgressList::CancelAction&& onCancel) noexcept;
    void ClearTaskSource() noexcept;

    // 펼친 목록을 rows로 맞춘다. 작업이 없으면 목록을 닫는다.
    void UpdateList(Span<const BackgroundTaskRow> rows) noexcept;

    // 목록을 펼친다(self-test — 사람은 영역을 누른다). 오류는 MenuAnchor::Open의 것.
    Result<void> OpenList() noexcept;
    void CloseList() noexcept;
    // 펼친 목록이다(닫혀 있으면 null).
    StatusBarProgressList* OpenedList() const noexcept;

    // 상태 표시줄에 넣을 뿌리다(Build 전이면 빈 포인터).
    SharedPtr<ui::SizeBox> Root() const noexcept;

    // summary를 보인다. moreFormat은 {Task}·{Count} 인자를 받는 Localized 서식(셸
    // ProgressMoreFormatText — 무효면 "+N"을 붙이지 않는다)이다. 글 묶기 실패는 Warning이고 앞
    // 글자를 둔다.
    void Apply(const StatusBarProgressSummary& summary, const Text& moreFormat) noexcept;

    // 영역이 보이는지다(self-test).
    bool IsShown() const noexcept;
    // 보이는 글자다(self-test — Build 전이면 빈 값).
    StringView ShownText() const noexcept;
    // 막대 값과 marquee 여부다(self-test).
    float BarValue() const noexcept;
    bool IsMarquee() const noexcept {
        return marquee_;
    }

private:
    Result<SharedPtr<ui::Element>> MakeList() noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    StatusBarProgressListStyle listStyle_;
    StringView cancelText_;
    TaskSource rows_;
    StatusBarProgressList::CancelAction onCancel_;
    SharedPtr<StatusBarProgressList> list_;
    SharedPtr<ui::MenuAnchor> anchor_;
    SharedPtr<ui::SizeBox> root_;
    SharedPtr<ui::TextLabel> label_;
    SharedPtr<ui::ProgressBar> bar_;
    bool marquee_ = false;
};

} // namespace rocks::editor
