#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include "../Transactions/ImportPins.h"
#include "AttachRecord.h"
#include "LateEventBindings.h"
#include "RootLinks.h"
#include "SnapshotImports.h"
#include "SnapshotParts.h"

#include <EditorBackend/Transactions/StructuralStep.h>
#include <Object/ObjectRefs.h>
#include <Object/ObjectSlotHold.h>
#include <World/WorldTypes.h>

namespace rocks {
class TypeRegistry;
class World;
} // namespace rocks

namespace rocks::editor::detail {

// type이 World 장부 형(Actor·Component·Level 또는 그 파생 — World API로만 만들고 지운다)인지다
// (Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.13절 — 일반 하위 객체 기록이 받지 않는 형).
// 등록되지 않은 형이면 그 조회 오류다.
Result<bool> IsWorldLedgerType(World& world, TypeId type) noexcept;
// 위와 같고 타입 등록부만 본다(World 없는 에셋 편집).
Result<bool> IsWorldLedgerType(TypeRegistry& types, TypeId type) noexcept;

// object의 형이 World 장부 형인지다(형을 읽지 못하면 그 오류).
Result<bool> IsWorldLedgerObject(World& world, ObjectHandle object) noexcept;

// world의 Registry를 동기 회수한다(RegistryCollect.h).
void CollectNow(World& world, const char* what) noexcept;

// start(포함)부터 Outer 사슬이 파괴 대기 아닌 이 World Actor에 닿는지 본다(40장 40.13절 1 — 일반
// 하위 객체의 자리, 기록의 있음 고정·되살리기도 쓴다). 사슬의 객체는 모두 살아 있어야 하고 사슬의
// Component는 파괴 대기가 아니어야 한다. 조회 오류는 그 오류, 살아 있지 않은 객체·파괴 대기
// Actor·Component·Actor에 닿지 않는 사슬은 InvalidArgument다.
Result<void> CheckSubobjectPlace(World& world, ObjectHandle start) noexcept;

// 구조 기록의 루트 하나다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절 c2). 없앨 때
// 노드 목록·Level·위치·스냅샷을 채우고 강한 import를 고정한다. 되살리면 스냅샷·외부 handle·고정을
// 버리고 hold를 놓는다.
struct SubtreeEntry {
    explicit SubtreeEntry(Allocator& allocator) noexcept
        : nodes(allocator), snapshot(allocator), nativeData(allocator), imports(allocator),
          pins(allocator), orders(allocator) {
    }

    ObjectHandle root{};
    // Actor 루트면 Level, Component 루트면 소유 Actor, 일반 하위 객체 루트면 Outer다.
    ObjectHandle owner{};
    // 없앨 때 owner 목록(Level actors·Actor components) 안 색인이다(일반 하위 객체는 0 — 순서는
    // Registry 이름 순이다).
    uint32 position = 0;
    // CollectSubtree(root) 목록이다(스냅샷 노드·hold 순서).
    Array<ObjectHandle> nodes;
    Array<uint8> snapshot;
    // 리플렉션 밖 데이터의 부가 byte 블록이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.6절
    // NP1 — 형 hook 짝, nodes 순서. hook 있는 노드가 없으면 비었다).
    Array<uint8> nativeData;
    SnapshotImports imports;
    // "없음" 동안 쥐는 강한 import와 그 고정이다(17.11절 c2 리뷰 — 다른 구조 단계가 덮는 것은
    // 기록부가 놓게 한다).
    ImportPins pins;
    // 자식이 둘 이상인 노드의 자식 순서다(되살리기는 노드 순서로 다시 링크한다 — 되살린 뒤
    // 맞춘다).
    ChildOrders orders;
    // 일반 하위 객체 루트의 있음 고정이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.13절 3 —
    // World 장부가 살리지 않으므로 "있음" 동안 기록이 쥔다. UE 트랜잭션 버퍼가 기록한 객체를 쥐는
    // 몫). Actor·Component 루트는 비었다.
    RootRef<Object> presentPin;
    ObjectSlotHold hold;
    // 없앨 때 Actor 루트가 편집기에서 숨겨져 있었다(Docs/Design/RocksStrata 44장 STD272). 저장하지
    // 않는 값이라 스냅샷에 없어 따로 쥔다 — UE는 같은 객체를 되살려 숨김이 남는다.
    bool hiddenInEditor = false;
    bool present = true;
    // 있음 쪽인데 지금 루트가 없다(낡은 handle·파괴 요청 — 17.11절 c2 재검토). 쓰기 직전·기록
    // 때(Describe Final)마다 다시 정하고 그 적용에서 건너뛴다. 다른 기록이 이번에 되살리지 못한
    // 루트를 다음 적용에서 되살릴 수 있다.
    bool lost = false;
    // 마지막 Apply가 있음·없음을 바꿨다(통지 목록).
    bool changed = false;
};

// Actor·Component·일반 하위 객체 생성·삭제의 구조 기록이다(17.6절 StructuralRecord의 Subtree 종류,
// 17.11절 c3, 일반 하위 객체는 40장 40.13절).
// 루트마다 항목 하나를 두고(삭제 한 번의 여러 루트, 생성은 하나) 적용이 쪽에 맞춰 모두 없애거나
// 되살린다. 항목별 있음 표시라 같은 방향을 다시 적용하면 남은 항목만 한다(StructuralStep 계약). 한
// 기록은 한 종류의 루트만 담는다. 삭제의 부착 변경(떼기·승격)은 안의 부착 기록이 쥔다 — 없애기는
// 부착을 뒤 상태로 옮긴 뒤 없애고, 되살리기는 되살린 뒤 전 상태로 옮긴다. 소유 스레드 전용이고
// World보다 먼저 부순다(소멸자가 "없음" 쪽 hold·고정을 놓는다 — 17.8절).
class SubtreeRecord final : public StructuralStep {
public:
    // Spawn은 redo 쪽이 있음, Destroy는 redo 쪽이 없음이다.
    enum class Kind : uint8 {
        Spawn,
        Destroy
    };

    // 루트 종류다. Subobject는 World 장부 밖 Inner다(Actor·Component·Level이 아닌 형 — 40.13절):
    // Registry Discard로 없애고 LoadObjectGraph로 되살리며 "있음" 동안 루트를 쥔다. LevelScript는
    // Level의 레벨 스크립트 Actor다. Actor와 같되 World의 전용 짝(DestroyLevelScript·
    // RestoreLevelScript)이 없애고 되살리며 Level의 levelScript를 함께 바꾼다(LevelScript 11.10절).
    enum class Roots : uint8 {
        Actor,
        LevelScript,
        Component,
        Subobject
    };

    SubtreeRecord(Allocator& allocator, World& world, Kind kind, Roots roots) noexcept;

    // 삭제의 부착 변경을 쥐는 기록이다(진입점이 떼기·승격을 여기에 기록하며 한다).
    AttachRecord& Attachments() noexcept {
        return attach_;
    }

    // 삭제 한 번의 다른 기록과 나눠 쥘 이벤트 연결이다(LateEventBindings.h). 이 기록이 나중에
    // 되살리며 잇는다.
    void ShareLateEvents(const SharedPtr<LateEventBindings>& events) noexcept {
        lateEvents_ = events;
    }

    // 지금 있는 루트(Actor 또는 Component)를 항목으로 더한다(노드 목록은
    // DescribePresent·RemoveAll이 구한다). 오류: 할당 실패.
    Result<void> AddRoot(ObjectHandle root) noexcept;

    // 있는 항목의 노드 목록·Level·위치를 지금 상태에서 구하고 통지·덮개 목록을 다시 만든다(Spawn
    // 기록). 오류: CollectSubtree·GetActorLevel의 오류, 할당 실패.
    Result<void> DescribePresent() noexcept;

    // 있는 루트들 사이의 강한 참조를 undo가 끊을 수 있는지 본다(DescribePresent 뒤 — Docs/Design/
    // RocksStrata/59-ActorDuplicate.ko.md STD429). 루트가 하나면 볼 것이 없다. 오류는
    // RootLinks::Check와 같다.
    Result<void> CheckRootLinks() noexcept;

    // 3·4단계와 정리다: 부착을 뒤 상태로 옮기고 → 있는 항목을 모두 스냅샷(강한 import 고정·자식
    // 순서) → 모두 DestroyActor·DestroyComponent(root, hold)·DiscardSubobject → Settle. 노드
    // 목록·스냅샷 실패는
    // 부착을 전 상태로 되돌리고(아무것도 바꾸지 않는다) 그 오류다. 파괴 요청 실패는 그 항목만
    // 있음으로 남기고 첫 오류다(나머지는 없앤다). 회수(5단계)는 Finish다 — 기록부가 덮인 고정을
    // 놓은 뒤라야 회수된다(삭제 진입점은 RecordStructural이 부른다).
    Result<void> Detach() noexcept;

    // 없는 항목을 (owner, 위치) 오름차순으로 모두 되살리고(RestoreActor·RestoreComponent·
    // RestoreSubobject) 부착을 전 상태로 옮긴다. 회수 대기 노드가 있으면 진행 중 증분 cycle을 닫고
    // 먼저 Collect한다. 실패한 항목은 없음으로 두고 같은 owner의 뒤 항목도 건너뛴 뒤(위치 색인이
    // 어긋난다 — 일반 하위 객체는 건너뛰지 않는다) 다른 owner를 계속하고 첫 오류다. native 편집
    // 데이터는 로드 뒤·등록 전에 읽고(WorldRestoreLoaded — 40.6절 3), 그 실패는 항목 실패가 아니라
    // LastNativeData로 센다. 모두 되살린 뒤 끊어 둔 루트 사이 강한 참조와 이벤트 연결을 잇는다.
    Result<void> RestoreAll() noexcept;

    // 있는·없는 항목이 하나라도 있는지다(진입점이 부분 실패 뒤에도 기록할지 본다). 있음 쪽은
    // 잃은 항목(lost)도 센다.
    bool AnyPresent() const noexcept;
    bool AnyAbsent() const noexcept;

    // CheckSettle·CheckCollectSafepoint다(쓰기 전에 Tick·hook·Borrow·생성 안 Busy — 증분 cycle은
    // 회수 전에 닫는다).
    Result<void> CheckApply() const noexcept override;
    // 있는 항목의 부분 트리를 다시 구한다(통지 목록 확보의 크기).
    Result<void> Prepare() noexcept override;
    Result<void> Apply(bool toRedoSide) noexcept override;
    usize AppendChanged(Array<ObjectHandle>& revived,
                        Array<ObjectHandle>& removed) const noexcept override;
    // 5단계 회수다: 없앤 뒤면 동기 Collect로 슬롯을 붙잡는다. 회수되지 않은 노드는 Warning(회수
    // 대기 — 되살리기 전에 다시 수집한다).
    void Finish() noexcept override;
    bool Covers(ObjectHandle handle) const noexcept override;
    // covering이 덮는 import 고정을 놓는다. 일반 하위 객체 루트를 covering이 덮으면 있음 고정을
    // 지금 상태에 맞춘다(40.13절 3 — 다른 단계가 없앴으면 놓고 되살렸으면 다시 쥔다).
    void ReleaseCoveredPins(const StructuralStep& covering) noexcept override;
    // 없는 항목의 강한 import를 history가 덮지 않는 것만 다시 고정하고, 있는 일반 하위 객체 항목의
    // 있음 고정을 지금 상태에 맞춘다.
    void RefreshPins(const TransactionHistory& history) noexcept override;
    // 항목의 root·owner·imports·고정 대상·자식 순서, 있음 쪽 노드(ended는 뺀다), 안의 부착
    // 기록을 바꾸고 덮개 목록을 다시 만든 뒤 고정(import·있음)을 놓는다(15장 15.13절 4 — 기록부가
    // RefreshAllPins로 다시 잡는다). 되살리거나 없앨 수 없게 된 항목(IsDropped)은 뺀다. 끝난
    // import는 그 참조만 비운다. Actor 루트의 Level이 끝났거나 바뀌었으면 아무것도 바꾸지 않고
    // Destroyed다. 덮개 목록 할당 실패는 그 오류다(handle은 이미 바뀌었다 — 기록부가 비운다).
    Result<bool> RemapObjects(const ObjectRemapTable& table) noexcept override;
    // 뺄 항목의 노드를 낸다.
    Result<void> CollectDropped(const ObjectRemapTable& table,
                                Array<ObjectHandle>& out) const noexcept override;
    bool HasEffect() const noexcept override {
        return !entries_.IsEmpty() || !attach_.IsEmpty();
    }

    usize BoxCount() const noexcept override;
    Span<const ObjectHandle> Objects() const noexcept override;
    // Spawn 기록이면 Objects(), 삭제 기록이면 비었다.
    Span<const ObjectHandle> CreatedObjects() const noexcept override;
    usize SnapshotBytes() const noexcept override;
    StructuralNativeData LastNativeData() const noexcept override;
    // 항목마다 owner(Actor 루트는 Level, Component 루트는 소유 Actor — 지운 뒤에도 산다)와 안의
    // 부착 기록의 기준이다(19장 19.3절).
    void VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept override;
    // 노드의 있음을 쓰고 owner에 기댄다. 안의 부착 기록의 자리도 낸다.
    Result<void> VisitClaims(StepClaimVisitor& visitor) const noexcept override;

private:
    // Describe가 루트가 없는 항목을 어떻게 다루는지다. Prepare는 적용 앞 준비라 같은 Transaction의
    // 앞 단계(같은 루트를 지운 삭제 기록 등)가 아직 되살리지 않았을 수 있다 — 노드 없이 두고 lost로
    // 표시하지 않는다(쓰기 때 다시 구한다). Final은 쓰기 직전·기록 때라 그때 없으면 기록 밖에서
    // 없어진 것이다.
    enum class DescribeMode : uint8 {
        Prepare,
        Final
    };

    // table을 따르면 더는 없애거나 되살릴 수 없는 항목인지다. 루트나 owner가 끝났거나, 없음 쪽
    // 항목의 owner가 새 객체로 바뀌었다(붙잡은 슬롯은 (Outer, 이름)으로 맞추므로 새 Outer 아래에서
    // 같은 handle로 되살릴 수 없다).
    static bool IsDropped(const SubtreeEntry& entry, const ObjectRemapTable& table) noexcept;
    // entry의 루트가 지금 World에 있고 파괴 대기가 아닌지다.
    bool IsRootLive(const SubtreeEntry& entry) const noexcept;
    // 있는 항목을 mode로 다시 구하고 통지·덮개 목록을 새로 만든다.
    Result<void> DescribeEntries(DescribeMode mode) noexcept;
    // entry의 노드 목록·Level·위치를 지금 상태에서 구한다. 루트가 없으면 Final은 lost로 표시하고
    // (Warning) Prepare는 노드를 비운 채 두며, 둘 다 성공이다. 일반 하위 객체는 자리(Outer 사슬의
    // Actor)가 없어져도 없는 것으로 본다. 있음 고정을 쥐지 못하면 그 오류다.
    Result<void> Describe(SubtreeEntry& entry, DescribeMode mode) noexcept;
    // entry를 17.5절 설정으로 찍는다(리플렉션 graph 뒤 부가 byte 블록 — 40.6절 3).
    Result<void> Snapshot(SubtreeEntry& entry) noexcept;
    // 있는 항목의 노드를 루트 번호와 함께 handle 순으로 모은다(루트 번호는 entries_ 색인).
    Result<void> CollectRootNodes(Array<RootNode>& out) const noexcept;
    // 스냅샷이 다른 항목의 노드를 강하게 가리키면(만든 루트들) 그 참조를 끊고 다시 찍는다. 끊을 수
    // 없으면 Warning을 남기고 그대로 둔다(redo가 그 항목을 되살리지 못할 수 있다).
    void CutRootLinks() noexcept;
    // 스냅샷·import·고정·자식 순서를 버린다.
    static void DropSnapshot(SubtreeEntry& entry) noexcept;
    // 모든 항목 노드로 통지 목록과 정렬한 덮개 목록을 새로 만들어 맞바꾼다(할당 실패면 옛 목록을
    // 둔다).
    Result<void> RebuildObjects() noexcept;
    // 일반 하위 객체 항목의 있음 고정을 맞춘다: 있음 쪽이고 lost가 아니며 루트의 자리가 살아
    // 있으면(CheckSubobjectPlace) 쥐고, 아니면 놓는다. 쥐지 못하면 그 오류다(호출자가 정한다 —
    // 기록·준비는 실패로, 고정 다시 잡기는 Warning으로). 다른 루트 종류는 무동작 성공이다.
    Result<void> SyncPresentPin(SubtreeEntry& entry) noexcept;
    // SyncPresentPin을 부르고 실패를 Warning으로 남긴다(고정 다시 잡기 — 반환값이 없는 경로).
    void SyncPresentPinOrWarn(SubtreeEntry& entry) noexcept;
    // 일반 하위 객체 항목을 없앤다(HoldSlots(부분 트리) → Registry Discard → 있음 고정 놓기).
    Result<void> DiscardSubobject(SubtreeEntry& entry) noexcept;
    // 일반 하위 객체 항목을 스냅샷에서 되살린다(LoadObjectGraph — owner 아래, hold 슬롯). owner의
    // 자리가 없어졌으면(CheckSubobjectPlace) 로드하지 않고 그 오류다. 되살린 루트가 hold에 없거나
    // Outer가 owner가 아니거나 장부 형 노드가 끼면 로드한 것을 Discard하고 InvalidArgument다.
    // loaded는 검사 뒤 한 번 부른다.
    Result<RootRef<Object>> RestoreSubobject(SubtreeEntry& entry, Span<const ObjectHandle> imports,
                                             const WorldRestoreLoaded& loaded) noexcept;

    // 루트가 Level actors에 놓인 Actor인지다(레벨 스크립트 포함).
    bool HasActorRoots() const noexcept {
        return roots_ == Roots::Actor || roots_ == Roots::LevelScript;
    }

    // 로그의 루트 이름이다("Actor"·"Level script"·"Component"·"Subobject").
    StringView RootNoun() const noexcept;

    Allocator& allocator_;
    World& world_;
    Kind kind_;
    Roots roots_;
    AttachRecord attach_;
    // 없음 동안 끊어 둔 루트 사이 강한 참조다(생성 기록만 — 삭제는 값 단계가 기록한다).
    RootLinks links_;
    Array<UniquePtr<SubtreeEntry>> entries_;
    // 모든 항목의 노드(항목 순)와 그 정렬 사본(Covers)이다.
    Array<ObjectHandle> objects_;
    Array<ObjectHandle> covered_;
    // 마지막 RestoreAll의 native 편집 데이터 결과다(40.6절 3 — Apply·RestoreAll이 처음에 비운다).
    StructuralNativeData lastNative_;
    // 혼자 하는 기록이면 비었다.
    SharedPtr<LateEventBindings> lateEvents_;
    // Detach가 없앤 뒤 아직 회수(Finish)하지 않았다.
    bool reclaimDue_ = false;
};

} // namespace rocks::editor::detail
