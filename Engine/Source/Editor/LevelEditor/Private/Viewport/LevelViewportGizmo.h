#pragma once

#include "LevelViewportSceneSnap.h"
#include "LevelViewportVertexSnap.h"

#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <Core/Optional.h>
#include <EditorBackend/Selection/SelectionListener.h>
#include <EditorBackend/WorldEditing/LevelSelectionView.h>
#include <EditorViewport/EditorViewportGizmo.h>
#include <EditorViewport/EditorViewportGizmoDrag.h>
#include <EditorViewport/EditorViewportSnapping.h>
#include <EditorViewport/EditorViewportInteraction.h>
#include <EditorViewport/EditorViewportProjection.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

struct CommandHeader;
class EditDocument;
class EditorMode;
class EditorModeManager;
class EditorNotifications;
class EditorWorldSource;
class EditorViewportGizmoGuideView;
class EditorViewportGizmoTarget;
class EditorViewportView;
class SceneViewElements;
class ShellTryoutState;

// gizmo 끌기 대상 하나의 시작 상태다(Docs/Design/RocksStrata 42.8절 4 — Actor의 루트 컴포넌트나
// 고른 SceneComponent다).
struct LevelViewportGizmoTarget {
    ObjectHandle component{};
    // 시작 상대 변환이다(크기 곱의 바탕).
    Transform startRelative{};
    Vec3d startWorldLocation{};
    Quatd startWorldRotation = Quatd::Identity();
    // 이번 끌기에서 위치를 쓴 적이 있는지다(회전·크기 끌기는 위치가 바뀌는 대상만 위치를 쓴다 —
    // 바꾸지 않은 성분을 상대 변환 되풀이로 흔들지 않는다).
    bool locationWritten = false;
};

// 레벨 viewport의 변환 gizmo다(Docs/Design/RocksStrata 42.8절 2 — UE 레벨 편집기 TRS gizmo와
// FActorElementEditorViewportInteractionCustomization의 쓰기 몫). viewport 입력 hook으로 걸려
// 선택한 actor·컴포넌트의 gizmo를 그리고(Append), 왼쪽 끌기를 대상 컴포넌트(actor면 루트) 상대 변환
// 쓰기로 바꾼다(끌기 하나 = Transaction 하나 — STD245).
//
// 틀: 자리는 마지막으로 고른 대상의 world 위치다. 축은 World면 world 축, Local이면 그 대상의 world
// 회전 축이고, Scale 모드는 늘 Local이다(UE TRS gizmo 크기 축은 local).
//
// 대상: LevelSelectionView::ManipulationRoots다(42.8절 4·47장 STD295 — 컴포넌트를 골랐으면 그
// SceneComponent, 아니면 actor의 루트. 파괴 대기·루트 없음·조상이 함께 선택된 것은 뺀다).
//
// 복제 끌기(61장 61.6절 — UE EditorTRSGizmo의 Alt 끌기): Alt를 누르고 옮기기 부위를 잡으면 끌기
// 문턱을 넘을 때 고른 것(Actor나 컴포넌트 — 62장)을 제자리에 복제하고 사본을 끈다. 끄는 중에 Alt를
// 새로 누르면 그 자리에 사본을 하나 남긴다. 사본이 끌리는 컴포넌트를 따라갈 자리면 남기지 않는다.
// 복제할 수 없으면 Alt 누름을 받지 않는다(카메라 궤도).
//
// 편집 모드(51장 51.5절): 활성 모드가 GizmoTarget을 주면 선택 대신 그것을 움직인다. 기록은 그
// 대상이 한다. 대상을 주지 않고 UsesTransformGizmo가 거짓이면 gizmo가 없다.
//
// 사용 예(레벨 viewport 패널):
//   gizmo_ = UniquePtr<LevelViewportGizmo>::TryMake(allocator, allocator, source, *viewport_);
//   viewport_->SetInteraction(gizmo_.Get());
//   (void)gizmo_->Connect();      // World가 바뀔 때마다
//   gizmo_->Append(out);          // DrawSceneViewElements 안 — 격자 뒤
//
// 수명: source·viewport 요소는 이 객체보다 오래 산다. 부수기 전에 viewport의 hook을 null로 풀어야
// 한다(소멸자는 진행 중 끌기를 지금 값으로 닫고 선택 구독을 놓는다). 셸 UI 스레드 전용이다.
class LevelViewportGizmo final : public EditorViewportInteraction, private SelectionListener {
public:
    LevelViewportGizmo(Allocator& allocator, EditorWorldSource& source,
                       EditorViewportView& viewport) noexcept;
    ~LevelViewportGizmo() noexcept override;

    LevelViewportGizmo(const LevelViewportGizmo&) = delete;
    LevelViewportGizmo& operator=(const LevelViewportGizmo&) = delete;

    // 끌기 가이드를 그릴 요소다(null이면 가이드가 없다 — 42.8절 8). 이 객체보다 오래 산다.
    void SetGuideView(EditorViewportGizmoGuideView* view) noexcept {
        guide_ = view;
    }

    // 끌기에 적용할 스냅과 기즈모 크기다(42.11절 — null이면 맞추지 않는다). 이 객체보다 오래 산다.
    void SetSnapping(const EditorViewportSnapping* snapping) noexcept {
        snapping_ = snapping;
    }

    // 활성 모드를 물을 관리자다(null이면 늘 선택을 움직인다 — 시험). 이 객체보다 오래 산다.
    void SetModes(const EditorModeManager* modes) noexcept {
        modes_ = modes;
    }

    // 복제하지 못한 것을 알릴 자리다(null이면 로그만). 이 객체보다 오래 산다.
    void SetNotifications(EditorNotifications* notifications) noexcept {
        notifications_ = notifications;
    }

    // Tryout 상태다. 도는 동안 끌어 복제하지 않는다(null이면 늘 할 수 있다 — 시험). 이 객체보다
    // 오래 산다.
    void SetTryout(const ShellTryoutState* tryout) noexcept {
        tryout_ = tryout;
    }

    // 활성 모드를 건너뛴다(조종을 놓은 화면 — Docs/Design/RocksStrata 54장 STD396). 켜면
    // Selection일 때와 같이 선택만 움직인다. 모드가 바꾼 기즈모 종류는 되돌렸다가 끌 때 다시
    // 바꾼다. 기즈모를 끄는 동안 부르지 않는다.
    void SkipModes(bool skips) noexcept;

    // 활성 모드가 준 대상이다(없으면 null).
    EditorViewportGizmoTarget* ModeTarget() const noexcept;

    // 보는 World 문서의 선택을 구독한다(앞 구독은 놓고 진행 중 끌기는 지금 값으로 닫는다). 열린
    // 것이 없으면 구독 없이 성공이다. 오류: 구독 할당 실패.
    Result<void> Connect() noexcept;
    // 선택 구독을 놓는다(진행 중 끌기는 지금 값으로 닫는다).
    void Disconnect() noexcept;
    // 보던 World를 곧 놓는다. 선택 구독을 놓고 진행 중 끌기를 잊는다(기록은 World를 놓는 쪽이
    // 취소한다 — EditorWorldSourceListener::OnWorldReleasing).
    void Release() noexcept;
    // 도는 게임이 한 프레임 나아갔다. 끌 수 있는 것을 다음에 다시 읽는다(게임은 부모나 Mobility를
    // 문서 revision을 올리지 않고 바꾼다 — EditorWorldSourceListener::OnWorldAdvanced).
    void OnWorldAdvanced() noexcept {
        rootsRead_ = false;
    }

    EditorViewportGizmoMode Mode() const noexcept {
        return mode_;
    }

    // 모드를 바꾼다(끄는 중이면 무시 — UE도 끄는 동안 모드 키를 받지 않는다).
    void SetMode(EditorViewportGizmoMode mode) noexcept;
    // 편집 모드가 잠깐 바꾼다(51.4절). 바꾸기 전의 모드를 기억하고, 이미 바꾼 채면 처음 것을 그대로
    // 둔다. 끄는 중이면 무시한다.
    void TakeMode(EditorViewportGizmoMode mode) noexcept;
    // TakeMode가 기억한 모드로 되돌린다(그사이 사용자가 바꿨어도 — UE). 기억한 것이 없거나 끄는
    // 중이면 그대로다.
    void ReturnMode() noexcept;
    // 기억한 모드를 잊는다(편집 모드가 바뀌었다).
    void ForgetTakenMode() noexcept {
        returnMode_.Reset();
        retakeMode_.Reset();
    }
    // Translate → Rotate → Scale → Translate다(UE CycleTransformGizmos). Select면 그대로다(gizmo가
    // 없다 — UE OnCycleWidgetMode).
    void CycleMode() noexcept;

    EditorViewportGizmoSpace Space() const noexcept {
        return space_;
    }

    // 좌표계를 바꾼다(끄는 중이면 무시).
    void SetSpace(EditorViewportGizmoSpace space) noexcept;
    // World → Local → Parent → World다(UE OnCycleCoordinateSystem).
    void CycleSpace() noexcept;

    // 지금 viewport 카메라로 gizmo를 out에 더한다(선택이 없으면 아무것도 없다). 오류는
    // AppendEditorViewportGizmo의 것이다.
    Result<void> Append(SceneViewElements& out) noexcept;

    // hover 부위다(시험).
    EditorViewportGizmoPart Hovered() const noexcept {
        return hovered_;
    }

    // 끄는 중인지다(시험).
    bool IsDragging() const noexcept {
        return drag_.IsActive();
    }

    // 모드 대상을 끄는 중이면 처음으로 되돌려 끝내고 참이다. 선택을 끄거나 끌기가 없으면 거짓이다.
    bool CancelTargetDrag() noexcept;

    // 정점 스냅의 점이 사라지는 중인지다. 그동안 프레임마다 AdvanceSnapPoints를 부른다.
    bool HasFadingSnapPoints() const noexcept {
        return vertexSnap_.IsFading();
    }

    void AdvanceSnapPoints(double seconds) noexcept;
    // 점이 사라지기 시작할 때 부른다(프레임 타이머를 거는 자리).
    void SetSnapPointsFading(Delegate<void()>&& fading) noexcept;

    // Alt를 새로 눌렀다. 선택을 끄는 중이면 마우스가 멈춰 있어도 지금 자리에 사본을 남기고
    // 참이다. control이면 사본은 남기지 않는다. 선택을 끄는 중이 아니면 거짓이다.
    bool OnAltPressed(bool control) noexcept;

    bool OnPress(const EditorViewportPointer& pointer) noexcept override;
    void OnDrag(const EditorViewportPointer& pointer) noexcept override;
    void OnRelease(const EditorViewportPointer& pointer) noexcept override;
    void OnPressLost() noexcept override;
    void OnHover(const Optional<EditorViewportPointer>& pointer) noexcept override;

private:
    void OnSelectionChanged(const SelectionSet& selection,
                            const SelectionEvent& event) noexcept override;

    // 물을 활성 모드다(없거나 건너뛰면 null).
    EditorMode* ActiveMode() const noexcept;
    // 선택을 움직이는 gizmo가 보이는지다(모드가 끄지 않음).
    bool UsesSelection() const noexcept;
    // frame에 놓은 지금 모드의 gizmo다(대상이 쓰지 않는 부위는 숨긴다).
    EditorViewportGizmoState MakeState(const EditorViewportGizmoFrame& frame,
                                       float dpiScale) const noexcept;
    // 모드 대상의 part 끌기를 시작한다.
    bool BeginTarget(EditorViewportGizmoTarget& target, const EditorViewportProjection& projection,
                     const EditorViewportGizmoState& state, EditorViewportGizmoPart part,
                     const EditorViewportPointer& pointer) noexcept;
    // 지금 카메라·물리 크기의 투영이다(크기가 0이면 없다).
    Optional<EditorViewportProjection> Projection() const noexcept;
    // 지금 선택의 gizmo 틀이다(끌 수 있는 것이 없으면 없다).
    Optional<EditorViewportGizmoFrame> Frame() noexcept;
    // 지금 선택의 끌 수 있는 컴포넌트다(고른 순서 — 선택이나 문서가 바뀌었을 때만 다시 읽는다).
    // 게임 World에서는 Movable인 것만이다(UE CanMoveElement의 ETypedElementWorldType::Game).
    Span<const ObjectHandle> Roots() noexcept;
    // 끌기 대상의 시작 상태를 모은다(없으면 거짓 — 할당 실패는 Warning 뒤 거짓).
    bool CollectTargets() noexcept;
    // 끄는 동안 게임이 지웠거나 움직일 수 없게 한 대상을 뺀다. 남은 것은 계속 끌린다.
    void DropLostTargets(World& world) noexcept;
    // 옮길 것을 놓을 면을 찾는 방법이다.
    struct SurfaceSearch {
        const EditorViewportProjection* projection = nullptr;
        // 평면 끌기면 그 평면의 법선이다. 없으면 화면에서 찾는다.
        Optional<Vec3d> planeNormal;
        LevelSurfaceOptions options;
    };

    // 시작 대비 변화를 대상마다 쓴다(열린 Transaction 안 — 실패는 Warning 뒤 거짓).
    // scaleGrid가 0보다 크면 선택의 결과 크기를 잡은 축마다 그 격자에 맞춘다.
    // surface가 있으면 대상마다 면에 놓는다.
    bool ApplyDelta(const EditorViewportGizmoDelta& delta, double scaleGrid,
                    const SurfaceSearch* surface) noexcept;
    // 이동 변화를 장면에 맞춘다(Actor와 표면 — 42.11절 7·8). 바꾼 이동을 돌려주고, 면에 놓을
    // 것이면 surface를 채운다.
    Vec3d SnapToScene(World& world, const Vec3d& translation,
                      const EditorViewportProjection& projection,
                      Optional<SurfaceSearch>& surface) noexcept;
    // 이동을 정점에 맞춘다(42.11절 6).
    Vec3d SnapToVertices(World& world, const Vec3d& translation,
                         const EditorViewportProjection& projection) noexcept;
    // 끌리는 것과 그 자식을 맞출 대상에서 뺀다(실패는 Warning 뒤 거짓).
    bool IgnoreTargets(World& world) noexcept;
    void ReportFading() noexcept;
    // target이 location으로 갈 때 그 자리의 면이다. 화면 밖이거나 면이 없으면 빈 값이다.
    Optional<LevelSurfacePlace> FindSurface(World& world, const LevelViewportGizmoTarget& target,
                                            const Vec3d& location,
                                            const SurfaceSearch& search) noexcept;
    // pixel까지 끈 변화를 쓴다(앞 걸음이 실패했으면 버린다). 복제 끌기면 문턱을 넘은 첫 걸음에서
    // 먼저 복제한다.
    void StepDrag(const Vec2d& pixel) noexcept;
    // 끌면서 복제할 것이다: 고른 Actor들이거나 한 Actor의 컴포넌트들이다.
    struct DuplicateSources {
        explicit DuplicateSources(Allocator& allocator) noexcept : objects(allocator) {
        }

        Array<ObjectHandle> objects;
        bool components = false;
    };

    // 고른 것을 끌면서 복제할 수 있으면 sources에 쓰고 참이다: Tryout이 돌지 않고, 모드가 복제를
    // 맡거나 막지 않고, LevelDuplication::CanRun이고, 복제할 수 없는 것이 하나도 없다
    // (LevelViewportGizmoDuplicate.cpp).
    bool ReadDuplicateSources(DuplicateSources& sources) const noexcept;
    // sources를 제자리에 복제한다(header의 Transaction 안). 실패하면 알린다.
    bool RunDuplicate(const CommandHeader& header, const DuplicateSources& sources,
                      bool select) noexcept;
    // 열린 Transaction에서 고른 것을 제자리에 복제하고 끌기 대상을 사본으로 바꾼다. 실패하면
    // 알리고 거짓이다.
    bool DuplicateForDrag() noexcept;
    // 지금 자리에 사본을 하나 남기고 끌기를 새 기록에서 잇는다. 할 수 없으면 그대로다.
    void DropDuplicate() noexcept;
    // component의 relativeTransform 성분 path에 value를 쓴다(실패는 Warning 뒤 거짓).
    bool WriteComponent(ObjectHandle component, StringView path, double value) noexcept;
    // 끌기를 닫는다(바뀐 것이 있으면 EndTransaction, 없거나 쓰기가 실패했으면 CancelTransaction).
    void FinishDrag() noexcept;
    void SetHovered(EditorViewportGizmoPart part) noexcept;
    // 그리기·가이드 입력이다(지금 모드·hover·끌기).
    EditorViewportGizmoState DrawState(const EditorViewportGizmoFrame& frame) const noexcept;
    // 가이드를 지금 카메라·끌기로 다시 셈한다(그릴 것이 없으면 지운다).
    void UpdateGuide() noexcept;
    void UpdateGuide(const EditorViewportProjection& projection,
                     const EditorViewportGizmoState& state) noexcept;
    // hover를 pointer 자리로 다시 정한다.
    void UpdateHover(const EditorViewportPointer& pointer) noexcept;

    Allocator& allocator_;
    EditorWorldSource& worldSource_;
    EditorViewportView& viewport_;
    EditorViewportGizmoGuideView* guide_ = nullptr;
    const EditorViewportSnapping* snapping_ = nullptr;
    const EditorModeManager* modes_ = nullptr;
    EditorNotifications* notifications_ = nullptr;
    const ShellTryoutState* tryout_ = nullptr;
    // 끄는 중인 모드 대상이다(선택을 끌거나 끌기가 없으면 null). 모드가 끝나기 전에 끌기를 닫는다.
    EditorViewportGizmoTarget* dragTarget_ = nullptr;
    // 선택을 구독한 문서다(null이면 구독 없음).
    EditDocument* listened_ = nullptr;
    EditorViewportGizmoMode mode_ = EditorViewportGizmoMode::Translate;
    // 편집 모드가 바꾼 모드와 그 전의 모드다. 바꾸지 않았으면 비어 있다.
    EditorViewportGizmoMode takenMode_ = EditorViewportGizmoMode::Translate;
    Optional<EditorViewportGizmoMode> returnMode_;
    // 모드를 건너뛰는 동안 미룬 TakeMode다.
    Optional<EditorViewportGizmoMode> retakeMode_;
    bool skipsModes_ = false;
    EditorViewportGizmoSpace space_ = EditorViewportGizmoSpace::World;
    EditorViewportGizmoPart hovered_ = EditorViewportGizmoPart::None;
    EditorViewportGizmoDrag drag_;
    LevelViewportSceneSnap sceneSnap_;
    LevelViewportVertexSnap vertexSnap_;
    Delegate<void()> snapPointsFading_;
    // 이번 끌기에서 마지막으로 쓴 이동(cm)이다.
    Vec3d snappedTranslation_{};
    // 끌기의 pivot(시작 틀 원점)이다.
    Vec3d pivot_{};
    Array<LevelViewportGizmoTarget> targets_;
    // Roots가 읽은 것과 그때의 선택 일련번호·문서 revision이다(rootsRead_가 거짓이면 다시 읽는다).
    LevelSelectionView selected_;
    Array<ObjectHandle> roots_;
    uint64 rootsSerial_ = 0;
    uint64 rootsRevision_ = 0;
    bool rootsRead_ = false;
    // 열린 Transaction이다(0이면 없음).
    uint64 transaction_ = 0;
    // 잡은 자리다(복제 끌기의 문턱).
    Vec2d pressPixel_{};
    // 복제 끌기인데 아직 문턱을 넘지 않았는지다.
    bool duplicatePending_ = false;
    // 마지막으로 본 Alt가 눌려 있었는지다(새로 누른 것만 사본을 남긴다).
    bool altHeld_ = false;
    // 이번 끌기에서 쓴 것이 있는지다.
    bool written_ = false;
    // 이번 끌기에서 쓰기가 실패했는지다(놓을 때 모두 되돌린다).
    bool failed_ = false;
};

} // namespace rocks::editor
