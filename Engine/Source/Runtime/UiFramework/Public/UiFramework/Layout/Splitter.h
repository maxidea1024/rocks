#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Optional.h>
#include <UiCore/Element.h>
#include <UiCore/Styles/SplitterStyle.h>
#include <UiFramework/Layout/SplitterResizeMode.h>
#include <UiFramework/Layout/SplitterSlotArgs.h>
#include <UiFramework/Layout/StackPanel.h>

namespace rocks::ui {

// 분할 막대 기본값이다(UE SSplitter — 최소 칸 길이 20, 26.4절).
inline constexpr float SplitterMinimumSlotSize = 20.0f;

// 칸 사이 손잡이를 끌어 크기를 나누는 패널이다(Docs/Design/UiToolkit 26.4절 — UE SSplitter). 칸은
// 비율(값의 몫)이나 내용 크기다. 배치는 UE ArrangeChildrenForLayout과 같다: 접힌 칸은 0, 손잡이
// 공간을 뺀 나머지를 비율로 나누고, 공간이 최소 합보다 크면 최소보다 작은 칸은 앞 칸에서 빌리고
// 모자라면 뒤 칸에서 빌린다. 손잡이를 왼쪽 버튼으로 끌면 앞 칸과 뒤 칸(크기 조절 모드)에 나눈다.
// 끌기 기준은 배치된 크기이고 끝나면 끝 콜백이다. 손잡이 위 두 번 누르기는 최대 크기 질의가 묶였을
// 때만 앞 칸을 그 크기로 맞춘다. 손잡이는 자식 위에 그린다(스타일 "Splitter").
//
// UE와 다른 점: UE ClampChild는 최소 칸 길이를 무시한다(858–864행) — Rocks는 max(최소 칸 길이,
// 칸 최소)로 자른다.
//
// 사용 예(콘텐츠 브라우저 원본 | 자산 보기):
//   auto split = SharedPtr<Splitter>::TryMake(allocator, allocator);
//   (void)split.Value()->AddSlot(sources, {.value = 0.25f, .minSize = 120});
//   (void)split.Value()->AddSlot(assets, {.value = 0.75f});
class ROCKS_UIFRAMEWORK_API Splitter final : public Element {
    ROCKS_UI_ELEMENT(Splitter, Element)

public:
    // 손잡이 위 두 번 누르기가 앞 칸에 맞출 크기다(손잡이 번호 — 없으면 아무것도 하지 않는다).
    using MaxSlotSizeQuery = Delegate<Optional<Vec2>(usize)>;

    explicit Splitter(Allocator& allocator) noexcept;

    void SetOrientation(StackDirection orientation) noexcept;
    StackDirection GetOrientation() const noexcept;
    void SetResizeMode(SplitterResizeMode mode) noexcept;
    // 최소 칸 길이다(UE MinimumSlotHeight). 음수·비유한이면 InvalidArgument다.
    Result<void> SetMinimumSlotSize(float size) noexcept;
    // 스타일을 고정한다(앱 스타일 "Splitter"를 받지 않는다). 두께가 0 이상 유한수가 아니면
    // InvalidArgument다.
    Result<void> SetStyle(const SplitterStyle& style) noexcept;
    const SplitterStyle& GetStyle() const noexcept;

    // 칸을 뒤에 더한다. 값·최소가 0 이상 유한수가 아니면 InvalidArgument다(값 0인 비율 칸은 공간을
    // 받지 않는다).
    Result<void> AddSlot(const SharedPtr<Element>& child, SplitterSlotArgs args = {}) noexcept;
    // 기본 칸 설정(비율 1)으로 더한다.
    Result<void> TryAddChild(const SharedPtr<Element>& child) noexcept override;
    bool RemoveChild(Element& child) noexcept override;
    usize SlotCount() const noexcept;
    float SlotValue(usize index) const noexcept;
    Result<void> SetSlotValue(usize index, float value) noexcept;
    // 칸의 크기 규칙과 최소 길이를 바꾼다(몫은 그대로다). 접으면 머리 높이만 쓰고 펼치면 남은
    // 길이를 나누는 영역처럼, 내용의 상태에 따라 규칙이 바뀌는 칸에 쓴다(UE SSplitter 칸의
    // SizeRule·MinSize 속성). 없는 칸이거나 최소가 0 이상 유한수가 아니면 InvalidArgument다.
    //
    // 사용 예(펼침 영역을 쌓은 세로 막대):
    //   (void)split->SetSlotSizing(0, expanded ? SplitterSizeRule::FractionOfParent
    //                                          : SplitterSizeRule::SizeToContent, 32);
    Result<void> SetSlotSizing(usize index, SplitterSizeRule rule, float minSize) noexcept;
    // 칸 값을 바깥에서 읽는다(Docs/Design/UiToolkit 35.2절 d3a1 — 여러 행의 분할 막대가 한 열 폭을
    // 나눠 쓴다). 묶이면 배치·SlotValue가 저장 값 대신 이것을 부르고, 끌기는 칸의 onResized로
    // 알린다(바깥 값을 바꾸는 것은 호출자다). 빈 delegate는 저장 값으로 돌아간다. 범위 밖은
    // InvalidArgument다. 0 이하·무한 값을 돌려주면 0으로 본다.
    //
    // 사용 예(디테일 격자 행):
    //   (void)split->AddSlot(value, {.value = 0.6f, .onResized =
    //   Delegate<void(float)>::CreateLambda(
    //                                    [&columns](float v) noexcept { columns.SetValueRatio(v);
    //                                    })});
    //   (void)split->SetSlotValueSource(1, Delegate<float()>::CreateLambda(
    //       [&columns]() noexcept { return columns.ValueRatio(); }));
    Result<void> SetSlotValueSource(usize index, Delegate<float()>&& source) noexcept;
    // 올린 손잡이를 바깥에서 정한다(묶이면 강조는 이 값 — 여러 행이 한 손잡이를 함께 올린다). 자기
    // 판정이 바뀌면 SetOnHoveredHandleChanged로 알린다(바깥이 그 값을 모든 행에 나눈다).
    void SetHoveredHandleSource(Delegate<Optional<usize>()>&& source) noexcept;
    void SetOnHoveredHandleChanged(Delegate<void(Optional<usize>)>&& callback) noexcept;
    // 마지막 배치의 칸 시작(주축 로컬)·길이다(시험·앱 저장·열 머리의 열 배치).
    float SlotOffset(usize index) const noexcept;
    float SlotLength(usize index) const noexcept;

    void SetOnFinishedResizing(Delegate<void()>&& callback) noexcept;
    void SetOnGetMaxSlotSize(MaxSlotSizeQuery&& query) noexcept;
    // 올린 손잡이(끄는 중이면 끄는 손잡이)다. 손잡이 i는 칸 i와 그 뒤 칸 사이다.
    Optional<usize> HoveredHandle() const noexcept;
    bool IsResizing() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    // 가로 분할 막대를 폭 width에 놓을 때의 크기다. 배치와 같은 규칙으로 나눈 칸 폭에서 자식을 다시
    // 재므로, 칸 안에서 줄을 바꾸는 글이 있으면 그만큼 높아진다. 세로 분할 막대는 원하는 크기
    // 그대로다. 지금 칸과 손잡이의 자리는 바꾸지 않는다.
    Vec2 MeasureForWidth(float width) noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaintOverlay(PaintList& list, int32 layer) const noexcept override;
    // 손잡이 위 누름은 미리보기(루트부터)에서 받는다 — 판정 두께가 손잡이보다 넓어 이웃 칸(머리 칸
    // 버튼 등)과 겹치는 자리에서도 커서가 보인 그대로 끌기가 시작된다.
    PointerReply OnPreviewPointerDown(const PointerEvent& event) noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 userId,
                              uint32 pointerId) noexcept override;
    input::MouseCursor QueryMouseCursor(Vec2 position) const noexcept override;

private:
    struct SlotState {
        SplitterSizeRule sizeRule = SplitterSizeRule::FractionOfParent;
        float value = 1.0f;
        float minSize = 0.0f;
        bool resizable = true;
        Delegate<void(float)> onResized{};
        // 바깥 값(SetSlotValueSource)이다.
        Delegate<float()> valueSource{};
    };

    // 칸 index의 지금 값(바깥 값 또는 저장 값)이다.
    float CurrentValue(usize index) const noexcept;
    // 올림 판정을 바꾸고(바뀌었으면) 알린다.
    void SetHovered(Optional<usize> handle) noexcept;

    void ApplyStyles(const UiHostServices& host) noexcept override;
    usize Axis() const noexcept;
    bool IsCollapsed(usize index) const noexcept;
    bool CanResize(usize index) const noexcept;
    float ClampSlot(usize index, float proposed) const noexcept;
    // 배치 계산(UE ArrangeChildrenForLayout) — 칸마다 시작·길이를 lengths_·offsets_에 쓴다.
    void Layout(Vec2 size) noexcept;
    float HandleSpace(usize visibleSlots) const noexcept;
    usize HandleSlotLimit() const noexcept;
    // 칸 하나와 뒤 손잡이가 차지하는 픽셀 맞춤 길이다(Layout·HandleCenter 공용).
    float SnappedSlotSpan(usize slot) const noexcept;
    float HandleCenter(usize slot) const noexcept;
    Optional<usize> HandleAt(Vec2 local) const noexcept;
    Optional<usize> ResizableAfter(usize handle) const noexcept;
    void ResizeByDelta(usize handle, float delta) noexcept;
    void ResizeByPointer(usize handle, Vec2 local) noexcept;
    void SetSlotSize(usize index, float coefficients, float length, float total) noexcept;

    Allocator& allocator_;
    Array<SlotState> slots_;
    Array<float> lengths_;
    Array<float> offsets_;
    StackDirection orientation_ = StackDirection::Horizontal;
    SplitterResizeMode resizeMode_ = SplitterResizeMode::FixedPosition;
    float minimumSlotSize_ = SplitterMinimumSlotSize;
    SplitterStyle style_;
    bool styleExplicit_ = false;
    Optional<usize> hovered_{};
    // 끌기를 끝낸다(놓기·취소·capture 잃음 공통 — 끝 콜백을 한 번 부른다, 26.4절).
    void EndResize() noexcept;
    bool resizing_ = false;
    PointerSource resizeSource_ = PointerSource::Mouse;
    uint32 resizeUser_ = 0;
    uint32 resizePointer_ = 0;
    // 누른 자리와 손잡이 가운데의 차이다(Rocks — UE는 가운데 기준이라 가운데가 아닌 자리를 누르면
    // 첫 이동에 손잡이가 포인터로 뛴다). 끄는 동안 손잡이는 이 차이를 유지한 채 포인터를 따른다.
    float grabOffset_ = 0.0f;
    Delegate<void()> finished_;
    MaxSlotSizeQuery maxSlotSize_;
    Delegate<Optional<usize>()> hoveredSource_;
    Delegate<void(Optional<usize>)> hoveredChanged_;
};

} // namespace rocks::ui
