#pragma once

#include "../../Prefab/Tests/PrefabExpandTestScene.h"
#include "../Private/NetPrefabSource.h"
#include "NetWorldLevelTestSupport.h"

#include <Core/Containers/HashMap.h>

// 서버와 클라이언트가 같은 prefab을 저마다 읽어 쓰는 시험
// 도구다(Docs/Design/GameNetworking 6.59절).
namespace rocks::net::test {

// 한쪽 World가 읽은 prefab들이다. 이름과 타입의 표가 World마다 다르므로 원형도 따로 만든다.
class PrefabShelf final : public NetPrefabSource {
public:
    PrefabShelf(World& world, TypeRegistry& types, NamePool& names, Allocator& objects) noexcept;

    Result<SharedPtr<const PrefabArchetype>> Find(const Guid& prefab) noexcept override;

    PrefabWorld* Prefabs() const noexcept override {
        return prefabs_.Get();
    }

    // inputs의 첫 에셋을 해석해 놓는다. inputs는 비운다.
    void Put(Allocator& allocator, Array<UniquePtr<PrefabArchetypeInput>>& inputs) noexcept;
    // 놓은 것을 Find가 error로 답하게 한다. None이면 원형을 준다. 놓지 않은 것은 NotFound다.
    void Answer(const Guid& prefab, ErrorCode error) noexcept;

    // 놓은 원형이다. 없으면 null이다.
    SharedPtr<const PrefabArchetype> Get(const Guid& prefab) const noexcept;

    // Find를 부른 횟수다.
    uint32 asked = 0;

private:
    struct Entry {
        SharedPtr<const PrefabArchetype> archetype;
        ErrorCode error = ErrorCode::None;
    };

    TypeRegistry& types_;
    NamePool& names_;
    PrefabArchetypeCache cache_;
    UniquePtr<PrefabWorld> prefabs_;
    HashMap<Guid, Entry> entries_;
};

// prefab을 짓는 World다. 두 World보다 오래 산다.
struct PrefabAuthor {
    PrefabAuthor() noexcept;

    // 복제하는 T다.
    template <typename T>
    ObjectHandle Author(bool replicated = true) noexcept {
        const ObjectHandle actor = scene.Author<T>();
        Flag(actor, replicated);
        return actor;
    }

    void Flag(ObjectHandle actor, bool replicated) noexcept;

    // 루트를 원형에서의 차례(NodeGuid 순)로 늘어놓는다. 그러면 만든 Actor의 차례도 이것과 같다.
    void Sort(Span<ObjectHandle> roots) noexcept;

    World& Source() noexcept {
        return *scene.source;
    }

    prefab_expand_test_support::ExpandScene scene;
};

// 두 World가 같은 prefab을 갖고 연결 하나로 이어진 것이다.
struct PrefabLink : PrefabAuthor, PlacementLink {
    explicit PrefabLink(bool playing = true, const NetServerReplicationDesc& desc = {},
                        Span<const WorldSubsystemType> subsystems = {}) noexcept;

    enum class Sides : uint8 {
        Both,
        Server,
        Client
    };

    // 짓는 World의 roots를 shelf에 prefab으로 놓는다. 몇 번을 놓아도 노드의 ID가 같다.
    void Fill(PrefabShelf& shelf, const Guid& prefab, Span<const ObjectHandle> roots) noexcept;
    // 짓는 World의 roots를 prefab으로 만들어 놓는다. 앞의 것이 있으면 바꾼다.
    void Publish(const Guid& prefab, Span<const ObjectHandle> roots,
                 Sides sides = Sides::Both) noexcept;

    // innerRoots로 만든 inner를 transform에 instance로 중첩한 prefab을 두 쪽에 놓는다.
    void PublishNested(const Guid& prefab, Span<const ObjectHandle> roots, const Guid& instance,
                       const Guid& inner, Span<const ObjectHandle> innerRoots,
                       const Transform& transform) noexcept;

    // 서버에서 prefab을 만든다. actors는 만든 루트의 차례다.
    Result<PrefabSpawnResult> TrySpawn(const Guid& prefab, SpawnPrefabParams params = {}) noexcept;
    // 루트 하나인 prefab이다.
    ObjectHandle SpawnOne(const Guid& prefab, SpawnPrefabParams params = {}) noexcept;

    // 서버가 상태를 보내는 component인지다.
    bool IsSent(ObjectHandle component) noexcept;

    // 받은 Actor가 서버와 같은 component를 같은 배치 번호로 갖는지다. 뒤에 더한 것은 수만 본다.
    bool HasSameParts(ObjectHandle actor) noexcept;

    PrefabShelf serverShelf;
    PrefabShelf clientShelf;
};

// 짓는 World의 PlacedActor 셋이다. 뒤의 것이 앞의 것의 arm에 붙어 있다. 만든 것의 차례도 같다.
inline constexpr uint32 ConvoySize = 3;
inline constexpr Guid Convoy{0x4e505245'46414200ull, 1};

struct ConvoyRoots {
    ObjectHandle actors[ConvoySize];

    Span<const ObjectHandle> View() const noexcept {
        return Span<const ObjectHandle>(actors);
    }
};

// 지어서 두 쪽에 놓는다.
ConvoyRoots PublishConvoy(PrefabLink& link, bool replicated = true,
                          const Guid& prefab = Convoy) noexcept;

// 복제 표지와 관계없이 센 component의 수다.
usize ComponentCountOf(World& world, ObjectHandle actor) noexcept;
ObjectHandle ComponentAt(World& world, ObjectHandle actor, usize index) noexcept;

} // namespace rocks::net::test
