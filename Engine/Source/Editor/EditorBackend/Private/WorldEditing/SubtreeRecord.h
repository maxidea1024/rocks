#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <Object/ObjectSlotHold.h>

namespace rocks {
class World;
} // namespace rocks

namespace rocks::editor::detail {

// 구조 기록의 루트 하나다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 c2). 없앨 때
// 노드 목록·Level·위치·스냅샷을 채우고, 되살리면 스냅샷과 외부 handle을 버리고 hold를 놓는다.
struct SubtreeEntry {
    explicit SubtreeEntry(Allocator& allocator) noexcept
        : nodes(allocator), snapshot(allocator), imports(allocator) {
    }

    ObjectHandle root{};
    ObjectHandle level{};
    // 없앨 때 Level actors 안 색인이다.
    uint32 position = 0;
    // CollectSubtree(root) 목록이다(스냅샷 노드·hold 순서).
    Array<ObjectHandle> nodes;
    Array<uint8> snapshot;
    Array<ObjectHandle> imports;
    ObjectSlotHold hold;
    bool present = true;
};

// Actor 생성·삭제의 구조 기록이다(17.6절 StructuralRecord의 Subtree 종류). 루트마다 항목 하나를
// 두고(삭제 한 번의 여러 Actor, Spawn은 하나) 적용이 쪽에 맞춰 모두 없애거나 되살린다. 항목별 있음
// 표시라 부분 실패 뒤 같은 방향을 다시 적용하면 남은 항목만 한다. 소유 스레드 전용이고 World보다
// 먼저 부순다(소멸자가 "없음" 쪽 hold를 놓는다 — 17.8절).
class SubtreeRecord final : public StructuralStep {
public:
    // Spawn은 redo 쪽이 있음, Destroy는 redo 쪽이 없음이다.
    enum class Kind : uint8 {
        Spawn,
        Destroy
    };

    SubtreeRecord(Allocator& allocator, World& world, Kind kind) noexcept;

    // 지금 있는 Actor root를 항목으로 더한다(노드 목록은 DescribePresent·RemoveAll이 구한다). 오류:
    // 할당 실패.
    Result<void> AddRoot(ObjectHandle root) noexcept;

    // 있는 항목의 노드 목록·Level·위치를 지금 상태에서 구하고 통지·덮개 목록을 다시 만든다(Spawn
    // 기록). 오류: CollectSubtree·GetActorLevel의 오류, 할당 실패.
    Result<void> DescribePresent() noexcept;

    // 있는 항목을 모두 없앤다(17.3절 3–5단계 — Detach 뒤 없는 항목이 있으면 Reclaim). 적용(undo·
    // redo)이 쓴다.
    Result<void> RemoveAll() noexcept;

    // 3·4단계와 정리다: 모두 스냅샷 → 모두 DestroyActor(root, hold) → Settle. 스냅샷 실패는
    // 아무것도 바꾸지 않고 그 오류다. 파괴 요청 실패는 그 항목만 있음으로 남기고 첫 오류다(나머지는
    // 없앤다). 삭제 진입점은 이것 뒤 RecordStructural(같은 Transaction 끊기 기록의 고정을 놓는다)
    // 뒤에 Reclaim한다 — 고정이 회수를 막지 않게.
    Result<void> Detach() noexcept;

    // 5단계 회수다: 동기 Collect로 없앤 항목의 슬롯을 붙잡는다. 회수되지 않은 노드는 Warning(회수
    // 대기 — 되살리기 전에 다시 수집한다).
    void Reclaim() noexcept;

    // 없는 항목을 (Level, 위치) 오름차순으로 모두 되살린다(RestoreActor). 회수 대기 노드가 있으면
    // 먼저 Collect한다. 실패하면 거기서 멈추고 그 오류다(되살린 항목은 있음으로 남는다).
    Result<void> RestoreAll() noexcept;

    // 있는·없는 항목이 하나라도 있는지다(진입점이 부분 실패 뒤에도 기록할지 본다).
    bool AnyPresent() const noexcept;
    bool AnyAbsent() const noexcept;

    Result<void> CheckApply() const noexcept override;
    Result<void> Apply(bool toRedoSide) noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;
    usize BoxCount() const noexcept override;
    Span<const ObjectHandle> Objects() const noexcept override;
    bool ObjectsPresent() const noexcept override;
    usize SnapshotBytes() const noexcept override;

private:
    // entry의 노드 목록·Level·위치를 지금 상태에서 구한다.
    Result<void> Describe(SubtreeEntry& entry) noexcept;
    // entry를 17.5절 설정으로 찍는다.
    Result<void> Snapshot(SubtreeEntry& entry) noexcept;
    // 모든 항목 노드로 통지 목록과 정렬한 덮개 목록을 다시 만든다.
    Result<void> RebuildObjects() noexcept;

    Allocator& allocator_;
    World& world_;
    Kind kind_;
    Array<UniquePtr<SubtreeEntry>> entries_;
    // 모든 항목의 노드(항목 순)와 그 정렬 사본(Covers)이다.
    Array<ObjectHandle> objects_;
    Array<ObjectHandle> covered_;
};

} // namespace rocks::editor::detail
