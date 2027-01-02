#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "DuplicateEntityIds.h"
#include "DuplicateEntries.h"
#include "DuplicateGraph.h"

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <World/EntityRemap.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

class TransactionHistory;

} // namespace rocks::editor

namespace rocks::editor::detail {

class ActorLabelSet;
class DuplicateInstances;

// 복제한 노드가 아니다.
inline constexpr uint32 NotCopied = NumericLimits<uint32>::Max();

// 복제할 Actor 하나다. sources_는 Level끼리 모은 차례다.
struct DuplicateSource {
    ObjectHandle actor{};
    // 받은 목록에서의 자리다.
    uint32 place = 0;
    // 함께 복제하는 묶음의 번호다(DuplicateEntry::root).
    uint32 root = 0;
    // levels_ 색인이다.
    uint32 level = 0;
    // 노드 구간이다(첫 노드가 Actor다).
    uint32 firstNode = 0;
    uint32 nodeCount = 0;
    // 소스의 Level 안 Entity Guid와 World 안 Entity ID다.
    Guid localId{};
    Guid worldId{};
    // 사본의 Level 안 Entity Guid다.
    Guid newId{};
    // 루트 component가 붙은 사본의 sources_ 색인이다(없으면 NotCopied).
    uint32 parentSource = NotCopied;
};

// 소스가 든 Level 하나와 그 소스 구간이다.
struct DuplicateLevel {
    ObjectHandle level{};
    // 레벨 인스턴스가 아니면 빈 값이다.
    Guid instance{};
    uint32 firstSource = 0;
    uint32 sourceCount = 0;
};

// 복제할 SceneComponent 하나의 부착과 자리다(소스에서 읽는다).
struct DuplicateScene {
    uint32 node = 0;
    // 사본이 붙을 부모의 노드다. NotCopied면 parent(함께 복제하는 보통 Actor 밖의 부모, 없으면
    // null)다.
    uint32 parentNode = NotCopied;
    ObjectHandle parent{};
    // parent가 함께 복제하는 prefab 인스턴스의 객체다. 그 짝에 붙인다.
    bool underInstance = false;
    // 위치가 부모를 따르지 않는다.
    bool absolute = false;
    // 소스의 부모가 복제하지 않는 component라 그 위의 부모에 World 자리를 지켜 붙인다.
    bool reparented = false;
    // offset만큼 옮길 루트다.
    bool moves = false;
    // 옮긴 뒤의 상대 위치다(moves이고 reparented가 아닐 때).
    Vec3d relativeLocation{};
    // 소스의 World 자리와 부모 사슬 깊이다(reparented일 때).
    Transform world;
    uint32 depth = 0;
};

// DuplicateActorsRecorded의 일꾼이다(Docs/Design/RocksStrata/59-ActorDuplicate.ko.md 59.4절). Plan
// → Create → Place → Finish → CollectAttached 차례로 한 번씩 부른다. Create부터 실패하면 Copies의
// null이 아닌 Actor를 부르는 쪽이 지운다. 게임 스레드 전용이고 World보다 먼저 부순다.
//
// 함께 복제하는 prefab 인스턴스(instances)는 이 일꾼이 만들지 않는다. Plan 전에 뜨고 Create 전에
// 놓아야 한다. 사본은 그 짝을 가리키고 그 짝에 붙는다. ids에는 Plan이 보통 Actor를 더하고, Create가
// 표를 읽는다. 둘 다 이 객체보다 오래 산다.
class ActorDuplicator {
public:
    ActorDuplicator(Allocator& allocator, World& world, DuplicateEntityIds& ids,
                    const DuplicateInstances& instances) noexcept;

    ActorDuplicator(const ActorDuplicator&) = delete;
    ActorDuplicator& operator=(const ActorDuplicator&) = delete;

    // 소스를 모두 읽고 노드, 부착, 옮길 자리를 정한다. World를 바꾸지 않는다.
    Result<void> Plan(Span<const DuplicateEntry> sources, const Vec3d& offset) noexcept;
    // 받은 목록 place번째 사본의 이름을 짓는다. Plan 뒤, Place 전에 모두 부른다. 오류: 이름을
    // 읽거나 짓지 못함.
    Result<void> MakeLabel(usize place, ActorLabelSet& labels) noexcept;
    // 그래프로 사본을 만들어 World에 넣는다. 등록하지 않은 상태다(World::SpawnActorDeferred와
    // 같다).
    Result<void> Create() noexcept;
    // 부착, 자리, 이름을 쓴다.
    Result<void> Place() noexcept;
    // 사본의 OnDuplicated를 부르고, 이벤트를 잇고, 부모부터 World::FinishSpawning을 부른다.
    Result<void> Finish() noexcept;
    // 다른 사본이나 사본 밖에 붙은 사본의 SceneComponent를 생성 기록에 넣을 차례로 out에 더한다.
    Result<void> CollectAttached(Array<ObjectHandle>& out) noexcept;

    // 받은 목록 차례의 사본이다. 아직 World에 넣지 않은 자리는 null이다.
    Span<const ObjectHandle> Copies() const noexcept {
        return copies_.View();
    }

    // 복제한 모든 객체의 짝을 열린 Transaction에 남긴다(59.11절). Finish 뒤에 부른다. 오류: 할당
    // 실패.
    Result<void> NoteCopies(TransactionHistory& history) const noexcept;

private:
    Result<void> GatherSources(Span<const DuplicateEntry> sources) noexcept;
    Result<void> GatherNodes() noexcept;
    Result<void> GatherScenes(const Vec3d& offset) noexcept;
    // 부모가 바뀐 component의 World 자리와, 옮길 루트의 새 상대 위치를 읽는다.
    Result<void> PlanPlace(DuplicateScene& scene, const Vec3d& offset) noexcept;

    // 저장한 그래프(graph_)에서 사본을 만들어 공개한다(held_에 쥔다).
    Result<void> Build() noexcept;
    Result<void> RemapEntityIds(ConstructionContext& transaction, uint32 level) noexcept;
    Result<void> Adopt() noexcept;

    Result<void> Attach(const DuplicateScene& scene) noexcept;
    Result<void> KeepWorldPlaces() noexcept;
    // 놓은 인스턴스를 따라 사본이 이미 offset만큼 옮겨졌는지다(scenes는 노드 → scenes_ 색인).
    bool IsCarried(const DuplicateScene& scene, Span<const uint32> scenes) const noexcept;
    // 그래프가 가리키는 바깥 객체 가운데 복제한 인스턴스의 것을 그 짝으로 바꾼다. 짝이 없으면
    // 비운다.
    void RedirectImports() noexcept;
    Result<void> MoveRoot(const DuplicateScene& scene) noexcept;
    // 사본마다 Actor, 그 component 차례로 OnDuplicated를 부른다.
    Result<void> NotifyDuplicated() noexcept;
    // 등록에 실패한 component가 없는지 본다. World는 그 component만 없애고 Actor는 남긴다.
    Result<void> CheckRegistered() const noexcept;

    // sources_ 구간의 노드다.
    Span<const ObjectHandle> CopyNodes(uint32 firstSource, uint32 sourceCount) const noexcept;

    static Result<Guid> IssueEntityId(void* user, Guid old) noexcept;
    static Result<void> AddWorldIds(void* user, Array<EntityRemap>& out) noexcept;

    Allocator& allocator_;
    World& world_;
    DuplicateEntityIds& ids_;
    const DuplicateInstances& instances_;
    Vec3d offset_{};
    Array<DuplicateLevel> levels_;
    Array<DuplicateSource> sources_;
    // 소스의 노드와 그 소스의 sources_ 색인이다.
    Array<ObjectHandle> nodes_;
    Array<uint32> nodeSources_;
    HashMap<ObjectHandle, uint32> nodeIndex_;
    // 소스 안에 있지만 저장하지 않아 뺀 객체다.
    HashSet<ObjectHandle> skipped_;
    Array<DuplicateScene> scenes_;
    // 받은 목록 차례의 소스와 새 이름이다.
    Array<ObjectHandle> ordered_;
    Array<String> labels_;

    // stage_가 빌린다.
    DuplicateGraph graph_;
    UniquePtr<ObjectGraphStage> stage_;
    // Commit한 뒤 World에 넣기 전의 사본이다(sources_ 차례).
    Array<RootRef<Object>> held_;
    // 지금 다시 매기는 Level의 (옛 Guid, 새 Guid)다(옛 값 순).
    Array<EntityRemap> ownIds_;
    // 그 Level의 사본이 쓰는 대응표다.
    Array<EntityRemap> table_;
    Array<ObjectHandle> copies_;
};

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
