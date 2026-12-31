#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ListView;
class SearchBox;
struct KeyEvent;
class TextShaper;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationNamePickerRows;

// 이름을 고르거나 새로 치는 목록이다(Docs/Design/AnimationComposition 13.16.7절): [찾기 칸] /
// [이름의 목록]. 메뉴 안에 놓는다.
//
// - 친 글이 든 이름만 남는다. 앞뒤 빈칸은 버리고 대소문자는 가리지 않는다.
// - 친 글과 같은 이름이 없으면 맨 위에 그 이름을 새로 만드는 줄이 있다. 쓸 수 없는 이름이면 그 줄이
//   없고 칸에 까닭이 보인다.
// - 글이 있으면 남은 첫 이름이, 없으면 만드는 줄이 강조된다. ↑·↓로 옮기고 Enter나 누르기로 고른다.
//
// 사용 예:
//   auto picker = SharedPtr<AnimationNamePicker>::TryMake(allocator, allocator, shaper, platform);
//   (void)picker.Value()->Initialize(Move(names), {.verify = ..., .picked = ...});
//   menu.AddWidget(Text(), SharedPtr<ui::Element>(picker.Value()));
//
// UI 스레드 전용이다.
class AnimationNamePicker final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationNamePicker, ui::Element)

public:
    static constexpr Vec2 Size{250.0f, 300.0f};

    struct Calls {
        // 새 이름으로 쓸 수 없는 까닭이다. 쓸 수 있으면 빈 Text다. 비지 않은 글에만 부른다.
        Delegate<Text(StringView)> verify{};
        // 골랐다. 글은 부르는 동안 산다. 메뉴를 닫는 것은 받는 쪽의 일이다. 닫아도 된다.
        Delegate<void(StringView)> picked{};
    };

    AnimationNamePicker(Allocator& allocator, SharedPtr<ui::TextShaper> shaper,
                        ui::Platform platform) noexcept;
    ~AnimationNamePicker() noexcept override;

    // names는 겹치지 않아야 하고 그 순서로 보인다. 오류: 두 번 AlreadyExists, 빈 shaper나 묶지 않은
    // 함수 InvalidArgument, 부품과 할당의 오류.
    Result<void> Initialize(Array<String>&& names, Calls&& calls) noexcept;

    void SetFilter(StringView text) noexcept;
    // 강조를 step(-1이나 1)만큼 옮긴다. 끝에서 멈춘다. 강조가 없으면 1은 첫 줄, -1은 끝 줄이다.
    void MoveHighlight(int32 step) noexcept;
    // 강조한 줄을 고른다. 없으면 아무 일도 없다.
    void PickHighlighted() noexcept;

    // ---- 보이는 줄 ----

    usize RowCount() const noexcept {
        return rows_.Size() + (canCreate_ ? 1 : 0);
    }

    // row가 새 이름을 만드는 줄인지다.
    bool IsCreateRow(usize row) const noexcept {
        return canCreate_ && row == 0;
    }

    // 고르면 줄 이름이다. 없는 줄이면 비어 있다.
    StringView NameAt(usize row) const noexcept;
    // 강조한 줄이다. 없으면 IndexNone이다.
    usize Highlighted() const noexcept;

    ui::SearchBox* Search() const noexcept;
    const SharedPtr<ui::TextShaper>& Shaper() const noexcept {
        return shaper_;
    }

    SharedPtr<ui::Element> FocusDelegate() const noexcept override;
    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    Result<void> BuildParts() noexcept;
    ui::KeyReply PreviewKey(const ui::KeyEvent& key) noexcept;
    // 남을 이름을 다시 모은다.
    Result<void> CollectRows() noexcept;
    void ShowProblem(const Text& problem) noexcept;
    void Highlight(usize row) noexcept;
    void Pick(usize row) noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    Calls calls_{};
    Array<String> names_;
    // 앞뒤 빈칸을 버린 찾는 글이다.
    String filter_;
    // 보이는 names_의 자리다. 만드는 줄은 들지 않는다.
    Array<uint32> rows_;
    bool canCreate_ = false;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::SearchBox> search_;
    SharedPtr<AnimationNamePickerRows> source_;
    SharedPtr<ui::ListView> list_;
};

} // namespace rocks::editor
