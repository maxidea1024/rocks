#pragma once

#include "AttachRecord.h"
#include "LateEventBindings.h"
#include "PlacedPrefabLookup.h"
#include "PlacedPrefabSnapshot.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <Object/InstancedStruct.h>
#include <Object/ObjectSlotHold.h>
#include <Prefab/PrefabSpawn.h>

namespace rocks::editor::detail {

// 기록 안의 인스턴스 하나다.
struct PlacedPrefabEntry {
    explicit PlacedPrefabEntry(Allocator& allocator) noexcept
        : nodes(allocator), removed(allocator), snapshot(allocator) {
    }

    // 없는 동안 쥔 것이다.
    enum class Stored : uint8 {
        // 있거나, 없애려 할 때 이미 없었다.
        Nothing,
        // 추적 인스턴스다(removed, snapshot, hold).
        Instance,
        // 펼치지 못해 보관하던 배치다(kept).
        Kept
    };

    PlacedPrefabTarget target;
    // 마지막으로 본 객체다. 있는 동안에도 덮개와 알림에 쓴다.
    Array<ObjectHandle> nodes;
    PrefabRemovedInstance removed;
    PlacedPrefabSnapshot snapshot;
    InstancedStruct<> kept;
    ObjectSlotHold hold;
    Stored stored = Stored::Nothing;
    bool present = true;
    // 마지막 Apply가 있음과 없음을 바꿨다.
    bool changed = false;
};

// 레벨에 놓은 prefab 인스턴스들을 없애고 같은 handle로 되살리는 기록이다(Docs/Design/Prefab/
// 38-Pf10Stages.ko.md 16.45.17절). 편집 한 번에 단계 하나이고 항목이 여럿이다. 놓기와 지우기는 같은
// 기록의 반대 방향이다.
//
// 항목은 적용할 때마다 열쇠로 다시 찾는다. 다시 펼쳐 id가 바뀌었거나, 펼치지 못하던 배치가 그 사이
// 펼쳐졌거나(그 반대도) 지금 모양대로 없앤다. 소유 스레드 전용이고 World의 prefab 서비스보다 먼저
// 부순다.
class PlacedPrefabRecord final : public StructuralStep {
public:
    // Place는 redo 쪽이 있음, Remove는 redo 쪽이 없음이다.
    enum class Kind : uint8 {
        Place,
        Remove
    };

    PlacedPrefabRecord(Allocator& allocator, World& world, const PlacedPrefabServices& services,
                       Kind kind) noexcept;

    // 지금 있는 인스턴스를 항목으로 더한다. 오류: 할당 실패.
    Result<void> Add(const PlacedPrefabTarget& target) noexcept;

    // 지우기 전에 인스턴스에서 뗀 바깥 객체의 부착이다. 없애기는 뗀 상태로, 되살리기는 붙은 상태로
    // 옮긴다.
    AttachRecord& Attachments() noexcept {
        return attach_;
    }

    // 삭제 한 번의 다른 기록과 나눠 쥘 이벤트 연결이다(LateEventBindings.h). 이 기록이 먼저
    // 되살리며 남긴다.
    void ShareLateEvents(const SharedPtr<LateEventBindings>& events) noexcept {
        lateEvents_ = events;
    }

    // 기록하지 않을 놓기를 취소한다. 항목의 인스턴스를 찍지 않고 모두 없앤 뒤 정리한다. 놓지 못한
    // 항목은 건너뛴다.
    void Discard() noexcept;

    // 있는 항목을 모두 찍은 뒤 없애고 정리한다. 찍지 못하면 아무것도 바꾸지 않고 그 오류다. 없애지
    // 못한 항목은 있음으로 남기고 나머지를 없앤 뒤 첫 오류다. 회수는 Finish다.
    Result<void> RemoveAll() noexcept;

    // 없는 항목을 같은 handle로 모두 되살린다. 실패한 항목은 없음으로 두고 나머지를 되살린 뒤 첫
    // 오류다(같은 방향을 다시 적용하면 남은 것만 한다). 기록하지 못한 단계를 되돌릴 때는 먼저
    // TransactionHistory::ReleaseCoveredPins를 부른다.
    Result<void> RestoreAll() noexcept;

    Result<void> CheckApply() const noexcept override;
    // 있는 항목의 노드 목록을 다시 만든다. 지금 없는 인스턴스는 오류가 아니다. 한 Transaction에서
    // 놓고 지웠으면 앞 단계가 아직 되살리지 않았다.
    Result<void> Prepare() noexcept override;
    Result<void> Apply(bool toRedoSide) noexcept override;
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    void Finish() noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;
    void ReleaseCoveredPins(const StructuralStep& covering) noexcept override;
    void RefreshPins(const TransactionHistory& history) noexcept override;
    // Level이 끝났거나, 없는 항목의 Level이 새 객체로 바뀌었으면 Destroyed다. 끝난 import는 비운다.
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;
    usize BoxCount() const noexcept override;
    Span<const ObjectHandle> Objects() const noexcept override;
    Span<const ObjectHandle> CreatedObjects() const noexcept override;
    usize SnapshotBytes() const noexcept override;
    StructuralNativeData LastNativeData() const noexcept override;
    void VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept override;
    // 노드의 있음과 배치의 자리(Level, 배치 열쇠)를 쓰고 Level에 기댄다. 펼치지 못한 배치는 객체가
    // 없어 배치의 자리로만 부딪힘을 본다. 떼었다 붙이는 바깥 부착의 자리도 낸다.
    Result<void> VisitClaims(StepClaimVisitor& visitor) const noexcept override;

private:
    // entry의 노드 목록을 지금 상태로 만든다(추적 인스턴스가 없으면 비운다).
    Result<void> Describe(PlacedPrefabEntry& entry) noexcept;
    Result<void> RebuildObjects() noexcept;
    // 추적 인스턴스면 찍는다.
    Result<void> Capture(PlacedPrefabEntry& entry) noexcept;
    Result<void> Remove(PlacedPrefabEntry& entry) noexcept;
    Result<void> Restore(PlacedPrefabEntry& entry, Array<GraphDeferredEvent>& events) noexcept;
    Result<void> RestoreInstance(PlacedPrefabEntry& entry,
                                 Array<GraphDeferredEvent>& events) noexcept;
    // 없는 동안 쥔 것을 버리고 슬롯 잡기를 놓는다.
    static void Forget(PlacedPrefabEntry& entry) noexcept;

    Allocator& allocator_;
    World& world_;
    PlacedPrefabServices services_;
    Kind kind_;
    AttachRecord attach_;
    Array<UniquePtr<PlacedPrefabEntry>> entries_;
    // 모든 항목의 노드와 그 정렬 사본(Covers)이다.
    Array<ObjectHandle> objects_;
    Array<ObjectHandle> covered_;
    StructuralNativeData lastNative_;
    // 혼자 하는 기록이면 비었다.
    SharedPtr<LateEventBindings> lateEvents_;
    // 없앤 뒤 아직 회수하지 않았다.
    bool reclaimDue_ = false;
};

// 기록하지 않고 targets를 없애고 그 레벨의 패키지를 dirty로 둔다. 이미 없는 것은 건너뛴다. 정리와
// 회수는 World의 다음 정리가 한다. 알림(NoteUnrecorded)은 부르는 쪽이 한다. 오류:
// PrefabWorld::RemoveInstance, PrefabLevelPlacements::TakeKept의 오류(앞의 것은 없앤 채다).
Result<void> RemovePlacedUnrecorded(TransactionHistory& history, World& world,
                                    Span<const PlacedPrefabTarget> targets) noexcept;

} // namespace rocks::editor::detail
