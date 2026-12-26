#include "../SmartObjectsLog.h"

#include <Core/Move.h>
#include <Gameplay/FindTagOwner.h>
#include <Meta/GeneratedType.h>
#include <Object/Interface.h>
#include <SmartObjects/Conditions/MatchActorTagsCondition.generated.h>
#include <SmartObjects/Conditions/MatchActorTagsCondition.h>
#include <SmartObjects/Conditions/MatchObjectTagsCondition.generated.h>
#include <SmartObjects/Conditions/MatchObjectTagsCondition.h>
#include <SmartObjects/Conditions/MatchSlotTagsCondition.generated.h>
#include <SmartObjects/Conditions/MatchSlotTagsCondition.h>
#include <SmartObjects/SmartObjectConditionSchema.h>
#include <SmartObjects/SmartObjectHandle.generated.h>
#include <SmartObjects/SmartObjectSlotHandle.generated.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <Tags/ITagOwner.generated.h>
#include <Tags/ITagOwner.h>
#include <WorldConditions/WorldConditionBuildContext.h>
#include <WorldConditions/WorldConditionContext.h>
#include <WorldConditions/WorldConditionResult.h>
#include <WorldConditions/WorldRuntimeConditionWithState.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// 태그를 보는 기본 선택 조건 셋이다(Docs/Design/SmartObject 4.10절).
namespace rocks {

namespace {

using SmartObjectConditionResult = Result<UniquePtr<WorldRuntimeCondition>>;

// 조건의 질의를 실행 조건이 가질 값으로 옮긴다. 오류: 비었거나 깨진 질의면 Error 뒤
// InvalidArgument, 할당 실패.
Result<tags::TagQuery> CopyConditionQuery(const WorldConditionBuildContext& context,
                                          const tags::TagQuery& source) noexcept {
    if (source.IsEmpty() || !tags::IsWellFormed(source)) {
        Log::Error(LogSmartObjects,
                   "World conditions ({Owner}): {Condition} has {Problem} tag query",
                   context.OwnerName(), context.ConditionName(),
                   source.IsEmpty() ? StringView("an empty") : StringView("a broken"));
        return Result<tags::TagQuery>::Failure(ErrorCode::InvalidArgument);
    }

    tags::TagQuery copy(context.ConditionAllocator());
    if (auto copied = copy.expressions.TryAppend(source.expressions.View()); !copied) {
        return Result<tags::TagQuery>::Failure(copied.Error());
    }

    if (auto copied = copy.tags.TryAppend(source.tags.View()); !copied) {
        return Result<tags::TagQuery>::Failure(copied.Error());
    }

    return Result<tags::TagQuery>::Success(Move(copy));
}

// 활성인 동안의 태그 구독이다.
struct SmartObjectTagWatchState {
    SmartObjectTagWatch watch;
};

// 객체의 태그를 본다.
struct ObjectTagsSource {
    using Handle = SmartObjectHandle;
    static constexpr StringView DataName = SmartObjectConditionSchema::SmartObjectHandleName;

    static Result<SmartObjectTagWatch> Watch(SmartObjectSubsystem& objects, Handle handle,
                                             WorldConditionInvalidator invalidator) noexcept {
        return objects.WatchTags(handle, Move(invalidator));
    }

    static bool Matches(const SmartObjectSubsystem& objects, Handle handle,
                        const tags::TagQuery& query) noexcept {
        return objects.MatchesTags(handle, query);
    }
};

// 자리의 태그를 본다.
struct SlotTagsSource {
    using Handle = SmartObjectSlotHandle;
    static constexpr StringView DataName = SmartObjectConditionSchema::SlotHandleName;

    static Result<SmartObjectTagWatch> Watch(SmartObjectSubsystem& objects, Handle handle,
                                             WorldConditionInvalidator invalidator) noexcept {
        return objects.WatchSlotTags(handle, Move(invalidator));
    }

    static bool Matches(const SmartObjectSubsystem& objects, Handle handle,
                        const tags::TagQuery& query) noexcept {
        return objects.SlotMatchesTags(handle, query);
    }
};

// Source의 태그가 질의에 맞는지다. 태그가 바뀔 때까지 답을 캐시한다.
template <class Source>
class SmartObjectTagsRuntime final
    : public WorldRuntimeConditionWithState<SmartObjectTagWatchState> {
public:
    SmartObjectTagsRuntime(WorldConditionDataRef handle, tags::TagQuery query) noexcept
        : handle_(handle), query_(Move(query)) {
    }

    bool ActivateWith(WorldConditionContext& context,
                      SmartObjectTagWatchState& state) const noexcept override {
        auto* const objects = context.FindService<SmartObjectSubsystem>();
        const auto* const handle = context.FindStruct<typename Source::Handle>(handle_);
        if (objects == nullptr || handle == nullptr) {
            return false;
        }

        // 실패하면 다음 평가에서 다시 활성화한다.
        const auto watched = Source::Watch(*objects, *handle, context.MakeInvalidator());
        if (!watched) {
            return false;
        }

        state.watch = watched.Value();
        return true;
    }

    WorldConditionResult EvaluateWith(WorldConditionContext& context,
                                      SmartObjectTagWatchState&) const noexcept override {
        const auto* const objects = context.FindService<SmartObjectSubsystem>();
        const auto* const handle = context.FindStruct<typename Source::Handle>(handle_);
        return objects != nullptr && handle != nullptr
                   ? WorldConditionResult::Cached(Source::Matches(*objects, *handle, query_))
                   : WorldConditionResult::Uncached(false);
    }

    void DeactivateWith(WorldConditionContext& context,
                        SmartObjectTagWatchState& state) const noexcept override {
        if (auto* const objects = context.FindService<SmartObjectSubsystem>()) {
            objects->UnwatchTags(state.watch);
        }

        state.watch = SmartObjectTagWatch{};
    }

private:
    WorldConditionDataRef handle_;
    tags::TagQuery query_;
};

template <class Source>
SmartObjectConditionResult MakeSmartObjectTagsRuntime(const WorldConditionBuildContext& context,
                                                      const tags::TagQuery& query) noexcept {
    const auto handle = context.RequireData(Source::DataName, TypeIdOf<typename Source::Handle>());
    if (!handle) {
        return SmartObjectConditionResult::Failure(handle.Error());
    }

    auto copy = CopyConditionQuery(context, query);
    return copy ? context.MakeCondition<SmartObjectTagsRuntime<Source>>(handle.Value(),
                                                                        Move(copy.Value()))
                : SmartObjectConditionResult::Failure(copy.Error());
}

struct ActorTagsState {
    // 태그가 없는 Actor를 한 번 알렸다.
    bool reported = false;
};

class ActorTagsRuntime final : public WorldRuntimeConditionWithState<ActorTagsState> {
public:
    ActorTagsRuntime(WorldConditionDataRef actor, tags::TagQuery query) noexcept
        : actor_(actor), query_(Move(query)) {
    }

    // Actor가 없으면 묶일 때까지 활성이 되지 않는다.
    bool ActivateWith(WorldConditionContext& context,
                      ActorTagsState& state) const noexcept override {
        World* const world = context.FindService<World>();
        const ObjectHandle actor = context.FindObject(actor_);
        if (world == nullptr || actor.IsNull()) {
            return false;
        }

        bool matches = false;
        if (ReadTags(*world, actor, matches)) {
            return true;
        }

        if (!state.reported) {
            state.reported = true;
            Log::Error(LogSmartObjects,
                       "Actor {Actor} has a smart object that tests its tags, but the actor has "
                       "none (neither it, its components nor its player state implement "
                       "ITagOwner)",
                       world->GetEntityId(actor));
        }

        return false;
    }

    WorldConditionResult EvaluateWith(WorldConditionContext& context,
                                      ActorTagsState&) const noexcept override {
        World* const world = context.FindService<World>();
        bool matches = false;
        if (world != nullptr) {
            (void)ReadTags(*world, context.FindObject(actor_), matches);
        }

        return WorldConditionResult::Uncached(matches);
    }

private:
    // actor가 태그를 가질 수 있는 Actor면 참이고, matches에 질의의 답을 둔다.
    bool ReadTags(World& world, ObjectHandle actor, bool& matches) const noexcept {
        auto borrow = world.Resolve<Object>(FindTagOwner(world, actor));
        if (!borrow) {
            return false;
        }

        const auto owner = ObjectCast<tags::ITagOwner>(borrow.Value());
        if (!owner || owner.Value() == nullptr) {
            return false;
        }

        // 태그가 없는 Actor의 집합은 비어 있을 수 있다. 없는 태그를 찾는 질의는 그때도 맞는다.
        const tags::TagIdSet* const owned = owner.Value()->OwnedTags();
        const tags::TagDictionary* const dictionary = world.Tags();
        matches = owned != nullptr
                      ? tags::MatchesQuery(query_, *owned)
                      : dictionary != nullptr &&
                            tags::MatchesQuery(*dictionary, query_,
                                               tags::TagSet(query_.tags.GetAllocator()));
        return true;
    }

    WorldConditionDataRef actor_;
    tags::TagQuery query_;
};

} // namespace

Result<UniquePtr<WorldRuntimeCondition>> MatchObjectTagsCondition::CreateRuntimeCondition(
    WorldConditionBuildContext& context) const noexcept {
    return MakeSmartObjectTagsRuntime<ObjectTagsSource>(context, query);
}

Result<UniquePtr<WorldRuntimeCondition>>
MatchSlotTagsCondition::CreateRuntimeCondition(WorldConditionBuildContext& context) const noexcept {
    return MakeSmartObjectTagsRuntime<SlotTagsSource>(context, query);
}

Result<UniquePtr<WorldRuntimeCondition>> MatchActorTagsCondition::CreateRuntimeCondition(
    WorldConditionBuildContext& context) const noexcept {
    const auto actor =
        context.RequireData(SmartObjectConditionSchema::SmartObjectActorName, TypeIdOf<Actor>());
    if (!actor) {
        return SmartObjectConditionResult::Failure(actor.Error());
    }

    auto copy = CopyConditionQuery(context, query);
    return copy ? context.MakeCondition<ActorTagsRuntime>(actor.Value(), Move(copy.Value()))
                : SmartObjectConditionResult::Failure(copy.Error());
}

} // namespace rocks
