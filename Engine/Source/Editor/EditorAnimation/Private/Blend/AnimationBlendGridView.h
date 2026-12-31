#pragma once

#include "AnimationBlendDropMark.h"
#include "AnimationBlendGridDropHandler.h"
#include "AnimationBlendGridHint.h"
#include "AnimationBlendGridOptions.h"
#include "AnimationBlendGridTransform.h"

#include <AnimationRuntime/Blend/AnimationBlendLayout.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <Localization/Text.h>
#include <Object/AssetId.h>
#include <ToolElements/Editing/LabelPool.h>
#include <ToolElements/Editing/PointerGrip.h>
#include <UiCore/Element.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

class TextShaper;
class UiTimer;

} // namespace rocks::ui

namespace rocks::editor {

class AnimationBlendGridSource;

inline constexpr Vec2 AnimationBlendGridViewDefaultSize{320, 240};
// 이만큼 안에 있는 표본과 미리 보기 점을 잡는다(픽셀 — UE ClickAndHighlightThreshold).
inline constexpr float AnimationBlendGrabDistance = 12.0f;
// 표본을 이만큼 끌면 옮기기 시작한다(픽셀 — UE DragThreshold).
inline constexpr float AnimationBlendDragDistance = 3.0f;
// useGrid에서 자기 자리의 가중이 이 값 이하인 표본을 붉게 알린다(UE SampleLookupWeightThreshold).
inline constexpr float AnimationBlendLowSelfWeight = 0.2f;

// 블렌드의 축 위에 표본, 삼각형, 미리 보기 점을 그리고 끌어 옮기는 화면이다(Docs/Design/
// AnimationBlend 10.5절 — UE SBlendSpaceGridWidget). 삼각형과 가중은 재생이 쓰는 함수로 구하므로
// 보이는 것과 재생이 같다. 단추와 숫자 칸, 상태 줄은 AnimationBlendGrid가 둘러싼다.
//
// 자료는 AnimationBlendGridSource로 빌린다. 화면이 소스보다 먼저 사라지거나 SetSource(nullptr)를
// 불러야 한다. 밖에서 소스를 바꾸면(되돌리기 등) 다음 프레임에 스스로 다시 읽는다. readOnly면 읽지
// 않는다.
//
// 스레드: UI 스레드 전용이다.
//
// 사용 예:
//   auto grid = SharedPtr<AnimationBlendGridView>::TryMake(allocator, allocator, shaper);
//   (void)grid.Value()->Initialize({.source = &blend});
//   grid.Value()->SetOnPreviewMoved(...);            // 미리 보기 캐릭터에 입력을 준다
//   grid.Value()->SetPreview(input, smoothedInput);  // 프레임마다
class AnimationBlendGridView final : public ui::Element {
    ROCKS_UI_ELEMENT(AnimationBlendGridView, ui::Element)

public:
    struct Args {
        // null이면 빈 화면이다.
        AnimationBlendGridSource* source = nullptr;
        // 글자의 크기다. 0이면 작은 글자 크기다.
        float fontSize = 0.0f;
        // 그리기만 한다. 고르기, 끌기, 포커스가 없고 입력을 부모가 받는다(그래프 노드 안의 그림).
        // 소스가 바뀌는 것을 스스로 확인하지 않는다. 쓰는 쪽이 SetSource나 Refresh를 부른다.
        bool readOnly = false;
        // 축의 이름, 화살표, 양 끝의 값을 그린다.
        bool showsAxes = true;
    };

    // 처리기는 그 처리기 안에서도 뗄 수 있다(빈 것을 준다). 그 안에서 다른 것으로 바꾸지는 못한다.
    using ChangedHandler = Delegate<void()>;
    using PreviewHandler = Delegate<void(Vec2d)>;
    // sample은 누른 표본이다. 빈 곳이면 비어 있다.
    using ClickHandler = Delegate<void(const ui::PointerEvent&, const Optional<uint32>& sample)>;
    // 누른 키를 처리했으면 참이다.
    using KeyHandler = Delegate<bool(const ui::KeyEvent&)>;

    AnimationBlendGridView(Allocator& allocator, SharedPtr<ui::TextShaper> shaper) noexcept;
    ~AnimationBlendGridView() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나 글꼴 크기가 음수·비유한이면 InvalidArgument다.
    Result<void> Initialize(const Args& args) noexcept;
    // 소스를 바꾼다. 진행하던 끌기를 취소하고 고르기를 푼다.
    void SetSource(AnimationBlendGridSource* source) noexcept;
    AnimationBlendGridSource* Source() const noexcept;

    void SetOptions(const AnimationBlendGridOptions& options) noexcept;
    const AnimationBlendGridOptions& Options() const noexcept;
    // 마지막 배치에서 sample의 이름을 보였는지다. 자리가 없으면 이름을 켰어도 빠진다(시험·진단).
    bool IsNameShown(uint32 sample) const noexcept;

    // 미리 보기의 입력과 완화한 입력(축 값)이다. 가중은 완화한 것으로 구한다. input이 비면 점이
    // 없고 옮길 수도 없다. smoothed가 비면 input과 같다. 비유한 값은 없는 것으로 본다. 끌고 있는
    // 동안에는 끄는 자리가 먼저다. 처리기는 부르지 않는다.
    void SetPreview(const Optional<Vec2d>& input, const Optional<Vec2d>& smoothed) noexcept;
    const Optional<Vec2d>& Preview() const noexcept;
    // 사용자가 점을 옮길 때마다 부른다. 취소하면 처음 자리로 한 번 더 부른다.
    void SetOnPreviewMoved(PreviewHandler&& handler) noexcept;

    // 고른 표본의 번호다. 없는 번호면 고르기를 푼다. 끌고 있으면 무시한다.
    void Select(const Optional<uint32>& sample) noexcept;
    const Optional<uint32>& Selected() const noexcept;
    void SetOnSelectionChanged(ChangedHandler&& handler) noexcept;
    // 고른 표본, 소스, 끄는 상태, 할 수 있는 조작이 바뀐 뒤 부른다. 둘러싼 부품이 숫자 칸과 상태
    // 줄을 맞춘다.
    void SetOnStateChanged(ChangedHandler&& handler) noexcept;
    // 끌지 않은 오른쪽 클릭이다. 메뉴를 여는 자리다. 표본 위였으면 먼저 그것을 고른다.
    void SetOnRightClick(ClickHandler&& handler) noexcept;
    // 왼쪽을 두 번 눌렀을 때다. 그 누름은 끌기를 시작하지 않는다.
    void SetOnDoubleClick(ClickHandler&& handler) noexcept;

    // 화면이 포커스를 가졌을 때의 키다(단축키). 끄는 동안과 Esc는 화면이 먼저 받는다.
    void SetOnKey(KeyHandler&& handler) noexcept;

    // 끌어 온 것을 받을 처리기다. 읽기 전용이거나 소스가 없으면 부르지 않는다.
    void SetDropHandler(AnimationBlendGridDropHandler&& handler) noexcept;
    // 끌어 온 클립을 놓을 자리들을 그린다. 비우면 지운다(처리기의 over에서 부르고 leave에서
    // 지운다).
    void SetDropMarks(Span<const AnimationBlendDropMark> marks) noexcept;
    Span<const AnimationBlendDropMark> DropMarks() const noexcept;

    // 문맥 메뉴를 만드는 함수다. 비우면 열린 메뉴도 닫는다. 읽기 전용이면 아무 일도 없다.
    void SetMenuFactory(ui::MenuAnchor::MenuFactory&& factory) noexcept;
    // 창 좌표 지점에 메뉴를 연다. 오류: 읽기 전용 NotReady, MenuAnchor::OpenAt의 오류.
    Result<void> OpenMenu(Vec2 position, uint32 user) noexcept;
    // 메뉴를 여는 자리다(메뉴 문맥을 만들 때 쓴다). 읽기 전용이면 null이다.
    ui::MenuAnchor* Menu() const noexcept;

    // 창 좌표 지점에서 AnimationBlendGrabDistance 안의 가장 가까운 표본이다. 없으면 비어 있다.
    Optional<uint32> FindSample(Vec2 position) const noexcept;
    // 창 좌표 지점의 축 값이다(범위로 자른다). snaps거나 축이 snapToGrid면 눈금에 붙인다. 화면
    // 밖이거나 쓸 수 있는 축이 없으면 비어 있다.
    Optional<Vec2d> FindValue(Vec2 position, bool snaps) const noexcept;

    // 표본을 붙일 축 값이다: 마지막 포인터의 자리, 포인터가 온 적이 없거나 화면 밖이면 범위의
    // 가운데. snapToGrid인 축은 눈금에 붙인다. 쓸 수 있는 축이 없으면 비어 있다.
    Optional<Vec2d> PointerValue() const noexcept;

    // 소스가 바뀌었는지 지금 확인한다(보통은 프레임마다 스스로 한다).
    void Refresh() noexcept;
    bool IsDragging() const noexcept;
    AnimationBlendGridHint Hint() const noexcept;

    // ---- 진단 ----

    const AnimationBlendGridTransform& Transform() const noexcept;
    // 그린 삼각형의 수다. 나누지 않았으면 0이다.
    usize TriangleCount() const noexcept;
    // 너무 얇거나 작아 붉게 그린 삼각형인지다.
    bool IsThinTriangle(usize triangle) const noexcept;
    // 표본의 가운데(요소 로컬)다.
    Vec2 SampleCenter(uint32 sample) const noexcept;
    // 미리 보기 입력에서 표본의 가중이다. 구하지 않았으면 0이다.
    float SampleWeight(uint32 sample) const noexcept;
    // useGrid에서 그 표본의 자리에 갔을 때 그 표본의 가중이다. useGrid가 아니면 1이다.
    float SelfWeight(uint32 sample) const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;
    Result<void> OnPaint(ui::PaintList& list, int32 layer) const noexcept override;
    ui::PointerReply OnPointerEvent(const ui::PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(ui::PointerSource source, uint32 user,
                              uint32 pointer) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    ui::KeyReply OnKeyEvent(const ui::KeyEvent& key) noexcept override;
    void OnDragLeave(const ui::DragEvent& event) noexcept override;
    ui::DragOverReply OnDragOver(const ui::DragEvent& event) noexcept override;
    bool OnDrop(const ui::DragEvent& event) noexcept override;
    ui::AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;

private:
    enum class Gesture : uint8 {
        None,
        // 표본을 누르고 아직 끌지 않았다.
        PressSample,
        // 빈 곳을 눌렀거나, 옮길 수 없는 표본이다.
        PressEmpty,
        MoveSample,
        MovePreview,
        // 오른쪽 단추다.
        PressRight,
    };

    // 바탕이 있는 글자 하나다(표본의 이름, 가중, 끄는 값).
    struct Tag {
        usize label = 0;
        Box2<float> box{{0, 0}, {0, 0}};
    };

    // 표본 하나의 그릴 것이다.
    struct ShownSample {
        AssetId clip{};
        // 축 값이다.
        Vec2 position{};
        // 요소 로컬이다.
        Vec2 center{};
        float weight = 0.0f;
        float selfWeight = 1.0f;
        bool isInvalid = false;
        // 이름이 화면에 있는지다.
        bool isNamed = false;
    };

    // 포인터가 가리키는 것이다. 표본이 미리 보기 점보다 먼저다.
    struct Hovered {
        Optional<uint32> sample{};
        bool isPreview = false;

        bool operator==(const Hovered&) const noexcept = default;
    };

    void ApplyTextContext(const ui::UiHostServices& host) noexcept override;
    void StartPolling() noexcept;
    // 소스와 수정 키를 확인한다.
    void Poll() noexcept;
    // 소스가 바뀌었으면 배치를 다시 만들고 없어진 표본을 놓는다.
    void Sync() noexcept;
    Result<void> ReadSource() noexcept;
    // 지금 크기와 여백으로 자리의 변환과 표본의 가운데를 다시 구한다.
    void PlaceSamples() noexcept;
    void UpdateWeights() noexcept;
    void ViewChanged() noexcept;
    void PreviewChanged() noexcept;
    // 다음 Poll이 처리기를 부르게 한다. 배치나 그리기 중에 처리기를 부르지 않으려는 것이다.
    void StateChanged() noexcept;

    // 글자의 크기로 여백을 정하고 자리와 글자를 모두 다시 만든다.
    Result<void> Rebuild() noexcept;
    Result<void> AddAxisLabels(AnimationBlendGridMargin& margin) noexcept;
    void PlaceAxisLabels() noexcept;
    Result<void> AddTags() noexcept;
    // 표본들의 이름이다. 앞에 놓은 이름과 겹치는 것은 뺀다. 고른 표본의 것을 먼저 놓는다.
    Result<void> AddNames() noexcept;
    Result<void> AddName(uint32 sample) noexcept;
    // text를 anchor(글자 상자의 pivot 자리)에 놓고 바탕 상자를 더한다.
    Result<void> AddTag(const Text& text, Vec2 anchor, Vec2 pivot) noexcept;
    Result<void> AddLabel(const Text& text, ui::ColorRef color) noexcept;
    Text ValueText(Vec2d value) const noexcept;
    Text SampleTitle(uint32 sample) const noexcept;
    Result<SharedPtr<ui::Element>> MakeHoverToolTip() noexcept;
    Result<void> AppendToolTipLine(const Text& line, String& out) const noexcept;

    Result<void> PaintGrid(ui::PaintList& list, int32 layer) const noexcept;
    Result<void> PaintTriangles(ui::PaintList& list, int32 layer) const noexcept;
    // Alt를 누르는 동안 입력이 든 삼각형, 선, 격자 칸이다.
    Result<void> PaintCurrentPart(ui::PaintList& list, int32 layer) const noexcept;
    Result<void> PaintCircles(ui::PaintList& list, int32 layer) const noexcept;
    Result<void> PaintPreview(ui::PaintList& list, int32 layer) const noexcept;
    Result<void> PaintSamples(ui::PaintList& list, int32 layer) const noexcept;
    Result<void> PaintAxes(ui::PaintList& list, int32 layer) const noexcept;
    Result<void> PaintTags(ui::PaintList& list, int32 layer) const noexcept;
    ui::ThemeSlot SampleColor(uint32 sample) const noexcept;

    Box2<float> Bounds() const noexcept;
    // 입력 점의 자리다. 범위 밖이면 요소 끝까지, 읽기 전용이면 범위 안으로 옮긴다.
    Vec2 PointCenter(Vec2d value) const noexcept;
    Hovered FindHovered(Vec2 local) const noexcept;
    Optional<uint32> FindSampleLocal(Vec2 local) const noexcept;
    void SetHovered(const Hovered& hovered) noexcept;
    ui::PointerReply OnPress(const ui::PointerEvent& event, Vec2 local) noexcept;
    // hasMoved는 앞 사건과 포인터의 자리가 다른지다.
    ui::PointerReply OnMove(const ui::PointerEvent& event, Vec2 local, bool hasMoved) noexcept;
    ui::PointerReply OnRelease(const ui::PointerEvent& event, Vec2 local) noexcept;
    // 고르고 알린다. 끌고 있어도 바꾼다.
    void ChangeSelection(const Optional<uint32>& sample) noexcept;
    // 고른 표본의 끌기를 연다. 옮길 축이 없거나 다른 편집이 열려 있으면 거짓이다.
    bool BeginSampleMove() noexcept;
    void UpdateSampleMove(bool snaps) noexcept;
    // 점을 로컬 픽셀 center로 옮긴다. 요소의 끝까지 갈 수 있어 범위 밖의 값도 된다.
    void MovePreviewTo(Vec2 center) noexcept;
    Vec2d PlacedValue(Vec2d value, bool snaps) const noexcept;
    void SetPreviewByUser(Vec2d value) noexcept;
    // 끌기를 끝낸다. apply가 거짓이면 처음 자리로 돌아간다.
    void EndGesture(bool apply) noexcept;
    // 다시 읽은 표본 가운데 앞에 고른 sample과 같은 것이다. 없으면 비어 있다. isSameCount는 표본의
    // 수가 그대로인지다.
    Optional<uint32> FindSame(const ShownSample& sample, bool isSameCount) const noexcept;
    // 읽은 표본의 번호인지다.
    bool IsSampleShown(const Optional<uint32>& sample) const noexcept;
    bool CanTakeDrop() const noexcept;
    AnimationBlendDropSpot SpotOf(const ui::DragEvent& event) const noexcept;

    Allocator& allocator_;
    SharedPtr<ui::TextShaper> shaper_;
    AnimationBlendGridSource* source_ = nullptr;
    bool isInitialized_ = false;
    bool readOnly_ = false;
    bool showsAxes_ = true;
    float fontSize_ = 0.0f;
    AnimationBlendGridOptions options_;
    ChangedHandler onSelectionChanged_;
    ChangedHandler onStateChanged_;
    PreviewHandler onPreviewMoved_;
    ClickHandler onRightClick_;
    ClickHandler onDoubleClick_;
    KeyHandler onKey_;
    AnimationBlendGridDropHandler dropHandler_;
    // 원점에 크기 0으로 두고 OpenAt으로 연다.
    SharedPtr<ui::MenuAnchor> menu_;
    SharedPtr<ui::UiTimer> poll_;

    // 읽은 소스다. 그리기와 입력은 이것만 본다. 소스가 그사이 바뀌어도 어긋나지 않는다.
    uint64 revision_ = 0;
    bool isRead_ = false;
    // 배치에 문제가 없어 나눴는지다.
    bool hasLayout_ = false;
    bool usesGrid_ = false;
    Array<AnimationBlendAxis> axes_;
    AnimationBlendLayout layout_;
    Array<bool> thin_;
    Array<ShownSample> samples_;
    uint32 triangle_ = 0;

    // 화면에 그릴 것이다. dirty_면 다음 배치에서 다시 만든다.
    bool dirty_ = true;
    bool isStateStale_ = false;
    // 글자가 차지한 여백이다.
    AnimationBlendGridMargin margin_;
    AnimationBlendGridTransform transform_;
    ui::LabelPool labels_;
    // labels_의 앞쪽은 축마다 이름, 최소, 최대다.
    usize axisLabels_ = 0;
    bool showsAxisName_[AnimationBlendGridAxes] = {false, false};
    // 이름 옆 화살표의 왼쪽 위다.
    Vec2 axisArrowAt_[AnimationBlendGridAxes]{};
    Array<Tag> tags_;
    String scratch_;

    Optional<Vec2d> preview_;
    Optional<Vec2d> smoothed_;
    Optional<uint32> selected_;
    Array<AnimationBlendDropMark> dropMarks_;
    Hovered hovered_;
    // 포인터가 화면 위에 있는지와 그 사용자다.
    bool isOver_ = false;
    uint32 pointerUser_ = 0;
    // Alt를 누르고 있다.
    bool showsDetail_ = false;

    Gesture gesture_ = Gesture::None;
    ui::PointerGrip grip_;
    // grip_의 단추를 아직 놓지 않았다. 취소한 뒤에는 gesture_ 없이 참이다.
    bool isHeld_ = false;
    input::MouseButton heldButton_ = input::MouseButton::Left;
    // 마지막 포인터 사건의 창 좌표다.
    Optional<Vec2> pointerAt_;
    Vec2 pressAt_{};
    Vec2 dragAt_{};
    // 누른 자리에서 표본이나 점의 가운데까지다.
    Vec2 grabOffset_{};
    // 끄는 표본의 처음 자리다.
    Vec2 moveStart_{};
    bool snapsMove_ = false;
    Vec2d previewStart_{};
};

} // namespace rocks::editor
