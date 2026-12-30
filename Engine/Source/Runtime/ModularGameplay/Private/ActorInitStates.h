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
    // 만든 순번이다. 지웠다가 다시 만든 기능과 가른다.
    uint64 serial = 0;
    // announced를 센 알림 묶음과 그 묶음에서 알린 횟수다.
    uint64 announcedRun = 0;
    uint32 announced = 0;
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
    // 상태가 바뀐 횟수다.
    uint64 changeCount = 0;
    // 참여자를 도는 중이다. 안쪽 부름은 checkAgain만 세우고, 도는 쪽이 끝에 다시 돈다.
    bool checkingOthers = false;
    bool checkAgain = false;
    uint32 checkPasses = 0;
    // 이번 바퀴를 시작할 때의 changeCount다.
    uint64 checkedChanges = 0;
};

// 상태 순서와 Actor 기능의 상태, 감시다(Docs/Design/ModularGameplay 4장). 순서와 클래스 감시는
// 관리자와 함께 살고 Actor 기록은 World와 함께 비운다.
class ActorInitStates {
public:
    ActorInitStates(TypeRegistry& types, Allocator& allocator) noexcept;
    ~ActorInitStates() noexcept;

    Result<void> OpenWorld(World& world) noexcept;
    void CloseWorld(World& world) noexcept;

    Result<void> RegisterState(tags::TagId state, InitStatePlacement placement,
                               tags::TagId relativeTo) noexcept;
    bool IsAtOrAfter(tags::TagId state, tags::TagId relative) const noexcept;

    Result<void> RegisterFeature(World& world, ObjectHandle actor, Name feature,
                                 ObjectHandle implementer) noexcept;
    Result<void> ChangeState(World& world, ObjectHandle actor, Name feature,
                             ObjectHandle implementer, tags::TagId state) noexcept;
    // ChangeState가 할당 말고는 성공할 인자인지다. 순서에 없는 상태면 처음 한 번 Warning이다.
    Result<void> CheckStep(World& world, ObjectHandle actor, Name feature, ObjectHandle implementer,
                           tags::TagId state) const noexcept;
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
    // watch가 앞으로 알림을 받을 수 있는지다. 감시하던 Actor가 사라졌으면 거짓이다.
    bool IsWatching(const InitStateWatch& watch) const noexcept;

    // actor의 참여자를 돌기 시작한다. 기록이 없거나 이미 도는 중이면 0이고, 도는 중이면 도는 쪽이
    // 한 바퀴 더 돌게 한다. 받은 번호로 끝낸다.
    uint64 BeginCheckingOthers(ObjectHandle actor) noexcept;
    // 한 바퀴를 마쳤다. 그 사이 상태가 바뀌었고 안쪽 부름도 있었으면 참이다(다시 돈다).
    bool ShouldCheckOthersAgain(ObjectHandle actor, uint64 serial) noexcept;
    void EndCheckingOthers(ObjectHandle actor, uint64 serial) noexcept;

    Result<void> Describe(StringBuilderBase& text, const tags::TagDictionary& tags) const noexcept;

private:
    // 알릴 변화다.
    struct PendingChange {
        ObjectHandle actor;
        Name feature;
        uint64 featureSerial = 0;
        ObjectHandle implementer;
        tags::TagId state;
        uint64 serial = 0;
        // 처리기 밖에서 생겼으면 0, 처리기 안이면 그 처리기를 부른 변화보다 1 크다.
        uint32 depth = 0;
        // 있으면 이 감시만 부른다(callIfReached).
        SharedPtr<InitStateWatch> only;
    };

    struct FeatureActorKey {
        ObjectHandle actor;
        uint64 serial = 0;
    };

    static PendingChange MakeChange(ObjectHandle actor, const FeatureRecord& feature) noexcept;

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

    // 상태가 빈 기능을 더한다.
    Result<FeatureRecord*> AddFeature(FeatureActor& record, Name feature) noexcept;
    static FeatureRecord* FindFeature(FeatureActor& record, Name feature) noexcept;
    static const FeatureRecord* FindFeature(const FeatureActor& record, Name feature) noexcept;
    // 구현 객체가 아직 살아 있으면 그것, 아니면 null이다.
    ObjectHandle LiveImplementer(ObjectHandle implementer) const noexcept;
    bool Matches(const InitStateWatch& watch, Name feature, tags::TagId state) const noexcept;
    // actor의 기능 가운데 watch가 이미 만족한 것마다 알림을 넣는다.
    Result<void> QueueReached(ObjectHandle actor, const SharedPtr<InitStateWatch>& watch) noexcept;
    Result<void> QueueChange(PendingChange&& change) noexcept;

    // 큐를 돈다. 이미 도는 중이면 아무것도 하지 않는다.
    void ProcessChanges() noexcept;
    // 알린 변화를 앞에서 버린다. 긴 묶음에서도 큐가 남은 변화만큼만 자란다.
    void DropAnnounced() noexcept;
    // change의 기능이 지금도 그 기능이면 그 기록이다. Actor가 사라지기로 했거나 기능을 지웠으면
    // null이다.
    FeatureRecord* FindChanged(const PendingChange& change) noexcept;
    void Deliver(const PendingChange& change) noexcept;
    Result<void> CollectWatches(const PendingChange& change,
                                Array<SharedPtr<InitStateWatch>>& out) const noexcept;

    // 순서에 없는 상태를 처음 한 번 알린다.
    void ReportUnknown(tags::TagId state) const noexcept;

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
    // 지금 알림 묶음의 번호와, 처리기가 지금 만드는 변화의 깊이다.
    uint64 run_ = 0;
    uint32 depth_ = 0;
    // 기록이 이만큼 되면 사라진 Actor의 것을 한 번 버린다.
    usize pruneAt_;
    bool processing_ = false;
    // 순서에 없는 태그를 썼다고 이미 알렸다.
    mutable bool unknownReported_ = false;
};

} // namespace detail
} // namespace rocks
