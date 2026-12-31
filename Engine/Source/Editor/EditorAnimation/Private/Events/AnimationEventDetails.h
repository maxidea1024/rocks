#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>

namespace rocks {

struct ClipEvent;

} // namespace rocks

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationCells;
class AnimationEventCommands;
class AnimationEventEditing;

// 고른 이벤트의 속성 행이다(Docs/Design/AnimationComposition 13.16.8절 — UE 이벤트의 Details).
// 배치는 부르는 쪽의 것이고 이 객체는 행만 놓는다. 컴포지션과 클립의 편집기가 함께 쓴다. 여럿이면
// 값이 같은 칸은 그 값을, 다른 칸은 "Multiple Values"를 보이고, 쓰면 모두에 한 단계로 쓴다. 행의
// 칸은 만들 때 고른 것을 함께 쥐어, 다른 것을 고른 뒤 늦게 온 확정도 치던 것에 쓴다. UI 스레드
// 전용이다.
//
// 사용 예(배치의 주인):
//   details->Start({.editing = &editing, .commands = events, .cells = &cells});
//   (void)details->SetEvents(numbers);                 // 고른 것이 바뀌면
//   if (details->NeedsRebuild()) { refresh.Request(); } // 프레임마다
//   ...customize 안에서 details->AddRows(layout)
//   details->Release();                                // commands와 cells를 놓기 전에
class AnimationEventDetails final : public EnableSharedFromThis<AnimationEventDetails> {
public:
    // 행이 놓이는 범주다. 부르는 쪽이 범주의 순서를 정할 때 쓴다.
    static constexpr StringView EventCategory = "Animation Event";
    static constexpr StringView TriggerCategory = "Animation Event Trigger";
    static constexpr StringView LinkCategory = "Animation Event Link";

    // 포인터는 Release까지 산다.
    struct StartArgs {
        AnimationEventEditing* editing = nullptr;
        // 값은 메뉴와 같은 명령으로 쓴다.
        AnimationEventCommands* commands = nullptr;
        AnimationCells* cells = nullptr;
    };

    explicit AnimationEventDetails(Allocator& allocator) noexcept;
    ~AnimationEventDetails() noexcept;

    AnimationEventDetails(const AnimationEventDetails&) = delete;
    AnimationEventDetails& operator=(const AnimationEventDetails&) = delete;

    // 오류: 재료가 모자람 InvalidArgument.
    Result<void> Start(const StartArgs& args) noexcept;
    // 그 뒤 남은 행은 아무 일도 하지 않는다.
    void Release() noexcept;

    // 보일 이벤트의 번호(AnimationEventEditing::EventNumber)를 바꾼다. 순서는 보지 않는다. 앞의
    // 것과 다르면 참이다. 오류: 할당 실패(앞의 것이 남는다).
    Result<bool> SetEvents(Span<const uint32> numbers) noexcept;
    bool HasEvents() const noexcept;

    // 마지막 AddRows 뒤에 행의 구성이 달라졌는지다. 값만 바뀐 것은 AnimationCells가 맞춘다. 구성을
    // 읽지 못하면 거짓이다.
    bool NeedsRebuild() const noexcept;

    // 고른 이벤트의 행을 놓는다. 고른 것이 없어도 부른다. 그때는 구성만 적는다. 오류: 놓은 뒤
    // NotReady, 행을 놓는 오류.
    Result<void> AddRows(InspectorLayoutBuilder& layout) noexcept;

    // 숫자, 체크, 고르기로 고치는 값이다. 이름과 종류와 설정은 따로 있다.
    enum class Field : uint8 {
        Time,
        Duration,
        WeightThreshold,
        Chance,
        OnDedicatedServer,
        OnFollower,
        FilterType,
        FilterLod,
        LinkMethod,
        LinkSlot,
        Immediate,
        Count
    };

private:
    using Numbers = Array<uint32>;
    using ElementResult = Result<SharedPtr<ui::Element>>;

    // 행의 구성을 정하는 값이다.
    struct Shape {
        explicit Shape(Allocator& allocator) noexcept : slots(allocator) {
        }

        bool operator==(const Shape& other) const noexcept;

        SharedPtr<const Numbers> events;
        // 연결할 슬롯의 목록이다. 고른 이벤트가 가리키는 없는 이름도 끝에 있다.
        Array<Name> slots;
        // 하나만 골랐을 때의 머리 글이다.
        Text label{};
        // 하나만 골랐을 때 에셋에서의 자리다. 설정의 행이 이 자리를 가리킨다.
        Optional<uint32> index;
        bool hasIssue = false;
        // 고른 것이 모두 구간인지다.
        bool areRanged = false;
    };

    // 고른 것 모두의 값이다. value는 모두 같을 때만 있다.
    struct Shared {
        Optional<double> value;
        bool isMixed = false;
    };

    Result<void> ReadShape(Shape& out) const noexcept;
    Result<void> AddEventRows(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddSettingsRow(InspectorLayoutBuilder& layout) noexcept;
    Text Title() const noexcept;

    // ---- 칸(AnimationEventDetailsCells.cpp) ----

    InspectorCustomRow MakeRow(Field field) noexcept;
    InspectorCustomRow MakeNameRow(bool isType) noexcept;
    ElementResult MakeCell(Field field, Allocator& allocator) noexcept;
    ElementResult MakeNumberCell(Field field, Allocator& allocator) noexcept;
    ElementResult MakeCheckCell(Field field, Allocator& allocator) noexcept;
    ElementResult MakeChoiceCell(Field field, Allocator& allocator) noexcept;
    ElementResult MakeNameCell(bool isType, Allocator& allocator) noexcept;
    ElementResult MakeIssueCell(Allocator& allocator) noexcept;
    ElementResult MakeManySettingsCell(Allocator& allocator) noexcept;

    bool CanEdit() const noexcept;
    // 필드를 고칠 수 있는지다. 거르는 LOD는 고른 것이 모두 LOD로 거를 때만이다.
    bool CanEditField(Field field, const Numbers& events) const noexcept;
    // 시간과 길이는 끄는 동안 화면에 보이는 값이다. 없는 이벤트거나 목록에 없는 슬롯이면 비어 있다.
    Optional<double> Read(Field field, uint32 number) const noexcept;
    Optional<double> ReadValue(Field field, const ClipEvent& event) const noexcept;
    Shared ReadAll(Field field, const Numbers& events) const noexcept;
    void Write(Field field, const Numbers& events, double value) noexcept;
    // 이름이나 종류다. 비어 있으면 서로 다르거나 없어진 것이 있는 것이고, 다르면 isMixed가 참이다.
    Optional<Name> ReadName(bool isType, const Numbers& events, bool& isMixed) const noexcept;
    Text IssueText(const Numbers& events) const noexcept;
    void RefreshCells() noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    // 마지막으로 지을 때의 것이다.
    InspectorRowUi rowUi_{};
    Shape shape_;
    // 지금 고른 것이다. 커지는 순서다. 다시 지으면 shape_.events가 된다.
    SharedPtr<const Numbers> events_;
};

} // namespace rocks::editor
