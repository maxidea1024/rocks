#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Math/Interval.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Text/String.h>
#include <ToolElements/Editing/EditListener.h>
#include <ToolElements/Editing/PointerGrip.h>
#include <ToolElements/Curves/CurveAxisLock.h>
#include <ToolElements/Curves/CurveFlipDirection.h>
#include <ToolElements/Curves/CurveGridLine.h>
#include <ToolElements/Curves/CurveHit.h>
#include <ToolElements/Editing/SelectMode.h>
#include <ToolElements/Curves/CurvePasteMode.h>
#include <ToolElements/Curves/CurveSelection.h>
#include <ToolElements/Curves/CurveSelectionInfo.h>
#include <ToolElements/Curves/CurveSide.h>
#include <ToolElements/Curves/CurveSnap.h>
#include <ToolElements/Curves/CurveSource.h>
#include <ToolElements/Curves/CurveSpace.h>
#include <ToolElements/Curves/CurveTangentVisibility.h>
#include <ToolElements/Curves/CurveViewMode.h>
#include <ToolElements/Time/TimeScaleChange.h>
#include <ToolElements/Time/TimeTick.h>
#include <ToolElements/Time/TimeFormat.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Platform.h>
#include <UiFramework/Menus/MenuBuilder.h>

namespace rocks::ui {

class BindingManager;
class CommandList;
class CommandSet;
class CurveCommandBinding;
class CurveHandleDrag;
class CurveKeyDrag;
class CurveKeyInsertion;
struct BufferedCurve;
struct CurveKeyChange;
struct CurveKeyReplacement;
class LabelPool;
class MenuAnchor;
class TextLabel;
class TextShaper;
class TimeScale;
class UiTimer;

// 곡선 화면의 크기 값이다(UE UCurveEditorSettings·SInteractiveCurveEditorView).
inline constexpr Vec2 CurveViewDefaultSize{480, 240};
// 키 그림 밖으로 이만큼까지 키를 누른 것으로 본다.
inline constexpr float CurveKeyHitMargin = 2;
// 곡선 선에서 이만큼까지 그 곡선 위로 본다.
inline constexpr float CurveHoverDistance = 10;
// 맞춤이 위아래·양옆에 두는 여백이다.
inline constexpr double CurveFitPadding = 50;
// 칸을 나눈 보기에서 곡선 하나가 원하는 높이와 칸 사이다(UE SCurveEditorViewStacked).
inline constexpr float CurveLaneHeight = 150;
inline constexpr float CurveLaneGap = 10;

// 곡선 여럿을 한 화면에 그리고 고치는 요소다(Docs/Design/UiToolkit 53.12.4절 — UE
// SInteractiveCurveEditorView). 휠과 Alt+오른쪽 끌기로 확대하고 오른쪽 끌기로 옮긴다. 키는
// 왼쪽으로 고르고 끌며, 가운데로 곡선 위에 새 키를 넣는다. F는 맞춤, Delete는 삭제, Enter는 현재
// 시간에 키 넣기다.
//
// 고른 키에는 접선 손잡이가 보인다. 손잡이를 끌면 기울기가 바뀌고, 가중 접선이면 길이도 바뀐다
// (Shift는 길이만, Ctrl+Shift는 기울기만). 접선 방식은 1–6, 가중 접선은 Ctrl+W, 오른쪽 클릭은
// 메뉴다.
//
// 곡선은 CurveSource로 빌린다. 소스를 부수기 전에 RemoveCurve를 부른다. 밖에서 소스를
// 바꾸면(되돌리기 등) 다음 프레임에 스스로 다시 읽는다. 끌기 한 번은 EditListener의 편집 묶음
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
        EditListener* listener = nullptr;
        // SetTimeScale을 쓰지 않을 때의 가로 눈금 표시다. 가로가 시간이 아니면
        // {TimeDisplay::Number}다.
        TimeFormat timeFormat{};
        // 앱이 가진 명령 정의(DefineCurveViewCommands로 채운 것)와 단축키다. 사용자가 바꾼
        // 단축키를 쓸 때 준다. 둘 다 주거나 둘 다 비우고, 화면보다 오래 살아야 한다. 비우면
        // 기본 단축키를 쓴다.
        const CommandSet* commandSet = nullptr;
        const BindingManager* bindings = nullptr;
        // 키를 복사하고 붙일 클립보드다. 비우면 그 명령이 꺼진다.
        Platform platform{};
    };

    using ChangedHandler = Delegate<void()>;
    // 가리킨 자리의 글을 만든다. 키 위면 그 키의 시간과 값이다.
    using HoverTextHandler =
        Delegate<Result<Text>(const CurveSource& source, double time, double value)>;

    CurveView(Allocator& allocator, SharedPtr<TextShaper> shaper) noexcept;
    ~CurveView() noexcept override;

    // 한 번만 부른다(AlreadyExists). 셰이퍼가 없거나, 글꼴 크기가 음수·비유한이거나, 명령 정의와
    // 단축키 가운데 하나만 주거나, 시간 형식이 유효하지 않으면 InvalidArgument다.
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

    // 곡선을 놓는 방식이다. 바꾸면 진행하던 끌기를 취소한다. 시간 범위는 그대로이고, Absolute로
    // 돌아오면 전에 보던 값 범위도 돌아온다. Stacked는 곡선 수만큼 높이를 원하므로 ScrollBox 안에
    // 두면 좋다.
    void SetMode(CurveViewMode mode) noexcept;
    CurveViewMode Mode() const noexcept;

    // 보이는 시간·값 범위와 픽셀 변환이다. Normalized의 값은 곡선마다 맞춘 0–1이고, Stacked에서는
    // 시간만 뜻이 있다. 곡선 하나의 변환은 CurveSpaceOf다.
    const CurveSpace& Space() const noexcept;
    // 그 곡선의 시간·값과 픽셀 사이 변환이다. 없는 번호면 Space()와 같다.
    CurveSpace CurveSpaceOf(CurveId curve) const noexcept;
    // 보이는 범위를 정한다(값은 Space()와 같은 뜻이고 Stacked에서는 쓰지 않는다). 오류는
    // CurveSpace::SetView와 같다.
    Result<void> SetView(const Interval<double>& time, const Interval<double>& value) noexcept;
    // 모든 곡선(FitAll)이나 고른 키(FitSelection — 없으면 모든 곡선)에 맞춘다. 범위의 길이가
    // 0이면 배율을 두고 가운데로 옮긴다. 배치 전이면 첫 배치에서 맞춘다. Stacked에서는 시간만
    // 맞춘다.
    void FitAll() noexcept;
    void FitSelection() noexcept;
    // 고른 키(없으면 모든 곡선)에 시간 축이나 값 축만 맞춘다.
    void FitTime() noexcept;
    void FitValue() noexcept;
    // 고른 키와 상관없이 모든 곡선에 값 축만 맞춘다. 보이는 곡선이 바뀌었을 때 쓴다.
    void FitAllValues() noexcept;
    // 보이는 범위가 바뀔 때마다(SetView 포함) 불린다.
    void SetOnViewChanged(ChangedHandler&& handler) noexcept;

    // 시간 축을 시간 눈금·트랙과 함께 쓴다(53.12.8절). 보이는 시간, 시간 글자의 형식, 현재 시간이
    // scale을 따르고, 여기서 옮기거나 확대하면 scale도 바뀐다. scale이 프레임에 맞추면 시간 스냅도
    // 한 프레임이 된다(그 뒤 SetTimeSnap으로 바꿀 수 있다). 첫 곡선을 더할 때는 값만 맞춘다.
    // null이면 연결을 끊는다. 오류는 TimeScale::AddOnChanged와 같다.
    Result<void> SetTimeScale(SharedPtr<TimeScale> scale) noexcept;

    // 키를 옮길 때 맞출 간격이다(초·값 단위). 0이면 맞추지 않는다. 음수·비유한은 0으로 본다.
    void SetTimeSnap(double seconds) noexcept;
    void SetValueSnap(double interval) noexcept;
    // 지금 쓰는 간격이다. 값 스냅이 보이는 격자를 따르는 동안 값 간격은 0이다.
    const CurveSnap& Snap() const noexcept;
    // 간격을 기억한 채 스냅을 켜고 끈다(UE Input Snapping·Output Snapping). 간격을 정한 적이 없으면
    // 시간은 한 프레임(프레임이 없으면 0.1초), 값은 보이는 격자 선에 맞춘다.
    void SetTimeSnapEnabled(bool enabled) noexcept;
    bool IsTimeSnapEnabled() const noexcept;
    void SetValueSnapEnabled(bool enabled) noexcept;
    bool IsValueSnapEnabled() const noexcept;
    // 키를 끌 때 한 축만 움직이게 한다. 끄는 동안 Shift를 누르면 끈 방향이 먼저다.
    void SetAxisLock(CurveAxisLock lock) noexcept;
    CurveAxisLock AxisLock() const noexcept;
    // 넣거나 옮기는 키의 시간이 머물 범위다. 비우면 막지 않는다. 함께 끄는 키는 간격을 지킨 채
    // 경계에서 멈추고, 이미 밖에 있는 키는 더 멀리만 못 간다. 한계 밖은 어둡게 덮는다. 끄는 중에
    // 바꾸면 다음 끌기부터 쓴다. 오류: 비유한이거나 뒤집힌 범위 InvalidArgument(그대로 둔다).
    //   (void)view->SetKeyTimeLimit(Interval<double>(0, 1));
    Result<void> SetKeyTimeLimit(const Optional<Interval<double>>& limit) noexcept;
    const Optional<Interval<double>>& KeyTimeLimit() const noexcept;
    // 이 값에 점선을 긋는다(기본값 표시 등). 비우거나 비유한이면 긋지 않는다.
    void SetValueGuide(const Optional<double>& value) noexcept;
    const Optional<double>& ValueGuide() const noexcept;
    // 가리킨 자리의 툴팁 글을 만드는 함수다. 묶지 않으면 이름·시간·값이다. 가로가 시간이 아니거나
    // 값에 단위가 있는 곡선에 쓴다.
    void SetHoverText(HoverTextHandler&& handler) noexcept;
    // Enter가 키를 넣고 붙인 키가 놓이는 시간이다. 한 번도 정하지 않고 시간 축도 없으면 붙인 키는
    // 원래 시간에 놓인다.
    void SetCurrentTime(double time) noexcept;

    // 접선 손잡이를 보일 키를 고르는 규칙이다. 기본은 고른 키만이다. 끄는 동안 바꾸면 그 끌기는
    // 이어진다.
    void SetTangentVisibility(CurveTangentVisibility visibility) noexcept;
    CurveTangentVisibility TangentVisibility() const noexcept;

    const CurveSelection& Selection() const noexcept;
    // 오류: 없는 곡선·키 NotFound, 할당 실패.
    Result<void> Select(const CurveKeyRef& ref, SelectMode mode) noexcept;
    Result<void> SelectAll() noexcept;
    void ClearSelection() noexcept;
    // 고른 키가 있는 곡선에서 고른 키와 고르지 않은 키를 바꾼다.
    Result<void> InvertSelection() noexcept;
    // 현재 시간의 키와 그 앞(Before)이나 뒤(After)의 모든 키를 고른다.
    Result<void> SelectFromCurrentTime(CurveSide side) noexcept;
    void SetOnSelectionChanged(ChangedHandler&& handler) noexcept;
    // 고른 키들의 공통 값이다. 선택이나 키가 바뀔 때만 다시 계산하므로 프레임마다 읽어도 된다.
    const CurveSelectionInfo& SelectionInfo() const noexcept;
    // 선택, 키, 곡선 목록이 바뀔 때마다 부른다(끄는 동안에도). 처리기는 화면을 읽기만 한다. 오류는
    // MulticastDelegate::TryAdd와 같다.
    Result<DelegateHandle> AddOnKeysChanged(ChangedHandler&& handler) noexcept;
    void RemoveOnKeysChanged(DelegateHandle handle) noexcept;

    // 아래는 모두 편집 묶음 하나다. 바꿀 것이 없으면(읽기 전용 곡선뿐이거나 선택이 비었으면) 묶음을
    // 열지 않고 성공한다. 끌고 있으면 Busy다. 옮기다 실패하면 되돌린 뒤 그 오류를
    // 돌려준다. 겹친 키를 지우지 못한 오류면 옮긴 자리는 남는다.
    Result<void> DeleteSelected() noexcept;
    // 고른 키를 시간 스냅 steps칸(스냅이 없으면 보이는 폭의 1%씩) 옮긴다.
    Result<void> NudgeSelected(int32 steps) noexcept;
    // 현재 시간에 모든 곡선의 키를 지금 값으로 넣고 그 키들을 고른다. 이미 키가 있는 곡선은
    // 건너뛴다.
    Result<void> AddKeysAtCurrentTime() noexcept;
    // 한 곡선의 time에 지금 값으로 키를 넣고 고른다. 오류: 없는 곡선 NotFound, 읽기 전용
    // Unsupported, 비유한 InvalidArgument.
    Result<void> AddKey(CurveId curve, double time) noexcept;
    // 고른 키를 모두 이 시간이나 값으로 옮긴다(스냅은 쓰지 않는다). 한 곡선에서 키를 둘 이상
    // 골랐으면 시간은 Unsupported다(SelectionInfo().timeEditable).
    Result<void> SetSelectedTime(double time) noexcept;
    Result<void> SetSelectedValue(double value) noexcept;
    // 고른 키의 보간과 접선 방식을 바꾼다. mode는 Cubic에서만 뜻이 있다.
    Result<void> SetSelectedInterp(CurveInterp interp,
                                   CurveTangentMode mode = CurveTangentMode::Auto) noexcept;
    // 고른 곡선 보간 키의 가중 접선을 켠다. 모두 켜져 있으면 끈다.
    Result<void> ToggleSelectedWeights() noexcept;
    // 고른 곡선 보간 키의 접선을 평평하게 하거나(Flatten), 양쪽을 평균으로 맞춘다(Straighten).
    Result<void> FlattenSelected() noexcept;
    Result<void> StraightenSelected() noexcept;
    // 키 범위 밖의 방식을 바꾼다. curve가 None이면 고른 키가 있는 곡선들이고, 고른 키가 없고
    // 곡선이 하나면 그 곡선이다. 오류: 없는 곡선 NotFound.
    Result<void> SetExtrapolation(CurveSide side, CurveExtrapolation value,
                                  CurveId curve = CurveId::None) noexcept;
    // 그 곡선들이 모두 value인지, 그 가운데 고칠 수 있는 것이 있는지다.
    bool IsExtrapolation(CurveSide side, CurveExtrapolation value,
                         CurveId curve = CurveId::None) const noexcept;
    bool CanSetExtrapolation(CurveId curve = CurveId::None) const noexcept;

    // 고른 키를 클립보드에 담는다. 고른 키가 없으면 모든 곡선을 담고, 붙일 때 원래 시간에 놓인다.
    // 키가 없으면 클립보드를 그대로 둔다. 오류: 클립보드가 없으면 NotReady, 할당 실패.
    Result<void> CopySelected() noexcept;
    // 담은 뒤 지운다. 고칠 수 없는 키는 담기만 한다.
    Result<void> CutSelected() noexcept;
    // 클립보드의 키를 curve에 붙이고 고른다. None이면 고른 키가 있는 곡선, 그것도 없으면 모든
    // 곡선이다. 첫 키는 현재 시간에 놓인다(SetCurrentTime). 담은 곡선이 여럿이면 이름이 같은
    // 것끼리 짝짓고 나머지는 순서대로 붙인다. 클립보드에 곡선 키가 없으면 아무 일도 하지 않는다.
    // 오류: NotReady, 깨진 형식 CorruptData, SetKeyTimeLimit보다 길면 InvalidArgument, 없는 곡선
    // NotFound, 읽기 전용 Unsupported.
    //   (void)view->Paste(CurvePasteMode::Merge);
    Result<void> Paste(CurvePasteMode mode, CurveId curve = CurveId::None) noexcept;
    bool CanCopy() const noexcept;
    bool CanPaste() const noexcept;
    // 고른 키를 가장 가까운 프레임의 곡선 위로 옮긴다(UE Smart Snap). 한 프레임에 여럿이면 가장
    // 가까운 키만 남는다. 프레임은 시간 형식의 것이고 없으면 시간 스냅 간격이다. 둘 다 없으면
    // 아무 일도 하지 않는다.
    Result<void> SnapSelectedToFrames() noexcept;
    bool CanSnapSelectedToFrames() const noexcept;
    // 키가 둘 이상인 모든 곡선에서 첫 키(Before)나 마지막 키(After)의 보간과 접선을 반대쪽 끝
    // 키에 복사한다. 반복하는 곡선의 이음매를 매끄럽게 할 때 쓴다.
    Result<void> MatchEndTangents(CurveSide from) noexcept;
    // 모든 곡선을 자기 키의 시간 범위나 값 범위 안에서 거울로 뒤집는다.
    Result<void> FlipCurves(CurveFlipDirection direction) noexcept;
    // 고칠 수 있는 곡선이 하나라도 있는지다.
    bool HasEditableCurve() const noexcept;

    // 고른 키가 있는 곡선(없으면 모든 곡선)을 보관한다(UE Buffer Curves). 이름이 같은 전의 보관은
    // 대신한다. 보관한 곡선은 이름이 같은 곡선 뒤에 회색으로 보이고, 화면과 함께 사라진다.
    Result<void> BufferCurves() noexcept;
    // 보관한 키로 그 곡선들의 키를 바꾼다. 이름이 같은 것끼리 짝짓고, 하나도 맞지 않으면 수가 같을
    // 때만 순서대로 짝짓는다. swap이면 지금 키를 대신 보관한다. 오류: 짝지을 수 없으면 NotFound.
    Result<void> ApplyBufferedCurves(bool swap = false) noexcept;
    usize BufferedCurveCount() const noexcept;
    // 보관하거나 바꿀 곡선의 수다.
    usize TargetCurveCount() const noexcept;
    void SetBufferedCurvesVisible(bool visible) noexcept;
    bool AreBufferedCurvesVisible() const noexcept;

    // 이 화면의 명령 목록이다(CurveViewCommandIds.h). 도구 막대와 메뉴가 같은 것을 쓴다.
    // Initialize 뒤에만 부른다. 화면이 도구 막대보다 오래 살아야 한다.
    //   toolBar.AddCommand(CurveInterpAutoCommand, view->Commands());
    const CommandList& Commands() const noexcept;
    // 열린 오른쪽 클릭 메뉴의 내용이다. 닫혀 있으면 null이다.
    Element* ContextMenuContent() const noexcept;
    // 오른쪽 클릭 메뉴 끝에 항목을 더하는 함수다. 메뉴를 열 때마다 부른다. 구획은 함수가 연다. 빈
    // 값이면 더하지 않는다.
    //
    // 사용 예:
    //   view->SetMenuExtension(MenuFill::CreateLambda([this](MenuBuilder& menu) noexcept {
    //       menu.BeginSection(DisplayText);
    //       menu.AddEntry(ShowGradientText, {.execute = ...});
    //       return Result<void>::Success();
    //   }));
    void SetMenuExtension(MenuFill&& fill) noexcept;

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

    void ApplyTextContext(const UiHostServices& host) noexcept override;

    Track* FindTrack(CurveId curve) const noexcept;
    const CurveKeyView* FindKey(const CurveKeyRef& ref) const noexcept;
    // 그 곡선의 변환이다. 보기 방식(53.12.5절)에 따라 곡선마다 다르다.
    CurveSpace SpaceOf(const Track& track) const noexcept;
    // 값 범위가 range인 곡선을 그 칸에 놓는 변환이다.
    CurveSpace MapSpace(const Interval<double>& range, const Box2<float>& lane) const noexcept;
    // 그 곡선의 키를 옮길 때의 스냅이다. 격자를 따르면 그 곡선의 값으로 바꾼 격자다.
    CurveSnap SnapOf(const Track& track) const noexcept;
    bool HasSelectedKey(const Track& track) const noexcept;
    // 고른 키가 있는 곡선인지다. 고른 키가 없으면 모두 참이다.
    bool IsSelectionTarget(const Track& track) const noexcept;
    // Stacked에서 그 곡선의 칸(요소 로컬)이다.
    Box2<float> LaneOf(const Track& track) const noexcept;
    // 곡선마다 맞출 값 범위를 다시 잰다. 키를 누르고 있는 동안에는 바꾸지 않는다(끄는 키가 범위를
    // 바꾸면 화면이 손 밑에서 움직인다 — UE AreBoundTransformUpdatesSuppressed).
    void UpdateRanges() noexcept;
    // 곡선이 늘거나 줄었다. 칸을 다시 나눈다.
    void TracksChanged() noexcept;
    // 소스가 바뀌었으면 키를 다시 읽고 선택을 맞춘다. 바뀌었으면 참이다.
    bool SyncTrack(Track& track) noexcept;
    Result<void> ReadTrack(Track& track) noexcept;
    void StartPolling() noexcept;
    // 곡선 점과 격자·축 글자를 다시 만든다.
    Result<void> Rebuild() noexcept;
    Result<void> RebuildLabels() noexcept;
    // 보관한 곡선마다 이름이 같은 곡선을 찾아 점을 만든다.
    Result<void> RebuildBuffered() noexcept;
    // Stacked의 칸 글자다.
    Result<void> BuildLaneLabels() noexcept;
    // pivot은 글자 상자에서 at에 닿는 자리다(0–1).
    Result<void> AddLabel(StringView text, ColorRef color, Vec2 at, Vec2 pivot) noexcept;
    Result<void> AddValueLabel(double value, double step, Vec2 at, Vec2 pivot) noexcept;
    void ViewChanged() noexcept;
    void OnTimeScaleChanged(TimeScaleChange change) noexcept;
    void FollowTimeFormat() noexcept;
    void SelectionChanged() noexcept;
    // 선택이나 키가 바뀌었다. 공통 값을 버리고 듣는 쪽에 알린다.
    void KeysChanged() noexcept;
    void Fit(bool selected, bool fitTime, bool fitValue) noexcept;
    // 빈 축은 지금 범위 그대로다. 값이 있는 축에는 여백을 더한다.
    void FitTo(const Optional<Interval<double>>& time,
               const Optional<Interval<double>>& value) noexcept;
    void ApplyPendingFit() noexcept;

    Result<void> PaintLanes(PaintList& list, int32 layer) const noexcept;
    Result<void> PaintGrid(PaintList& list, int32 layer) const noexcept;
    Result<void> PaintGuide(PaintList& list, int32 layer) const noexcept;
    Result<void> PaintBuffered(PaintList& list, int32 layer) const noexcept;
    Result<void> PaintTrack(PaintList& list, const Track& track, bool hovered,
                            int32 layer) const noexcept;
    Result<void> PaintKeys(PaintList& list, const Track& track, int32 layer) const noexcept;
    Result<void> PaintHandles(PaintList& list, const Track& track, int32 layer) const noexcept;
    template <typename Callback>
    void ForEachHandle(const Track& track, Callback&& callback) const noexcept;

    CurveHit HitTestLocal(Vec2 local) const noexcept;
    PointerReply OnPress(const PointerEvent& event, Vec2 local) noexcept;
    PointerReply OnMove(const PointerEvent& event, Vec2 local) noexcept;
    PointerReply OnRelease(const PointerEvent& event, Vec2 local) noexcept;
    void PressMiddle(const PointerEvent& event, Vec2 local) noexcept;
    // 키나 손잡이를 눌렀다. 선택을 규칙대로 바꾼다.
    void PressPart(const CurveHit& hit, SelectMode mode) noexcept;
    // 손잡이를 고른다. 그 키를 이미 골랐으면 고른 다른 키의 같은 쪽 손잡이도 함께다(UE).
    Result<void> SelectHandle(const CurveKeyRef& ref) noexcept;
    // 누른 채 문턱을 넘었다.
    void StartDrag() noexcept;
    // 고른 키의 끌기를 연다. 바꿀 키가 없으면 거짓이다.
    bool BeginKeyDrag() noexcept;
    void UpdateKeyDrag(uint32 user, EditChange change) noexcept;
    void EndKeyDrag(bool apply) noexcept;
    // 고른 손잡이의 끌기를 연다. 바꿀 손잡이가 없으면 거짓이다.
    bool BeginHandleDrag() noexcept;
    void UpdateHandleDrag(uint32 user) noexcept;
    void EndHandleDrag(bool apply) noexcept;
    void FinishMarquee(uint32 user) noexcept;
    Result<void> AddKeys(CurveId only, double at) noexcept;
    Result<void> RemoveSelected(const Text& label) noexcept;
    // refs만 고른다.
    Result<void> SelectOnly(Span<const CurveKeyRef> refs) noexcept;
    // 한 묶음으로 새 키를 모두 넣은 뒤 옛 키를 지운다. 넣다가 실패하면 처음으로 돌아가고, 지우다
    // 실패하면 한 데까지 남는다.
    Result<void> ReplaceKeys(const Text& label, Array<CurveKeyReplacement>& changes) noexcept;
    // 한 묶음으로 있는 키를 바꾼다. 실패하면 ReplaceKeys와 같다. 비어 있으면 묶음을 열지 않는다.
    Result<void> ApplyKeyChanges(const Text& label, Span<const CurveKeyChange> changes) noexcept;
    // track의 지금 곡선을 떠낸다.
    Result<UniquePtr<BufferedCurve>> MakeBufferedCurve(const Track& track) const noexcept;
    // 곡선의 이름을 이 화면의 언어로 out에 쓴다. 오류: 할당 실패.
    Result<void> ReadCurveName(const Track& track, String& out) const noexcept;
    // Smart Snap이 맞출 간격이다. 0이면 프레임이 없다.
    double FrameInterval() const noexcept;
    // 새 키를 놓을 시간이다. 스냅과 시간 한계를 따른다.
    double KeyTimeAt(double time) const noexcept;
    Result<void> SetSelectedPlace(Optional<double> time, Optional<double> value) noexcept;
    // 연 끌기(drag_)의 곡선마다 moveCurve(번호)를 부르고 겹친 키를 정리한다. 실패하면 처음 값이다.
    template <typename MoveCurve>
    Result<void> MoveSelected(const Text& label, MoveCurve&& moveCurve) noexcept;
    // 고른 키마다 make(지금 모양, 첫 바꾸기, 이어서 할 바꾸기)를 부르고 한 묶음으로 쓴다. make가
    // 거짓이면 그 키는 그대로다. 둘째는 tangentWeight를 채웠을 때만 쓴다.
    template <typename Make>
    Result<void> EditSelectedShapes(const Text& label, Make&& make) noexcept;
    bool IsExtrapolationTarget(const Track& track, CurveId curve) const noexcept;

    void OpenContextMenu(Vec2 local, uint32 user) noexcept;
    Result<SharedPtr<Element>> MakeContextMenu() noexcept;
    void BuildExtrapolationMenu(MenuBuilder& menu, CurveSide side, CurveId curve) noexcept;
    // 진행하던 누름을 버린다. 옮기던 키는 처음 값으로 돌아간다.
    void CancelGesture() noexcept;
    void SetHovered(const CurveHit& hit) noexcept;
    Result<SharedPtr<Element>> MakeHoverToolTip() noexcept;
    // 올려놓은 곡선의 이름과 그 자리의 시간·값이다. 오류: 올려놓은 곡선이 없으면 NotFound, 할당
    // 실패.
    Result<Text> HoverText() const noexcept;
    void UpdateHoverToolTip() noexcept;

    void BeginEdit(const Text& label) noexcept;
    void EndEdit(bool applied) noexcept;
    // 쓴 뒤의 키를 다시 읽는다.
    void SyncAll() noexcept;

    Allocator& allocator_;
    SharedPtr<TextShaper> shaper_;
    EditListener* listener_ = nullptr;
    TimeFormat timeFormat_{};
    float fontSize_ = 0;
    bool initialized_ = false;
    Array<UniquePtr<Track>> tracks_;
    uint32 nextCurve_ = 1;
    CurveSpace space_;
    CurveViewMode mode_ = CurveViewMode::Absolute;
    // 다른 방식을 보는 동안의 Absolute 값 범위다.
    Interval<double> absoluteValue_;
    CurveSnap snap_;
    Platform platform_{};
    // 마지막으로 정한 간격이다. 스냅을 다시 켤 때 쓴다. 0이면 정한 적이 없다.
    double timeSnapInterval_ = 0;
    double valueSnapInterval_ = 0;
    // 사용자가 시간 스냅을 껐다. 시간 축의 형식이 바뀌어도 켜지 않는다.
    bool timeSnapOff_ = false;
    // 값 스냅이 보이는 격자를 따르는지와 그 격자의 작은 간격이다(보기의 값 단위).
    bool valueSnapToGrid_ = false;
    double valueGridStep_ = 0;
    CurveAxisLock axisLock_ = CurveAxisLock::None;
    Optional<Interval<double>> keyTimeLimit_;
    Optional<double> valueGuide_;
    HoverTextHandler hoverText_;
    SharedPtr<TimeScale> timeScale_;
    DelegateHandle timeScaleHandle_;
    double currentTime_ = 0;
    bool hasCurrentTime_ = false;
    CurveSelection selection_;
    CurveTangentVisibility tangentVisibility_ = CurveTangentVisibility::Selected;
    ChangedHandler onViewChanged_;
    MenuFill menuExtension_;
    ChangedHandler onSelectionChanged_;
    MulticastDelegate<void()> onKeysChanged_;
    mutable CurveSelectionInfo info_;
    mutable bool infoKnown_ = false;
    UniquePtr<CurveCommandBinding> commands_;
    SharedPtr<MenuAnchor> menu_;
    // 메뉴를 연 자리의 곡선·키와 시간이다.
    CurveHit menuHit_;
    double menuTime_ = 0;
    SharedPtr<UiTimer> poll_;
    Array<UniquePtr<BufferedCurve>> buffered_;
    bool bufferedVisible_ = true;
    bool bufferedDirty_ = false;

    // 화면에 그릴 것이다. viewDirty_면 다음 배치에서 다시 만든다.
    bool viewDirty_ = true;
    bool viewSet_ = false;
    bool fitPending_ = false;
    // 미룬 맞춤이 시간 축도 바꾸는지다.
    bool fitPendingTime_ = false;
    bool fitPendingValue_ = true;
    bool fitPendingSelected_ = false;
    Array<CurveGridLine> valueLines_;
    Array<TimeTick> timeTicks_;
    // 눈금 글자의 너비를 재는 레이블이다. 그리지 않는다.
    SharedPtr<TextLabel> probe_;
    UniquePtr<LabelPool> labels_;
    String scratch_;
    uint64 samples_ = 0;
    CurveHit hovered_;
    Vec2 hoverAt_{};
    WeakPtr<TextLabel> hoverLabel_;

    // 누름 상태다.
    Gesture gesture_ = Gesture::None;
    input::MouseButton button_ = input::MouseButton::Left;
    // 지금 끌기를 시작한 포인터다.
    PointerGrip grip_;
    Vec2 pressAt_{};
    Vec2 dragAt_{};
    // 누른 자리의 시간이다(값은 곡선마다 다르므로 Track이 갖는다).
    double pressTime_ = 0;
    // 누른 자리가 키인지 손잡이인지다.
    CurveKeyPart pressPart_ = CurveKeyPart::Key;
    // Shift를 누른 채 끌 때 묶인 축이다.
    CurveAxisLock shiftLock_ = CurveAxisLock::None;
    CurveSpace zoomStart_;
    UniquePtr<CurveKeyDrag> drag_;
    UniquePtr<CurveHandleDrag> handleDrag_;
    UniquePtr<CurveKeyInsertion> insertion_;
    bool editing_ = false;
};

} // namespace rocks::ui
