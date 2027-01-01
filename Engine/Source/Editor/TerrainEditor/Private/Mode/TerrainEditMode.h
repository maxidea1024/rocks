#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Import/TerrainExportProblem.h"
#include "../Import/TerrainFileLayer.h"
#include "../Import/TerrainFileWriter.h"
#include "../Import/TerrainHeightReader.h"
#include "../Import/TerrainRegionFile.h"
#include "../Import/TerrainSampleReading.h"
#include "../Import/TerrainTransferSelection.h"
#include "../Import/TerrainWeightReader.h"
#include "../Layers/TerrainLayerAction.h"
#include "../Tools/Spline/TerrainSplineClipboard.h"
#include "../Tools/Spline/TerrainSplineJoinAnswer.h"
#include "../Tools/Spline/TerrainSplineStep.h"
#include "../Tools/TerrainAddTool.h"
#include "../Tools/TerrainBrushEffect.h"
#include "../Tools/TerrainBrushModifiers.h"
#include "../Tools/TerrainBrushStroke.h"
#include "../Tools/TerrainDeleteTool.h"
#include "../Tools/TerrainEditLayerChoices.h"
#include "../Tools/TerrainHeightRange.h"
#include "../Tools/TerrainImportGizmo.h"
#include "../Tools/TerrainMirrorTool.h"
#include "../Tools/TerrainNewCreatePlan.h"
#include "../Tools/TerrainNewTool.h"
#include "../Tools/TerrainRampTool.h"
#include "../Tools/TerrainRegionClipboard.h"
#include "../Tools/TerrainRegionGizmo.h"
#include "../Tools/TerrainRegionToolState.h"
#include "../Tools/TerrainSelectTool.h"
#include "../Tools/TerrainToolHit.h"
#include "../Tools/TerrainToolKind.h"
#include "../Tools/TerrainToolMode.h"
#include "../Tools/TerrainToolPreferences.h"
#include "../Tools/TerrainToolStroke.h"
#include "../Tools/TerrainToolTable.h"
#include "../Tools/TerrainToolTarget.h"
#include "TerrainAfterReading.h"
#include "TerrainEditBlock.h"
#include "TerrainEditChoice.h"
#include "TerrainEditNotice.h"
#include "TerrainEditPrompter.h"
#include "TerrainEditRunner.h"
#include "TerrainViewMemory.h"

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Documents/DocumentListener.h>
#include <EditorBackend/Selection/SelectionListener.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <EditorViewport/EditorViewportNavigation.h>
#include <EditorViewport/Modes/EditorMode.h>
#include <EditorViewport/Modes/EditorModeToken.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <Terrain/TerrainSizing.h>
#include <TerrainEditor/Tools/TerrainLayerFileSet.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainTools/Brush/TerrainBrushDirection.h>
#include <TerrainTools/Brush/TerrainBrushImage.h>
#include <TerrainTools/Brush/TerrainBrushKind.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushPlace.h>
#include <TerrainTools/World/TerrainResize.h>
#include <TerrainTools/World/TerrainResizeRefusal.h>
#include <TerrainTools/World/TerrainSculptValues.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>
#include <UiFramework/Application/Platform.h>

namespace rocks {

class TerrainEditLayerEditing;
class TerrainEditLayerList;
class DerivedAssetRecipes;
class TerrainEditorWorldService;
class TerrainLayerList;
class TerrainNewLayerEditing;
class TerrainPaintLayerEditing;
class TerrainPasteEffect;
class TerrainScriptBrushEditing;
class TerrainScriptBrushList;
class TerrainSplineDrag;
class TerrainSplineEditing;
class TerrainSplineSocketChoices;
class TerrainWorldDisplay;
class TypeRegistry;
struct TerrainExportFiles;
struct TerrainNewCreateLayer;
struct TerrainCreateTargetLayer;
struct TerrainRegionClip;
struct TerrainRegionExport;
struct TerrainRegionGrid;
struct TerrainSplineHandle;
struct TerrainSplineHit;
struct TerrainSplineIconStyle;
struct TerrainSplineNetwork;
struct TerrainSplineSelection;

namespace editor {

class EditorModeManager;
class TransactionScope;
class WorldDocument;

} // namespace editor

// 지형 편집 모드다(Docs/Design/Terrain 7.9.4절 — UE FEdModeLandscape). viewport 입력을 받아 지금
// 도구에 주고, 대상 지형과 도구 설정을 갖는다.
//
// - 대상: 고른 Terrain Actor의 지형이다. 고른 것이 없으면 첫 지형이고, 지형이 없으면 New 도구다.
//   New를 쓰는 동안 지형이 생기면 그 지형의 Select 도구가 된다.
// - 왼쪽 누름 하나가 레벨 undo 하나다. New의 끌기와 붓 크기 끌기는 도구 문서의 undo다.
// - 도구는 탭(TerrainToolMode)으로 나뉘고, 탭마다 마지막에 쓴 도구를 기억한다.
// - 할 일이 없으면 NeedsTick이 거짓이라 편집기가 쉰다.
//
// 등록은 RegisterTerrainEditMode로 한다. 함수는 셸 UI 스레드에서 EditorModeManager가 부른다.
class TerrainEditMode final : public editor::EditorMode,
                              private editor::TransactionListener,
                              private editor::SelectionListener {
public:
    static constexpr StringView Id = "Terrain";
    static constexpr int32 Order = 300;

    // service와 modes는 이 객체보다 오래 산다. platform은 복사한 영역을 주고받는 클립보드다. 시험은
    // 진짜 클립보드 대신 가짜를 준다.
    TerrainEditMode(Allocator& allocator, TerrainEditorWorldService& service,
                    editor::EditorModeManager& modes, UniquePtr<TerrainEditPrompter> prompter,
                    const ui::Platform& platform) noexcept;
    ~TerrainEditMode() override;

    // 오류: 열린 레벨이 없으면 NotReady, 도구 문서를 만들지 못하거나 구독하지 못하면 그 오류.
    Result<void> Enter(const editor::PanelServices& services) noexcept override;
    void Exit() noexcept override;

    // --- 패널과 명령이 쓰는 것. 모드가 켜진 동안만 부른다.

    TerrainToolKind Tool() const noexcept {
        return kind_;
    }

    TerrainToolMode ToolMode() const noexcept {
        return TerrainToolModeOf(kind_);
    }

    // 도구를 바꾼다. 하던 누름은 먼저 끝낸다. 지형이 없는데 New가 아니면 거짓이고 그대로다.
    bool SetTool(TerrainToolKind kind) noexcept;
    // 탭을 바꾼다. 그 탭에서 마지막에 쓴 도구가 된다. 지형이 없는데 Manage가 아니면 거짓이고
    // 그대로다.
    bool SetToolMode(TerrainToolMode mode) noexcept;
    // 지금 탭의 도구 막대에서 앞이나 뒤 도구로 옮긴다. 끝에서 멈춘다.
    void StepTool(int32 step) noexcept;

    // 지금 도구의 붓 종류다(8.9.4절). 도구마다 마지막에 쓴 것을 기억한다. 붓을 고르지 않는 도구면
    // Circle이다.
    TerrainBrushKind BrushKind() const noexcept {
        return brushKinds_[static_cast<usize>(kind_)];
    }
    // 지금 도구의 붓을 바꾼다. 하던 누름은 먼저 끝낸다. 도구가 쓸 수 없는 붓이면 거짓이고
    // 그대로다.
    bool SetBrushKind(TerrainBrushKind kind) noexcept;

    // 붓을 한 걸음 키우거나(양수) 줄인다: component 붓은 칸 수, 다른 붓은 반경, 경사로는 폭이다.
    // 도구 설정의 undo 하나다. 크기가 없는 Mirror와 Region 붓에서는 아무 일도 없다.
    void StepBrushSize(int32 step) noexcept;
    // 붓의 감쇠를 한 걸음 바꾼다. 감쇠를 쓰는 붓(Circle, Pattern, Region)이 아니면 아무 일도 없다.
    void StepBrushFalloff(int32 step) noexcept;
    // 도구의 세기를 한 걸음 바꾼다. 세기를 쓰지 않는 도구나 붓이면 아무 일도 없다.
    void StepBrushStrength(int32 step) noexcept;
    // 붓 그림의 각도를 한 걸음 바꾼다. 지금 붓이 그 값을 쓰지 않으면 아무 일도 없다.
    void StepBrushRotation(int32 step) noexcept;

    // 지금 도구를 쓸 수 없는 까닭이다.
    TerrainEditBlock Block() const noexcept;

    // --- edit layer(8.11.2절)

    // 도구가 고치는 edit layer다. 고른 것이 없거나 사라졌으면 맨 아래 layer고, 지형이나 주인이
    // 없으면 null이다.
    Guid EditLayer() const noexcept;
    // 도구가 고칠 edit layer를 고른다. 하던 누름은 먼저 끝낸다. undo에 남지 않는다.
    void SetEditLayer(const Guid& layer) noexcept;
    // edit layer를 바꾸는 명령이다.
    TerrainEditLayerEditing& EditLayers() noexcept {
        return *editLayers_;
    }
    // 지금 도구가 고치는 대상이다. 알파와 Clear가 다룬다. Manage 탭과 Mask에서는 앞 도구의
    // 대상이다.
    TerrainToolTargetType LayerTargetType() const noexcept {
        return layerTarget_;
    }
    // 지금 도구가 고른 edit layer에 쓰는지다.
    bool AffectsEditLayers() const noexcept {
        return AffectsTerrainEditLayers(kind_);
    }
    // 고른 edit layer를 고칠 수 없는 까닭이다. 도구가 무엇인지는 보지 않는다.
    TerrainEditBlock LayerBlock() const noexcept;
    // 패널에 edit layer 목록을 보일 때인지다(8.11.3절): 대상 지형의 주인이 있고, 도구가 New와
    // Mask가 아니다.
    bool ShowsEditLayers() const noexcept;
    // 패널의 edit layer 목록이다. 패널이 보이기 전에 Refresh한다.
    TerrainEditLayerList& EditLayerList() noexcept {
        return *editLayerList_;
    }
    // 찾거나 만든 edit layer다. 쓸 수 없으면 null이다.
    using EditLayerCallback = Delegate<void(const Guid& layer)>;

    // 자기 layer가 있어야 하는 도구가 쓸 edit layer를 찾거나 만든다(8.11.4절 — UE
    // GetOrCreateEditLayer).
    //
    // - name은 비어 있지 않다. 이름이 name인 layer가 있으면 그것이다. 종류가 kind가 아니면 까닭을
    // 창으로 알리고 null이다.
    // - 없으면 맨 위에 만든다. 프로젝트 설정 showDialogForAutomaticLayerCreation이 켜져 있으면 넣을
    //   자리를 from의 창 위에서 묻는다. 만들지 못하면 까닭을 창으로 알리고 null이다.
    // - done은 한 번 부른다. 묻는 창이 열리면 닫힌 뒤, 아니면 이 함수 안이다. 창이 열린 동안 모드가
    //   끝나면 부르지 않는다. 창이 열린 동안 다시 부르면 앞의 done은 새 요청을 마친 뒤에 온다. 고른
    //   edit layer는 바꾸지 않는다: 부르는 쪽이 정한다.
    //
    // 사용 예(spline 도구):
    //   mode.FindOrCreateEditLayer(splines, ObjectTypeIdOf<TerrainSplineLayer>(), panel,
    //                              EditLayerCallback::CreateLambda([&](const Guid& layer) noexcept
    //                              {
    //                                  if (!(layer == Guid{})) { mode.SetEditLayer(layer); }
    //                              }));
    void FindOrCreateEditLayer(Name name, TypeId kind, const ui::Element& from,
                               EditLayerCallback&& done) noexcept;
    // spline layer와 다른 도구 사이를 오간다(8.12.6절 — UE ToggleSplinesTool): layer가 spline
    // layer고 지금 도구가 Splines가 아니면 Splines로, 아니면 Sculpt와 Paint 탭 가운데 마지막에 쓴
    // 도구로 간다. layer를 고른다. 없는 layer거나 고칠 수 없는 때면 아무 일도 없다.
    void ToggleSplinesTool(const Guid& layer) noexcept;

    // --- Splines 도구(8.12.6절). 도구가 Splines가 아니면 아무 일도 없다.

    TerrainSplineOptions SplineOptions() const noexcept;
    // 모드가 끝날 때 사용자 설정에 저장한다.
    void SetSplineOptions(const TerrainSplineOptions& options) noexcept;
    // 지금 고를 수 있는지다. 끄는 중이거나 레벨을 고칠 수 없으면 거짓이다.
    bool CanSelectSplines() const noexcept;
    // 앞에 고른 것을 놓고 대상 지형의 점이나 segment 모두를 고른다.
    void SelectAllSplines(bool isSegments) noexcept;
    // 도구가 고른 것이다. 도구가 Splines가 아니면 null이다. 다음 명령까지 유효하다.
    const TerrainSplineSelection* SelectedSplines() const noexcept;
    // segment의 끝에 고를 socket의 이름을 out 뒤에 더한다(TerrainSplineSocketChoices::Read).
    Result<void> ReadSplineSockets(TerrainSplineSocketChoices& choices,
                                   Array<String>& out) const noexcept;
    // 길을 따라 고른 것을 옮긴다(TerrainSplineStep).
    bool CanStepSplines(TerrainSplineStep step) const noexcept;
    void StepSplines(TerrainSplineStep step) noexcept;
    // 고른 것에서 이어진 같은 종류를 모두 고른다.
    void SelectConnectedSplines() noexcept;
    // 고른 segment를 그 점들로, 고른 점을 그 segment들로 바꾼다.
    void SwitchSplineKind() noexcept;
    // 고른 segment의 시작과 끝을 바꾼다. 고칠 수 없으면 까닭을 from이 붙은 창 위에 보인다.
    void FlipSplineSegments(const ui::Element& from) noexcept;
    // 대상 지형에 spline layer가 없는지다. 주인이 없거나 읽지 못하면 거짓이다. 도구와 상관없다.
    bool LacksSplineLayer() const noexcept;
    // 이름이 Splines인 spline layer를 만든다. 고른 edit layer는 그대로다. 만들 수 없는 까닭과
    // 자리를 묻는 창은 from이 붙은 창 위에 보인다.
    void CreateSplineLayer(const ui::Element& from) noexcept;
    // 패널에 보일 알림이다: 마지막 갱신이 실패한 까닭, spline layer가 없다는 주의, 칠하지 못한 칠
    // layer. 없으면 비어 있다.
    Optional<TerrainEditNotice> SplineNotice() const noexcept;

    // 열린 레벨에서 지형의 패치 layer에 붙지 않은 패치의 수다(15.11절). 붙일 지형이 없으면 0이다.
    usize UnassignedPatchCount() const noexcept;
    // 그 패치들을 알리는 글이다. 마지막 FixPatchBindings가 다 붙이지 못했으면 그것도 알린다.
    Text UnassignedPatchesText() const noexcept;
    // 그 패치들을 모두 붙인다(undo 하나). 편집할 수 없는 때면 아무 일도 없다.
    void FixPatchBindings() noexcept;

    // 이 모드에서 놓은 스크립트 brush를 붙일 곳이다(18.9절): 고른 지형의 고른 edit layer다. 주인이
    // 있는 지형을 고르지 않았으면 비었다.
    TerrainScriptBrushPlace ScriptBrushPlace() const noexcept;

    // --- 스크립트 brush(18.10절)

    // 스크립트 brush를 바꾸는 명령이다.
    TerrainScriptBrushEditing& ScriptBrushes() noexcept {
        return *scriptBrushes_;
    }
    // 고른 edit layer의 brush 목록이다. 패널이 보이기 전에 Refresh한다.
    TerrainScriptBrushList& ScriptBrushList() noexcept {
        return *scriptBrushList_;
    }
    // 도구와 상관없이 지금 레벨을 고칠 수 있는지다.
    bool CanEditLevel() const noexcept {
        return ModeBlock() == TerrainEditBlock::None;
    }
    // 고른 edit layer에 brush를 놓을 수 없는 까닭이다. 도구가 무엇인지는 보지 않는다.
    TerrainEditBlock ScriptBrushBlock() const noexcept;
    // Script Brush 도구가 되고 brush만 선택한다.
    void SelectScriptBrush(ObjectHandle brush) noexcept;
    bool IsScriptBrushSelected(ObjectHandle brush) const noexcept;
    // 패널 위에 보일 알림이다(18.10.4절): 실패한 brush, 오래 걸리는 갱신, 붙지 않은 brush. 없으면
    // 비어 있다.
    Optional<TerrainEditNotice> ScriptBrushNotice() const noexcept;

    // 시각(ns)을 주는 함수다. 시험이 바꾼다. null이면 platform::MonotonicNanoseconds다.
    using Clock = uint64 (*)() noexcept;
    void SetClock(Clock clock) noexcept;

    // edit layer의 속성을 Inspector에 보인다. 없는 layer면 아무 일도 없다.
    void InspectEditLayer(const Guid& layer) noexcept;
    // 열린 레벨의 타입들이다.
    TypeRegistry& Types() const noexcept;

    // 칠할 layer의 이름이다. 지형에 칠할 layer가 없으면 빈 이름이다.
    Name PaintLayer() const noexcept;
    // 칠할 layer를 고른다. 하던 누름은 먼저 끝낸다. 지형에 없는 이름이면 목록의 첫 layer를 쓴다.
    void SetPaintLayer(Name layerName) noexcept;
    // 칠 layer 목록을 바꾸는 명령이다(8.10.4절).
    TerrainPaintLayerEditing& PaintLayers() noexcept {
        return *layers_;
    }
    // New 도구의 칠 layer 줄이다(8.10.6절).
    TerrainNewLayerEditing& NewLayers() noexcept {
        return *newLayers_;
    }
    // Target Layers 목록이다(8.10.5절). 패널이 보이기 전에 Refresh한다.
    TerrainLayerList& LayerList() noexcept {
        return *layerList_;
    }
    // 지금 도구로 누르면 layer에 하는 일이다(8.10.5절). held는 누르고 있는 수식키다. 높이와 구멍의
    // 줄은 빈 이름으로 묻는다. 섞기 묶음은 LayerList에서 읽는다.
    TerrainLayerAction LayerAction(Name layer,
                                   const editor::EditorViewportModifiers& held) const noexcept;
    // 열린 레벨의 지형 편집 표시다. 없으면 null이다.
    TerrainWorldDisplay* Display() const noexcept;
    // 화면이 쓰는 에셋 관리자에 저장하지 않은 파생 에셋을 알리는 창구다. 관리자가 없으면 null이다.
    DerivedAssetRecipes* DerivedRecipes() const noexcept;
    // 칠 layer 썸네일을 그리는지다: 프로젝트 설정이 켜져 있고(TerrainSettings::
    // displayTargetLayerThumbnails) 표시 색이 그림을 대신하는 Layer Usage 보기가 아니다. 바뀌면
    // 다음 Tick이 패널을 맞춘다.
    bool ShowsLayerPreviews() const noexcept;
    // Layer Debug 보기에서 layer를 보일 색을 정한다(8.10.5절). channel은 TerrainWorldDisplay의
    // bit이고 0이면 보이지 않는다. 같은 색을 쓰던 layer는 그 색을 잃는다. 실패는 로그로 남긴다.
    void SetLayerDebugChannel(Name layer, uint8 channel) noexcept;
    // 대상 지형이 component마다의 칠 layer 수를 제한하는지다(TerrainProxy의
    // maxPaintedLayersPerComponent). 주인이 없어 알 수 없으면 참이다.
    bool HasPaintLayerLimit() const noexcept;

    // 대상 지형이다. 없으면 null GUID다.
    const Guid& TerrainGuid() const noexcept;
    // 대상을 바꾼다. 색인에 없는 GUID면 거짓이고 그대로다.
    bool SetTerrain(const Guid& terrainGuid) noexcept;
    // 레벨의 지형들을 색인 순서로 out에 담는다(앞 내용은 지운다). 오류: 할당 실패.
    Result<void> CollectTerrains(Array<TerrainEditChoice>& out) const noexcept;

    // 대상 지형에서 고른 component 수다.
    usize SelectedComponentCount() const noexcept;
    // 고른 component를 모두 놓는다(레벨의 undo 하나). 고른 것이 없거나 편집할 수 없으면 아무 일도
    // 없다.
    void ClearComponentSelection() noexcept;

    // 대상 지형에 선택 영역(0이 아닌 mask)이 있는지다.
    bool HasSelectedRegion() const noexcept;
    // 선택 영역을 모두 비운다(레벨의 undo 하나). 영역이 없거나 편집할 수 없으면 아무 일도 없다.
    void ClearSelectedRegion() noexcept;

    // 대상 지형에 구멍을 보일 수 없는 component가 있는지다(8.9.6절). 머티리얼을 처음 볼 때 패키지를
    // 연다.
    bool HasHolelessComponents() const noexcept;

    // --- Flatten 목표 높이(8.9.3절)

    // 대상 지형의 높이맵이 담을 수 있는 World Z의 범위다. 대상이 없으면 비어 있다.
    Optional<TerrainHeightRange> HeightRange() const noexcept {
        return target_->HeightRange();
    }
    // 목표 높이를 viewport에서 고르기 시작한다. Flatten 도구가 아니거나 편집할 수 없으면 아무 일도
    // 없다. viewport를 왼쪽으로 누르면 그 높이로 끝난다. Esc와 도구 바꾸기는 취소다.
    void BeginFlattenPick() noexcept;
    // 고르기를 끝낸다. isKept면 고른 높이가 도구 설정이 된다(undo 하나).
    void EndFlattenPick(bool isKept) noexcept;
    // 고르는 중인 높이(World Z)다. 고르지 않으면 비어 있다.
    const Optional<float>& PickedFlattenHeight() const noexcept {
        return pickedFlatten_;
    }

    // --- 경사로(8.9.5절)

    // 두 점이 있어 경사로를 만들 수 있는지다(단추가 켜지는 때). 고칠 수 없는 layer는 ApplyRamp가
    // 알린다.
    bool CanApplyRamp() const noexcept;
    // 두 점을 잇는 경사로를 만든다. 레벨의 undo 하나다. 만들 수 없는 까닭은 from이 붙은 창 위에
    // 보인다. 점은 남는다. 경사로 도구가 아니거나 점을 끄는 중이면 아무 일도 없다.
    void ApplyRamp(const ui::Element& from) noexcept;
    // 점을 모두 지운다.
    void ResetRamp() noexcept;

    // --- Mirror(8.9.7절)

    // 선이 지형의 안쪽을 지나 적용할 수 있는지다(단추가 켜지는 때). 고칠 수 없는 layer는
    // ApplyMirror가 알린다.
    bool CanApplyMirror() const noexcept;
    // 지형의 한쪽을 선 너머로 옮긴다. 레벨의 undo 하나다. 옮길 수 없는 까닭은 from이 붙은 창 위에
    // 보인다. Mirror 도구가 아니거나 선을 끄는 중이면 아무 일도 없다.
    void ApplyMirror(const ui::Element& from) noexcept;
    // 선을 지형 가운데로 옮긴다(도구 설정의 undo 하나). Mirror 도구가 아니거나 편집할 수 없으면
    // 아무 일도 없다.
    void RecenterMirror() noexcept;

    // --- Copy/Paste(8.9.7절). 아래 동작은 Copy/Paste 도구가 아니거나, 편집할 수 없거나, 상자를
    // 끄는 중이면 아무 일도 없다.

    // 복사한 영역이 있는지다(높이를 맞추고 비우는 단추가 켜지는 때).
    bool HasCopiedRegion() const noexcept {
        return !!clip_;
    }
    // 상자를 맞출 선택 영역이나 고른 component가 있는지다(맞추기 단추가 켜지는 때).
    bool CanFitRegion() const noexcept;
    // 상자 안을 복사하고 클립보드에도 넣는다. fitsSelection이면 상자를 먼저 고른 곳에 맞춘다(도구
    // 설정의 undo 하나). Select와 Mask 도구에서도 듣고, 끝나면 Copy/Paste 도구가 된다. 복사할 것이
    // 없으면 Warning을 남기고 앞의 복사본을 지킨다.
    void CopyRegion(bool fitsSelection) noexcept;
    // 상자를 선택 영역이나 고른 component에 맞춘다(도구 설정의 undo 하나).
    void FitRegion() noexcept;
    // 복사한 높이의 최소와 최대를 상자의 바닥과 천장에 맞춘다(도구 설정의 undo 하나).
    void FitRegionHeights() noexcept;
    // 복사한 영역을 버린다. 클립보드에 지형 영역이 있으면 함께 비운다.
    void ClearCopiedRegion() noexcept;
    // 상자를 맞추는 간격을 바꾸고 바로 맞춘다(도구 설정의 undo 하나).
    void SetRegionSnap(TerrainRegionSnap snap) noexcept;

    // --- 상자의 파일(8.9.8절 "상자의 파일", 8.10.6절 TN8e4)

    // 상자로 읽어들일 높이 파일을 정한다(도구 설정의 undo 하나). 칠 layer마다의 파일은
    // SetLayerFileSelected와 ChooseLayerFile로 정한다. 읽는 것은 ImportRegionFile이 한다.
    void ChooseRegionFile(StringView file) noexcept;
    // 정한 파일을 읽을 수 있는지다(Import 단추가 켜지는 때): 높이 파일이 있고 체크한 칠 layer마다
    // 파일이 있다.
    bool CanImportRegionFile() const noexcept;
    // 정한 파일을 작업 스레드에서 읽어 복사한 영역으로 삼는다. 상자는 그대로다. 읽을 수 없으면 아무
    // 일도 없다.
    void ImportRegionFile() noexcept;
    // 복사한 영역을 파일로 쓸 수 있는지다(Export 단추가 켜지는 때).
    bool CanExportRegionFile() const noexcept;
    // 복사한 영역에서 파일로 나갈 것을 out에 담는다. 파일은 비어 있고, 부르는 쪽이 저마다 정해
    // ExportRegionFiles에 준다. 쓸 수 없는 때면 out은 비어 있다. 오류: 할당 실패 OutOfMemory, 이름
    // 테이블이 없으면 NotReady.
    //
    // 사용 예:
    //   TerrainRegionExport wanted;
    //   if (mode.CollectRegionExport(wanted)) {
    //       for (TerrainRegionExport::Item& item : wanted.items) { item.path = Ask(item); }
    //       mode.ExportRegionFiles(wanted);
    //   }
    Result<void> CollectRegionExport(TerrainRegionExport& out) const noexcept;
    // CollectRegionExport가 채운 wanted를 아직 쓸 수 있는지다. 그 뒤에 복사한 영역이 바뀌었으면
    // 알린다. 파일을 묻는 동안 다음 것을 묻기 전에 부른다.
    bool CheckRegionExport(const TerrainRegionExport& wanted) noexcept;
    // 복사한 영역을 wanted의 파일들에 쓴다. 확장자가 없으면 png다. wanted를 채운 뒤에 복사한 영역이
    // 바뀌었으면 쓰지 않고 알린다. 쓸 수 없는 때면 아무 일도 없다.
    void ExportRegionFiles(const TerrainRegionExport& wanted) noexcept;
    // 상자의 파일을 읽거나 쓰는 중인지, 마지막 결과가 무엇인지, 빠진 파일이 있는지다. 없으면 비어
    // 있다.
    Optional<TerrainEditNotice> RegionFileNotice() const noexcept;

    // 포인터가 편집 viewport 위에 있는지다. 카메라를 끄는 동안에도 참이다.
    bool IsPointerInside() const noexcept {
        return isPointerInside_;
    }
    // Esc가 하는 일이다: 하던 누름을 취소하고, 없으면 목표 높이 고르기나 gizmo 끌기를 취소하거나
    // 경사로의 점을 지운다. 취소할 것이 없으면 거짓이다.
    bool CancelCurrent() noexcept;

    TerrainToolDocument& Settings() noexcept {
        return *document_;
    }

    // 사용자 층과 프로젝트 설정이다(붓 크기의 최대값).
    const TerrainToolPreferences& Preferences() const noexcept {
        return *preferences_;
    }

    // 묻는 창을 여는 쪽이다. 패널이 쓴다.
    TerrainEditPrompter& Prompter() noexcept {
        return *prompter_;
    }

    // 가져올 높이 파일을 고른다(7.9.5절). 작업 스레드에서 읽고, 읽기가 끝나면 도구 설정의 경로가
    // undo 하나로 바뀐다. New 도구면 파일에 맞는 새 지형 크기도 함께 바뀐다. 읽지 못한 파일은
    // 경로만 바뀌고 까닭이 ImportReading에 남는다. 빈 path는 고른 것을 지운다. 끝나면 다시 그리라고
    // 알린다.
    void ChooseImportFile(StringView path, bool flipY) noexcept;
    // 읽은 파일을 다른 크기 후보로 다시 읽는다. New 도구면 끝나고 그 크기에 맞는 새 지형 크기가
    // 된다(undo 하나). 읽은 파일이 없거나 이미 그 크기면 아무 일도 없다.
    void ChooseImportSize(const TerrainFileSize& size) noexcept;
    // 마지막으로 고른 파일의 폴더다. 고른 적이 없으면 비어 있다. 모드를 껐다 켜도 남는다.
    StringView ImportFolder() const noexcept {
        return importFolder_.View();
    }
    bool IsReadingImport() const noexcept {
        return reader_.IsReading();
    }
    // 읽었거나 읽고 있는 파일이 이것인지다.
    bool IsImportFor(StringView path, bool flipY) const noexcept {
        return reader_.IsFor(path, flipY);
    }
    // 도구 설정의 파일을 읽은 결과다. 고르지 않았거나 읽는 중이면 null이다.
    const TerrainHeightReading* ImportReading() const noexcept {
        return reader_.Reading();
    }

    // --- 새 지형 만들기(7.9.6절)

    // 가져올 파일 가운데 타일로 나눈 것(TerrainFileTiles)이 있는지다. 가져오는 중이 아니면
    // 거짓이다.
    bool HasTiledImport() const noexcept;

    // 새로 만들지(거짓) 파일에서 가져올지(참)다. 설정이 아니라 모드의 상태라 undo에 남지 않는다.
    bool IsImporting() const noexcept {
        return isImporting_;
    }
    void SetImporting(bool importing) noexcept;

    // CreateNewTerrain이 지금 일을 할 수 있는지다(단추가 켜지는 때).
    bool CanCreateNewTerrain() const noexcept;
    // 도구 설정대로 지형을 만들고, 만든 지형의 Sculpt 도구가 된다. 레벨의 undo 하나다. 칠 layer
    // 파일과, 읽은 뒤에 바뀐 높이 파일은 작업 스레드에서 읽고 끝나는 대로 만든다. 만들지 못한
    // 까닭은 NewNotice에 남는다. CanCreateNewTerrain이 거짓이면 아무 일도 없다.
    void CreateNewTerrain() noexcept;
    // 단추 아래에 보일 알림이다: 읽는 중, 마지막으로 만들지 못한 까닭, 칠 layer 줄의 마지막 명령을
    // 하지 못한 까닭, 파일의 주의. 없으면 비어 있다.
    Optional<TerrainEditNotice> NewNotice() const noexcept;
    // 읽은 파일에 맞는 새 지형 크기를 다시 고른다(undo 하나). 읽은 파일이 없으면 아무 일도 없다.
    void FitToImport() noexcept;

    // --- region 격자(9.8.5절)

    // 편집하는 레벨이 월드 스트리밍을 켰는지다. 새 지형은 이때만 region을 갖는다.
    bool IsStreamingLevel() const noexcept;
    // 대상 지형의 지금 region 격자다(TerrainRegionGrid, 0이면 region이 없다). 대상이 없으면 비어
    // 있다.
    Optional<int32> CurrentGridSize() const noexcept;

    // --- Resize(8.9.8절)

    // 대상 지형의 지금 크기다. component가 없으면 component 수가 0이고, 대상이 없으면 비어 있다.
    Optional<TerrainSizing> CurrentSizing() const noexcept;
    // 도구 설정의 새 크기와 region 격자로 바꿀 수 없는 까닭이다. 둘 다 지금과 같으면 SameSize고,
    // 대상이나 설정을 읽지 못하면 Empty다.
    TerrainResizeRefusal ResizeRefusal() const noexcept;
    // ApplyResize가 지금 일을 할 수 있는지다(단추가 켜지는 때).
    bool CanApplyResize() const noexcept;
    // 도구 설정의 크기로 새 지형을 만들고 옛 지형을 지운다. 레벨의 undo 하나다. 새 지형이 골라지고
    // 대상이 되며 도구는 그대로다. region 격자만 다르면 지형을 새로 만들지 않고 component를 새
    // region으로 옮긴다. component 선택은 undo와 redo에서도 따라온다. 실패하면 모두 되돌리고
    // HasResizeFailed가 참이 된다. CanApplyResize가 거짓이면 아무 일도 없다.
    void ApplyResize() noexcept;
    // 마지막 ApplyResize가 실패했는지다. 다시 적용하거나, 도구나 대상을 바꾸면 거짓이 된다.
    bool HasResizeFailed() const noexcept {
        return resizeFailed_;
    }

    // --- Import/Export(8.9.8절, 8.10.6절). 높이 파일은 New와, 칠 layer의 체크와 파일은 Copy/Paste
    // 상자와 함께 쓴다.

    // 가져올지(거짓) 내보낼지(참)다. 설정이 아니라 모드의 상태라 undo에 남지 않고, 모드를 껐다 켜도
    // 남는다.
    bool IsExporting() const noexcept {
        return isExporting_;
    }
    void SetExporting(bool exporting) noexcept;
    // ChooseLayerFile이 정하는 것이 내보낼 파일인지다. 가져올 파일이면 거짓이다.
    bool ChoosesExportFile() const noexcept {
        return kind_ == TerrainToolKind::ImportExport && isExporting_;
    }
    // 지금 도구의 칠 layer마다의 파일 설정이다. Copy/Paste 도구면 상자의 것이다.
    TerrainLayerFileSet LayerFileSet() const noexcept {
        return kind_ == TerrainToolKind::CopyPaste ? TerrainLayerFileSet::Region
                                                   : TerrainLayerFileSet::Transfer;
    }

    // 파일을 고를 수 있는 칠 layer다(CollectTerrainFileLayers). 패널의 줄이 된다.
    Result<void> CollectFileLayers(Array<TerrainFileLayer>& layers) const noexcept;
    // 높이를 가져오거나 내보낼지를 바꾼다(도구 설정의 undo 하나).
    void SetUsesHeightmapFile(bool uses) noexcept;
    // 칠 layer 하나를 가져오거나 내보낼지를 바꾼다(도구 설정의 undo 하나). layer는 이름이다.
    void SetLayerFileSelected(StringView layer, bool selected) noexcept;
    // 칠 layer의 가져오거나 내보낼 파일을 정한다(도구 설정의 undo 하나). 내보낼 파일에 확장자가
    // 없으면 .png를 붙인다. 빈 file은 고른 것을 지운다. 가져올 파일은 작업 스레드에서 열고, 까닭은
    // LayerFileError에 남는다. 같은 파일이면 다시 연다. New 도구면 새 지형의 칠 layer다.
    void ChooseLayerFile(StringView layer, StringView file) noexcept;
    // 칠 layer를 체크했거나 파일을 정했는지다.
    bool HasLayerFile(StringView layer) const noexcept;
    // 칠 layer의 체크와 파일을 처음으로 되돌린다(도구 설정의 undo 하나).
    void ResetLayerFile(StringView layer) noexcept;
    // 칠 layer의 파일을 가져올 수 없는 까닭이다. 없거나 아직 여는 중이면 빈 글이다.
    Text LayerFileError(Name layer) const noexcept;

    // ImportFiles가 지금 일을 할 수 있는지다(단추가 켜지는 때): 체크한 파일을 모두 읽을 수 있고,
    // 크기가 같고, 그 자리에 component가 있다. 고칠 수 없는 layer는 ImportFiles가 알린다.
    bool CanImportFiles() const noexcept;
    // 체크한 파일을 대상 지형의 고른 edit layer에 넣는다. 레벨의 undo 하나다. 넣을 수 없는 까닭과,
    // 크기가 달라 맞춰 넣어도 되는지 묻는 창은 from이 붙은 창 위에 보인다. weight와 바뀐 높이
    // 파일은 작업 스레드에서 읽고 끝나는 대로 넣는다. 그동안 고른 것이 달라졌으면 넣지 않는다.
    // 결과는 TransferNotice에 남는다. CanImportFiles가 거짓이면 아무 일도 없다.
    void ImportFiles(const ui::Element& from) noexcept;

    // ExportFiles가 지금 일을 할 수 있는지다(단추가 켜지는 때).
    bool CanExportFiles() const noexcept;
    // 체크한 것을 도구 설정대로 파일로 쓴다. 값은 바로 읽고, 쓰는 일은 작업 스레드가 한다. 쓰는
    // 동안 모드를 끝내면 다 쓸 때까지 기다린다. 결과는 TransferNotice에 남는다. CanExportFiles가
    // 거짓이면 아무 일도 없다.
    void ExportFiles() noexcept;
    // 높이를 내보낼 파일을 정한다(도구 설정의 undo 하나). 확장자가 없으면 .png를 붙인다. 빈 file은
    // 고른 것을 지운다.
    void ChooseExportFile(StringView file) noexcept;
    // 패널에 보일 알림이다: 쓰는 중, 할 수 없는 까닭, 마지막 결과, 파일의 주의. 없으면 비어 있다.
    Optional<TerrainEditNotice> TransferNotice() const noexcept;

    // --- EditorMode

    bool OnKey(editor::EditorViewportView& view,
               const editor::EditorViewportKey& key) noexcept override;
    bool OnPress(editor::EditorViewportView& view,
                 const editor::EditorViewportPointer& pointer) noexcept override;
    void OnDrag(editor::EditorViewportView& view,
                const editor::EditorViewportPointer& pointer) noexcept override;
    void OnRelease(editor::EditorViewportView& view,
                   const editor::EditorViewportPointer& pointer) noexcept override;
    void OnPressLost(editor::EditorViewportView& view) noexcept override;
    void OnHover(editor::EditorViewportView& view,
                 const Optional<editor::EditorViewportPointer>& pointer) noexcept override;
    bool OnClick(editor::EditorViewportView& view,
                 const editor::EditorViewportClick& click) noexcept override;
    bool OnPicked(editor::EditorViewportView& view, const editor::EditorViewportClick& click,
                  const editor::EditorPickedItem& item) noexcept override;
    bool NeedsTick() const noexcept override;
    void Tick(editor::EditorViewportView& view, double seconds) noexcept override;
    Optional<input::MouseCursor>
    Cursor(const editor::EditorViewportView& view,
           const editor::EditorViewportPointer& pointer) const noexcept override;
    bool UsesTransformGizmo() const noexcept override;
    editor::EditorViewportGizmoTarget* GizmoTarget() noexcept override;
    bool AllowsSelection(ObjectHandle actor) const noexcept override;
    editor::EditorModeEditState
    EditCommandState(editor::EditorModeEdit edit) const noexcept override;
    void RunEditCommand(editor::EditorModeEdit edit, const ui::Element& from) noexcept override;
    Result<void> AppendElements(const editor::EditorViewportView& view,
                                editor::SceneViewElements& elements) noexcept override;
    SharedPtr<const ui::CommandList> Commands() const noexcept override;
    bool HasPanel() const noexcept override {
        return true;
    }
    Result<SharedPtr<ui::Element>> MakePanel(const editor::PanelContext& context) noexcept override;

private:
    // 받은 누름이 하는 일이다.
    enum class Press : uint8 {
        None,
        // component 도구가 적용하는 중이다.
        Stroke,
        // 붓 도구가 적용하는 중이다.
        Brush,
        // Ctrl+Alt+오른쪽으로 끌어 붓의 크기와 감쇠를 바꾼다.
        Sizing,
        // New의 테두리를 끈다.
        Border,
        // 경사로의 점을 끈다.
        Ramp,
        // spline의 접선 손잡이를 끈다.
        Spline,
        // 쓸 수 없는 도구다. 놓을 때 까닭을 보인다.
        Blocked,
        // 자리가 없었거나 취소했다. 뗄 때까지 버린다.
        Ignored
    };

    // 도구 설정 문서와 그 기록부를 듣는다. 레벨 기록부와 Transaction id가 겹치므로 따로 듣는다.
    class SettingsListener final : public editor::TransactionListener,
                                   public editor::DocumentListener {
    public:
        explicit SettingsListener(TerrainEditMode& mode) noexcept : mode_(mode) {
        }

        void OnTransactionEvent(const editor::TransactionEvent& event) noexcept override {
            mode_.OnHistoryEvent(event.kind);
        }

        void OnRevisionChanged(const editor::EditDocument& document,
                               uint64 revision) noexcept override;

    private:
        TerrainEditMode& mode_;
    };

    // 레벨 기록부의 알림이다.
    void OnTransactionEvent(const editor::TransactionEvent& event) noexcept override;
    // 두 기록부에 공통인 일이다.
    void OnHistoryEvent(editor::TransactionEventKind kind) noexcept;
    void OnSelectionChanged(const editor::SelectionSet& selection,
                            const editor::SelectionEvent& event) noexcept override;

    Result<void> Start(const editor::PanelServices& services) noexcept;
    Result<void> Listen() noexcept;
    // 칠 layer 목록의 명령을 만든다.
    Result<void> MakePaintLayers(const editor::PanelServices& services) noexcept;
    Result<void> MakeEditLayers(const editor::PanelServices& services) noexcept;
    Result<void> MakeScriptBrushes() noexcept;
    // 패널의 명령을 시작하고 끝낼 때 하는 일이다.
    TerrainEditRunner::Calls MakeRunnerCalls() noexcept;
    void Stop() noexcept;
    // 명령 목록을 만든다. 셸 명령이 없으면 키 없이 간다(Warning).
    void BuildCommands(const editor::PanelServices& services) noexcept;

    // 지금 component 도구다. New, 경사로, 붓 도구면 null이다.
    TerrainTool* ActiveTool() noexcept;
    // 붓을 고르는 도구인지다: 높이나 칠을 고치는 도구, Visibility, Mask.
    bool UsesBrush() const noexcept {
        return !TerrainBrushesOf(kind_).IsEmpty();
    }
    // 도구와 상관없이 레벨을 고칠 수 없는 까닭이다(NoLevel, Tryout).
    TerrainEditBlock ModeBlock() const noexcept;
    // 칠하는 도구인데 칠할 layer나 그 layer info가 없는 까닭이다. 다른 도구는 늘 None이다.
    TerrainEditBlock PaintLayerBlock() const noexcept;
    // 지금 붓의 그림이 없으면 NoBrushImage다.
    TerrainEditBlock ImageBlock() const noexcept;
    // 사용자 층에 저장하는 도구 값의 지금 값이다. 읽지 못하면 Error 로그와 빈 값이다.
    Optional<TerrainToolPreferences::Values> ReadValues() const noexcept;
    int32 BrushSize() const noexcept;
    bool UsesBrushFalloff() const noexcept;
    // 지금 도구와 붓이 세기를 쓰는지다. Region 붓은 상자를 그대로 붙인다.
    bool UsesBrushStrength() const noexcept;
    bool CanRotateBrush() const noexcept;
    // values의 붓 텍스처를 읽은 그림이다. 그림을 쓰지 않는 붓이거나 읽지 못하면 비어 있다.
    SharedPtr<const TerrainBrushImage>
    BrushImage(const TerrainToolPreferences::Values& values) const noexcept;
    // 지금 도구가 적용할 붓이다.
    TerrainStrokeBrush MakeBrush(const TerrainToolPreferences::Values& values) const noexcept;
    // 지금 도구의 누름 하나가 고칠 것이다. 붓 도구일 때만 부른다. 오류: 할당 실패, 칠할 layer가
    // 사라졌으면 NotFound.
    Result<UniquePtr<TerrainBrushEffect>>
    MakeBrushEffect(const TerrainToolPreferences::Values& values) noexcept;
    Result<UniquePtr<TerrainBrushEffect>>
    MakePaintEffect(TerrainPaintTool tool, const TerrainToolPreferences::Values& values) noexcept;
    // 지금 탭의 세기와 붓 크기, 감쇠를 넣은 값이다. 붓을 그리고 적용하는 쪽은 이것을 쓴다.
    TerrainSculptValues ToolValues(const TerrainToolPreferences::Values& values) const noexcept;
    // `=`이나 `-`를 누르고 있어 값 대신 component의 허용 목록을 고치는지다(8.10.3절).
    bool EditsAllowList(const TerrainToolPreferences::Values& values) const noexcept;
    // 허용 목록을 고치는 key면 누르고 있는지를 적고 참이다.
    bool NoteAllowKey(const editor::EditorViewportKey& key) noexcept;
    // components에서 지금 도구의 칠 제한이 막는 것을 뺀다. 제한을 보지 않는 도구면 그대로다.
    Result<void> KeepPaintable(const TerrainToolPreferences::Values& values,
                               Array<ObjectHandle>& components) const noexcept;
    // hit에 댄 붓이 칠할 수 있는 component가 하나라도 있는지다.
    Result<bool> HasPaintable(const TerrainToolHit& hit,
                              const TerrainToolPreferences::Values& values) const noexcept;
    // hit에 붓을 댈 수 없는 까닭이다: Visibility가 구멍을 보일 수 없는 component를 덮으면
    // NoHoleMaterial, Copy/Paste에 복사한 영역이 없으면 NoCopiedRegion이다. 다른 도구는 늘
    // None이다. 오류는 TerrainHoleEffect::CanApply의 것이다.
    Result<TerrainEditBlock> PlaceBlock(const TerrainToolHit& hit,
                                        const TerrainToolPreferences::Values& values) noexcept;
    // 포인터가 멈춰 있어도 이어서 적용하는지다. 구멍과 허용 목록은 같은 자리에 또 적용해도 같고,
    // Region 붓은 누름 하나에 한 번만 붙인다.
    bool AppliesWithoutMoving(const TerrainToolPreferences::Values& values) const noexcept {
        const bool isWanted = ToolMode() == TerrainToolMode::Paint
                                  ? values.applyWithoutMovingPaint
                                  : values.applyWithoutMovingSculpt;
        return isWanted && kind_ != TerrainToolKind::Visibility && !changesAllowList_ &&
               BrushKind() != TerrainBrushKind::Region;
    }
    // 포인터가 움직인 방향을 Alpha 붓의 각도로 적는다.
    void TrackDirection(const editor::EditorViewportView& view) noexcept;
    // Ctrl 규칙(TerrainEditorControlType)이 이 누름을 받는지다.
    bool AcceptsControl(bool control) const noexcept;

    // 도구 설정이 가리키는 파일을 읽었거나 읽고 있는지 보고, 아니면 읽는다(undo와 redo가 경로를
    // 바꾼 때).
    void RefreshImport() noexcept;
    void RefreshHeightmap() noexcept;
    // 체크한 칠 layer의 파일을 연다. 가져오는 중이 아니면 연 것을 버린다.
    void RefreshLayerFiles() noexcept;
    // 끝난 읽기를 받는다. 설정 문서에서 끌기가 열려 있으면 끝날 때까지 미룬다.
    void UpdateImport() noexcept;
    // size는 읽을 크기 후보다. 비어 있거나 파일에 없으면 첫 후보다.
    void StartReading(StringView path, bool flipY, const TerrainFileSize& size = {}) noexcept;
    void KeepImportFolder(StringView path) noexcept;
    // 읽은 파일에 맞는 크기다. 읽지 못했으면 비어 있다.
    Optional<TerrainSizing> ChooseImportSizing(const TerrainHeightReading& reading) const noexcept;
    // 고른 높이 파일을 다 읽었으면 도구 설정에 넣는다.
    void FinishChoosing() noexcept;

    // wanted의 weight와 바뀐 높이 파일을 읽고 next를 한다. 읽을 것이 없으면 바로 한다. 고른 파일의
    // 크기가 있을 때(ImportSize)만 부른다. 실패하면 부르는 쪽이 ForgetAfterReading을 부른다.
    Result<void> StartPending(TerrainTransferSelection&& wanted, TerrainAfterReading next) noexcept;
    // 하려던 일이 기다리는 파일이 남았는지다.
    bool IsReadingPending() const noexcept {
        return (pending_.usesHeightmap && reader_.IsReading()) || weights_.IsLoading();
    }
    // 바뀐 높이 파일을 rereadSize_로 다시 읽기 시작한다. 읽은 파일이 있을 때만 부른다. 시작하지
    // 못하면 Error 로그와 거짓이다.
    bool ReadAgain() noexcept;
    // 하려던 일의 파일을 모두 읽었다. 그동안 달라진 것이 없으면 하고, 읽은 weight를 버린다.
    void FinishReading() noexcept;
    // 읽은 것이 하려던 것(wanted, 만들기면 plan도)과 같은지다. 아니면 까닭을 알린다.
    bool CheckRead(const TerrainTransferSelection& wanted, const TerrainNewCreatePlan& plan,
                   TerrainAfterReading next) noexcept;
    // 읽고 나서 하려던 일을 버린다.
    void ForgetAfterReading() noexcept;
    // 높이 파일이 바뀌었다. 그 파일로 하려던 일이면 버리고 알린다.
    void StopPendingHeights() noexcept;
    // next를 하는 도구의 알림을 바꾼다.
    void NoteReading(TerrainAfterReading next, ui::NoticeKind kind, Text&& message) noexcept;
    // 지금 설정으로 지형을 만들고 고른다. importsFiles면 읽은 높이와 weight를 넣고, 아니면 평평하고
    // 칠이 없다.
    void CreateNow(bool importsFiles) noexcept;
    // 지금 설정으로 만들 지형을 out에 담는다. 오류: 할당 실패, 도구 설정을 읽지 못한 오류.
    Result<void> ReadCreatePlan(TerrainNewCreatePlan& out) const noexcept;
    // rows를 지형에 넣을 칠 layer로 바꾼다. 오류: 할당 실패.
    Result<void> MakeNewLayers(Span<const TerrainNewLayer> rows, bool importsFiles,
                               Array<TerrainNewCreateLayer>& out) const noexcept;
    // 마지막으로 맞춘 뒤에 에셋이 바뀌었는지다. 머티리얼의 칠 layer가 달라졌을 수 있다.
    bool HasChangedPackages() const noexcept;
    // ShowsLayerPreviews가 패널에 알린 것과 다른지다.
    bool HasChangedPreviews() const noexcept;

    // 고른 Actor 가운데 마지막 지형이다. 없으면 null handle이다.
    ObjectHandle SelectedTerrainActor() const noexcept;
    // 레벨 선택을 actor 하나로 바꾼다. null이면 비운다.
    void SelectOnly(ObjectHandle actor) noexcept;
    Guid TerrainGuidOf(ObjectHandle actor) const noexcept;
    // 대상을 바꾼다. 앞 지형에서 고르던 목표 높이는 취소한다.
    void ChangeTarget(const Guid& terrainGuid) noexcept;
    // 색인과 선택을 보고 대상을 맞춘다.
    void RefreshTarget() noexcept;
    // 앞에서 본 뒤 색인에 새로 생긴 지형이다. 목록을 지금 것으로 바꾼다.
    Guid TakeNewTerrain() noexcept;
    void ChangeTool(TerrainToolKind kind) noexcept;

    // 고른 것을 Inspector에 보인다(Strata 51.7절). 고른 component고, Splines 도구에서는 고른 점과
    // segment다. 앞에 보인 것과 같으면 다시 보내지 않는다.
    // isPicked는 사용자가 방금 고른 때다. 그때는 같아도 보낸다(그 사이 Inspector가 레벨 선택으로
    // 돌아갔을 수 있다).
    void ShowPicked(bool isPicked) noexcept;
    // 지금 고른 것을 적기만 한다.
    void NotePicked() noexcept;
    // 지금 고른 것을 적고, 앞에 보이던 것을 거둔다. 대상이나 고르는 것의 종류가 바뀐 때다.
    void ResetPicked() noexcept;
    // 대상 지형에서 고른 것을 out에 담는다(먼저 비운다). 실패하면 Warning을 남기고 거짓이다.
    bool ReadPicked(Array<ObjectHandle>& out) const noexcept;

    // 누름이나 패널의 끌기가 값을 바꾸는 중인지다. 이 동안 대상과 붓을 다시 맞추지 않는다.
    bool IsChanging() const noexcept {
        return press_ == Press::Stroke || press_ == Press::Brush || press_ == Press::Sizing ||
               press_ == Press::Border || press_ == Press::Ramp || IsDraggingLayerAlpha() ||
               IsDraggingSpline();
    }
    // gizmo나 접선 손잡이로 spline을 끄는 중인지다.
    bool IsDraggingSpline() const noexcept;
    // 패널에서 edit layer의 알파를 끄는 중인지다.
    bool IsDraggingLayerAlpha() const noexcept;
    // 누르는 동안 도구를 쓸 수 없게 되었는지다.
    bool IsPressStopped() const noexcept;
    // Sculpt 도구의 값을 바꾼다. now와 같으면 아무 일도 없다.
    void SetSculptValues(const TerrainToolPreferences::Values& now, const TerrainSculptValues& next,
                         StringView title) noexcept;
    // 지금 탭의 세기, 붓 크기, 감쇠를 바꾼다. next에서 그 셋만 본다(Sculpt 탭이면 모두 본다). now와
    // 같으면 아무 일도 없다.
    void SetBrushValues(const TerrainToolPreferences::Values& now, const TerrainSculptValues& next,
                        StringView title) noexcept;
    // 붓 도구의 누름을 시작한다. 지형을 맞히지 않았으면 누름은 버려진다. 댈 수 없는 자리면 놓을 때
    // 까닭을 보인다.
    void BeginBrush(const Ray<double>& ray, const TerrainBrushModifiers& modifiers) noexcept;
    // 경사로의 점을 놓거나 고른다. 점도 지형도 맞히지 않았으면 누름은 버려진다.
    void BeginRamp(const editor::EditorViewportProjection& projection, const Vec2d& pixel) noexcept;
    // 점 위의 커서다. 점이 없는 자리면 비어 있다.
    Optional<input::MouseCursor> RampCursor(const editor::EditorViewportView& view,
                                            const Vec2d& pixel) const noexcept;
    // 경사로를 만들 수 없는 까닭이다.
    TerrainEditBlock RampBlock() const noexcept;
    // 고른 점을 지형 높이로 내린다. 고른 점이 없으면 거짓이다.
    bool SnapRampPoint() noexcept;
    void StepRampWidth(const TerrainToolPreferences::Values& now, int32 step) noexcept;
    Result<void> AppendRamp(editor::SceneViewElements& elements) noexcept;

    // --- Splines(8.12.5절). 본문은 TerrainEditModeSpline.cpp와
    // TerrainEditModeSplineCommands.cpp다.
    struct SplineQuestion;

    // 도구를 만든다. 오류: 할당 실패.
    Result<void> MakeSplines(const TerrainSplineOptions& options) noexcept;
    // 도구에 들어가고 나온다. 나오면 끌던 것과 묻던 것을 버리고 고른 것을 놓는다.
    void EnterSplines() noexcept;
    void LeaveSplines() noexcept;
    // 대상이 terrainGuid로 바뀌기 전에 부른다. 다른 지형의 것을 놓는다.
    void ForgetOtherSplines(const Guid& terrainGuid) noexcept;
    // 없어진 것을 놓고, 고른 것의 지형을 대상으로 하고, 그림을 맞춘다. 다른 도구면 아무 일도 없다.
    void RefreshSplines() noexcept;
    // 레벨의 모든 지형의 spline에 도구의 그림을 보이거나 거둔다.
    void ShowSplines() noexcept;
    void HideSplines() noexcept;
    TerrainSplineIconStyle SplineIcon() const noexcept;
    // 도구가 켜져 있고 고른 것이 있는지다.
    bool HasSelectedSplines() const noexcept;
    // 명령 하나가 끝났다. 레벨과 화면, 패널을 맞춘다.
    void FinishSplineCommand() noexcept;
    // Ctrl + 왼쪽: 잇거나 나누거나 점을 더한다. 접선 손잡이면 끌기 시작한다. 나머지는 거짓이다.
    bool PressSpline(editor::EditorViewportView& view,
                     const editor::EditorViewportPointer& pointer) noexcept;
    void AddSpline(const editor::EditorViewportProjection& projection, const Vec2d& pixel) noexcept;
    // click이 spline을 고르는 것인지다.
    bool PicksSplines(const editor::EditorViewportClick& click) const noexcept;
    // 누른 것을 고른다. 비었으면 고른 것을 놓는다(isAdding이면 그대로 둔다).
    void SelectSpline(editor::EditorViewportView& view, const Optional<TerrainSplineHit>& hit,
                      bool isAdding) noexcept;
    bool KeySpline(editor::EditorViewportView& view, const editor::EditorViewportKey& key) noexcept;
    // 고르기가 고른 것을 바꿨으면(isChanged) gizmo의 방식을 맞춘다: segment가 있으면 Scale, 점만
    // 있으면 앞의 방식이다.
    void FollowSplineKind(bool isChanged) noexcept;
    // 고른 것을 바꾼 명령이 끝났다. FinishSplineCommand를 하고 Inspector에 보인다.
    void FinishSplineSelection() noexcept;
    // 하던 누름을 끝내고 spline을 고칠 수 있는지 본다. 막혔으면 까닭을 from이 붙은 창 위에
    // 보인다.
    bool CanEditSplines(const ui::Element& from) noexcept;
    editor::EditorModeEditState SplineCommandState(editor::EditorModeEdit edit) const noexcept;
    void RunSplineCommand(editor::EditorModeEdit edit, const ui::Element& from) noexcept;
    // 고른 것을 클립보드에 넣는다. 넣지 못했으면 거짓이다. needsAll이면 손상되어 넣을 수 없는
    // 것이 있을 때 아무것도 넣지 않는다(Warning).
    bool CopySplines(bool needsAll) noexcept;
    void PasteSplines(const TerrainSplineNetwork& network, const Vec3d& offset,
                      StringView title) noexcept;
    // 고른 것을 title의 undo 하나로 지운다. 이을 수 있는 점마다 from이 붙은 창 위에 묻는다.
    void DeleteSplines(StringView title, const ui::Element& from) noexcept;
    void ContinueSplineDeletion() noexcept;
    void AnswerSplineDeletion(TerrainSplineJoinAnswer answer) noexcept;
    // 지금 화면에 보일 접선 손잡이를 out에 담는다. 손잡이가 없는 화면이면 비어 있다.
    Result<void> ReadSplineHandles(const editor::EditorViewportView& view,
                                   const editor::EditorViewportProjection& projection,
                                   Array<TerrainSplineHandle>& out) const noexcept;
    // pixel에 있는 접선 손잡이다.
    Optional<TerrainSplineHandle>
    FindSplineHandle(const editor::EditorViewportView& view,
                     const editor::EditorViewportProjection& projection,
                     const Vec2d& pixel) const noexcept;
    Result<void> AppendSplines(const editor::EditorViewportView& view,
                               const editor::EditorViewportProjection& projection,
                               editor::SceneViewElements& elements) const noexcept;

    // --- Script Brush(18.10.1절). 본문은 TerrainEditModeScriptBrush.cpp다.

    // 도구 설정의 brush 클래스다. 고르지 않았거나 읽지 못하면 null이다.
    TypeId ScriptBrushClass() const noexcept;
    // 고른 클래스의 brush를 pixel의 지형에 놓는다. 고르지 않았거나 지형이 없는 자리면 거짓이다.
    bool PressScriptBrush(const editor::EditorViewportProjection& projection,
                          const Vec2d& pixel) noexcept;
    bool IsScriptBrush(ObjectHandle actor) const noexcept;
    // 레벨에서 brush만 선택했는지다. 하나도 없으면 거짓이다.
    bool SelectsOnlyScriptBrushes() const noexcept;
    // 레벨 선택에서 brush를 뺀다(UE ExitTool).
    void ReleaseScriptBrushes() noexcept;
    // 단 하나가 오래 돌고 있는지다(TerrainEditorBrushes::IsRunSlow).
    bool IsScriptBrushSlow() const noexcept;
    // 패널에 알린 뒤에 brush의 상태가 바뀌었는지다.
    bool HasChangedScriptBrushes() const noexcept;
    // 지금 상태를 알린 것으로 적고 패널을 다시 읽게 한다.
    void NoteScriptBrushes() noexcept;
    // edit layer, 칠 layer, 스크립트 brush의 명령을 하지 못한 까닭을 지운다. 대상이나 도구가
    // 바뀌면 부른다.
    void ForgetEditNotices() noexcept;

    // Mirror를 적용할 수 없는 까닭이다.
    TerrainEditBlock MirrorBlock() const noexcept;
    // 도구 설정의 선 자리다. 읽지 못하면 Error 로그와 빈 값이다.
    Optional<Vec2d> MirrorPoint() const noexcept;
    // 선을 대상 지형의 처음 자리에 놓는다. undo에 남지 않는다.
    void PlaceMirrorPoint() noexcept;

    // component 크기는 그대로 두고 대상 지형의 region 격자만 gridSize로 바꾼다.
    Result<void> RunGridChange(TerrainToolTransaction& transaction, int32 gridSize) noexcept;
    // Resize의 새 값을 대상 지형의 지금 값으로 되돌린다. undo에 남지 않는다.
    void PlaceResize() noexcept;
    // 도구 설정의 새 크기다. 읽지 못하면 Error 로그와 빈 값이다.
    Optional<TerrainResize> WantedResize() const noexcept;

    struct ImportQuestion;
    struct PlaceQuestion;

    // FindOrCreateEditLayer의 본문이다. done은 마지막에 부른다.
    void MakeToolEditLayer(Name name, TypeId kind, const ui::Element& from,
                           EditLayerCallback&& done) noexcept;
    // 지금 지형에 layer가 있는지다.
    bool HasEditLayer(const Guid& layer) const noexcept;
    // made의 자리를 묻는다. 묻지 못하면 맨 위에 둔 채 done을 부른다.
    void AskEditLayerPlace(const Guid& made, const ui::Element& from,
                           EditLayerCallback&& done) noexcept;
    // 묻던 layer를 target의 자리로 옮기고(null이면 그대로) 기다리던 done을 부른다. 묻는 중이
    // 아니면 아무 일도 없다.
    void AnswerEditLayerPlace(const Guid& target) noexcept;

    // 체크한 것을 내보낼 수 있는지다.
    struct ExportState {
        // 모두 쓸 수 있다.
        bool isReady = false;
        // 정한 파일을 쓸 수 없는 까닭이다.
        TerrainExportProblem problem = TerrainExportProblem::None;
    };

    // 가져올 파일의 자리를 정하는 중인지다.
    bool IsPlacingImport() const noexcept {
        return kind_ == TerrainToolKind::ImportExport && !isExporting_;
    }
    // 파일을 읽어 지형에 넣으려는 중인지다: Import, 또는 New에서 파일로 만들기.
    bool ReadsImport() const noexcept {
        return kind_ == TerrainToolKind::New ? isImporting_ : IsPlacingImport();
    }
    // 자리를 끄던 것을 끝내고, 물음과 알림과 다시 읽고 하려던 가져오기를 버린다.
    void EndTransfer() noexcept;
    // 가져올 자리를 지형의 모서리로 되돌린다. undo에 남지 않는다.
    void PlaceImport() noexcept;
    void NoteTransfer(ui::NoticeKind kind, Text&& message) noexcept;
    // 지금 체크한 것이다. 읽지 못하면 Error 로그와 아무것도 체크하지 않은 값이다.
    TerrainTransferSelection ReadTransfer() const noexcept;
    // 상자로 읽어들일 것이다. 규칙은 ReadTransfer와 같다.
    TerrainTransferSelection ReadRegionFiles() const noexcept;
    // 도구 설정과 칠 layer로 read(설정, 칠 layer들, 담을 곳)를 부른다.
    template <class Read>
    TerrainTransferSelection ReadSelection(const Read& read) const noexcept;
    // 지금 도구가 가져올 것이다. New면 새 지형의 파일이고 아니면 ReadTransfer다.
    TerrainTransferSelection ReadFiles() const noexcept;
    // selection의 칠 layer마다 layer info가 있고, 파일이 읽을 수 있고 size 크기인지다.
    bool AreLayersReady(const TerrainTransferSelection& selection,
                        const TerrainFileSize& size) const noexcept;
    // 칠 layer 하나의 파일 설정을 change로 바꾸고 파일을 다시 맞춘다.
    template <class Change>
    void ChangeLayerFile(StringView layer, StringView title, Change&& change) noexcept;
    void ForgetLayerReading(StringView layer) noexcept;
    // 파일을 정한 칠 layer마다의 요청이다. 경로는 selection의 것이다.
    Result<void> ListWeightRequests(const TerrainTransferSelection& selection,
                                    Array<TerrainWeightReader::Request>& requests) const noexcept;
    // 대상 지형의 정점 수다. 없거나 너무 넓으면 비어 있다.
    Optional<TerrainFileSize> TerrainVertexSize() const noexcept;
    // 함께 가져올 크기다(8.10.6절 "크기"). 읽은 파일이 없으면 비어 있다.
    Optional<TerrainFileSize> ImportSize(const TerrainTransferSelection& selection) const noexcept;
    Optional<TerrainFileSize> ImportSize() const noexcept;
    // 체크한 파일을 읽으며 남은 첫 주의다. 없으면 null이다.
    const TerrainFileReport*
    ImportWarning(const TerrainTransferSelection& selection) const noexcept;
    // 파일을 넣을 수 없는 까닭이다.
    TerrainEditBlock ImportBlock() const noexcept;
    // 크기가 다른 파일을 늘이거나 잘라 맞춘다면 물을 것이다. 묻지 않아도 되면 비어 있다.
    Optional<ImportQuestion> ImportSizeQuestion(const TerrainFileSize& file) const noexcept;
    // 물음에 계속한다고 답했다.
    void AcceptImportSize() noexcept;
    // 체크한 것의 값을 읽고 넣는다. 읽을 것이 없으면 바로 넣는다. CanImportFiles가 참일 때만
    // 부른다. 실패는 로그와 알림을 남긴다.
    void ContinueImport() noexcept;
    void ImportNow(const TerrainTransferSelection& selection) noexcept;
    // 견주지 못하면 Error 로그와 쓸 수 없는 값이다.
    ExportState ReadExport(const TerrainTransferSelection& selection) const noexcept;
    // selection의 파일마다의 경로와 형식을 files에 담는다. 값은 비어 있다. region마다 나누면 타일의
    // 자리를 뺀 이름이다.
    Result<void> ListExport(const TerrainTransferSelection& selection,
                            TerrainExportFiles& files) const noexcept;
    // 내보내는 파일을 나누는 격자다. 파일 하나면 region이 없는 격자다.
    TerrainRegionGrid ExportGrid(const TerrainTransferSelection& selection) const noexcept;
    Result<void> StartExport(const TerrainTransferSelection& selection) noexcept;
    // 쓰기가 끝났다. 실패는 로그에도 남는다.
    void NoteExported() noexcept;

    // Copy와 Paste 명령을 모드가 하는 도구인지다.
    bool UsesRegionCommands() const noexcept;
    // 처음 놓는 상자다: 지형 가운데의 component 하나. 복사본이 있으면 크기는 복사한 상자의 것이다.
    // 놓을 곳이 없으면 비어 있다.
    Optional<TerrainRegionBox> DefaultRegion() const noexcept;
    // 선택 영역이나 고른 component에 맞춘 상자다. 고른 것이 없으면 비어 있다.
    Optional<TerrainRegionBox> SelectedRegion() const noexcept;
    // 상자를 아직 놓지 않았으면 처음 자리에 놓는다. 상자가 없으면 거짓이다. 아래 셋과 함께 undo에
    // 남지 않는다.
    bool EnsureRegionPlaced() noexcept;
    // 상자를 놓지 않은 것으로 돌리고, Copy/Paste 도구면 처음 자리에 놓는다.
    void ResetRegion() noexcept;
    // 상자가 대상 지형에 닿지 않으면 ResetRegion이다.
    void ResetDistantRegion() noexcept;
    // clip을 가진 복사본으로 하고 높이 맞춤을 되돌린다. null이면 버린다. size가 있으면 놓은 상자를
    // 그 크기로 바꾼다. 상자를 고칠 수 없으면(패널의 값을 끄는 중 등) Warning을 남기고 거짓이며
    // 아무것도 바뀌지 않는다.
    bool KeepRegionClip(SharedPtr<const TerrainRegionClip>&& clip,
                        const Vec3d* size = nullptr) noexcept;
    // 클립보드에 새 복사본이 있으면 받고 상자를 그 크기로 바꾼다.
    void ImportRegion() noexcept;
    // 상자의 파일을 읽거나 쓴 것이 끝났으면 받는다. 도구 설정이나 레벨을 끄는 동안은 미룬다.
    void UpdateRegionFile() noexcept;
    // 읽은 파일을 복사한 영역으로 삼는다. 삼지 못하면 로그를 남기고 거짓이다.
    bool KeepRegionFile() noexcept;
    // 복사본의 칠 layer를 내보낼 파일에 쓸 이름이다: 대상 지형의 목록, 에셋, AssetId의 차례로
    // 찾는다. layers는 CollectFileLayers의 것이다.
    Result<void> ReadRegionLayerName(const AssetId& layerInfo, Span<const TerrainFileLayer> layers,
                                     String& out) const noexcept;
    // 상자 전체를 붙일 수 없는 까닭이다.
    TerrainEditBlock PasteBlock() const noexcept;
    // 상자 전체를 붙이고 Copy/Paste 도구가 된다. 붙일 수 없는 까닭은 from이 붙은 창 위에 보인다.
    void PasteRegion(const ui::Element& from) noexcept;
    // 복사본의 칠 layer 가운데 대상 지형에 이름만 있는 것(layer info 없음)과 거기에 넣을 layer
    // info를 out에 모은다. 이름은 layer info 에셋에서 읽는다. 읽지 못한 것은 건너뛴다. 오류: 할당
    // 실패.
    Result<void> CollectPasteFills(Array<TerrainCreateTargetLayer>& out) const noexcept;
    // 지금 상자와 설정으로 붙이는 것이다. 오류: 상자나 복사본이 없으면 NotReady, 할당 실패.
    Result<UniquePtr<TerrainPasteEffect>> MakePasteEffect() noexcept;
    // 누름이 쓸 설정을 지금 도구 설정으로 바꾼다.
    void UpdateBrushValues() noexcept;
    bool CanPickFlattenHeight() const noexcept;
    // 목표 높이를 고르는 누름이면 끝내고 참이다.
    bool PressFlattenPick(const editor::EditorViewportView& view,
                          const editor::EditorViewportPointer& pointer) noexcept;
    // 포인터 아래의 자리를 찾았다. 격자를 옮기고 고르는 중이면 그 높이를 본다.
    void NoteFlattenHover(const TerrainToolHit& hit) noexcept;
    Result<void> AppendFlattenPreview(editor::SceneViewElements& elements) noexcept;
    // 붓 크기 끌기를 받을 누름이면 시작하고 참이다.
    bool PressSizing(const editor::EditorViewportView& view,
                     const editor::EditorViewportPointer& pointer) noexcept;
    void DragSizing(const Vec2d& pixel) noexcept;
    void CancelSizing() noexcept;

    // 하던 누름과 패널에서 끌던 알파를 마지막으로 받은 값으로 끝낸다. 뗄 때까지의 입력은 버린다.
    void FinishPress() noexcept;
    void CancelPress() noexcept;

    // 다음 hover까지 붓을 찾지 않는다.
    void ForgetHover() noexcept;
    // hoverPixel_의 ray를 view의 지금 카메라로 다시 만든다.
    void RefreshHover(const editor::EditorViewportView& view) noexcept;
    // 붓 아래를 다시 찾아 표시를 바꾼다.
    void RefreshBrush() noexcept;
    void RefreshToolBrush() noexcept;
    Result<void> ShowToolBrush(const TerrainToolHit& hit,
                               const TerrainToolPreferences::Values& values) noexcept;
    Result<void> ShowBrush(const TerrainTool& tool, const TerrainToolHit& hit) noexcept;
    // Circle, Alpha, Pattern 붓을 보인다.
    Result<void> ShowRoundBrush(const TerrainToolHit& hit,
                                const TerrainToolPreferences::Values& values,
                                bool canPaint) noexcept;
    // hit에서 한 변이 size인 component 붓이 덮는 칸을 brushKeys_에 담는다.
    Result<void> FindBrushKeys(const TerrainToolHit& hit, int32 size) noexcept;
    // brushKeys_의 component를 보인다. values가 있으면 칠 제한이 막은 것은 보이지 않고, 모두
    // 막혔으면 칠할 수 없다고 보인다. Component 붓은 막힌 것을 건너뛰고 칠한다.
    Result<void> ShowBrushKeys(bool canPaint,
                               const TerrainToolPreferences::Values* values) noexcept;
    void ClearBrush() noexcept;
    bool IsBrushShown() const noexcept {
        return isRoundShown_ || !brushKeys_.IsEmpty();
    }
    // 지금 도구가 지형 위에 보일 것을 표시에 준다.
    void ShowToolDisplay(const TerrainToolPreferences::Values* values) noexcept;
    // 문서나 선택이 바뀌었다. 다음 Tick이나 입력이 대상과 붓을 다시 본다.
    void MarkStale() noexcept;
    // 바뀐 것이 있으면 병합을 마치고 대상을 맞춘다. 도구로 끄는 동안은 미룬다.
    void RefreshStale() noexcept;

    Allocator& allocator_;
    TerrainEditorWorldService& service_;
    editor::EditorModeManager& modes_;
    UniquePtr<TerrainEditPrompter> prompter_;

    // 켜진 동안만 있다.
    const editor::PanelServices* services_ = nullptr;
    editor::WorldDocument* levelDocument_ = nullptr;
    UniquePtr<TerrainToolPreferences> preferences_;
    UniquePtr<TerrainToolDocument> document_;
    UniquePtr<TerrainToolTarget> target_;
    UniquePtr<TerrainNewTool> new_;
    UniquePtr<TerrainRampTool> ramp_;
    UniquePtr<TerrainMirrorTool> mirror_;
    UniquePtr<TerrainRegionGizmo> region_;
    UniquePtr<TerrainImportGizmo> importGizmo_;
    UniquePtr<TerrainSplineEditing> splines_;
    // splines_를 빌린다.
    UniquePtr<TerrainSplineDrag> splineDrag_;
    // 지우며 묻는 중이면 있다.
    SharedPtr<SplineQuestion> splineQuestion_;
    // spline을 끄는 동안 undo나 redo가 레벨을 바꿨다. 다음 Tick이 끌기를 취소한다.
    bool stopsSplineDrag_ = false;
    UniquePtr<TerrainEditLayerEditing> editLayers_;
    UniquePtr<TerrainEditLayerList> editLayerList_;
    UniquePtr<TerrainScriptBrushEditing> scriptBrushes_;
    UniquePtr<TerrainScriptBrushList> scriptBrushList_;
    Clock clock_ = nullptr;
    // 패널에 알린 brush의 상태다.
    uint64 shownBrushSerial_ = 0;
    bool showsSlowBrush_ = false;
    UniquePtr<TerrainPaintLayerEditing> layers_;
    // layers_의 폴더를 빌린다.
    UniquePtr<TerrainNewLayerEditing> newLayers_;
    // layers_의 머티리얼 이름을 빌린다.
    UniquePtr<TerrainLayerList> layerList_;
    UniquePtr<TerrainToolStroke> stroke_;
    UniquePtr<TerrainBrushStroke> brush_;
    // 붓 크기를 끄는 동안의 도구 설정 Transaction이다.
    UniquePtr<editor::TransactionScope> sizing_;
    SharedPtr<ui::CommandList> commands_;
    bool isListeningHistory_ = false;
    bool isListeningSelection_ = false;
    bool isListeningSettings_ = false;
    bool isListeningRevision_ = false;
    SettingsListener settingsListener_{*this};

    TerrainSelectTool select_;
    TerrainAddTool add_;
    TerrainDeleteTool delete_;
    TerrainToolKind kind_ = TerrainToolKind::Select;
    TerrainToolTargetType layerTarget_ = TerrainToolTargetType::Heightmap;
    // 탭마다 마지막에 쓴 도구다. 모드를 껐다 켜도 남는다.
    TerrainToolKind remembered_[TerrainToolModeCount] = {
        TerrainToolKind::Select, TerrainToolKind::Sculpt, TerrainToolKind::Paint};
    // Sculpt와 Paint 가운데 마지막에 쓴 탭이다(UE LastActiveToolModeName).
    TerrainToolMode lastEditing_ = TerrainToolMode::Sculpt;
    // 도구마다 마지막에 쓴 붓이다. 모드를 껐다 켜도 남는다(저장하지 않는다).
    TerrainBrushKind brushKinds_[TerrainToolKindCount] = {};
    TerrainBrushDirection direction_;
    Press press_ = Press::None;
    // Press::Blocked의 까닭이다. 놓을 때 보인다.
    TerrainEditBlock blocked_ = TerrainEditBlock::None;
    // 붓 크기 끌기가 마지막으로 본 픽셀이다.
    Vec2d sizingPixel_{};
    // 고르는 중인 Flatten 목표 높이다.
    Optional<float> pickedFlatten_;
    // 목표 높이 격자의 가운데(지형 좌표)다. 포인터가 지형을 벗어나도 남는다. 대상 지형 위를 아직
    // 지나지 않았으면 비어 있다.
    Optional<Vec2d> flattenCenter_;
    // Press::Brush가 멈춘 채로도 적용하는지다.
    bool appliesWithoutMoving_ = false;
    // `=`과 `-`를 누르고 있는지다(허용 목록 칠하기).
    bool addsAllowed_ = false;
    bool removesAllowed_ = false;
    // Press::Brush가 값 대신 허용 목록을 고친다. 누를 때 정한다.
    bool changesAllowList_ = false;
    // 누름이 마지막으로 받은 펜 압력이다.
    float brushPressure_ = 1.0f;
    // 마지막으로 본 지형들이다(New에서 새 지형을 알아본다).
    Array<Guid> known_{TerrainAllocator()};

    // 마지막으로 본 고른 것(ReadPicked)과 그 지형이다. 이것과 달라지면 Inspector에 보낸다.
    Array<ObjectHandle> noted_{TerrainAllocator()};
    Guid notedTerrain_{};
    // 마지막으로 Inspector에 보낸 목록이 비어 있지 않다. 그 목록은 늘 지금 대상의 것이다.
    bool isInspecting_ = false;

    // 포인터가 있는 픽셀과 그 ray다. viewport 밖이거나 카메라를 끄는 동안은 비어 있다.
    Optional<Vec2d> hoverPixel_;
    // 포인터가 viewport 위에 있는지다. 카메라를 끄는 동안 hoverPixel_은 비지만 이 값은 남는다.
    bool isPointerInside_ = false;
    Optional<Ray<double>> hover_;
    // hoverPixel_을 준 viewport다. 같은지 볼 때만 쓴다(viewport가 먼저 사라질 수 있다).
    const editor::EditorViewportView* hoverView_ = nullptr;
    // Circle, Alpha, Pattern 붓이 보인다.
    bool isRoundShown_ = false;
    // component 붓이 덮은 칸이다.
    Array<IntVec2> brushKeys_{TerrainAllocator()};
    Array<ObjectHandle> brushComponents_{TerrainAllocator()};
    bool isStale_ = false;
    // 고른 Actor가 바뀌었다(대상을 그 지형으로 바꾼다).
    bool isSelectionStale_ = false;

    TerrainHeightReader reader_;
    // 읽기가 끝나면 도구 설정을 바꾼다(ChooseImportFile). 아니면 설정에 있는 파일을 다시 읽는
    // 것이다.
    bool isChoosingImport_ = false;
    // 칠 layer마다의 파일이다. Import/Export 도구에서 가져올 때만 연다.
    TerrainWeightReader weights_;
    // 마지막으로 연 때의 TerrainEditorWorldService::PackagesRevision이다.
    uint64 layerFilesRevision_ = 0;
    // 패널에 알린 ShowsLayerPreviews다.
    bool shownPreviews_ = true;
    // 읽는 중이면 끝나고 할 일이다. rereadSize_는 고른 때의 크기이고, pending_과
    // pendingPlacement_는 넣으려던 것과 그 자리다. pendingPlan_은 만들려던 지형이다.
    TerrainAfterReading afterReading_ = TerrainAfterReading::None;
    TerrainFileSize rereadSize_;
    TerrainTransferSelection pending_;
    Optional<TerrainImportPlacement> pendingPlacement_;
    TerrainNewCreatePlan pendingPlan_;

    TerrainFileWriter writer_;
    // 답을 기다리는 물음이다. 놓으면 답을 듣지 않는다.
    SharedPtr<ImportQuestion> importQuestion_;
    SharedPtr<PlaceQuestion> placeQuestion_;
    // 마지막으로 가져오거나 내보낸 결과다.
    Optional<TerrainEditNotice> transferNotice_;

    // 모드를 껐다 켜도 남는다(저장하지 않는다).
    bool isImporting_ = false;
    bool isExporting_ = false;
    String importFolder_{TerrainAllocator()};
    // 마지막으로 새 지형을 만들지 못한 까닭이다.
    Optional<TerrainEditNotice> newNotice_;
    bool resizeFailed_ = false;
    // 마지막 FixPatchBindings 뒤에도 붙지 않은 패치의 수다.
    usize unfixedPatches_ = 0;
    TerrainViewMemory view_;
    // 지형마다 고른 edit layer다. 모드가 꺼진 동안만 든다(켜진 동안은 target_이 갖는다).
    TerrainEditLayerChoices keptEditLayers_;

    // 복사한 영역이다. 모드를 껐다 켜도 남고, 그때 상자도 keptRegion_으로 돌아온다.
    TerrainRegionClipboard clipboard_;
    TerrainSplineClipboard splineClipboard_;
    SharedPtr<const TerrainRegionClip> clip_;
    Optional<TerrainRegionToolState> keptRegion_;
    TerrainRegionFile regionFile_;
};

// 지형 편집 모드를 modes에 등록한다. 토큰을 놓으면 모드가 끝나고 부서진다. 오류는
// EditorModeManager::Register의 것이다.
//
// 사용 예(모듈 Startup):
//   auto token = RegisterTerrainEditMode(levelEditor->Modes(), *service_, context.Lease());
Result<editor::EditorModeToken> RegisterTerrainEditMode(editor::EditorModeManager& modes,
                                                        TerrainEditorWorldService& service,
                                                        ModuleLease lease) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
