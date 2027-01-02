#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <UiCore/VectorImageKey.h>

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

// 바로 쓰는 숫자를 끄는 일의 단계다.
enum class AnimationCellDrag : uint8 {
    Began,
    Ended,
    // 끌기 전의 값을 다시 쓴 뒤에 온다. Ended는 오지 않는다.
    Canceled
};

// 숫자 칸이다. 끄는 동안에는 칸의 수만 움직이고 놓을 때 한 번 쓴다. isLive면 끄는 동안에도 쓴다.
struct AnimationNumberCell {
    // 지금 값이다. 비어 있으면 칸이 비고 꺼진다.
    Delegate<Optional<double>()> read{};
    // read가 비었을 때 묻는다. 참이면 고른 것들의 값이 서로 다른 것이다. "Multiple Values"를
    // 보이고, 새로 친 값만 쓴다.
    Delegate<bool()> mixed{};
    // 앞의 값과 다른 값만 온다. 받지 않으면 칸은 read의 값으로 돌아간다.
    Delegate<void(double)> write{};
    // 비어 있으면 늘 켜져 있다.
    Delegate<bool()> enabled{};
    // 끌 때의 범위다. 친 값은 자르지 않는다. 비어 있으면 끝이 없다.
    Delegate<Optional<InspectorSliderRange>()> slider{};
    // 툴팁을 열 때마다 묻는다. 비어 있으면 값이 보인다.
    Delegate<Text()> toolTip{};
    // 친 값도 이보다 작아지지 않는다. 비어 있으면 끝이 없다.
    Optional<double> minimum{};
    bool isInteger = false;
    // 끌기를 취소하면 끌기 전의 값을 쓴다. 실행 취소에 남지 않는 값에만 쓴다.
    bool isLive = false;
    // isLive일 때만 부른다. 비어 있어도 된다.
    Delegate<void(AnimationCellDrag)> drag{};
};

// 축마다 수 하나가 있는 칸이다. 끄는 동안에도 쓴다.
struct AnimationVectorCell {
    // 2부터 ui::MaxVectorComponents까지다.
    uint32 componentCount = 2;
    // 축의 지금 값이다. 비어 있으면 그 축이 비고, 모두 비면 칸이 꺼진다.
    Delegate<Optional<double>(uint32)> read{};
    // 앞의 값과 다른 값만 온다.
    Delegate<void(uint32, double)> write{};
    Delegate<bool()> enabled{};
    // 비어 있어도 된다.
    Delegate<void(AnimationCellDrag)> drag{};
};

// 고칠 수 있는 한 줄 글이다. Enter나 초점을 잃을 때 쓴다. Esc는 앞의 글로 돌아간다.
struct AnimationTextCell {
    // 지금 글을 out에 쓴다. out은 비어 있다. 실패하면 앞의 글을 그대로 보인다.
    Delegate<Result<void>(String&)> read{};
    // 참이면 고른 것들의 글이 서로 다른 것이다. read를 부르지 않고 빈칸에 "Multiple Values"를
    // 흐리게 보이고, 새로 친 글만 쓴다.
    Delegate<bool()> mixed{};
    // 보이던 것과 다른 글만 온다. 받지 않으면 칸은 read의 글로 돌아간다.
    Delegate<void(StringView)> write{};
    Delegate<bool()> enabled{};
    // 굵은 글로 보인다. 목록에서 줄의 이름이 되는 칸에 쓴다.
    bool isBold = false;
};

// 체크 상자다. read가 비어 있는 값을 돌려주면 꺼진다.
struct AnimationCheckCell {
    Delegate<Optional<bool>()> read{};
    // read가 비었을 때 묻는다. 참이면 고른 것들의 값이 서로 다른 것이다. 누르면 켠다.
    Delegate<bool()> mixed{};
    Delegate<void(bool)> write{};
    Delegate<bool()> enabled{};
};

// 목록에서 하나를 고르는 칸이다. 항목은 만들 때 정해진다.
struct AnimationChoiceCell {
    Span<const Text> options{};
    // 고른 항목의 번호다. 비어 있으면 아무것도 고르지 않은 모양이다.
    Delegate<Optional<uint32>()> read{};
    // 아무것도 고르지 않았을 때 보일 글이다. 비어 있으면 빈칸이다.
    Text emptyText{};
    Delegate<void(uint32)> write{};
    Delegate<bool()> enabled{};
};

// 글이나 그림, 또는 둘 다 있는 단추다.
struct AnimationButtonCell {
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
class AnimationCells final {
public:
    using ElementResult = Result<SharedPtr<ui::Element>>;

    explicit AnimationCells(Allocator& allocator) noexcept;
    ~AnimationCells() noexcept;

    AnimationCells(const AnimationCells&) = delete;
    AnimationCells& operator=(const AnimationCells&) = delete;

    ElementResult MakeNumber(Allocator& allocator, const InspectorRowUi& ui,
                             AnimationNumberCell&& cell) noexcept;
    ElementResult MakeVector(Allocator& allocator, const InspectorRowUi& ui,
                             AnimationVectorCell&& cell) noexcept;
    ElementResult MakeTextBox(Allocator& allocator, const InspectorRowUi& ui,
                              AnimationTextCell&& cell) noexcept;
    ElementResult MakeCheck(Allocator& allocator, const InspectorRowUi& ui,
                            AnimationCheckCell&& cell) noexcept;
    ElementResult MakeChoice(Allocator& allocator, const InspectorRowUi& ui,
                             AnimationChoiceCell&& cell) noexcept;
    ElementResult MakeButton(Allocator& allocator, const InspectorRowUi& ui,
                             AnimationButtonCell&& cell) noexcept;
    // 한 줄 글이다. 넘치면 줄이고 툴팁에 모두 보인다.
    ElementResult MakeText(Allocator& allocator, const InspectorRowUi& ui,
                           Delegate<Text()>&& text) noexcept;
    // 오류 아이콘과 그 까닭이다. 까닭은 MakeText의 글이다.
    ElementResult MakeIssue(Allocator& allocator, const InspectorRowUi& ui,
                            Delegate<Text()>&& reason) noexcept;
    // 열 때마다 text를 묻는 툴팁을 target에 단다.
    static Result<void> SetToolTip(ui::Element& target, Allocator& allocator,
                                   const InspectorRowUi& ui, Delegate<Text()>&& text) noexcept;

    // 위의 것이 아닌 칸이다. refresh를 지금 한 번 부르고, element가 사는 동안 Refresh마다 부른다.
    // release는 살아 있는 칸에 Clear가 한 번 부른다. 문서를 스스로 쥔 칸이 여기서 놓는다.
    Result<void> Follow(const SharedPtr<ui::Element>& element, Delegate<void()>&& refresh,
                        Delegate<void()>&& release = {}) noexcept;

    // 살아 있는 칸을 모두 지금 값으로 맞춘다. 칸의 값을 치거나 끄는 중이면 에셋의 값이 바뀐 때만
    // 건드린다. refresh 안에서 칸을 만들지 않는다.
    void Refresh() noexcept;
    void Clear() noexcept;

private:
    struct Entry {
        WeakPtr<ui::Element> element;
        Delegate<void()> refresh;
        Delegate<void()> release;
    };

    Allocator& allocator_;
    Array<Entry> entries_;
};

} // namespace rocks::editor
