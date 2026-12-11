#pragma once

#include "../Progress/ProgressDisplayModel.h"

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector4.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Localization/Loc.h>
#include <UiCore/Styles/StyleBrush.h>
#include <UiFramework/Text/CommonText.h>

namespace rocks::ui {
class Button;
class Element;
class ProgressBar;
class TextLabel;
class TextShaper;
class VerticalStack;
} // namespace rocks::ui

namespace rocks::editor {

// 진행 작업 Cancel 단추 글자다(상태 표시줄 펼침 목록·진행 창 — Docs/Design/RocksStrata 28장
// STD100·STD102).
inline constexpr TextLiteral ProgressCancelText = ui::CommonText::Cancel;

// 진행 창 모양이다(Docs/Design/RocksStrata 28장 STD102 — UE SSlowTaskWidget, StrataStyle
// Strata.ProgressWindow.* 값).
struct ProgressWindowStyle {
    ui::StyleBrush background{};
    Vec4 padding{};
    // 내용 폭이다(UE FixedWidth 600 — 창은 이 폭 + 여백에 맞춘다).
    float width = 0.0f;
    float mainBarHeight = 0.0f;
    float secondaryBarHeight = 0.0f;
};

// 막는 작업의 모달 진행 창 내용이다(28장 28.5절 5 — UE SSlowTaskWidget). 작업마다 주 글(문구,
// 없으면 제목)과 오른쪽 백분율, 주 막대, 첫 하위 작업의 보조 글(흐린 색)·보조 막대, 취소할 수
// 있으면 가운데 Cancel 단추(누르면 onCancel, 취소 요청 뒤 비활성)를 쌓는다. 작업 id 차례와 취소
// 가능 여부가 같으면 값만 바꾸고, 다르면 다시 짓는다. 창은 셸 진행 소비자가 열고 닫는다. UI
// 스레드에서만 쓴다.
//
// 사용 예:
//   auto view = SharedPtr<ProgressWindowView>::TryMake(allocator, allocator, shaper, style,
//                                                      cancelText, Move(onCancel));
//   if (auto root = view.Value()->Build(); root) { view.Value()->Update(model.WindowItems()); }
class ProgressWindowView {
public:
    using CancelAction = Delegate<void(ProgressTaskId)>;

    // cancelText는 단추 글자다(복제해 쥐고 단추 레이블에 묶는다 — 그 창의 언어로 보인다).
    ProgressWindowView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                       const ProgressWindowStyle& style, const Text& cancelText,
                       CancelAction&& onCancel) noexcept;

    ProgressWindowView(const ProgressWindowView&) = delete;
    ProgressWindowView& operator=(const ProgressWindowView&) = delete;

    // 빈 내용 뿌리를 만든다(모달 창 내용). 백분율 서식을 만들지 못하면 Warning이고 백분율 없이
    // 보인다. 오류: 잘못된 모양(폭·막대 높이가 양수가 아님) InvalidArgument, 할당 오류.
    Result<SharedPtr<ui::Element>> Build() noexcept;

    // items를 보인다. 작업을 짓지 못하면 Warning이고 그 뒤 작업은 빠진다(다음 Update가 다시
    // 짓는다).
    void Update(Span<const ProgressWindowItem> items) noexcept;

    // Build가 만든 뿌리다(Build 전이면 빈 포인터).
    const SharedPtr<ui::Element>& Root() const noexcept {
        return root_;
    }

    usize ItemCount() const noexcept {
        return items_.Size();
    }

    // 작업 id다(self-test — 범위 밖이면 NoProgressTask).
    ProgressTaskId ItemTask(usize index) const noexcept;
    // 작업의 Cancel 단추가 있고 활성인지다(self-test).
    bool CanCancel(usize index) const noexcept;
    // 작업의 Cancel 단추를 누른 것과 같다(self-test — 단추가 없거나 비활성이면 거짓).
    bool PressCancel(usize index) noexcept;
    // 작업의 보조 막대가 보이는지다(self-test).
    bool ShowsSecondary(usize index) const noexcept;

private:
    struct ItemParts {
        ProgressTaskId id = NoProgressTask;
        SharedPtr<ui::Element> root;
        SharedPtr<ui::TextLabel> message;
        SharedPtr<ui::TextLabel> percent;
        SharedPtr<ui::ProgressBar> bar;
        SharedPtr<ui::Element> secondary;
        SharedPtr<ui::TextLabel> secondaryMessage;
        SharedPtr<ui::ProgressBar> secondaryBar;
        // 취소할 수 없는 작업이면 비었다.
        SharedPtr<ui::Button> cancel;
    };

    bool SameItems(Span<const ProgressWindowItem> items) const noexcept;
    Result<void> Rebuild(Span<const ProgressWindowItem> items) noexcept;
    Result<ItemParts> MakeItem(const ProgressWindowItem& item) noexcept;
    Result<SharedPtr<ui::Element>> MakeSecondary(ItemParts& parts) noexcept;
    void Refresh(ItemParts& parts, const ProgressWindowItem& item) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ProgressWindowStyle style_;
    Text cancelText_;
    CancelAction onCancel_;
    SharedPtr<ui::Element> root_;
    SharedPtr<ui::VerticalStack> stack_;
    Array<ItemParts> items_;
};

} // namespace rocks::editor
