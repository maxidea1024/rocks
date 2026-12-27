#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/ClassPicker/ClassChoice.h>
#include <ToolElements/Filtering/TextFilterExpression.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ListView;
class SearchBox;
class TextShaper;

} // namespace rocks::ui

namespace rocks::editor {

class ClassPickerRowSource;

// 클래스 고르기 창의 [검색 상자] / [목록]이다(Docs/Design/RocksStrata 56.4절). 검색 글과 고른 줄을
// 갖는다.
//
// 사용 예(ClassPickerDialog):
//   auto list = SharedPtr<ClassPickerList>::TryMake(allocator, allocator, shaper, platform);
//   (void)list.Value()->Initialize(Move(choices), {.changed = ..., .picked = ...});
//
// 수명: 창의 내용이 쥔다. 두 콜백은 이 요소가 사는 동안 불린다. UI 스레드 전용이다.
class ClassPickerList final : public ui::Element {
    ROCKS_UI_ELEMENT(ClassPickerList, ui::Element)

public:
    struct Calls {
        // 고른 줄이 바뀌었다(Selected).
        Delegate<void()> changed;
        // 고른 클래스로 정했다: 두 번 누르기나 검색 상자의 Enter다.
        Delegate<void()> picked;
    };

    ClassPickerList(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                    ui::Platform platform) noexcept;
    ~ClassPickerList() noexcept override;

    // 부품을 만든다. 오류: 두 번 부르면 AlreadyExists, 빈 shaper나 묶지 않은 콜백 InvalidArgument,
    // 부품과 할당의 오류.
    Result<void> Initialize(Array<ClassChoice>&& choices, Calls&& calls) noexcept;

    // 고른 클래스다. 없으면 null이다.
    const ClassChoice* Selected() const noexcept;

    // 고른 줄을 step(-1이나 1)만큼 옮긴다. 고른 것이 없으면 1은 첫 줄, -1은 끝 줄이다. 끝에서
    // 멈춘다. 옮기지 못했으면 거짓이다.
    bool MoveSelection(int32 step) noexcept;

    // 걸러서 보이는 줄의 수와 그 줄의 클래스다.
    usize ShownCount() const noexcept {
        return shown_.Size();
    }
    const ClassChoice& ShownAt(usize index) const noexcept {
        return choices_[shown_[index]];
    }

    // 목록의 키다(모은 차례 + 1. 걸러도 그대로다).
    uint64 KeyAt(usize index) const noexcept {
        return static_cast<uint64>(shown_[index]) + 1;
    }
    // 모르는 키면 null이다.
    const ClassChoice* FindByKey(uint64 key) const noexcept;

    ui::SearchBox* Search() const noexcept;
    ui::ListView* List() const noexcept;
    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildParts() noexcept;
    void ListenToList() noexcept;
    ui::KeyReply PreviewKey(const ui::KeyEvent& key) noexcept;
    void SetFilter(StringView text) noexcept;
    // 지금 식으로 보이는 줄을 다시 모은다.
    Result<void> CollectShown() noexcept;
    // 고른 것이 보이면 그대로, 아니면 검색 글이 있을 때 첫 줄을 고른다.
    void KeepSelection() noexcept;
    void SelectAt(usize index) noexcept;
    // 보이는 줄의 차례다. 없으면 IndexNone이다.
    usize IndexOf(uint64 key) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    Calls calls_;
    Array<ClassChoice> choices_;
    // 보이는 choices_의 차례다.
    Array<uint32> shown_;
    ui::TextFilterExpression filter_;
    SharedPtr<ui::Element> content_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<ClassPickerRowSource> source_;
    SharedPtr<ui::ListView> list_;
};

} // namespace rocks::editor
