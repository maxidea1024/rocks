#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Color.h>
#include <Core/Math/Interval.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <ToolElements/Colors/ColorPickerSettings.h>
#include <ToolElements/Editing/EditChange.h>
#include <ToolElements/Editing/EditListener.h>
#include <ToolElements/Editing/PointerGrip.h>
#include <ToolElements/Curves/GradientSources.h>
#include <ToolElements/Curves/GradientStopMark.h>
#include <UiCore/Element.h>
#include <UiFramework/Menus/MenuBuilder.h>
#include <UiCore/GradientStop.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::ui {

class ColorPicker;
class ColorThemeStore;
class CurveKeyDrag;
class Frame;
class GradientStopTable;
class MenuAnchor;
class TextLabel;
class TextShaper;
class UiTimer;

inline constexpr Vec2 GradientEditorDefaultSize{240, 75};

// R·G·B·A 곡선을 색 막대와 정지점으로 고치는 요소다(Docs/Design/UiToolkit 53.12.6절 — UE
// SColorGradientEditor). 위 줄은 색 정지점, 아래 줄은 불투명도 정지점이다. 빈 줄을 누르면 정지점을
// 넣고, 끌면 옮기고, 두 번 누르면 색 고르기 창, 오른쪽 클릭은 메뉴, Delete는 삭제다.
//
// 곡선은 CurveSource로 빌린다. 소스를 부수기 전에 SetSources({})를 부른다. 밖에서 소스를 바꿔도
// 다음 프레임에 스스로 알아챈다. 편집마다 EditListener가 한 묶음을 받는다.
//
// 스레드: UI 스레드 전용이다.
//
// 사용 예:
//   auto editor = SharedPtr<GradientEditor>::TryMake(allocator, allocator, shaper, platform);
//   (void)editor.Value()->Initialize({.time = {0, 1}, .listener = &history});
//   (void)editor.Value()->SetSources({&red, &green, &blue, &alpha});
class ROCKS_TOOLELEMENTS_API GradientEditor final : public Element {
    ROCKS_UI_ELEMENT(GradientEditor, Element)

public:
    struct Args {
        // 안내 글과 색 고르기 창의 글자 크기다. 0이면 작은 글자 크기다.
        float fontSize = 0;
        // 막대가 보이는 시간 범위다.
        Interval<double> time{0, 1};
        // 끄는 정지점을 보이는 범위 안에 둔다.
        bool clampToView = true;
        // 거짓이면 막대만 그리고 입력을 받지 않는다(목록의 견본).
        bool showStops = true;
        bool separateOpacity = false;
        // 편집 묶음을 듣는 곳이다. 편집기보다 오래 살아야 한다. null이면 알리지 않는다.
        EditListener* listener = nullptr;
        // 색 고르기 창의 테마·최근 색이다. 편집기보다 오래 살아야 한다. null이면 두지 않는다.
        ColorThemeStore* themes = nullptr;
    };

    using ChangedHandler = Delegate<void()>;

    GradientEditor(Allocator& allocator, SharedPtr<TextShaper> shaper, Platform platform) noexcept;
    ~GradientEditor() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나, 글꼴 크기가 음수·비유한이거나, 시간 범위가
    // 비었거나 비유한이면 InvalidArgument다.
    Result<void> Initialize(const Args& args) noexcept;

    // 고칠 곡선을 바꾼다. 진행하던 편집은 취소하고 선택을 푼다. 실패하면 앞 곡선 그대로다. 오류:
    // Initialize 전 NotReady, R·G·B 가운데 일부만 있거나 A만 있으면 InvalidArgument, 읽기 오류.
    Result<void> SetSources(const GradientSources& sources) noexcept;
    // 보이는 시간 범위다. 오류는 Initialize와 같다.
    Result<void> SetTimeRange(const Interval<double>& time) noexcept;
    const Interval<double>& TimeRange() const noexcept;
    // 색과 불투명도를 위아래로 나눠 그린다.
    void SetSeparateOpacity(bool separate) noexcept;
    bool IsSeparateOpacity() const noexcept;

    // 시간 순서의 정지점이다. 다음 변경까지 유효하다.
    Span<const GradientStopMark> Stops(GradientStopKind kind) const noexcept;
    // 짝이 없는 색 키가 있는지다. 막대에 경고가 보인다.
    bool HasUnpairedKeys() const noexcept;
    LinearColor ColorAt(double time) const noexcept;
    // 고른 정지점이다. 없으면 비어 있다.
    const Optional<GradientStopMark>& Selected() const noexcept;
    // Stops(kind)의 index번째를 고른다. 없으면 NotFound다.
    Result<void> Select(GradientStopKind kind, usize index) noexcept;
    void ClearSelection() noexcept;
    void SetOnSelectionChanged(ChangedHandler&& handler) noexcept;

    // 아래는 모두 편집 묶음 하나다. 바꿀 것이 없으면 묶음을 열지 않고 성공한다. 편집 중이면
    // Busy이고, 고칠 수 없는 줄이면 Unsupported다. 실패하면 바뀐 것을 되돌린다.
    //
    // time에 정지점을 넣고 고른다. color가 비면 지금 색이다. 그 시간에 이미 정지점이 있으면
    // 고르기만 하고, 색 키가 일부 채널에만 있으면 빠진 채널을 채운다. 비유한이면 InvalidArgument다.
    Result<void> AddStop(GradientStopKind kind, double time,
                         const Optional<LinearColor>& color = {}) noexcept;
    Result<void> RemoveSelected() noexcept;
    // 다른 정지점과 겹치면 그것을 대신한다.
    Result<void> SetSelectedTime(double time) noexcept;
    // 색 정지점이면 r·g·b, 불투명도 정지점이면 a를 쓴다.
    Result<void> SetSelectedColor(const LinearColor& color) noexcept;

    // 고른 색 정지점의 색 고르기 창을 연다. 고른 색 정지점이 없거나 고칠 수 없으면 Unsupported다.
    Result<void> OpenColorPicker(uint32 user = 0) noexcept;
    // 열린 창과 메뉴다. 닫혀 있으면 null이다.
    ColorPicker* Picker() const noexcept;
    Element* ContextMenuContent() const noexcept;
    // 오른쪽 클릭 메뉴 끝에 항목을 더하는 함수다. 규칙은 CurveView::SetMenuExtension과 같다.
    void SetMenuExtension(MenuFill&& fill) noexcept;

    // 소스가 바뀌었는지 지금 확인한다(보통은 프레임마다 스스로 한다).
    void Refresh() noexcept;
    // 정지점이 놓이는 자리(창 좌표)다.
    Vec2 StopPosition(const GradientStopMark& stop) const noexcept;
    // 창 좌표 position에 보이는 정지점이 있는지다.
    bool IsStopAt(Vec2 position) const noexcept;
    bool IsDraggingStop() const noexcept;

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
    // 누른 단추가 하는 일이다.
    enum class Gesture : uint8 {
        None,
        PressStop,
        MoveStop,
        // 빈 줄이나 막대를 눌렀다.
        PressEmpty,
        PressMenu,
    };

    // 막대가 놓이는 자리(요소 로컬)다.
    Box2<float> BarBox() const noexcept;
    float TimeToX(double time) const noexcept;
    double XToTime(float x) const noexcept;
    // 그 자리의 줄이다. 막대나 밖이면 비어 있다.
    Optional<GradientStopKind> StripAt(Vec2 local) const noexcept;
    const GradientStopMark* StopAt(Vec2 local) const noexcept;
    // 메뉴나 색 고르기 창을 열 때의 선택이 그대로인지다. 늦은 확정이 다른 정지점에 써지지 않게
    // 본다.
    bool IsSelected(uint32 version) const noexcept;
    // 정지점이 보이는 시간 안에 있는지다. 밖의 것은 그리지도 잡지도 않는다.
    bool IsStopShown(const GradientStopMark& stop) const noexcept;

    void StartPolling() noexcept;
    // 소스가 바뀌었으면 다시 읽고 선택을 맞춘다.
    void Sync() noexcept;
    void StopsChanged() noexcept;
    // sameStop은 바깥 변경을 따라간 같은 정지점이라는 뜻이다(핸들이 바뀌어도 선택은 그대로다).
    void SelectMark(const Optional<GradientStopMark>& mark, bool sameStop = false) noexcept;
    Result<void> SampleBar() noexcept;
    Result<void> MakeHint(GradientStopKind kind, SharedPtr<TextLabel>& out) noexcept;

    Result<void> PaintBar(PaintList& list, int32 layer) const noexcept;
    Result<void> PaintStop(PaintList& list, const GradientStopMark& stop, bool selected,
                           int32 layer) const noexcept;

    PointerReply OnPress(const PointerEvent& event, Vec2 local) noexcept;
    PointerReply OnMove(const PointerEvent& event, Vec2 local) noexcept;
    PointerReply OnRelease(const PointerEvent& event, Vec2 local) noexcept;
    void MoveDraggedStop(Vec2 local) noexcept;
    void CancelGesture() noexcept;

    // 고른 정지점의 키를 옮길 준비를 하고 편집 묶음을 연다. 오류: Busy, Unsupported, 할당 실패.
    Result<void> OpenEdit(const Text& label) noexcept;
    Result<void> OpenColorEdit() noexcept;
    Result<void> WriteTime(double time, EditChange change) noexcept;
    Result<void> WriteColor(const LinearColor& color, EditChange change) noexcept;
    // OpenEdit로 연 편집을 확정하거나 처음 값으로 돌린다.
    Result<void> CloseEdit(bool apply) noexcept;
    // 창이나 메뉴에서 이어지는 편집이다. 처음 바꿀 때 묶음을 연다.
    void WriteLive(const LinearColor& color) noexcept;
    void FinishLive(bool apply) noexcept;
    LinearColor SelectedColor() const noexcept;

    Result<SharedPtr<Element>> MakePicker() noexcept;
    Result<SharedPtr<Element>> MakeMenu() noexcept;
    Result<void> AddStopEntries(MenuBuilder& menu) noexcept;
    Result<void> AddOpacityBox(MenuBuilder& menu) noexcept;
    Result<void> AddTimeBox(MenuBuilder& menu) noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    Platform platform_;
    EditListener* listener_ = nullptr;
    ColorThemeStore* themes_ = nullptr;
    float fontSize_ = 0;
    bool initialized_ = false;
    bool clampToView_ = true;
    bool showStops_ = true;
    bool separate_ = false;
    Interval<double> time_{0, 1};
    UniquePtr<GradientStopTable> table_;
    Optional<GradientStopMark> selected_;
    // 다른 정지점을 고를 때마다 는다.
    uint32 selectionVersion_ = 0;
    ChangedHandler onSelectionChanged_;
    MenuFill menuExtension_;
    SharedPtr<MenuAnchor> menu_;
    SharedPtr<MenuAnchor> pickerAnchor_;
    WeakPtr<ColorPicker> picker_;
    ColorPickerSettings pickerSettings_;
    SharedPtr<TextLabel> colorHint_;
    SharedPtr<TextLabel> opacityHint_;
    SharedPtr<Frame> warning_;
    SharedPtr<UiTimer> poll_;

    // 막대에서 읽은 색이다. barDirty_면 다음 배치에서 다시 읽는다.
    bool barDirty_ = true;
    Vec2 barSize_{};
    Array<GradientStop> colorBar_;
    Array<GradientStop> opacityBar_;
    bool transparent_ = false;

    Gesture gesture_ = Gesture::None;
    input::MouseButton button_ = input::MouseButton::Left;
    // 지금 끌기를 시작한 포인터다.
    PointerGrip grip_;
    Vec2 pressAt_{};
    // 누른 정지점의 시간과 누른 자리의 시간 차이다.
    double grabOffset_ = 0;
    Optional<GradientStopKind> hoveredStrip_;
    // 메뉴를 정지점에서 열었는지다.
    bool menuOnStop_ = false;
    UniquePtr<CurveKeyDrag> drag_;
    // 편집 묶음이 열려 있다.
    bool editing_ = false;
};

} // namespace rocks::ui
