#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <ToolElements/Curves/CurveEditListener.h>
#include <ToolElements/Curves/CurveGridLine.h>
#include <ToolElements/Curves/CurveHit.h>
#include <ToolElements/Curves/CurveSelectMode.h>
#include <ToolElements/Curves/CurveSelection.h>
#include <ToolElements/Curves/CurveSnap.h>
#include <ToolElements/Curves/CurveSource.h>
#include <ToolElements/Curves/CurveSpace.h>
#include <ToolElements/Curves/CurveTangentVisibility.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class CurveHandleDrag;
class CurveKeyDrag;
class CurveKeyInsertion;
class TextLabel;
class TextShaper;
class UiTimer;

// 곡선 화면의 크기 값이다(UE UCurveEditorSettings·SInteractiveCurveEditorView).
inline constexpr Vec2 CurveViewDefaultSize{480, 240};
// 키 그림 밖으로 이만큼까지 키를 누른 것으로 본다.
inline constexpr float CurveKeyHitMargin = 2;
// 곡선 선에서 이만큼까지 그 곡선 위로 본다.
inline constexpr float CurveHoverDistance = 10;
// 맞춤이 위아래·양옆에 두는 여백이다.
inline constexpr double CurveFitPadding = 50;

// 곡선 여럿을 한 화면에 그리고 고치는 요소다(Docs/Design/UiToolkit 53.12.4절 — UE
// SInteractiveCurveEditorView). 휠과 Alt+오른쪽 끌기로 확대하고 오른쪽 끌기로 옮긴다. 키는
// 왼쪽으로 고르고 끌며, 가운데로 곡선 위에 새 키를 넣는다. F는 맞춤, Delete는 삭제, Enter는 현재
// 시간에 키 넣기다.
//
// 고른 키에는 접선 손잡이가 보인다. 손잡이를 끌면 기울기가 바뀌고, 가중 접선이면 길이도 바뀐다
// (Shift는 길이만, Ctrl+Shift는 기울기만).
//
// 곡선은 CurveSource로 빌린다. 소스를 부수기 전에 RemoveCurve를 부른다. 밖에서 소스를
// 바꾸면(되돌리기 등) 다음 프레임에 스스로 다시 읽는다. 끌기 한 번은 CurveEditListener의 편집 묶음
// 하나다.
//
// 스레드: UI 스레드 전용이다.
//
// 사용 예:
//   auto view = SharedPtr<CurveView>::TryMake(allocator, allocator, shaper);
//   (void)view.Value()->Initialize({.listener = &history});
//   auto size = view.Value()->AddCurve(sizeSource);
//   view.Value()->SetTimeSnap(1.0 / 30.0);
class ROCKS_TOOLELEMENTS_API CurveView final : public Element {
    ROCKS_UI_ELEMENT(CurveView, Element)

public:
    struct Args {
        // 축 글자 크기다. 0이면 작은 글자 크기다.
        float fontSize = 0;
        // 편집 묶음을 듣는 곳이다. 화면보다 오래 살아야 한다. null이면 알리지 않는다.
        CurveEditListener* listener = nullptr;
    };

    using ChangedHandler = Delegate<void()>;

    CurveView(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~CurveView() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나 글꼴 크기가 음수·비유한이면
    // InvalidArgument다.
    Result<void> Initialize(const Args& args) noexcept;

    // 곡선을 맨 위에 더하고 번호를 돌려준다. 첫 곡선이면 다음 배치에서 전체에 맞춘다(SetView를
    // 부른 적이 있으면 그대로 둔다). 오류: Initialize 전 NotReady, 이미 있는 소스 AlreadyExists,
    // 할당 실패.
    Result<CurveId> AddCurve(CurveSource& source) noexcept;
    // 곡선을 뗀다. 끌고 있던 곡선이면 그 끌기를 취소한다. 없는 번호는 무시한다.
    void RemoveCurve(CurveId curve) noexcept;
    usize CurveCount() const noexcept;
    // 없는 번호면 null이다.
    CurveSource* FindCurve(CurveId curve) const noexcept;

    // 보이는 시간·값 범위와 픽셀 변환이다.
    const CurveSpace& Space() const noexcept;
    // 보이는 범위를 정한다. 오류는 CurveSpace::SetView와 같다.
    Result<void> SetView(const Interval<double>& time, const Interval<double>& value) noexcept;
    // 모든 곡선(FitAll)이나 고른 키(FitSelection — 없으면 모든 곡선)에 맞춘다. 범위의 길이가
    // 0이면 배율을 두고 가운데로 옮긴다. 배치 전이면 첫 배치에서 맞춘다.
    void FitAll() noexcept;
    void FitSelection() noexcept;
    // 보이는 범위가 바뀔 때마다(SetView 포함) 불린다.
    void SetOnViewChanged(ChangedHandler&& handler) noexcept;

    // 키를 옮길 때 맞출 간격이다(초·값 단위). 0이면 맞추지 않는다. 음수·비유한은 0으로 본다.
    void SetTimeSnap(double seconds) noexcept;
    void SetValueSnap(double interval) noexcept;
    const CurveSnap& Snap() const noexcept;
    // Enter가 키를 넣는 시간이다.
    void SetCurrentTime(double time) noexcept;

    // 접선 손잡이를 보일 키를 고르는 규칙이다. 기본은 고른 키만이다. 끄는 동안 바꾸면 그 끌기는
    // 이어진다.
    void SetTangentVisibility(CurveTangentVisibility visibility) noexcept;
    CurveTangentVisibility TangentVisibility() const noexcept;

    const CurveSelection& Selection() const noexcept;
    // 오류: 없는 곡선·키 NotFound, 할당 실패.
    Result<void> Select(const CurveKeyRef& ref, CurveSelectMode mode) noexcept;
    Result<void> SelectAll() noexcept;
    void ClearSelection() noexcept;
    void SetOnSelectionChanged(ChangedHandler&& handler) noexcept;

    // 아래 셋은 편집 묶음 하나다. 바꿀 것이 없으면(읽기 전용 곡선뿐이거나 선택이 비었으면) 묶음을
    // 열지 않고 성공한다. 끌고 있으면 Busy다. 실패하면 바뀐 것을 되돌린 뒤 그 오류를 돌려준다.
    Result<void> DeleteSelected() noexcept;
    // 고른 키를 시간 스냅 steps칸(스냅이 없으면 보이는 폭의 1%씩) 옮긴다.
    Result<void> NudgeSelected(int32 steps) noexcept;
    // 현재 시간에 모든 곡선의 키를 지금 값으로 넣고 그 키들을 고른다. 이미 키가 있는 곡선은
    // 건너뛴다.
    Result<void> AddKeysAtCurrentTime() noexcept;

    // 소스가 바뀌었는지 지금 확인한다(보통은 프레임마다 스스로 한다).
    void Refresh() noexcept;
    // 창 좌표 지점의 키·접선 손잡이·곡선이다. 이 순서로 먼저이고, 겹치면 가까운 것이다.
    CurveHit HitTest(Vec2 position) const noexcept;
    // 가리키고 있는 것이다.
    const CurveHit& Hovered() const noexcept;
    // 키나 접선 손잡이를 끌고 있는지다.
    bool IsDraggingKeys() const noexcept;
    // 진단: 마지막에 만든 그 곡선의 화면 점 수와 표본을 만든 누적 횟수다.
    usize SampledPointCount(CurveId curve) const noexcept;
    uint64 SampleCount() const noexcept;

    Vec2 ComputeDesiredSize(float) const noexcept override;
    Result<void> Arrange(const Geometry& geometry) noexcept override;
    Result<void> OnPaint(PaintList& list, int32 layer) const noexcept override;
    PointerReply OnPointerEvent(const PointerEvent& event) noexcept override;
    void OnPointerCaptureLost(PointerSource source, uint32 user, uint32 pointer) noexcept override;
    void OnMouseLeave(uint32 user) noexcept override;
    bool SupportsKeyboardFocus() const noexcept override;
    KeyReply OnKeyEvent(const KeyEvent& key) noexcept override;
    AccessibleRole GetAccessibleRole() const noexcept override;
    Text DefaultAccessibleText() const noexcept override;

private:
    struct Track;

    // 누른 단추가 하는 일이다.
    enum class Gesture : uint8 {
        None,
        // 왼쪽을 누르고 아직 끌지 않았다(키나 접선 손잡이).
        PressKey,
        PressEmpty,
        // 가운데를 누르고 아직 끌지 않았다.
        PressMiddle,
        MoveKeys,
        MoveHandles,
        Marquee,
        PressPan,
        Pan,
        PressZoom,
        Zoom,
    };

    // Shift를 누른 채 끌 때 묶인 축이다.
    enum class AxisLock : uint8 {
        None,
        Time,
        Value,
    };

    void ApplyTextContext(const UiHostServices& host) noexcept override;

    Track* FindTrack(CurveId curve) const noexcept;
    const CurveKeyView* FindKey(const CurveKeyRef& ref) const noexcept;
    // 그 곡선의 변환이다. 보기 방식(53.12.5절)에 따라 곡선마다 다를 수 있다.
    const CurveSpace& SpaceOf(const Track& track) const noexcept;
    // 소스가 바뀌었으면 키를 다시 읽고 선택을 맞춘다. 바뀌었으면 참이다.
    bool SyncTrack(Track& track) noexcept;
    Result<void> ReadTrack(Track& track) noexcept;
    void StartPolling() noexcept;
    // 곡선 점과 격자·축 글자를 다시 만든다.
    Result<void> Rebuild() noexcept;
    Result<void> RebuildLabels() noexcept;
    Result<void> ShapeLabel(Array<SharedPtr<TextLabel>>& labels, usize index, double value,
                            double step) noexcept;
    void ViewChanged() noexcept;
    void SelectionChanged() noexcept;
    void FitTo(const Interval<double>& time, const Interval<double>& value) noexcept;
    void ApplyPendingFit() noexcept;

    Result<void> PaintGrid(PaintList& list, int32 layer) const noexcept;
    Result<void> PaintTrack(PaintList& list, const Track& track, bool hovered,
                            int32 layer) const noexcept;
    Result<void> PaintKeys(PaintList& list, const Track& track, int32 layer) const noexcept;
    Result<void> PaintHandles(PaintList& list, const Track& track, int32 layer) const noexcept;
    template <typename Callback>
    void ForEachHandle(const Track& track, Callback&& callback) const noexcept;

    Optional<Vec2> Local(Vec2 position) const noexcept;
    CurveHit HitTestLocal(Vec2 local) const noexcept;
    CurveSelectMode ModeFor(uint32 user) const noexcept;
    bool ShiftDown(uint32 user) const noexcept;
    PointerReply OnPress(const PointerEvent& event, Vec2 local) noexcept;
    PointerReply OnMove(const PointerEvent& event, Vec2 local) noexcept;
    PointerReply OnRelease(const PointerEvent& event, Vec2 local) noexcept;
    void PressMiddle(const PointerEvent& event, Vec2 local) noexcept;
    // 키나 손잡이를 눌렀다. 선택을 규칙대로 바꾼다.
    void PressPart(const CurveHit& hit, CurveSelectMode mode) noexcept;
    // 손잡이를 고른다. 그 키를 이미 골랐으면 고른 다른 키의 같은 쪽 손잡이도 함께다(UE).
    Result<void> SelectHandle(const CurveKeyRef& ref) noexcept;
    // 누른 채 문턱을 넘었다.
    void StartDrag() noexcept;
    // 고른 키의 끌기를 연다. 바꿀 키가 없으면 거짓이다.
    bool BeginKeyDrag() noexcept;
    void UpdateKeyDrag(uint32 user, CurveChange change) noexcept;
    void EndKeyDrag(bool apply) noexcept;
    // 고른 손잡이의 끌기를 연다. 바꿀 손잡이가 없으면 거짓이다.
    bool BeginHandleDrag() noexcept;
    void UpdateHandleDrag(uint32 user) noexcept;
    void EndHandleDrag(bool apply) noexcept;
    void FinishMarquee(uint32 user) noexcept;
    // 진행하던 누름을 버린다. 옮기던 키는 처음 값으로 돌아간다.
    void CancelGesture() noexcept;
    void SetHovered(const CurveHit& hit) noexcept;
    Result<SharedPtr<Element>> MakeHoverToolTip() noexcept;

    void BeginEdit(const Text& label) noexcept;
    void EndEdit(bool applied) noexcept;
    // 쓴 뒤의 키를 다시 읽는다.
    void SyncAll() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    CurveEditListener* listener_ = nullptr;
    float fontSize_ = 0;
    bool initialized_ = false;
    Array<UniquePtr<Track>> tracks_;
    uint32 nextCurve_ = 1;
    CurveSpace space_;
    CurveSnap snap_;
    double currentTime_ = 0;
    CurveSelection selection_;
    CurveTangentVisibility tangentVisibility_ = CurveTangentVisibility::Selected;
    ChangedHandler onViewChanged_;
    ChangedHandler onSelectionChanged_;
    SharedPtr<UiTimer> poll_;

    // 화면에 그릴 것이다. viewDirty_면 다음 배치에서 다시 만든다.
    bool viewDirty_ = true;
    bool viewSet_ = false;
    bool fitPending_ = false;
    Array<CurveGridLine> valueLines_;
    Array<CurveGridLine> timeLines_;
    Array<SharedPtr<TextLabel>> valueLabels_;
    Array<SharedPtr<TextLabel>> timeLabels_;
    String scratch_;
    uint64 samples_ = 0;
    CurveHit hovered_;
    Vec2 hoverAt_{};

    // 누름 상태다.
    Gesture gesture_ = Gesture::None;
    input::MouseButton button_ = input::MouseButton::Left;
    Vec2 pressAt_{};
    Vec2 dragAt_{};
    double pressTime_ = 0;
    double pressValue_ = 0;
    // 누른 자리가 키인지 손잡이인지다.
    CurveKeyPart pressPart_ = CurveKeyPart::Key;
    AxisLock lock_ = AxisLock::None;
    CurveSpace zoomStart_;
    UniquePtr<CurveKeyDrag> drag_;
    UniquePtr<CurveHandleDrag> handleDrag_;
    UniquePtr<CurveKeyInsertion> insertion_;
    bool editing_ = false;
};

} // namespace rocks::ui
