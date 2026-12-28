#pragma once

#include "AnimationEventWorkspace.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Localization/Text.h>

namespace rocks {

struct AnimationEventLimits;
struct ClipEvent;

} // namespace rocks

namespace rocks::ui {

class MenuBuilder;

} // namespace rocks::ui

namespace rocks::editor {

struct AnimationCopiedEvents;

// 이벤트를 붙일 자리다.
struct AnimationEventPasteSpot {
    // 가장 위의 이벤트가 올 트랙의 번호(AnimationEventEditing::TrackNumber)다. 비어 있으면 첫
    // 트랙이다.
    Optional<uint32> track{};
    // 첫 이벤트가 올 시간(초)이다. 비어 있으면 복사한 시간 그대로다.
    Optional<double> time{};
};

// 이벤트와 이벤트 트랙에 하는 일과 그 메뉴다(Docs/Design/AnimationComposition 13.16.7절). 어느
// 것이든 실행 취소 한 단계이고, 할 수 없으면 아무것도 바꾸지 않는다. 컴포지션과 클립의 편집기가
// 함께 쓴다. 단축키와 메뉴를 여는 것은 편집기의 일이다.
//
// 인자의 number는 AnimationEventEditing의 번호다. 없어진 번호는 건너뛴다. 메뉴 항목이 창보다 오래
// 남을 수 있어 약하게 가리킨다. UI 스레드 전용이다.
//
// 사용 예:
//   auto events = SharedPtr<AnimationEventCommands>::TryMake(allocator, allocator);
//   (void)events.Value()->Start({.editing = &editing, .tracks = &tracks, ...});
//   if (events.Value()->CanDuplicate()) { events.Value()->Duplicate(); }
//   events.Value()->Release();   // editing과 트랙을 놓기 전에
class AnimationEventCommands final : public EnableSharedFromThis<AnimationEventCommands> {
public:
    explicit AnimationEventCommands(Allocator& allocator) noexcept;
    ~AnimationEventCommands() noexcept;

    AnimationEventCommands(const AnimationEventCommands&) = delete;
    AnimationEventCommands& operator=(const AnimationEventCommands&) = delete;

    // 이벤트 줄에 메뉴를 단다. 오류: 재료가 모자람 InvalidArgument, 두 번 AlreadyExists.
    Result<void> Start(AnimationEventWorkspace&& workspace) noexcept;
    // 그 뒤에는 모든 명령이 꺼지고 메뉴가 비어 있다. onNotice 안에서 불러도 된다.
    void Release() noexcept;

    // ---- 고른 이벤트 ----

    bool CanRemove() const noexcept;
    bool CanCopy() const noexcept;
    bool CanCut() const noexcept;
    bool CanDuplicate() const noexcept;
    // 클립보드의 글이 이벤트이고 붙일 수 있는지다. 판이 달라도 참이고, 누르면 까닭을 알린다.
    bool CanPaste() const noexcept;

    // 고른 이벤트만 지운다. 함께 고른 다른 것은 남는다.
    void Remove() noexcept;
    // 복사했으면 참이다.
    bool Copy() noexcept;
    void Cut() noexcept;
    // 같은 트랙에서 원본의 뒤에 놓고 새것을 고른다.
    void Duplicate() noexcept;
    // 모자란 트랙은 만든다. 붙인 것을 고른다.
    void Paste(const AnimationEventPasteSpot& spot) noexcept;

    // ---- 이벤트 ----

    // 이벤트를 더할 수 없는 까닭이다. 더할 수 있으면 빈 Text다.
    Text AddProblem() const noexcept;
    // 이벤트의 이름으로 쓸 수 없는 까닭이다. 쓸 수 있으면 빈 Text다.
    Text NameProblem(StringView name) const noexcept;
    // time(초)에 놓을 새 이벤트의 시작이다. 프레임에 맞추는 중이면 맞추고 길이 안으로 자른다.
    // 구간이면 끝의 한 프레임 앞까지다.
    double NewTime(double time, bool isRanged) const noexcept;
    // NewTime의 자리에 만들고 고른다. 구간의 길이는 한 프레임이다.
    void Add(StringView name, const Optional<uint32>& track, double time, bool isRanged) noexcept;

    void Rename(Span<const uint32> numbers, StringView name) noexcept;
    void SetWeightThreshold(Span<const uint32> numbers, double threshold) noexcept;
    // 종류의 이름이다. 빈 글이면 비운다.
    void SetType(Span<const uint32> numbers, StringView type) noexcept;
    void SetImmediate(Span<const uint32> numbers, bool isImmediate) noexcept;
    // 모두의 시작을 seconds로 옮긴다. 0초와 길이 안으로 자른다.
    void SetTime(Span<const uint32> numbers, double seconds) noexcept;
    // 구간의 길이다. 한 프레임과 타임라인의 끝으로 자른다. 시점 이벤트에는 쓰지 않는다.
    void SetDuration(Span<const uint32> numbers, double seconds) noexcept;

    using EventChange = Delegate<void(ClipEvent&)>;
    // numbers의 이벤트마다 change를 한 단계로 한다. 위에 없는 값을 쓸 때다. title은 실행 취소
    // 목록에 보이는 이름이고 여럿이면 manyTitle이다.
    void Change(StringView title, StringView manyTitle, Span<const uint32> numbers,
                const EventChange& change) noexcept;

    // ---- 트랙 ----

    // before의 위에, 비어 있으면 끝에 트랙을 넣고 그 이름의 칸을 연다.
    void InsertTrack(const Optional<uint32>& before) noexcept;
    // 이벤트는 옆 트랙으로 간다. 하나는 남는다.
    void RemoveTrack(uint32 number) noexcept;

    // ---- 메뉴(AnimationEventCommandsMenu.cpp) ----

    // 고른 이벤트의 값을 고치는 항목이다. 지금 고른 것에 쓴다. Cut 등은 편집기가 더한다.
    void FillEventMenu(ui::MenuBuilder& menu) noexcept;
    // Add Event…와 Add Ranged Event…다. track과 time은 누른 자리다.
    void FillAddMenu(ui::MenuBuilder& menu, const Optional<uint32>& track, double time) noexcept;
    // Paste at Original Time이다.
    void AddPasteAtOriginalTime(ui::MenuBuilder& menu, const Optional<uint32>& track) noexcept;
    // 트랙 줄의 메뉴다. 머리 줄이면 track이 비어 있다.
    void FillTrackMenu(ui::MenuBuilder& menu, const Optional<uint32>& track) noexcept;

private:
    using NamePicked = Delegate<void(StringView)>;

    // 다시 읽는다. 놓았으면 거짓이다.
    bool Refresh() const noexcept;
    bool CanEdit() const noexcept;
    double FrameLength() const noexcept;
    AnimationEventLimits Limits() const noexcept;
    // 고른 이벤트의 자리(Draft)다. 앞에서부터다. 읽지 못하면 비어 있고 Warning이다.
    Array<uint32> ReadSelected() const noexcept;
    bool HasSelected() const noexcept;
    void Notify(const Text& reason) const noexcept;
    void SelectEvents(Span<const uint32> numbers) noexcept;

    bool RemoveSelected(StringView title, StringView manyTitle) noexcept;
    // 클립보드의 이벤트를 읽는다. 읽지 못하면 까닭을 알리고 거짓이다.
    bool ReadClipboard(AnimationCopiedEvents& out) noexcept;
    // 이 에셋에서 쓸 수 없는 값을 비운다. 즉시 표시를 껐으면 참이다.
    bool FitToAsset(AnimationCopiedEvents& copied) const noexcept;

    // ---- 메뉴 ----

    // 이름을 고르는 하위 메뉴다. 고르면 메뉴를 닫고 picked를 부른다.
    void AddNameMenu(ui::MenuBuilder& menu, Text&& label, Text&& toolTip, bool canPick,
                     NamePicked&& picked) noexcept;
    // 고를 이름이다. 이 에셋의 이벤트와 스켈레톤이 같은 에셋이 쓰는 것이다.
    Result<void> CollectNames(Array<String>& out) const noexcept;
    void AddTimes(ui::MenuBuilder& menu, uint32 number, const ClipEvent& event) noexcept;
    // seconds와 한도는 초다. isFrame이면 프레임 번호로 보이고 고친 값을 초로 바꿔 set에 준다.
    void AddTimeField(ui::MenuBuilder& menu, const Text& label, uint32 number, double seconds,
                      double first, double last, bool isFrame,
                      void (AnimationEventCommands::*set)(Span<const uint32>,
                                                          double) noexcept) noexcept;
    void AddWeight(ui::MenuBuilder& menu) noexcept;
    void AddImmediate(ui::MenuBuilder& menu) noexcept;

    Allocator& allocator_;
    AnimationEventWorkspace workspace_{};
    // 이벤트의 메뉴를 열 때 고른 번호다. 메뉴의 칸은 고른 것이 바뀌어도 이것에 쓴다.
    Array<uint32> targets_;
};

} // namespace rocks::editor
