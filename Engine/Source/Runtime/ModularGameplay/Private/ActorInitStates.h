#pragma once

#include "ActorClassChain.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/TypeHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Meta/TypeSchema.h>
#include <ModularGameplay/InitStateTypes.h>
#include <Object/ObjectHandle.h>
#include <World/WorldTypes.h>

namespace rocks {

class TypeRegistry;

namespace tags {
class TagDictionary;
} // namespace tags

namespace detail {

// Actor 기능 하나다.
struct FeatureRecord {
    Name name;
    // 등록만 했으면 비어 있다.
    tags::TagId state;
    ObjectHandle implementer;
};

// 등록된 감시다. 도는 쪽이 함께 쥐므로 처리기 안에서 풀어도 된다.
struct InitStateWatch {
    InitStateWatch(InitStateHandler&& function, Name featureName, tags::TagId state,
                   uint64 number) noexcept
        : handler(Move(function)), feature(featureName), required(state), serial(number) {
    }

    InitStateHandler handler;
    // 비면 모든 기능이다.
    Name feature;
    // 비면 모든 상태다.
    tags::TagId required;
    // 등록한 순번이다. 이보다 앞선 변화는 듣지 않는다.
    uint64 serial;
    // 한 Actor의 감시면 그 Actor, 클래스 감시면 null이다.
    ObjectHandle actor;
    TypeId actorClass;
    bool removed = false;
};

// 기능이나 감시가 있는 Actor 하나다.
struct FeatureActor {
    explicit FeatureActor(Allocator& allocator) noexcept : features(allocator), watches(allocator) {
    }

    bool IsEmpty() const noexcept {
        return features.IsEmpty() && watches.IsEmpty();
    }

    Array<FeatureRecord> features;
    Array<SharedPtr<InitStateWatch>> watches;
    SharedPtr<ActorClassChain> chain;
    // 기록을 만든 순번이다. 지웠다가 다시 만든 기록과 가른다.
    uint64 serial = 0;
    // 참여자를 도는 중이다(안쪽 부름은 무시한다).
    bool checkingOthers = false;
};

// 상태 순서와 Actor 기능의 상태, 감시다(Docs/Design/ModularGameplay 4장). 순서와 클래스 감시는
// 관리자와 함께 살고 Actor 기록은 World와 함께 비운다.
class ActorInitStates {
public:
    ActorInitStates(TypeRegistry& types, Allocator& allocator) noexcept;

    Result<void> OpenWorld(World& world) noexcept;
    void CloseWorld(World& world) noexcept;

    Result<void> RegisterState(tags::TagId state, InitStatePlacement placement,
                               tags::TagId relativeTo) noexcept;
    bool IsAtOrAfter(tags::TagId state, tags::TagId relative) const noexcept;

    Result<void> RegisterFeature(World& world, ObjectHandle actor, Name feature,
                                 ObjectHandle implementer) noexcept;
    Result<void> ChangeState(World& world, ObjectHandle actor, Name feature,
                             ObjectHandle implementer, tags::TagId state) noexcept;
    Result<void> RemoveImplementer(World& world, ObjectHandle actor,
                                   ObjectHandle implementer) noexcept;
    Result<void> RemoveActor(World& world, ObjectHandle actor) noexcept;

    tags::TagId StateOf(ObjectHandle actor, Name feature) const noexcept;
    bool HaveAllReached(ObjectHandle actor, tags::TagId state, Name excluding) const noexcept;
    ObjectHandle ImplementerOf(ObjectHandle actor, Name feature,
                               tags::TagId required) const noexcept;
    Result<void> CollectImplementers(ObjectHandle actor, tags::TagId required, Name excluding,
                                     Array<ObjectHandle>& out) const noexcept;

    Result<SharedPtr<InitStateWatch>> WatchActor(World& world, ObjectHandle actor, Name feature,
                                                 tags::TagId required, InitStateHandler&& handler,
                                                 bool callIfReached) noexcept;
    Result<SharedPtr<InitStateWatch>> WatchClass(TypeId actorClass, Name feature,
                                                 tags::TagId required, InitStateHandler&& handler,
                                                 bool callIfReached) noexcept;
    void Release(const SharedPtr<InitStateWatch>& watch) noexcept;

    // actor의 참여자를 돌기 시작한다. 이미 도는 중이거나 기록이 없으면 0이다. 받은 번호로 끝낸다.
    uint64 BeginCheckingOthers(ObjectHandle actor) noexcept;
    void EndCheckingOthers(ObjectHandle actor, uint64 serial) noexcept;

    Result<void> Describe(StringBuilderBase& text, const tags::TagDictionary& tags) const noexcept;

private:
    // 알릴 변화다.
    struct PendingChange {
        ObjectHandle actor;
        uint64 actorSerial = 0;
        FeatureRecord feature;
        uint64 serial = 0;
        // 있으면 이 감시만 부른다(callIfReached).
        SharedPtr<InitStateWatch> only;
    };

    struct FeatureActorKey {
        ObjectHandle actor;
        uint64 serial = 0;
    };

    // 바꿀 수 있는 Actor인지다.
    Result<void> CheckActor(World& world, ObjectHandle actor) const noexcept;
    Result<void> CheckFeature(World& world, ObjectHandle actor, Name feature,
                              ObjectHandle implementer) const noexcept;
    Result<FeatureActor*> FindOrAddActor(ObjectHandle actor) noexcept;
    Result<SharedPtr<ActorClassChain>> ClassChainOf(ObjectHandle actor) noexcept;
    void DropEmptyActor(ObjectHandle actor) noexcept;
    // 기록을 지우고 그 감시를 푼다.
    void ForgetActor(ObjectHandle actor) noexcept;
    // 지우지 않고 사라진 Actor의 기록을 버린다.
    void PruneActors() noexcept;

    // 로그·진단에 쓸 기능 이름이다. 돌려받은 lease가 사는 동안 TextOf의 글이 유효하다.
    Result<NameLease> ReadName(Name name) const noexcept;
    static StringView TextOf(const Result<NameLease>& name) noexcept;

    static FeatureRecord* FindFeature(FeatureActor& record, Name feature) noexcept;
    static const FeatureRecord* FindFeature(const FeatureActor& record, Name feature) noexcept;
    // 구현 객체가 아직 살아 있으면 그것, 아니면 null이다.
    ObjectHandle LiveImplementer(ObjectHandle implementer) const noexcept;
    bool Matches(const InitStateWatch& watch, const FeatureRecord& feature) const noexcept;
    // 기록의 기능 가운데 watch가 이미 만족한 것마다 알림을 넣는다.
    Result<void> QueueReached(const FeatureActorKey& key,
                              const SharedPtr<InitStateWatch>& watch) noexcept;

    // 큐를 돈다. 이미 도는 중이면 아무것도 하지 않는다.
    void ProcessChanges() noexcept;
    void Deliver(const PendingChange& change) noexcept;
    Result<void> CollectWatches(const PendingChange& change,
                                Array<SharedPtr<InitStateWatch>>& out) const noexcept;

    static uint32 RemapHandles(void* owner, ActorRegenerationRemap remap, void* user) noexcept;
    uint32 Remap(World& world, ActorRegenerationRemap remap, void* user) noexcept;

    TypeRegistry& types_;
    Allocator& allocator_;
    World* world_ = nullptr;
    Array<tags::TagId> order_;
    HashMap<ObjectHandle, FeatureActor> actors_;
    HashMap<TypeId, Array<SharedPtr<InitStateWatch>>> classWatches_;
    HashMap<TypeId, SharedPtr<ActorClassChain>> chains_;
    Array<PendingChange> changes_;
    // changes_에서 다음에 알릴 자리다.
    usize nextChange_ = 0;
    uint64 nextSerial_ = 1;
    // 기록이 이만큼 되면 사라진 Actor의 것을 한 번 버린다.
    usize pruneAt_;
    bool processing_ = false;
    // 순서에 없는 태그를 비교했다고 이미 알렸다.
    mutable bool unknownReported_ = false;
};

} // namespace detail
} // namespace rocks
