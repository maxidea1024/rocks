#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/Edit/TerrainEditLayerWeights.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/Edit/TerrainChangeRecord.h>
#include <TerrainTools/Edit/TerrainLayerEntryRecord.h>
#include <TerrainTools/Edit/TerrainWeightPlaneRecord.h>

namespace rocks {

class World;

// 지형 편집 소스의 undo 기록 단계다(Docs/Design/Terrain 5.7절 TN2d4a2 — UE FChange 몫을 Strata
// StructuralStep으로). 한 지형 proxy Actor(owner — 주인 Terrain이나 TerrainRegion)의 component
// 기록을 순서대로 쥔다: 사각형 기록(TerrainChangeRecord — 평면 자리와 쥔 값)과 layer 항목
// 기록(TerrainLayerEntryRecord — 뺀·넣은 항목 사본)과 weight 평면 기록(TerrainWeightPlaneRecord —
// 옮긴 평면의 두 주인, 뺀 평면의 사본). 기록마다 교환 상태(그 기록이 지금 redo 값을
// 쥐는가)를 두어, 같은 방향을 다시 적용하면 남은 기록만 옮긴다(Strata 단계 규칙).
//
// 적용: undo는 뒤 기록부터, redo는 앞 기록부터 옮긴다. 사각형은 TerrainSwapChangeRect, 항목은
// TerrainApplyLayerEntry, weight 평면은 TerrainApplyWeightPlane이다. 기록 밖에서 사라진 component는
// Warning을 남기고 건너뛰며 첫 오류로 NotFound를 돌려준다. 맞바꾸기·항목 적용이 실패하면 거기서
// 멈추고 그 오류다(뒤 기록은 옮기지 않는다 — 같은 component의 순서가 깨지지 않게). 옮긴
// component마다 지형 병합을 예약한다(높이· height alpha는 Heightmap, weight는 Weightmap, 항목은
// 지형 전체 둘 다).
//
// 객체를 붙잡지 않고(TouchesObjects·Covers 거짓) 패키지 기준은 owner다. 예산은 상자 1개와 쥔 값·
// 항목 사본 byte다.
//
// 수명: Transaction이 소유한다(TerrainEditorChangeSink가 만들어 RecordStructural로 넘긴다). world는
// 빌리고 기록부보다 오래 산다. 게임 스레드 전용이다.
//
// 사용 예(sink 안):
//   auto made = UniquePtr<TerrainRectChangeStep>::TryMake(TerrainAllocator(), world, owner, guid);
//   (void)made.Value()->TryAddChange(change);
//   UniquePtr<editor::StructuralStep> step = Move(made.Value());
//   (void)history.RecordStructural(step);
class ROCKS_TERRAINEDITOR_API TerrainRectChangeStep final : public editor::StructuralStep {
public:
    // owner는 기록할 component들을 가진 지형 proxy Actor, terrainGuid는 그 지형이다(병합 예약 키).
    TerrainRectChangeStep(World& world, ObjectHandle owner, const Guid& terrainGuid) noexcept;
    ~TerrainRectChangeStep() override;

    // 기록 component들을 가진 지형 proxy Actor다(패키지 기준 — remap 뒤 새 handle).
    ObjectHandle Owner() const noexcept {
        return owner_;
    }

    // 병합을 예약할 지형이다.
    const Guid& TerrainGuid() const noexcept {
        return terrainGuid_;
    }

    // 쥔 기록(사각형·layer 항목) 수다.
    usize RecordCount() const noexcept {
        return records_.Size();
    }

    // index번 기록의 component다(index는 RecordCount() 안 — remap 확인용).
    ObjectHandle RecordComponent(usize index) const noexcept {
        return records_[index].component;
    }

    // 사각형 기록을 끝에 더한다(값은 복사한다 — change의 span은 호출 동안만 유효). Heights·
    // HeightAlpha는 before16, Weights는 before8을 쥔다. 오류: component가 null이면
    // InvalidArgument, 값 길이가 사각형과 다르면 InvalidArgument, 할당 실패 OutOfMemory(그대로다).
    Result<void> TryAddChange(const TerrainChangeRecord& change) noexcept;

    // layer 항목 기록을 끝에 더한다(removed·added는 TryClone으로 복사한다). 오류: component가
    // null이거나 Removed인데 removed가 null이면 InvalidArgument, 할당 실패 OutOfMemory(그대로다).
    Result<void> TryAddLayerEntry(const TerrainLayerEntryRecord& entry) noexcept;

    // weight 평면 기록(8.10.4절)을 끝에 더한다(removed는 복사한다). 오류: component나 layerInfo가
    // null이거나, 뺀 기록(replacement가 null)인데 removed가 null이면 InvalidArgument, 할당 실패
    // OutOfMemory(그대로다).
    Result<void> TryAddWeightPlane(const TerrainWeightPlaneRecord& plane) noexcept;

    // World::CheckSettle의 오류(Tick·hook 안 Busy 등)다.
    Result<void> CheckApply() const noexcept override;
    Result<void> Apply(bool toRedoSide) noexcept override;
    // 마지막 Apply가 옮긴 기록 수다(객체 목록에는 싣지 않는다).
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;
    void VisitPackageAnchors(editor::PackageAnchorVisitor& visitor) const noexcept override;

    bool TouchesObjects() const noexcept override {
        return false;
    }

    // component·owner handle을 바꾸고 끝난(ended) component의 기록은 뺀다. 바꿨거나 뺐으면 참이다.
    // 할당하지 않는다. 오류: owner가 ended면 Destroyed(아무것도 바꾸지 않는다 — 기록부가 구간 끝에
    // 비운다).
    Result<bool> RemapObjects(const editor::ObjectRemapTable& table) noexcept override;

    usize BoxCount() const noexcept override {
        return 1;
    }

    usize SnapshotBytes() const noexcept override {
        return snapshotBytes_;
    }

private:
    enum class RecordKind : uint8 {
        // rect, held16, held8, heldPlaneExists를 쓴다.
        Rect,
        // layerEntry, removedData, addedData를 쓴다.
        LayerEntry,
        // weightPlane, removedPlane을 쓴다.
        WeightPlane,
    };

    // 기록 하나다. kind가 어느 칸을 쓰는지 정한다.
    struct Record {
        ObjectHandle component{};
        RecordKind kind = RecordKind::Rect;
        // 지금 redo 값을 쥐는가다(undo를 적용하면 참 — 기록 직후는 거짓).
        bool redoSide = false;
        TerrainChangeRecord rect;
        Array<uint16> held16{TerrainAllocator()};
        Array<uint8> held8{TerrainAllocator()};
        bool heldPlaneExists = true;
        TerrainLayerEntryRecord layerEntry;
        TerrainEditLayerData removedData;
        TerrainEditLayerData addedData;
        bool hasRemoved = false;
        bool hasAdded = false;
        TerrainWeightPlaneRecord weightPlane;
        TerrainEditLayerWeights removedPlane;
        usize bytes = 0;
    };

    // 기록 하나를 toRedoSide 쪽으로 옮긴다. component를 읽지 못하면 missing을 켜고 그 오류다(옮기지
    // 않음 — Warning은 부르는 쪽). 그 밖의 실패는 맞바꾸기·항목 적용 오류다(missing 거짓).
    Result<void> ApplyRecord(Record& record, bool toRedoSide, bool& missing) noexcept;
    // 옮긴 기록의 병합을 예약한다(실패는 Warning — 화면이 낡는다).
    void RequestMerge(const Record& record) noexcept;

    World* world_;
    ObjectHandle owner_;
    Guid terrainGuid_;
    Array<Record> records_{TerrainAllocator()};
    usize snapshotBytes_ = 0;
    // 마지막 Apply가 옮긴 기록 수다.
    usize changed_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
