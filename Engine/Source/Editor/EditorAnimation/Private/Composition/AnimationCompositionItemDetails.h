#pragma once

#include "../Timeline/AnimationTimelineItem.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>

namespace rocks {

struct AnimationCompositionSection;
struct AnimationCompositionSegment;

} // namespace rocks

namespace rocks::ui {

class Element;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationCells;
class AnimationCompositionEdits;
class AnimationEventCommands;
class AnimationEventDetails;
class AnimationEventEditing;

// 타임라인에서 고른 섹션과 세그먼트와 이벤트의 Details다(Docs/Design/AnimationComposition 13.14.8,
// 13.16.8절 — UE 섹션과 세그먼트와 이벤트의 Details). 에셋의 필드는 모두 숨기고 고른 것의 행만
// 놓는다. 이벤트의 행은 AnimationEventDetails가 놓는다. 여럿이면 값이 같은 칸은 그 값을, 다른 칸은
// "Multiple Values"를 보이고, 쓰면 모두에 한 단계로 쓴다. UI 스레드 전용이다.
//
// 사용 예(창이 details를 쥔다):
//   (void)details->Start({.edits = &edits, .cells = &cells, ...});
//   args.instanceLayouts = details->Layouts();   // AssetDetailsArgs
//   ...
//   if (const auto changed = details->SetItems(selected.View()); changed && changed.Value()) {
//       // HasItems가 바뀌었으면 화면의 대상을 준다(AssetDetailsContent::retarget)
//   }
class AnimationCompositionItemDetails final
    : public EnableSharedFromThis<AnimationCompositionItemDetails> {
public:
    // 포인터는 Release까지 산다. 번호는 AnimationCompositionEdits의 것이다(SectionNumber 등).
    struct StartArgs {
        AnimationCompositionEdits* edits = nullptr;
        AnimationCells* cells = nullptr;
        // 이벤트를 읽고 고치는 길과 그 명령이다.
        AnimationEventEditing* eventEditing = nullptr;
        AnimationEventCommands* eventCommands = nullptr;
        // 섹션의 이름과 시작(초)을 바꾸는 일이다. 타임라인의 메뉴와 같은 것을 쓴다.
        Delegate<void(uint32, StringView)> renameSection{};
        Delegate<void(uint32, double)> setSectionTime{};
        // 세그먼트의 클립을 바꾸는 일과, 바꿀 수 있어 보이는지다.
        Delegate<void(uint32, AssetId)> replaceClip{};
        Delegate<bool(uint32, AssetId)> couldReplace{};
    };

    explicit AnimationCompositionItemDetails(Allocator& allocator) noexcept;
    ~AnimationCompositionItemDetails() noexcept;

    AnimationCompositionItemDetails(const AnimationCompositionItemDetails&) = delete;
    AnimationCompositionItemDetails& operator=(const AnimationCompositionItemDetails&) = delete;

    // 오류: 재료가 모자람 InvalidArgument, 할당 실패.
    Result<void> Start(StartArgs&& args) noexcept;
    // 그 뒤 남은 행은 아무 일도 하지 않는다.
    void Release() noexcept;

    // 이 객체의 것이다. 속성 화면이 놓일 때까지 이 객체도 살아야 한다.
    Span<const InspectorInstanceLayout> Layouts() const noexcept {
        return Span<const InspectorInstanceLayout>(layouts_, 1);
    }

    // 보일 것을 바꾼다. 순서는 보지 않는다. 앞의 것과 다르면 참이고, 다음 Refresh가 행을 다시 짓게
    // 한다. 앞의 행에 남은 칸은 앞의 것에 쓴다. 오류: 할당 실패(앞의 것이 남는다).
    Result<bool> SetItems(Span<const ui::TrackItemId> items) noexcept;

    // 섹션이나 세그먼트나 이벤트가 하나라도 있는지다.
    bool HasItems() const noexcept;

    // 행의 구성이 바뀌었으면 다시 짓게 한다. 값만 바뀐 것은 AnimationCells가 맞춘다.
    void Refresh() noexcept;

private:
    // 고른 섹션과 세그먼트다. 행의 칸이 함께 쥔다. 번호는 커지는 순서다.
    struct Items {
        explicit Items(Allocator& allocator) noexcept : sections(allocator), segments(allocator) {
        }

        Array<uint32> sections;
        Array<uint32> segments;
    };

    // 행의 구성을 정하는 값이다.
    struct Shape {
        explicit Shape(Allocator& allocator) noexcept : sections(allocator), slots(allocator) {
        }

        bool operator==(const Shape& other) const noexcept;

        SharedPtr<const Items> items;
        // 다음 섹션과 연결할 슬롯의 목록이다. 고른 섹션이 가리키는 없는 이름도 끝에 있다. 칸이 그
        // 이름을 보여야 무엇이 잘못인지 알 수 있다.
        Array<Name> sections;
        Array<Name> slots;
        // 묶음의 머리에 보일 이름을 정한다. 하나만 골랐을 때만 있다.
        Name sectionName{};
        AssetId segmentClip{};
        // 클립의 이름을 바꿔도 머리가 따라간다.
        Text segmentName{};
        bool hasSectionIssue = false;
        bool hasSegmentIssue = false;
        bool hasLongSegment = false;
    };

    enum class NumberField : uint8 {
        SectionStart,
        ClipStart,
        ClipEnd,
        PlayRate,
        LoopCount,
    };

    enum class ChoiceField : uint8 {
        NextSection,
        LinkMethod,
        LinkSlot,
    };

    using ElementResult = Result<SharedPtr<ui::Element>>;

    Result<void> ReadShape(Shape& out) const noexcept;
    Result<void> Customize(InspectorLayoutBuilder& layout) noexcept;
    Result<void> HideFields(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddSectionRows(InspectorLayoutBuilder& layout) noexcept;
    Result<void> AddSegmentRows(InspectorLayoutBuilder& layout) noexcept;
    // 문제의 까닭이다. isSection이 아니면 세그먼트의 것이다.
    Result<void> AddIssueRow(InspectorLayoutBuilder& layout, bool isSection) noexcept;
    Text SectionTitle() const noexcept;
    Text SegmentTitle() const noexcept;
    Text IssueText(const Items& items, bool isSection) const noexcept;

    ElementResult MakeIssueCell(bool isSection, Allocator& allocator) noexcept;
    InspectorCustomRow MakeNumberRow(NumberField field) noexcept;
    InspectorCustomRow MakeChoiceRow(ChoiceField field) noexcept;
    ElementResult MakeNameCell(Allocator& allocator) noexcept;
    ElementResult MakeNumberCell(NumberField field, Allocator& allocator) noexcept;
    ElementResult MakeChoiceCell(ChoiceField field, Allocator& allocator) noexcept;
    ElementResult MakeAnimationCell(Allocator& allocator) noexcept;
    ElementResult MakeResetLengthCell(Allocator& allocator) noexcept;

    // 고른 것 하나의 값이다. 없어진 번호면 비어 있다.
    Optional<double> ReadNumber(NumberField field, uint32 number) const noexcept;
    Optional<uint32> ReadChoice(ChoiceField field, uint32 number) const noexcept;
    // 모두 같으면 그 값, 아니면 비어 있다. isMixed는 서로 다른지다.
    Optional<double> ReadNumbers(NumberField field, const Items& items,
                                 bool& isMixed) const noexcept;
    void WriteNumber(NumberField field, const Items& items, double value) noexcept;
    void WriteChoice(ChoiceField field, const Items& items, uint32 choice) noexcept;
    void WriteName(const Items& items, StringView text) noexcept;
    void ResetLength(const Items& items) noexcept;
    // 고른 것 모두에 change를 한 단계로 한다. 하나라도 받지 않으면 모두 그대로다.
    void EditSections(StringView title, const Items& items,
                      const Delegate<Result<void>(AnimationCompositionSection&)>& change) noexcept;
    void EditSegments(StringView title, const Items& items,
                      const Delegate<Result<void>(AnimationCompositionSegment&)>& change) noexcept;
    bool CanEdit() const noexcept;
    bool IsFirstSection(const Items& items) const noexcept;

    Allocator& allocator_;
    StartArgs args_{};
    InspectorInstanceLayout layouts_[1]{};
    // 마지막으로 지을 때의 것이다.
    InspectorRowUi rowUi_{};
    InspectorRefreshRequest refresh_{};
    Shape shape_;
    // 지금 고른 것이다. 다시 지으면 shape_.items가 된다.
    SharedPtr<const Items> items_;
    SharedPtr<AnimationEventDetails> events_;
};

} // namespace rocks::editor
