#pragma once

#include "AnimationCompositionChains.h"

#include <Animation/Composition/AnimationCompositionValidation.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Localization/Loc.h>
#include <Localization/Text.h>

namespace rocks::ui {

class Button;
class ComboButton;
class Element;
class ProgressBar;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationCompositionEdits;
class AnimationCompositionPreview;
class AnimationCompositionSectionCommands;

// 패널을 지을 재료다. 포인터가 가리키는 것은 Release까지 산다.
struct AnimationCompositionSectionsPanelArgs {
    SharedPtr<ui::TextShaper> shaper{};
    AnimationCompositionEdits* edits = nullptr;
    AnimationCompositionSectionCommands* commands = nullptr;
    AnimationCompositionPreview* preview = nullptr;
    // 상자를 눌러 고른 섹션(AnimationCompositionEdits::SectionNumber)이다. 창이 타임라인에서
    // 고른다.
    Delegate<void(uint32)> onPicked{};
};

// Composition Sections 탭의 내용이다(Docs/Design/AnimationComposition 13.15.9절 — UE
// SAnimMontageSectionsPanel). 사슬마다 한 줄이 있고, 줄에는 재생 단추, 섹션 상자, 다음 섹션 단추가
// 차례로 있다. 줄은 에셋에 있는 값으로 짓고, 지금 섹션의 진행 막대만 미리 보기를 따라간다.
//
// 사용 예(창):
//   auto panel = SharedPtr<AnimationCompositionSectionsPanel>::TryMake(allocator, allocator);
//   (void)panel.Value()->Build({.shaper = shaper, .edits = &edits, .commands = &sections,
//                               .preview = preview.Get(), .onPicked = select});
//   ...panel.Value()->Element()를 탭에...
//   panel.Value()->Update();     // 프레임마다. 처리기 안에서 부르지 않는다
//   panel.Value()->Release();    // edits와 미리 보기를 놓기 전
//
// 수명: 요소는 탭이 더 쥘 수 있다. Release 뒤의 단추와 목록은 아무 일도 하지 않는다. UI 스레드
// 전용이다.
class AnimationCompositionSectionsPanel final
    : public EnableSharedFromThis<AnimationCompositionSectionsPanel> {
public:
    explicit AnimationCompositionSectionsPanel(Allocator& allocator) noexcept;
    ~AnimationCompositionSectionsPanel() noexcept;

    AnimationCompositionSectionsPanel(const AnimationCompositionSectionsPanel&) = delete;
    AnimationCompositionSectionsPanel& operator=(const AnimationCompositionSectionsPanel&) = delete;

    // 한 번만 부른다(AlreadyExists). 줄은 첫 Update가 짓는다. 오류: 재료가 모자람 InvalidArgument,
    // 요소를 만드는 오류.
    Result<void> Build(AnimationCompositionSectionsPanelArgs&& args) noexcept;

    // 섹션이 바뀌었으면 줄을 다시 짓고 진행 막대를 맞춘다. 목록이 열려 있으면 닫힌 뒤에 짓는다.
    // 줄을 다시 지으면 누르던 단추가 부서지므로 단추의 처리기 안에서 부르지 않는다.
    void Update() noexcept;

    // 열린 목록을 닫고 처리기를 뗀다. 여러 번 불러도 된다.
    void Release() noexcept;

    // Build 전이면 null이다.
    SharedPtr<ui::Element> Element() const noexcept;

    // ---- 시험 ----

    // 줄에 보이는 섹션 하나다.
    struct Item {
        // 사슬(줄)의 번호와 놓인 순서의 섹션 번호다.
        uint32 row = 0;
        uint32 section = 0;
        SharedPtr<ui::Button> box;
        SharedPtr<ui::ComboButton> next;
        // 지금 섹션이 아니면 숨어 있다.
        SharedPtr<ui::ProgressBar> progress;
    };

    // 줄의 차례로, 줄 안에서는 지나는 차례로 있다.
    Span<const Item> Items() const noexcept {
        return items_.View();
    }

    // 줄마다의 재생 단추다.
    Span<const SharedPtr<ui::Button>> PlayButtons() const noexcept {
        return plays_.View();
    }

    ui::Button* CreateDefaultButton() const noexcept {
        return createDefault_.Get();
    }

    ui::Button* ClearButton() const noexcept {
        return clear_.Get();
    }

    ui::Button* PreviewAllButton() const noexcept {
        return previewAll_.Get();
    }

    const AnimationCompositionChains& Chains() const noexcept {
        return chains_;
    }

private:
    // 줄을 지을 때 본 섹션이다. 하나라도 다르면 다시 짓는다.
    struct Shown {
        uint32 number = 0;
        Name name{};
        // 에셋에 적힌 다음 섹션과 그 자리다. 없는 이름이면 자리가 없음이다.
        Name nextName{};
        uint32 next = AnimationCompositionNoSection;
        bool isLater = false;
        Optional<AnimationCompositionIssue> issue{};

        // Name의 ==는 대소문자를 보지 않는다. 보이는 글이 바뀌었는지까지 견준다.
        friend bool operator==(const Shown& left, const Shown& right) noexcept {
            return left.number == right.number && left.name == right.name &&
                   left.name.displayId == right.name.displayId && left.nextName == right.nextName &&
                   left.nextName.displayId == right.nextName.displayId && left.next == right.next &&
                   left.isLater == right.isLater && left.issue == right.issue;
        }
    };

    Result<void> BuildButtons() noexcept;
    Result<SharedPtr<ui::Button>> MakeTextButton(TextLiteral text, TextLiteral toolTip,
                                                 Delegate<void()>&& onClicked) const noexcept;

    Result<void> ReadSections(Array<Shown>& out) const noexcept;
    bool IsMenuOpen() const noexcept;
    // 섹션이 바뀌었으면 줄을 다시 짓는다.
    void FollowSections() noexcept;
    Result<void> BuildRows() noexcept;
    // 줄을 모두 뗀다.
    void ClearRows() noexcept;
    Result<void> AddRow(uint32 row) noexcept;
    Result<SharedPtr<ui::Element>> MakePlayButton(uint32 head) noexcept;
    Result<SharedPtr<ui::Element>> MakeSectionBox(Item& item) noexcept;
    Result<SharedPtr<ui::Element>> MakeNextButton(Item& item) noexcept;
    Result<SharedPtr<ui::Element>> MakeNextMenu(uint32 number, ui::ComboButton& button) noexcept;
    void ShowProgress() noexcept;
    // 미리 보는 줄과 섹션의 items_ 번호다. 없으면 비어 있다.
    Optional<usize> FindPlayedItem() const noexcept;

    void Pick(uint32 number, uint32 head) noexcept;

    Allocator& allocator_;
    AnimationCompositionSectionsPanelArgs args_{};
    SharedPtr<ui::VerticalStack> root_;
    SharedPtr<ui::VerticalStack> rows_;
    SharedPtr<ui::Button> createDefault_;
    SharedPtr<ui::Button> clear_;
    SharedPtr<ui::Button> previewAll_;

    Array<Shown> shown_;
    AnimationCompositionChains chains_;
    Array<Item> items_;
    Array<SharedPtr<ui::Button>> plays_;
    // shown_과 견준 edits의 번호다. 아직 견주지 않았으면 비어 있다.
    Optional<uint64> watched_;
    Optional<usize> played_;
};

} // namespace rocks::editor
