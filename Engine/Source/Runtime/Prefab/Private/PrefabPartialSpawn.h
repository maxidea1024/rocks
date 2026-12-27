#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabSpawn.h>
#include <World/EntityRemap.h>
#include <World/PrefabOrigins.h>

// SpawnPrefab이 원형의 일부만 만들 때(PrefabPartialSpawn)의 계획과, World에 넘기는 배치 번호다
// (Docs/Design/GameNetworking 6.59절).
namespace rocks::prefab_partial_spawn {

// 인스턴스 하나의 계획이다.
struct PartialPlan {
    explicit PartialPlan(Allocator& allocator) noexcept
        : skip(allocator), roots(allocator), rootGuids(allocator), missing(allocator) {
    }

    // PrefabGraphStage::Begin의 표지다. 뺄 것이 없으면 비어 있다.
    Array<uint8> skip;
    // 만들 루트 Actor의 노드 번호와 그 원형 Entity다. 원형 순서다.
    Array<uint32> roots;
    Array<Guid> rootGuids;

    // 만들지 않을 루트 Actor다.
    struct MissingRoot {
        Guid entity;
        // 인스턴스에서 지운 것이다. 고르지 않은 것과 달리 뒤에도 생기지 않는다.
        bool removed = false;
    };

    Array<MissingRoot> missing;
};

// partial을 archetype에 맞춰 본다. 오류: 없는 루트나 배치 번호, 커지는 순서가 아님, 루트를 하나만
// 고르지 않고 omitted를 줌, omitted가 클래스가 선언한 component를 가리킴, 지운 루트를 고름
// InvalidArgument(Error 로그), 할당 실패.
Result<void> BuildPartialPlan(const PrefabArchetype& archetype, const PrefabPartialSpawn& partial,
                              PartialPlan& out) noexcept;

// 만들지 않은 루트 Actor의 원형 Entity → 새 값을 out에 더한다. 지운 것은 빈 Guid이고 고르지 않은
// 것은 issue가 준 값이다. 그 Actor가 뒤에 와도 찾게 한다. SoftEntityId는 Actor만 가리키므로
// component는 넣지 않는다.
Result<void> AddMissingEntities(const PartialPlan& plan,
                                Result<Guid> (*issue)(void* user, Guid old) noexcept, void* user,
                                Array<EntityRemap>& out) noexcept;

// 묶음의 모든 Actor의 원형 자리와 배치 번호다. 편입 전에 다 만들고, 인스턴스마다 잘라 넘긴다.
class AdoptParts {
public:
    explicit AdoptParts(Allocator& allocator) noexcept
        : actors_(allocator), parts_(allocator), removedRoots_(allocator), starts_(allocator),
          numbers_(allocator) {
    }

    // 인스턴스 하나를 더한다. roots는 실효 루트의 노드 번호, nodes는 원형 노드 순서의 handle,
    // added는 override가 더한 노드의 handle이다. partial이 있으면 지운 루트를 거기서 받고, 없으면
    // 만들지 않은 루트가 지운 것이다. 공개한 뒤 편입하기 전에 부른다. 오류: 할당 실패, Actor를
    // 빌리지 못한 오류.
    Result<void> Add(World& world, const PrefabArchetype& archetype, Span<const uint32> roots,
                     Span<const ObjectHandle> nodes, Span<const ObjectHandle> added,
                     const PrefabPartialSpawn* partial) noexcept;

    // Add한 차례로 instance번째 것을 out에 넣는다. 다음 Add까지 유효하다.
    void Fill(usize instance, PrefabAdoption& out) const noexcept;

private:
    Result<void> AddActor(World& world, const PrefabArchetype& archetype, uint32 node,
                          Span<const ObjectHandle> nodes, Span<const ObjectHandle> added) noexcept;
    Result<void> AddPart(PrefabAdoptActor& actor, ObjectHandle component) noexcept;

    struct Start {
        usize actor = 0;
        usize part = 0;
        usize removedRoot = 0;
    };

    Array<PrefabAdoptActor> actors_;
    Array<PrefabAdoptPart> parts_;
    Array<uint32> removedRoots_;
    Array<Start> starts_;
    // Actor 하나의 component → 만들어졌는지 볼 때 쓴다.
    HashMap<ObjectHandle, uint32> numbers_;
};

} // namespace rocks::prefab_partial_spawn
