#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

// 숫자 칸이다. 끄는 동안에는 칸의 수만 움직이고 놓을 때 한 번 쓴다.
struct AnimationBlendNumberCell {
    // 지금 값이다. 비어 있으면 칸이 비고 꺼진다.
    Delegate<Optional<double>()> read{};
    // 앞의 값과 다른 값만 온다. 받지 않으면 칸은 read의 값으로 돌아간다.
    Delegate<void(double)> write{};
    // 비어 있으면 늘 켜져 있다.
    Delegate<bool()> enabled{};
    // 끌 때의 범위다. 친 값은 자르지 않는다. 비어 있으면 끝이 없다.
    Delegate<Optional<InspectorSliderRange>()> slider{};
    // 툴팁을 열 때마다 묻는다. 비어 있으면 값이 보인다.
    Delegate<Text()> toolTip{};
    bool isInteger = false;
};

// 체크 상자다. read가 비어 있는 값을 돌려주면 꺼진다.
struct AnimationBlendCheckCell {
    Delegate<Optional<bool>()> read{};
    Delegate<void(bool)> write{};
    Delegate<bool()> enabled{};
};

// 목록에서 하나를 고르는 칸이다. 항목은 만들 때 정해진다.
struct AnimationBlendChoiceCell {
    Span<const Text> options{};
    // 고른 항목의 번호다. 비어 있으면 아무것도 고르지 않은 모양이다.
    Delegate<Optional<uint32>()> read{};
    Delegate<void(uint32)> write{};
    Delegate<bool()> enabled{};
};

// 글이나 그림, 또는 둘 다 있는 단추다.
struct AnimationBlendButtonCell {
    Delegate<Text()> text{};
    Optional<ui::VectorImageKey> icon{};
    // 툴팁을 열 때마다 묻는다.
    Delegate<Text()> toolTip{};
    Delegate<bool()> enabled{};
    Delegate<void()> run{};
};

// 블렌드의 값을 보이고 고치는 칸들이다(Docs/Design/AnimationBlend 10.6.2절). 속성 화면은 행이 보일
// 때마다 칸을 새로 만들고, 값이 바뀌어도 행은 다시 짓지 않는다. 그래서 살아 있는 칸을 여기에 적어
// 두고 값이 바뀔 때 Refresh로 모두 맞춘다.
//
// 칸의 함수들은 칸이 살아 있는 동안 불린다. 함수가 잡은 것이 먼저 사라지면 그 전에 Clear를 부른다.
// 그 뒤의 칸은 아무 일도 하지 않는다. UI 스레드 전용이다.
//
// 사용 예:
//   auto cell = cells.MakeNumber(allocator, ui, {.read = ..., .write = ...});
//   ...
//   if (edits.Revision() != seen) { cells.Refresh(); }
class AnimationBlendCells final {
public:
    using ElementResult = Result<SharedPtr<ui::Element>>;

    explicit AnimationBlendCells(Allocator& allocator) noexcept;
    ~AnimationBlendCells() noexcept;

    AnimationBlendCells(const AnimationBlendCells&) = delete;
    AnimationBlendCells& operator=(const AnimationBlendCells&) = delete;

    ElementResult MakeNumber(Allocator& allocator, const InspectorRowUi& ui,
                             AnimationBlendNumberCell&& cell) noexcept;
    ElementResult MakeCheck(Allocator& allocator, const InspectorRowUi& ui,
                            AnimationBlendCheckCell&& cell) noexcept;
    ElementResult MakeChoice(Allocator& allocator, const InspectorRowUi& ui,
                             AnimationBlendChoiceCell&& cell) noexcept;
    ElementResult MakeButton(Allocator& allocator, const InspectorRowUi& ui,
                             AnimationBlendButtonCell&& cell) noexcept;
    // 한 줄 글이다. 넘치면 줄이고 툴팁에 모두 보인다.
    ElementResult MakeText(Allocator& allocator, const InspectorRowUi& ui,
                           Delegate<Text()>&& text) noexcept;
    // 열 때마다 text를 묻는 툴팁을 target에 단다.
    static Result<void> SetToolTip(ui::Element& target, Allocator& allocator,
                                   const InspectorRowUi& ui, Delegate<Text()>&& text) noexcept;

    // 위의 것이 아닌 칸이다. refresh를 지금 한 번 부르고, element가 사는 동안 Refresh마다 부른다.
    Result<void> Follow(const SharedPtr<ui::Element>& element, Delegate<void()>&& refresh) noexcept;

    // 살아 있는 칸을 모두 지금 값으로 맞춘다. 칸의 값을 치거나 끄는 중이면 에셋의 값이 바뀐 때만
    // 건드린다. refresh 안에서 칸을 만들지 않는다.
    void Refresh() noexcept;
    void Clear() noexcept;

private:
    struct Entry {
        WeakPtr<ui::Element> element;
        Delegate<void()> refresh;
    };

    Allocator& allocator_;
    Array<Entry> entries_;
};

} // namespace rocks::editor
