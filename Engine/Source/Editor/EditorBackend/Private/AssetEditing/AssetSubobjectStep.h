#pragma once

#include "../Transactions/ImportPins.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorBackend/AssetEditing/AssetSubobjectEdits.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectSlotHold.h>

namespace rocks {

class ObjectRegistry;
struct GraphDeferredEvent;

} // namespace rocks

namespace rocks::editor::detail {

// root(포함)와 그 아래의 살아 있는 객체를 Outer가 앞에 오는 차례로 out 끝에 붙인다. 오류: 살아
// 있지 않은 root Destroyed, 조회 오류, 할당 실패(out은 그대로다).
Result<void> CollectAssetSubtree(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 ObjectHandle root, Array<ObjectHandle>& out) noexcept;

// 에셋 패키지 안 객체의 생성과 삭제를 기록하는 구조 단계다(Docs/Design/RocksStrata/
// 63-AssetSubobjects.ko.md 63.3절). 루트마다 항목 하나이고, 없앨 때 스냅샷을 찍어 Discard하며
// 되살릴 때 같은 handle로 읽는다. World의 짝은 SubtreeRecord다. 패키지 정책 Registry는 Outer가
// Inner를 살리므로 "있음" 동안 객체를 쥐지 않는다(AS1-D4). 회수는 되살리기 직전에만 한다(AS1-D5).
// 소유 스레드 전용이고 Registry보다 먼저 부순다.
//
// 사용 예(만든 객체를 기록한다):
//   auto step = UniquePtr<AssetSubobjectStep>::TryMake(allocator, allocator, registry, access,
//                                                      AssetSubobjectStep::Kind::Create);
//   if (auto added = step.Value()->AddRoot(object, slot); !added) { ... }
//   if (auto described = step.Value()->DescribePresent(); !described) { ... }
class AssetSubobjectStep final : public StructuralStep {
public:
    // Create는 redo 쪽이 있음, Destroy는 redo 쪽이 없음이다.
    enum class Kind : uint8 {
        Create,
        Destroy
    };

    AssetSubobjectStep(Allocator& allocator, ObjectRegistry& registry,
                       const ObjectAccessContext& access, Kind kind) noexcept;

    // 지금 있는 root를 항목으로 더한다. 오류: 할당 실패.
    Result<void> AddRoot(ObjectHandle root, const AssetSubobjectSlot& slot) noexcept;

    // 있는 항목의 노드 목록과 owner를 지금 상태에서 구한다. 없어진 루트는 Warning을 남기고 이번
    // 적용에서 건너뛴다. 오류: 조회 오류, 할당 실패.
    Result<void> DescribePresent() noexcept;

    // 있는 항목을 모두 찍고 슬롯을 붙잡는다(아직 없애지 않는다). 실패하면 찍은 것을 모두 버리고 그
    // 오류다. 뒤이어 DiscardCaptured나 DropCaptured를 부른다.
    Result<void> Capture() noexcept;

    // Capture로 찍은 항목의 스냅샷이 다른 항목의 노드를 강하게 가리키는지다. 그런 항목들은 하나씩
    // 되살릴 수 없다(AS1-D2). Capture 뒤에만 부른다.
    bool HasLinkBetweenRoots() const noexcept;

    // Capture로 찍은 항목을 모두 Discard한다. 실패한 항목은 있음으로 남고 첫 오류를 준다.
    Result<void> DiscardCaptured() noexcept;

    // Capture로 찍은 것을 버린다(없애지 않고 그만둘 때).
    void DropCaptured() noexcept;

    // 없는 항목을 모두 같은 handle로 되살린다. 회수되지 않은 노드가 있으면 진행 중인 회수를 닫고
    // 먼저 회수한다. 실패한 항목은 없음으로 두고 나머지를 계속한 뒤 첫 오류를 준다.
    Result<void> RestoreAll() noexcept;

    // 없는 항목이 하나라도 있는지다.
    bool AnyAbsent() const noexcept;

    // 회수할 수 있는 때인지다(누가 객체를 빌리고 있으면 Busy — undo 전체가 쓰기 전에 멈춘다).
    Result<void> CheckApply() const noexcept override;
    Result<void> Prepare() noexcept override;
    Result<void> Apply(bool toRedoSide) noexcept override;
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    // 지금 없음인 항목의 노드면 참이다. 기록부가 그 객체를 쥐지 않아야 회수되고 되살릴 수 있다.
    bool Covers(ObjectHandle handle) const noexcept override;
    void ReleaseCoveredPins(const StructuralStep& covering) noexcept override;
    void RefreshPins(const TransactionHistory& history) noexcept override;
    // 항목마다 owner다.
    void VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept override;
    // 항목의 객체들(있음이면 기록한 뒤 안에 더한 것도)의 있음, owner의 안, 담는 목록의 쓰기다.
    // 목록을 함께 내야 목록과 객체가 같이 되돌아가거나 같이 남는다(63.4절).
    Result<void> VisitClaims(StepClaimVisitor& visitor) const noexcept override;
    // 루트·owner·import가 끝났거나 없음인 항목의 owner가 바뀌었으면 아무것도 바꾸지 않고
    // Destroyed다(붙잡은 슬롯은 옛 Outer 아래에서만 되살아난다).
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;
    usize BoxCount() const noexcept override;
    Span<const ObjectHandle> Objects() const noexcept override;
    // 만들기 기록이면 Objects(), 지우기 기록이면 비었다.
    Span<const ObjectHandle> CreatedObjects() const noexcept override;
    usize SnapshotBytes() const noexcept override;
    StructuralNativeData LastNativeData() const noexcept override;

private:
    // 루트 하나의 기록이다.
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept
            : nodes(allocator), snapshot(allocator), nativeData(allocator), imports(allocator),
              pins(allocator) {
        }

        ObjectHandle root{};
        // 루트의 Outer다.
        ObjectHandle owner{};
        // 루트를 담는 목록의 자리다. 고른 거래를 거꾸로 쓰는 쪽이 부딪힘을 볼 때 쓴다(63.4절).
        AssetSubobjectSlot slot;
        // 루트와 그 아래 객체다(Outer가 앞). 스냅샷 노드와 같은 차례다.
        Array<ObjectHandle> nodes;
        Array<uint8> snapshot;
        // 리플렉션 밖 데이터의 부가 byte다(타입 hook 짝 — 40장 40.6절).
        Array<uint8> nativeData;
        // 스냅샷의 외부 참조 대상이다(강한 것과 약한 것).
        Array<ObjectHandle> imports;
        ImportPins pins;
        ObjectSlotHold hold;
        bool present = true;
        // 있음 쪽인데 지금 루트가 없다. 적용할 때마다 다시 정한다: 다른 기록이 이번에 되살리지 못한
        // 루트를 다음 적용에서 되살릴 수 있다.
        bool lost = false;
        // Capture로 찍어 두고 아직 없애지 않았다.
        bool captured = false;
        // 마지막 Apply가 있음과 없음을 바꿨다.
        bool changed = false;
    };

    // 루트가 없는 항목을 어떻게 다루는지다. 같은 거래의 뒤 기록이 아직 되살리지 않았을 수 있으므로
    // Prepare는 잃은 것으로 정하지 않는다. Final은 쓰기 직전이나 기록할 때다.
    enum class DescribeMode : uint8 {
        Prepare,
        Final
    };

    Result<void> DescribeEntries(DescribeMode mode) noexcept;
    Result<void> Describe(Entry& entry, DescribeMode mode) noexcept;
    Result<void> CaptureEntry(Entry& entry) noexcept;
    Result<void> RestoreEntry(Entry& entry, Array<GraphDeferredEvent>& events) noexcept;
    // 되살린 root가 기록한 것과 같은 객체인지다(같은 handle, 같은 Outer).
    bool IsRestored(const Entry& entry, ObjectHandle root) const noexcept;
    // 없음 쪽 노드 가운데 아직 분류되지 않은 것이 있는지다(분류된 뒤는 HasRunningReclaim이 본다).
    bool HasUnreclaimed() const noexcept;
    // 모든 항목의 노드로 Objects() 목록을 다시 만든다. 할당에 실패하면 앞 목록을 둔다.
    Result<void> RebuildObjects() noexcept;
    static void DropSnapshot(Entry& entry) noexcept;

    Allocator& allocator_;
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    Kind kind_;
    Array<UniquePtr<Entry>> entries_;
    Array<ObjectHandle> objects_;
    StructuralNativeData lastNative_;
};

} // namespace rocks::editor::detail
