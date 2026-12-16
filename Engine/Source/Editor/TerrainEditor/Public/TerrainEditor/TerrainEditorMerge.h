#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/TransactionClosingListener.h>
#include <EditorBackend/Transactions/TransactionListener.h>
#include <Object/EditChange.h>
#include <Object/EditObjects.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TerrainPaintLayerSource;
class World;

namespace editor {
class TransactionHistory;
} // namespace editor

// 편집 World 하나의 지형 병합 처리기다(Docs/Design/Terrain 5.7절 TN2d4c1 — UE
// ALandscape::TickLayers와 edit layer·component의 PostEditChangeProperty·PostEditUndo가 거는 갱신).
// 편집 관찰자로 병합 결과를 바꾸는 편집·취소·undo를 보고 TerrainWorldSubsystem에 병합을 예약하고,
// 예약을 처리한다 (TerrainWorldMerge::Process).
//
// 예약 규칙(UE 그대로):
// - 편집(OnAfterEdit)은 값이 바뀐 객체만 본다. TerrainEditLayer면 어느 필드든 주인 지형 전체의
//   높이·weight 병합을 예약한다. Terrain이면 편집 항목의 첫 필드가 editLayers일 때만이다.
// - 취소(OnEditCancelled)는 취소된 객체에 같은 규칙이다(미리보기 값을 되돌렸다).
// - undo(OnUndoApplied)는 되쓴 객체를 필드와 상관없이 본다. edit layer·Terrain은 지형 전체,
//   TerrainComponent는 그 component의 높이·weight 병합이다.
// - 지형 이동·회전·크기: Terrain의 root SceneComponent에서 relativeTransform을 편집·취소·undo하면
//   지형 전체다(UE ALandscape PostEditChangeProperty의 RelativeLocation·Rotation·Scale3D 갈래 —
//   법선이 scale을 쓴다). absolute 플래그와 region proxy의 root는 보지 않는다(UE와 같다).
// - edit layer의 outer가 Terrain이 아니면(TerrainRegion 등) 예약하지 않는다. 읽기 Busy·예약 실패는
//   Warning이다(예약을 잃으면 화면이 낡는다).
//
// 처리 시점:
// - 조작 직후: 도구가 TerrainWorldEdit를 놓고 sink EndOperation 뒤 ProcessPending을 부른다.
// - Transaction 닫기 직전(OnTransactionClosing): 그 Transaction 안에서 처리한다(쓰기가 그
//   Transaction에 기록된다). Interactive 편집이 열려 있거나 Registry 편집 진입이 Busy면 처리하지
//   않고 예약을 둔다(Debug 로그).
// - undo·redo·Cancel·Transaction 끝 뒤(UndoApplied·RedoApplied·Canceled·Finalized 통지 —
// Finalized는
//   보통 커밋 End에서도 온다): 관찰자가 마지막 처리 뒤 새로 예약했을 때만 기록 없는 편집
//   구간(TransactionHistory::BeginUnrecorded) 안에서 처리한다. 구간이 열리지 않으면 Warning과 함께
//   예약을 둔다.
// - 닫기 직전·통지 뒤 처리가 실패하면 Warning을 남긴다(예약은 남아 다음 처리 지점이 다시 한다).
//
// 사용 예(편집 World 서비스 started·ended):
//   TerrainEditorMerge merge(world, history, paintLayers);
//   if (auto attached = merge.Attach(); !attached) { return; }   // 원인은 Error 로그
//   ...
//   merge.Detach();
//
// 수명: world·history·paintLayers를 빌리고 셋보다 먼저 Detach하거나 부순다(소멸자가 뗀다). 게임
// 스레드 전용이다.
class ROCKS_TERRAINEDITOR_API TerrainEditorMerge final : public EditObserver,
                                                         public editor::TransactionListener,
                                                         public editor::TransactionClosingListener {
public:
    TerrainEditorMerge(World& world, editor::TransactionHistory& history,
                       TerrainPaintLayerSource& paintLayers) noexcept;
    ~TerrainEditorMerge();

    TerrainEditorMerge(const TerrainEditorMerge&) = delete;
    TerrainEditorMerge& operator=(const TerrainEditorMerge&) = delete;

    // World Registry의 편집 관찰자 목록(ObjectRegistry::GetEditObservers — RegistryEditing이
    // 건다)에 관찰자를, 기록부에 통지 구독자와 닫기 구독자를 단다. 예약 규칙이 보는 필드 id
    // (Terrain editLayers·SceneComponent relativeTransform)를 여기서 생성 스키마에서 찾는다.
    // 오류: 이미 달았거나 필드를 찾지 못하면 InvalidArgument, 관찰자 목록이 없으면 NotFound, 다는
    // 중 실패는 그 오류(앞에 단 것을 뗀다). 모두 Error 로그다.
    Result<void> Attach() noexcept;

    // 단 것을 모두 뗀다. 달지 않았으면 아무것도 하지 않는다.
    void Detach() noexcept;

    bool IsAttached() const noexcept {
        return observers_ != nullptr;
    }

    // World 지형 색인에서 예약이 있는 지형을 모두 처리하고 처리한 지형 수를 돌려준다. 지형 색인이
    // 없으면 0이다. 한 지형의 실패는 나머지를 처리한 뒤 첫 오류로 돌려준다(처리가 예약을 되돌린다).
    // 처리 중 다시 부르면 Busy다(Error 로그). 처리할 지형 목록을 만들지 못하면 그 오류와 Error
    // 로그이고 새 예약 표지를 그대로 둔다. 열린 Transaction이 있으면 쓰기가 그 Transaction에
    // 기록되고, 없으면 부르는 쪽이 기록 없는 편집 구간을 연다.
    //
    // 사용 예(도구 조작 뒤):
    //   sink.EndOperation();
    //   if (auto merged = merge.ProcessPending(); !merged) { /* 예약은 남는다 — 원인을 알린다 */ }
    Result<usize> ProcessPending() noexcept;

    // 관찰자가 마지막 처리 뒤 새로 예약했는지다(undo·redo·Cancel 뒤 처리의 조건).
    bool HasNewRequests() const noexcept {
        return newRequests_;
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
    // 편집·취소 규칙으로 object 하나를 본다(items는 그 편집의 항목).
    void ReserveEdited(ObjectHandle object, Span<const EditItem> items) noexcept;

    // undo 규칙으로 되쓴 객체 하나를 본다.
    void ReserveUndone(const UndoEvent& undo) noexcept;

    // component가 Terrain의 root면 그 지형 전체를 예약한다(지형 이동·회전·크기).
    void ReserveMovedRoot(ObjectHandle component) noexcept;

    // 주인 지형 전체·component 하나의 높이·weight 병합을 예약한다.
    void ReserveTerrain(ObjectHandle terrain) noexcept;
    void ReserveComponent(ObjectHandle component) noexcept;

    // 예약이 남은 지형이 있는지다.
    bool AnyRequests() const noexcept;

    // 지금 처리해도 되는지다(Interactive 편집·편집 진입 Busy면 거짓 — where는 Debug 로그용).
    bool CanProcessNow(const char* where) const noexcept;

    // 닫기 직전·통지 뒤 처리다(실패는 where를 적은 Warning — 예약은 남는다).
    void ProcessAt(const char* where) noexcept;

    World& world_;
    editor::TransactionHistory& history_;
    TerrainPaintLayerSource& paintLayers_;
    EditObservers* observers_ = nullptr;
    // Attach가 찾은 필드 id다(Terrain editLayers·SceneComponent relativeTransform).
    Guid editLayersField_{};
    Guid relativeTransformField_{};
    bool processing_ = false;
    bool newRequests_ = false;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
