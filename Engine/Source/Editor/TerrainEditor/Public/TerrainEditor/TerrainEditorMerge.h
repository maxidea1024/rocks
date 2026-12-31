#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <EditorBackend/Transactions/TransactionClosingListener.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <Object/AssetId.h>
#include <Object/EditChange.h>
#include <Object/EditObjects.h>
#include <Object/ObjectHandle.h>
#include <Terrain/World/TerrainHeightsChangeKind.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainEditor/TerrainEditorBrushBindings.h>
#include <TerrainEditor/TerrainEditorBrushes.h>
#include <TerrainEditor/TerrainEditorComponentWatch.h>
#include <TerrainEditor/TerrainEditorGroupWatch.h>
#include <TerrainEditor/TerrainEditorPatchBindings.h>
#include <TerrainEditor/TerrainEditorPatchWatch.h>
#include <TerrainEditor/TerrainEditorPropagation.h>
#include <TerrainEditor/TerrainEditorSplineSockets.h>
#include <TerrainEditor/TerrainEditorSplineUpdate.h>
#include <TerrainTools/World/TerrainHeightChanges.h>

namespace rocks {

class TerrainCollisionSource;
class TerrainComponentTexels;
class TerrainInfo;
class TerrainPaintLayerSource;
class TerrainSplineMeshSource;
class TerrainSplineModulationSource;
class TerrainWorldSubsystem;
class World;

namespace editor {
class TransactionHistory;
} // namespace editor

// 편집 World 하나의 지형 병합 처리기다(Docs/Design/Terrain 5.7절 TN2d4c1·TN2d4c2 — UE
// ALandscape::TickLayers와 edit layer·component의 PostEditChangeProperty·PostEditUndo가 거는 갱신).
// 편집 관찰자로 병합 결과를 바꾸는 편집·취소·undo를 보고 TerrainWorldSubsystem에 병합을 예약하고,
// 예약을 처리한다(TerrainWorldMerge::Process).
//
// 예약 규칙(UE 그대로 — 지형 이동의 끄는 동안 갱신만 다르다):
// - 편집(OnAfterEdit)은 값이 바뀐 객체만 본다. TerrainEditLayer면 어느 필드든 주인 지형 전체의
//   높이·weight 병합을 예약한다. Terrain이면 편집 항목의 첫 필드가 editLayers일 때만이다.
// - 지형 이동·회전·크기: Terrain의 root SceneComponent에서 relativeTransform을 편집하면 지형
//   전체다(UE ALandscape PostEditChangeProperty의 RelativeLocation·Rotation·Scale3D 갈래 — 법선이
//   scale을 쓴다). absolute 플래그와 region proxy의 root는 보지 않는다(UE와 같다).
// - 끄는 동안(Interactive 항목): 프로젝트 설정 TerrainSettings::
//   updateEditLayersDuringInteractiveChanges(설정 문맥이 없으면 끔)가 켜져 있을 때만 예약한다.
//   지형 이동은 그때 높이만 예약한다(Rocks엔 BP brush가 없어 변환에 달린 것은 법선뿐이다).
//   설정 때문에 건너뛴 끌기는 놓을 때의 Commit이 changed가 아니어도 쓰기가 있으면 예약한다.
// - 취소(OnEditCancelled)는 취소된 객체에 같은 규칙이되 설정과 상관없이 전체다(되돌린 값).
// - undo(OnUndoApplied)는 되쓴 객체를 필드와 상관없이 본다. edit layer·Terrain은 지형 전체,
//   TerrainComponent는 그 component, 지형 root는 relativeTransform을 되썼을 때 지형 전체다.
// - 되살림(TN2d4d): undo·redo·Cancel·Transaction 끝 통지의 revived에서 지형 proxy는 지형 전체의
//   높이·weight, proxy가 함께 되살지 않은 TerrainComponent는 그 component를 예약한다(병합 결과
//   merged는 기록되지 않아 스냅샷의 것이 낡을 수 있다 — UE ULandscapeComponent::PostEditUndo의
//   RequestHeightmapUpdate·RequestWeightmapUpdate). 같은 통지 뒤 처리가 다시 만든다.
// - component가 없어진 칸: 남은 이웃의 높이를 예약한다(7.9.3절 — TerrainEditorComponentWatch).
//   처리 지점마다 예약이 있는지 보기 전에 칸 목록을 견준다. 그래서 지우기와 더하기의 undo처럼
//   component가 어떻게 없어졌든 이웃의 경계 법선이 맞는다.
// - LOD 그룹 이웃(9.3.1절 — TerrainEditorGroupWatch): 끄는 중이 아닌 처리 지점마다 같은 그룹 지형의
//   드나듦, 이동, 그룹 키를 견줘 경계 법선이 낡은 component를 예약한다.
// - spline(8.12.3절): 점, segment, spline component는 어느 필드든, Terrain은 editLayers와
//   targetLayers의 편집이 그 지형의 spline layer 갱신을 요청한다. 끄는 동안과 취소의 규칙은
//   위와 같고, undo와 되살림은 필드와 상관없이 요청한다. 갱신은 병합보다 먼저 한다
//   (TerrainEditorSplineUpdate).
// - edit layer의 outer가 Terrain이 아니면(TerrainRegion 등) 예약하지 않는다. 읽기 Busy·예약 실패는
//   Warning이다(예약을 잃으면 화면이 낡는다).
//
// 주인 편집 전파(2.7절 TN2d6 — TerrainEditorPropagation): 진행 중이 아닌 편집이 Terrain의 공유
// 속성이나 그 root의 relativeTransform을 쓰면(changed가 아닌 놓기 포함) 표시하고, 닫기 직전에
// 병합보다 먼저 등록된 region 모두에 쓴다(같은 Transaction). Transaction 밖 편집은 다음 Tick·저장
// 전이 기록 없는 구간에서 쓴다. undo·redo는 표시하지 않고 Cancel은 표시를 지운다.
//
// 처리 시점:
// - 조작 직후: 도구가 TerrainWorldEdit를 놓고 sink EndOperation 뒤 ProcessPending을 부른다.
// - Transaction 닫기 직전(OnTransactionClosing): 그 Transaction 안에서 처리한다(쓰기가 그
//   Transaction에 기록된다). Interactive 편집이 열려 있거나 Registry 편집 진입이 Busy면 처리하지
//   않고 예약을 둔다(Debug 로그).
// - undo·redo·Cancel·Transaction 끝 뒤(UndoApplied·RedoApplied·Canceled·Finalized 통지 —
//   Finalized는 보통 커밋 End에서도 온다): 관찰자가 마지막 처리 뒤 새로 예약했을 때만 기록 없는
//   편집 구간(TransactionHistory::BeginUnrecorded) 안에서 처리한다. 구간이 열리지 않으면 Warning과
//   함께 예약을 둔다.
// - 프레임(Tick — 셸 서비스 tick): 아래 Tick 설명.
// - spline 점의 메시나 segment의 연결을 고친 것은 병합 예약과 따로 표시한다. 연결은
//   Transaction을 닫기 직전에 맞춘다(TerrainEditorSplineSockets — 8.13.3절). undo와 redo가
//   되돌린 연결은 다음 Tick이나 저장 전에 메시의 지금 socket으로 맞춘다.
// - layer info·물리 재질 변경(ReservePaintLayersChanged·ReservePhysicalMaterialsChanged — 셸
//   서비스 packagesChanged): 예약만 하고 다음 Tick이 처리한다.
// - 저장 전(ProcessBeforeSave — 셸 서비스 saving, TN2d5): 남은 예약을 모두 처리한다.
// - 렌더 자료(Docs/Design/Terrain 3.10.3절 TN4c): 병합 처리(ProcessPending)마다 바로 뒤에 지형
// 색인의
//   렌더 예약을 처리한다(병합이 실패해도 한다). 병합할 것이 없으면 Tick이 새 예약
//   (TerrainWorldSubsystem::RenderRequestSerial)이 있을 때만 처리한다. 필드를 쓰지 않아 기록 없는
//   구간이 필요 없고 끄는 동안에도 한다. 실패는 처리 쪽이 Error를 남기고 예약은 다음 처리가 한다.
// - 닫기 직전·통지 뒤·프레임 처리가 실패하면 Warning, 저장 전 처리가 실패하면 Error를 남긴다
//   (예약은 남아 다음 처리 지점이 다시 한다).
//
// 바닥이 바뀐 알림(6.7절 — TerrainWorldSubsystem::OnHeightsChanged): 병합이 바꾼 높이와 구멍을
// 모았다가 Transaction을 닫기 직전(Edited), undo·redo·Cancel 뒤(Restored), 프레임과 저장 전
// (Unrecorded)에 알린다. 획을 끄는 동안과 Interactive 편집이 열린 동안에는 모으기만 한다.
//
// 재저장 목록(등록 맞추기가 바꾼 proxy — TerrainInfo::ModifiedProxyCount)은 시작·통지 뒤·저장 전에
// 패키지를 dirty로 두고 비운다(MarkModifiedProxies, TN2d5). 레벨을 연 뒤에는 겹친 정점을 검사해
// 맞춘다(CheckOpenedTerrains, TN2e).
//
// 사용 예(편집 World 서비스 started·tick·ended):
//   TerrainEditorMerge merge(world, history, paintLayers, collision, splineModulation,
//                            splineMeshes);
//   if (auto attached = merge.Attach(); !attached) { return; }   // 원인은 Error 로그
//   merge.Tick();   // 프레임마다
//   merge.Detach();
//
// 수명: world·history·paintLayers·collision(충돌 값 소스 — 4.6절 5 TN3c1)·splineModulation(spline
// 감쇠 변조의 소스 — 8.12.3절)·splineMeshes(점 메시의 socket을 묻는 곳 — 8.13.3절)와 관찰자
// 목록(RegistryEditing)을 빌리고 그보다 먼저 Detach하거나 부순다(소멸자가 뗀다). 게임 스레드
// 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorMerge final : public EditObserver,
                                                         public editor::TransactionListener,
                                                         public editor::TransactionClosingListener {
public:
    TerrainEditorMerge(World& world, editor::TransactionHistory& history,
                       TerrainPaintLayerSource& paintLayers, TerrainCollisionSource& collision,
                       TerrainSplineModulationSource& splineModulation,
                       TerrainSplineMeshSource& splineMeshes) noexcept;
    ~TerrainEditorMerge();

    TerrainEditorMerge(const TerrainEditorMerge&) = delete;
    TerrainEditorMerge& operator=(const TerrainEditorMerge&) = delete;

    // World Registry의 편집 관찰자 목록(ObjectRegistry::GetEditObservers — RegistryEditing이
    // 건다)에 관찰자를, 기록부에 통지 구독자와 닫기 구독자를 단다. 예약 규칙이 보는 필드 id
    // (Terrain editLayers·targetLayers, SceneComponent relativeTransform, spline의 메시와 연결)를
    // 여기서 생성 스키마에서 찾는다. 오류: 이미 달았거나 필드를 찾지 못하면 InvalidArgument, 관찰자
    // 목록이 없으면 NotFound, 다는 중 실패는 그 오류(앞에 단 것을 뗀다). 모두 Error 로그다.
    Result<void> Attach() noexcept;

    // 단 것을 모두 뗀다. 달지 않았으면 아무것도 하지 않는다. 처리기 마커(새 예약·미룸·끄는 동안
    // 멈춤·건너뛴 끌기)도 지운다 — 지형 색인의 예약은 그대로라 다시 단 뒤 처리 지점이 한다.
    void Detach() noexcept;

    bool IsAttached() const noexcept {
        return observers_ != nullptr;
    }

    // World 지형 색인에서 예약이 있는 지형을 모두 처리하고 처리한 지형 수를 돌려준다. 지형 색인이
    // 없으면 0이다. 지형 패치의 텍스처를 읽지 못해 남은 예약은 실패가 아니다(15.7절). 한 지형의
    // 실패는 나머지를 처리한 뒤 첫 오류로 돌려준다(처리가 예약을 되돌린다). 처리 중 다시 부르면
    // Busy다(Error 로그). 처리할 지형 목록을 만들지 못하면 그 오류와 Error 로그이고 마커를 그대로
    // 둔다. 열린 Transaction이 있으면 쓰기가 그 Transaction에 기록되고, 없으면 부르는 쪽이 기록
    // 없는 편집 구간을 연다. Interactive 편집이 열려 있으면(기록부 OpenEditCount) 미룸
    // 처리다(TerrainWorldMergeOptions::deferFieldWrites — 경계·mip·배치 필드는 놓을 때 쓰고, 미룬
    // 것이 있으면 미룸 마커를 켠다). 끝에 렌더 예약을 처리한다(실패는 이 결과에 넣지 않는다 — Error
    // 로그만).
    //
    // 사용 예(도구 조작 뒤):
    //   sink.EndOperation();
    //   if (auto merged = merge.ProcessPending(); !merged) { /* 예약은 남는다 — 원인을 알린다 */ }
    Result<usize> ProcessPending() noexcept;

    // 프레임 처리 지점이다(UE TickLayers — 셸 서비스 tick이 부른다, 5.7절 TN2d4c2). 시간을 보지
    // 않고 마커로만 처리한다. 달려 있지 않거나 처리 중이면 아무것도 하지 않는다.
    // - 끄는 중(OpenEditCount > 0): 새 예약 마커가 켜져 있고 Registry 편집 진입이 Interactive
    //   허용으로 열려 있으면 미룸 처리다. 실패하면 Warning 한 번 뒤 그 끄는 상태 동안 멈춘다.
    // - 아니면: 새 예약 마커나 미룸 마커가 켜져 있을 때만, 열린 Transaction이 없으면 기록 없는
    //   구간에서 처리한다(있으면 닫기 직전 처리에 맡긴다). 구간이 열리지 않으면 Debug로 다음
    //   프레임에 다시 한다. 실패는 Warning이고 다시 하지 않는다(다음 조작·닫기·저장 전이 한다).
    // - 이어서 스크립트 brush의 끝난 결과를 넣거나 다음 단을 시작한다(18.6절). 여기서 예약한 병합은
    //   다음 프레임에 처리한다.
    // - 이어서 마지막 처리 뒤 새 렌더 예약이 있으면 렌더 자료를 만든다(병합 여부와 상관없다).
    void Tick() noexcept;

    // 저장 전 처리다(5.7절 TN2d5 — UE ALandscapeProxy::PreSave의 FlushLayerContentThisFrame, 셸
    // 서비스 saving이 부른다 — 자동 저장 사본도 같다). 달려 있지 않으면 아무것도 하지 않는다. 기록
    // 없는 편집 구간을 열어 새 예약 마커와 상관없이 지형 색인의 남은 예약을 모두 처리하고(레벨로
    // 거르지 않는다), 같은 구간에서 재저장 목록을 dirty로 둔다(MarkModifiedProxies — 문서 revision
    // 통지가 구간 닫기 한 번으로 모인다). 구간이 열리지 않거나 처리가 실패하면 Error이고 저장은
    // 막지 않는다(남은 예약은 다음 처리 지점이 한다). 돌아올 때 구간은 닫혀 있다.
    //
    // 사용 예(서비스 saving):
    //   merge->ProcessBeforeSave();
    void ProcessBeforeSave() noexcept;

    // ProcessBeforeSave 뒤에 생긴 Collision 예약을 같은 방법으로 처리한다(4.7.4절). 저장 직전에
    // 만든 grass map이 충돌을 바꾼 때다. 남은 Collision 예약이 없으면 아무것도 하지 않는다.
    //
    // 사용 예:
    //   grass->ProcessBeforeSave();
    //   merge->ProcessCollisionBeforeSave();
    void ProcessCollisionBeforeSave() noexcept;

    // 다른 쪽이 직접 한 예약이 남아 있으면 다음 Tick이 처리하게 한다. proxy의 편집 hook과
    // TerrainGrassBuilder가 한 Collision 예약이 그렇다(4.6절 5 TN3c2 세부·4.7.4절).
    void NoticeRequests() noexcept;

    // 지형의 남은 spline layer 갱신을 마친다(8.12.3절). Collapse처럼 그 layer의 데이터를 읽어
    // 없애는 조작 앞에 부른다. 남은 것이 없으면 바로 성공이다. 스스로 기록 없는 편집 구간을 열고,
    // 앞서 실패한 갱신도 다시 하고, 다른 예약도 함께 처리한다. 열린 Transaction 안에서 부르지
    // 않는다.
    //
    // 오류: 구간을 열지 못한 오류, ProcessPending의 오류, 변조 텍스처를 읽지 못해 갱신이 남으면
    // DependencyFailed.
    //
    // 사용 예(Collapse 앞):
    //   if (auto finished = merge->FinishSplineUpdate(guid); !finished) { /* 합치지 않는다 */ }
    Result<void> FinishSplineUpdate(const Guid& terrainGuid) noexcept;

    // spline layer 갱신의 처리기다. 패널이 문제(Issues)를 보인다.
    const TerrainEditorSplineUpdate& Splines() const noexcept {
        return splines_;
    }

    // 열기 검사다(Docs/Design/Terrain 2.3절 TN2e — Rocks 고유, UE에 대응 기능이 없다): 지형 색인의
    // 지형마다 편집 묶음(TerrainWorldEdit)을 열어 component 경계의 겹친 정점을 맞춘다
    // (TerrainEditData::ReconcileSharedVertices — 어긋난 평면마다 Error). 맞춘 지형은 component
    // 패키지를 기록 없이 dirty로 두고(TransactionHistory::MarkPackages — 추적기가 없으면 건너뛴다,
    // 읽기 전용 패키지도 둔다) 높이·weight 전체 병합을 예약한다(맞춤은 경계 값만 고쳐 안쪽 법선·
    // bounds·weightmap 배치가 낡는다). 맞춘 지형이 있으면 끝에 NoteUnrecorded 한 번과
    // ProcessPending을 부른다(처리 실패는 Warning — 예약은 남고 새 예약 마커를 켜 다음 Tick이 한 번
    // 다시 한다). 묶음을 열지 못했거나 패키지 목록 자리를 잡지 못한 지형(편집 소스가 없는
    // component — 손상 행 등, 할당 실패)은 Warning을 남기고 건너뛴다(아무것도 바꾸기 전). 맞춤의
    // 할당 실패는 이미 맞춘 평면이 남으므로 Warning을 남기고 맞춘 지형처럼 다룬다. 이어서(건너뛴
    // 지형은 빼고) 충돌 짝을 본다(4.6절 5 TN3c3 — UE ALandscapeProxy::PostLoad): proxy에 붙은 충돌
    // component 가운데 색인에 없거나 같은 칸에 TerrainComponent가 없거나 칸의 proxy가 다른 것은
    // 없애고, 짝 없는 component는 짝을 만들며(지형마다 Warning 하나씩), 데이터가
    // 없거나 크기가 칸 proxy mip과 다르거나 source 있는 재질 값이 충돌 소스의 지금 값과 다른 짝은
    // Collision을 예약한다. 바꾼 지형은 맞춘 지형과 같이 dirty로 두고 끝에 처리한다. 값은 기록하지
    // 않는다. 달려 있지 않거나 지형 색인이 없거나 처리 중이거나 열린 Transaction이 있으면(Debug)
    // 아무것도 하지 않는다. 스스로 기록 없는 구간을 열지 않는다 — 부르는 쪽(셸
    // 서비스 started)이 열어 재저장 목록 통지와 하나로 묶는다.
    //
    // 사용 예(서비스 started — Attach 뒤):
    //   auto scope = history.BeginUnrecorded();
    //   if (scope) { merge->CheckOpenedTerrains(); }
    //   merge->MarkModifiedProxies();
    void CheckOpenedTerrains() noexcept;

    // 재저장 목록을 dirty로 두고 비운다(5.7절 TN2d5 — UE ULandscapeInfo::
    // MarkModifiedPackagesAsDirty): 지형마다 목록 proxy의 패키지를 기록 없이 dirty로 두고
    // (TransactionHistory::MarkPackages) 목록을 비운 뒤, 하나라도 비웠으면 문서 revision 통지를
    // 한 번 낸다(NoteUnrecorded — 기록 없는 편집 구간 안이면 그 구간을 닫을 때). 스스로 구간을 열지
    // 않는다. 달려 있지 않거나, 기록부에 패키지 추적기가 없거나(HasPackageTracker — 목록 그대로),
    // 지형 색인이 없으면 아무것도 하지 않는다. 열린 Transaction이 있으면 목록을 두고 Debug 로그다
    // (Transaction 끝 통지가 다시 한다). 셸 서비스 started(Attach 뒤)·Transaction 통지 뒤·저장 전
    // 처리가 부른다.
    //
    // 사용 예(서비스 started):
    //   merge->MarkModifiedProxies();
    void MarkModifiedProxies() noexcept;

    // 칠 layer info 에셋이 바뀌었다(5.7절 TN2d4c3 — UE ALandscapeProxy::
    // OnLayerInfoObjectDataChanged): 칠 layer 사용 테이블(TerrainInfo::LayerAt — 구멍 자리는 엔진
    // 구멍 layer)에 packages 중 하나가 있는 지형마다 weight 병합 전체와 spline layer 갱신을
    // 예약하고 새 예약 마커를 켠다(다음 Tick이 처리한다). packages가 비면 "모름"이라 layer info를
    // 하나라도 쓰는 지형 모두다. 지형 색인이 없으면 아무것도 하지 않는다. 예약 실패는 Warning이다.
    // 처리하지 않는다(알림 안에서는 예약만 — 서비스 계약).
    //
    // 사용 예(서비스 packagesChanged):
    //   merge.ReservePaintLayersChanged(packages);
    void ReservePaintLayersChanged(Span<const AssetId> packages) noexcept;

    // 물리 재질 에셋이 바뀌었다(4.6절 5 TN3c2 세부): 칸의 충돌 짝 데이터가 packages 중 하나를
    // 쓰거나 요청한 지형마다 Collision 전체를 예약하고 새 예약 마커를 켠다(다음 Tick이 처리한다).
    // "쓴다"는 재질 테이블(TerrainCollisionData::materials의 source, 빈 id 제외), "요청했다"는 칸
    // proxy의 defaultPhysicalMaterial과 데이터 칠 layer info(충돌 소스 FindLayer)의 물리
    // 재질이다(읽지 못해 엔진 기본으로 대체된 재질을 나중에 만들거나 고친 경우). packages가 비면
    // "모름"이라 충돌 데이터가 있는 지형 모두다. 지형 색인이 없으면 아무것도 하지 않는다. 칸
    // 목록 할당 실패·layer info 읽기 실패·예약 실패는 Warning이다. 처리하지 않는다(알림 안에서는
    // 예약만).
    //
    // 사용 예(서비스 packagesChanged — layer info 다음):
    //   merge.ReservePhysicalMaterialsChanged(packages);
    void ReservePhysicalMaterialsChanged(Span<const AssetId> packages) noexcept;

    // 메시 에셋이 바뀌었다(8.13.3절): 그 메시를 쓰는 spline 점의 연결을 다음 Tick이 메시의 지금
    // socket에 맞춘다(TerrainEditorSplineSockets). packages가 비면 메시가 있는 점 모두다.
    //
    // 사용 예(서비스 packagesChanged):
    //   merge.ReserveSplineMeshesChanged(packages);
    void ReserveSplineMeshesChanged(Span<const AssetId> packages) noexcept {
        sockets_.MarkMeshesChanged(packages);
    }

    // 관찰자나 에셋 변경 예약(ReservePaintLayersChanged·ReservePhysicalMaterialsChanged)이 마지막
    // 처리 뒤 새로 예약했는지다
    // (undo·redo·Cancel·프레임 처리의 조건).
    bool HasNewRequests() const noexcept {
        return newRequests_;
    }

    // 끄는 동안 처리가 필드 쓰기를 미뤄 놓을 때 쓸 예약이 남았는지다.
    bool HasDeferredWrites() const noexcept {
        return deferredPending_;
    }

    // 렌더 자료를 처리한 횟수다. 달라졌으면 배치나 component가 바뀌었을 수 있다
    // (TerrainEditorHoleCheck::Tick).
    uint64 RenderProcessCount() const noexcept {
        return renderProcessCount_;
    }

    // 로드되지 않아 병합에서 패치가 빠진 레벨이다(15.7절). 지형 편집 World 서비스가 이름을 찾아
    // 알리고 비운다.
    Span<const AssetId> MissingPatchLevels() const noexcept {
        return missingPatchLevels_.View();
    }

    // 지형 패치를 붙이고 검사하는 곳이다(15.8절).
    TerrainEditorPatchBindings& PatchBindings() noexcept {
        return patchBindings_;
    }

    // 스크립트 brush를 붙이고 검사하는 곳이다(18.9절).
    TerrainEditorBrushBindings& BrushBindings() noexcept {
        return brushBindings_;
    }

    // 스크립트 brush를 그려 결과를 넣는 곳이다(18.6절). 그리는 쪽은 부르는 쪽이 정한다.
    TerrainEditorBrushes& Brushes() noexcept {
        return brushes_;
    }

    void ClearMissingPatchLevels() noexcept {
        missingPatchLevels_.Clear();
    }

    // EditObserver다. OnBeforeEdit는 아무것도 하지 않는다.
    void OnBeforeEdit(const EditBatch& batch) noexcept override;
    void OnAfterEdit(const EditBatch& batch) noexcept override;
    void OnEditCancelled(const EditBatch& batch) noexcept override;
    void OnUndoApplied(const EditBatch& batch) noexcept override;

    // TransactionListener다(undo·redo·Cancel 뒤 처리).
    void OnTransactionEvent(const editor::TransactionEvent& event) noexcept override;

    // TransactionClosingListener다(닫히는 Transaction 안에서 처리).
    void OnTransactionClosing(editor::TransactionHistory& history, uint64 id) noexcept override;

private:
    // Tick의 병합 몫이다.
    void TickMerge() noexcept;

    // OnTransactionEvent와 OnTransactionClosing의 병합 몫이다.
    void MergeAfterTransaction(const editor::TransactionEvent& event) noexcept;
    void MergeBeforeClosing(uint64 id) noexcept;

    // 생기거나 없어진 칸을 본다. Transaction 안에서 바뀐 칸은 바뀐 바닥으로도 모은다(6.7절).
    bool CheckComponents() noexcept;

    // 모은 바닥의 변화가 있고 받는 쪽도 있는지다. 받는 쪽이 없으면 모은 것을 버린다.
    bool HasHeightChanges() noexcept;

    // 모은 변화를 지형마다 한 번 알리고 비운다. 부르는 쪽이 Transaction이나 기록 없는 구간을 연
    // 채로 부른다.
    void PublishHeightChanges(TerrainHeightsChangeKind kind) noexcept;

    // Transaction 밖에서 기록 없는 구간을 열고 알린다. 지금 편집할 수 없으면 모은 것을 두고 다음
    // 때에 알린다.
    void PublishOutsideTransaction(TerrainHeightsChangeKind kind) noexcept;

    // LOD 그룹 이웃의 드나듦과 이동을 본다(9.3.1절). 끄는 동안에는 보지 않는다. 예약했으면 참이다.
    // retryFailed면 앞서 실패한 지형도 다시 견준다.
    bool CheckGroups(bool retryFailed = false) noexcept;

    // 지형 패치의 변화를 본다(15.7절). 끄는 동안에는 설정이 켜졌을 때만 본다. 나머지는
    // CheckGroups와 같다.
    bool CheckPatches(bool retryFailed = false) noexcept;

    // 스크립트 brush와 저장된 결과를 견준다(18.7절). 끄는 동안에는 보지 않는다. 예약했으면 참이다.
    bool CheckBrushes() noexcept;

    // 병합 예약이 있는 지형의 GUID를 out에 담는다(먼저 비운다). 할당 실패는 Error 로그와 그
    // 오류다.
    static Result<void> CollectPending(const TerrainWorldSubsystem& subsystem,
                                       Array<Guid>& out) noexcept;

    // 렌더 예약이 남은 지형이 있는지다.
    bool AnyRenderRequests() const noexcept;

    // 지형 색인의 렌더 예약을 모두 처리한다(TerrainWorldRenderData::Process — 실패는 Error 로그).
    void ProcessRenderData() noexcept;

    // 편집·취소 규칙으로 object 하나를 본다(cancelled면 취소 — 설정과 상관없이 전체).
    void ReserveEdited(ObjectHandle object, const EditBatch& batch, bool cancelled) noexcept;

    // terrain의 spline layer 갱신을 요청한다. null이면 아무것도 하지 않는다. dragging이면 끄는 동안
    // 갱신의 규칙을 따르고 serial은 그 편집의 번호다.
    void ReserveSplines(ObjectHandle terrain, bool dragging, uint64 serial) noexcept;

    // 끄는 동안 갱신을 예약할지다(설정). 아니면 그 편집 serial을 기억한다(놓을 때 Commit 예약).
    bool ReservesInteractive(uint64 serial) noexcept;

    // 프로젝트 설정 updateEditLayersDuringInteractiveChanges다(설정 문맥이 없으면 거짓).
    bool UpdatesDuringInteractive() const noexcept;

    // undo 규칙으로 되쓴 객체 하나를 본다.
    void ReserveUndone(const UndoEvent& undo) noexcept;

    // 통지의 revived에서 되살린 지형 proxy·component를 예약한다(위 되살림 규칙).
    void ReserveRevived(Span<const ObjectHandle> revived) noexcept;

    // 열기 검사의 지형 하나다(겹친 정점을 맞췄거나 충돌 짝을 바꿨으면 참 — 패키지 dirty와 병합
    // 예약까지 한다).
    bool CheckOpenedTerrain(TerrainWorldSubsystem& subsystem, const Guid& terrainGuid) noexcept;

    // 열기 검사의 겹친 정점 맞춤 결과다.
    enum class OpenedReconcile : uint8 {
        // 편집 데이터를 열지 못해 지형을 건너뛰었다(Warning — 충돌도 보지 않는다).
        Skipped,
        // 겹친 정점이 이미 같았다.
        Kept,
        // 맞추고 패키지 dirty와 병합 예약까지 했다.
        Reconciled,
    };

    // 열기 검사의 겹친 정점 맞춤이다. name은 로그 이름이다.
    OpenedReconcile ReconcileOpenedTerrain(TerrainWorldSubsystem& subsystem,
                                           const Guid& terrainGuid, StringView name) noexcept;

    // 열기 검사의 칠 layer 이름 검사다. 배치에 적힌 이름이 layer info와 다르면 weight 병합을
    // 예약하고 참이다(14.7.1절).
    bool CheckOpenedLayerNames(TerrainWorldSubsystem& subsystem, const Guid& terrainGuid) noexcept;

    // 열기 검사의 충돌 짝 검사다(짝을 만들거나 없앴거나 Collision을 예약했으면 참).
    bool CheckOpenedCollision(TerrainWorldSubsystem& subsystem, const Guid& terrainGuid,
                              StringView name) noexcept;

    // info의 proxy(주인과 region)마다 붙은 충돌 component를 out 끝에 잇는다(파괴 대기는 뺀다).
    // 오류: Actor·component를 읽지 못한 오류, OutOfMemory.
    Result<void> OpenedCollisionComponents(const TerrainInfo& info,
                                           Array<ObjectHandle>& out) noexcept;

    // proxy에 붙은 충돌 component pair를 버릴지다: 충돌 칸 테이블에 없음(같은 칸 두 번째 등), 같은
    // 칸에 TerrainComponent가 없음, 칸의 proxy가 owner와 다름.
    static bool OpenedCollisionDiscarded(const TerrainInfo& info, ObjectHandle pair,
                                         ObjectHandle owner) noexcept;

    // component의 짝의 데이터가 낡았는지다: 없음, 크기가 칸 proxy mip과 다름, 머티리얼에서 만든
    // 값이 component에 저장한 것과 다름, source 있는 재질 값이 충돌 소스의 지금 값과 다름(읽기 실패
    // 포함). 짝·component·proxy를 읽지 못하면 그 오류다.
    Result<bool> OpenedCollisionStale(ObjectHandle pair, ObjectHandle component, ObjectHandle proxy,
                                      const TerrainComponentTexels& texels) noexcept;

    // component와 같은 칸 key에 충돌 짝을 미뤄 추가로 만든다(sectionBase·상대 자리를 먼저 넣고
    // 등록한다). 등록 뒤 info의 충돌 칸 테이블 key 칸이 그 짝이 아니면(색인이 거부 — Error는
    // 지형 색인이 남긴다) 없애고 AlreadyExists다. 그 밖의 실패도 만든 것을 없애고 그 오류다.
    Result<ObjectHandle> AddOpenedCollisionPair(const TerrainInfo& info, IntVec2 key,
                                                ObjectHandle proxy,
                                                ObjectHandle component) noexcept;

    // 주인 지형 전체에 kinds를, component 하나에 높이·weight 병합을 예약한다.
    void ReserveTerrain(ObjectHandle terrain, TerrainMergeKind kinds) noexcept;
    void ReserveComponent(ObjectHandle component) noexcept;

    // 진행 중이 아닌 편집이 쓴 object가 주인 지형이나 그 root면 region 전파를 표시한다(2.7절
    // TN2d6).
    void NotePropagation(ObjectHandle object, const EditBatch& batch) noexcept;

    // 진행 중이 아닌 편집이 점의 메시나 segment의 연결을 썼으면 연결을 맞출 것으로 표시한다
    // (8.13.3절). part는 점이나 segment다.
    void NoteSplineSockets(ObjectHandle part, const EditBatch& batch) noexcept;

    // undo나 redo가 되돌린 part의 연결을 다시 맞출 것으로 표시한다. 숨은 자리도 그때 값으로
    // 돌아왔으므로 그 사이에 메시의 socket이 옮겨졌으면 낡았다.
    void NoteRestoredSplinePart(ObjectHandle part) noexcept;

    // part가 segment면 고른 끝의 점을, 점이면 그 점을 transaction의 것으로 표시한다.
    void MarkSplineSockets(ObjectHandle part, bool isStart, bool isEnd,
                           uint64 transaction) noexcept;

    // 예약이 남은 지형이 있는지다.
    bool AnyRequests() const noexcept;

    // 값이 그대로인(changed가 아닌) Commit의 객체가 proxy면 NoticeRequests를 부른다(끌기를
    // 놓는 Commit이 마지막 갱신과 같은 값일 때 — proxy hook은 그때 충돌 값 변경을 예약한다).
    void NoticeProxyEdit(ObjectHandle object) noexcept;

    // 저장 전 처리다. retriesFailed면 앞서 실패한 갱신도 다시 하고 문제를 알린다.
    void ProcessSaving(bool retriesFailed) noexcept;

    // 지금 처리해도 되는지다(Interactive 편집·편집 진입 Busy면 거짓 — where는 Debug 로그용).
    bool CanProcessNow(const char* where) const noexcept;

    // 닫기 직전·통지 뒤·프레임 처리다(실패는 where를 적은 Warning — 예약은 남는다). 성공이면
    // 참이다.
    bool ProcessAt(const char* where) noexcept;

    World& world_;
    editor::TransactionHistory& history_;
    TerrainPaintLayerSource& paintLayers_;
    TerrainCollisionSource& collision_;
    EditObservers* observers_ = nullptr;
    // Attach가 찾은 필드 id다.
    Guid editLayersField_{};
    Guid targetLayersField_{};
    Guid relativeTransformField_{};
    Guid splineMeshField_{};
    Guid splineStartField_{};
    Guid splineEndField_{};
    // 설정 때문에 끄는 동안 갱신을 건너뛴 편집 serial이다(0 = 없음).
    uint64 skippedSerial_ = 0;
    // region에 쓸 주인 편집 표시다.
    TerrainEditorPropagation propagation_;
    // 없어진 component의 이웃을 찾는 칸 목록이다.
    TerrainEditorComponentWatch componentWatch_;
    TerrainEditorGroupWatch groupWatch_;
    TerrainEditorPatchWatch patchWatch_;
    // 병합에서 패치가 빠진 레벨이다(MissingPatchLevels).
    Array<AssetId> missingPatchLevels_{TerrainAllocator()};
    TerrainEditorPatchBindings patchBindings_;
    TerrainEditorBrushBindings brushBindings_;
    TerrainEditorBrushes brushes_;
    // 메시가 바뀐 spline 점의 연결이다. splines_보다 먼저 맞춘다.
    TerrainEditorSplineSockets sockets_;
    TerrainEditorSplineUpdate splines_;
    bool processing_ = false;
    bool newRequests_ = false;
    // 마지막에 처리한 렌더 예약 번호다(TerrainWorldSubsystem::RenderRequestSerial). 달 때 0이라
    // 이미 있던 예약도 첫 Tick이 처리한다.
    uint64 renderedSerial_ = 0;
    uint64 renderProcessCount_ = 0;
    // 마지막에 본 되살아난 병합 번호다(TerrainWorldSubsystem::RestoredMergeSerial).
    uint64 restoredSerial_ = 0;
    // 끄는 동안 처리가 미룬 필드 쓰기의 예약이 남았다.
    bool deferredPending_ = false;
    // 끄는 동안 처리가 실패해 그 끄는 상태 동안 멈췄다.
    bool dragStopped_ = false;
    // 병합이 바꾼 바닥이다. 다음에 알릴 때까지 모은다(6.7절).
    TerrainHeightChanges heightChanges_;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
