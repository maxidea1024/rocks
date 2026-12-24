// Sparks 능력이 이벤트, 태그, 수치, 효과, 능력을 기다리는 함수다(Docs/Design/Abilities 9.5절).
#include "AbilityScriptNotices.h"
#include "AbilityScriptValues.h"
#include "AbilityScriptWaits.h"
#include "AbilitySystemScript.h"

#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/Script/AbilityAttributeWait.generated.h>
#include <Abilities/Script/AbilityAttributeWait.h>
#include <Abilities/Script/AbilityEffectRemovedWait.generated.h>
#include <Abilities/Script/AbilityEffectRemovedWait.h>
#include <Abilities/Script/AbilityEffectWait.generated.h>
#include <Abilities/Script/AbilityEffectWait.h>
#include <Abilities/Script/AbilityEventWait.generated.h>
#include <Abilities/Script/AbilityEventWait.h>
#include <Abilities/Script/AbilityScriptEffectQuery.h>
#include <Abilities/Script/AbilityTagCountWait.generated.h>
#include <Abilities/Script/AbilityTagCountWait.h>
#include <Abilities/Script/AbilityUseWait.generated.h>
#include <Abilities/Script/AbilityUseWait.h>
#include <Abilities/Script/AbilityWait.generated.h>
#include <Abilities/Tasks/WaitAbilityTask.h>
#include <Abilities/Tasks/WaitAttributeChangeTask.h>
#include <Abilities/Tasks/WaitAttributeRatioTask.h>
#include <Abilities/Tasks/WaitAttributeTask.h>
#include <Abilities/Tasks/WaitEffectRemovedTask.h>
#include <Abilities/Tasks/WaitEffectStacksTask.h>
#include <Abilities/Tasks/WaitEffectTask.h>
#include <Abilities/Tasks/WaitEventTask.h>
#include <Abilities/Tasks/WaitTagCountTask.h>
#include <Abilities/Tasks/WaitTagQueryTask.h>
#include <Abilities/Tasks/WaitTagTask.h>
#include <Base/InitializerList.h>
#include <Tags/TagQueryBuilder.h>
#include <World/World.h>

namespace rocks {

namespace {

using SystemWaits = detail::AbilityScriptWaits;
using SystemValues = detail::AbilityScriptValues;

template <class Task>
using StartedTask = Result<SharedPtr<Task>>;

// 빈 태그는 묻지 않는다는 뜻이라 그대로 빈 값이다.
Result<tags::TagId> ToChoice(const World& world, const tags::Tag& tag) noexcept {
    return tag == tags::Tag{} ? Result<tags::TagId>::Success(tags::TagId{})
                              : SystemValues::ToTag(world, tag);
}

auto NoticeInto(const SystemWaits::Ref& ref) noexcept {
    return SystemWaits::HearAs<AbilityEffectWait>(
        ref, [](World& world, const AbilityEffectEvent& event) noexcept {
            return Result<AbilityEffectNotice>::Success(
                detail::AbilityScriptNotices::Make(world, event));
        });
}

WeakObjectRef<AbilityWait> WaitTag(Ability& ability, World* world, StringView function,
                                   const tags::Tag& tag, WaitTagTask::Until until,
                                   ObjectHandle target, bool once) noexcept {
    return SystemWaits::Begin<AbilityWait>(
        ability, function, once,
        [&](Ability& owner, const SystemWaits::Ref& ref) noexcept -> StartedTask<WaitTagTask> {
            const auto id = SystemValues::ToTag(*world, tag);
            if (!id) {
                return StartedTask<WaitTagTask>::Failure(id.Error());
            }

            return WaitTagTask::Start(
                owner, {.tag = id.Value(), .until = until, .target = target, .once = once},
                SystemWaits::HearNothing(ref));
        });
}

WeakObjectRef<AbilityWait> WaitTags(Ability& ability, World* world, StringView function,
                                    const tags::TagSet& required, const tags::TagSet& ignored,
                                    const WaitTagQueryTask::Options& options) noexcept {
    return SystemWaits::Begin<AbilityWait>(
        ability, function, options.once,
        [&](Ability& owner, const SystemWaits::Ref& ref) noexcept -> StartedTask<WaitTagQueryTask> {
            tags::TagQuery query(world->Objects().ObjectAllocator());
            // 둘 다 비었으면 빈 질의이고, task가 거절한다.
            if (!required.tags.IsEmpty() || !ignored.tags.IsEmpty()) {
                tags::TagQueryBuilder builder(query);
                builder.Begin(tags::TagQueryExpressionType::AllExprMatch);
                if (!required.tags.IsEmpty()) {
                    builder.Begin(tags::TagQueryExpressionType::AllTagsMatch)
                        .Add(required.tags.View())
                        .End();
                }

                if (!ignored.tags.IsEmpty()) {
                    builder.Begin(tags::TagQueryExpressionType::NoTagsMatch)
                        .Add(ignored.tags.View())
                        .End();
                }

                if (auto built = builder.End().Finish(); !built) {
                    return StartedTask<WaitTagQueryTask>::Failure(built.Error());
                }
            }

            return WaitTagQueryTask::Start(owner, query, options, SystemWaits::HearNothing(ref));
        });
}

WeakObjectRef<AbilityEffectWait> WaitEffect(Ability& ability, StringView function,
                                            const AbilityScriptEffectQuery& query,
                                            const WaitEffectTask::Options& options) noexcept {
    return SystemWaits::Begin<AbilityEffectWait>(
        ability, function, options.once,
        [&](Ability& owner, const SystemWaits::Ref& ref) noexcept -> StartedTask<WaitEffectTask> {
            const auto read =
                detail::AbilitySystemScript::EffectQuery(*owner.AbilitySystem(), query);
            if (!read) {
                return StartedTask<WaitEffectTask>::Failure(read.Error());
            }

            WaitEffectTask::Options chosen = options;
            chosen.query = &read.Value();
            return WaitEffectTask::Start(owner, chosen, NoticeInto(ref));
        });
}

WeakObjectRef<AbilityUseWait> WaitUse(Ability& ability, World* world, StringView function,
                                      const tags::Tag& with, const tags::Tag& without,
                                      const WaitAbilityTask::Options& options) noexcept {
    return SystemWaits::Begin<AbilityUseWait>(
        ability, function, options.once,
        [&](Ability& owner, const SystemWaits::Ref& ref) noexcept -> StartedTask<WaitAbilityTask> {
            const auto withId = ToChoice(*world, with);
            const auto withoutId = ToChoice(*world, without);
            if (!withId || !withoutId) {
                return StartedTask<WaitAbilityTask>::Failure(!withId ? withId.Error()
                                                                     : withoutId.Error());
            }

            WaitAbilityTask::Options chosen = options;
            chosen.with = withId.Value();
            chosen.without = withoutId.Value();
            return WaitAbilityTask::Start(
                owner, chosen,
                SystemWaits::HearAs<AbilityUseWait>(
                    ref, [](World& used, const AbilityEvent& event) noexcept {
                        return Result<AbilityUse>::Success(
                            detail::AbilityScriptNotices::Make(used, event));
                    }));
        });
}

} // namespace

WeakObjectRef<AbilityEventWait> Ability::ScriptWaitEvent(const tags::Tag& tag, bool exact,
                                                         WeakObjectRef<Object> target,
                                                         bool once) noexcept {
    return SystemWaits::Begin<AbilityEventWait>(
        *this, "WaitEvent", once,
        [&](Ability& owner, const SystemWaits::Ref& ref) noexcept -> StartedTask<WaitEventTask> {
            const auto id = SystemValues::ToTag(*world_, tag);
            if (!id) {
                return StartedTask<WaitEventTask>::Failure(id.Error());
            }

            return WaitEventTask::Start(
                owner, {.tag = id.Value(), .exact = exact, .target = target.Handle(), .once = once},
                SystemWaits::HearAs<AbilityEventWait>(
                    ref, [](World& world, const AbilityEventData& event) noexcept {
                        // 스크립트의 이벤트에는 문맥이 없다.
                        return event.TryCloneWithoutContext(world.Objects().ObjectAllocator());
                    }));
        });
}

// --- 태그 ---

WeakObjectRef<AbilityWait> Ability::ScriptWaitTagAdded(const tags::Tag& tag,
                                                       WeakObjectRef<Object> target,
                                                       bool once) noexcept {
    return WaitTag(*this, world_, "WaitTagAdded", tag, WaitTagTask::Until::Present, target.Handle(),
                   once);
}

WeakObjectRef<AbilityWait> Ability::ScriptWaitTagRemoved(const tags::Tag& tag,
                                                         WeakObjectRef<Object> target,
                                                         bool once) noexcept {
    return WaitTag(*this, world_, "WaitTagRemoved", tag, WaitTagTask::Until::Absent,
                   target.Handle(), once);
}

WeakObjectRef<AbilityTagCountWait>
Ability::ScriptWaitTagCount(const tags::Tag& tag, WeakObjectRef<Object> target) noexcept {
    return SystemWaits::Begin<AbilityTagCountWait>(
        *this, "WaitTagCount", false,
        [&](Ability& owner, const SystemWaits::Ref& ref) noexcept -> StartedTask<WaitTagCountTask> {
            const auto id = SystemValues::ToTag(*world_, tag);
            if (!id) {
                return StartedTask<WaitTagCountTask>::Failure(id.Error());
            }

            return WaitTagCountTask::Start(
                owner, {.tag = id.Value(), .target = target.Handle()},
                SystemWaits::HearAs<AbilityTagCountWait>(ref, [](World&, uint32 count) noexcept {
                    return Result<int32>::Success(static_cast<int32>(count));
                }));
        });
}

WeakObjectRef<AbilityWait> Ability::ScriptWaitTagsMatch(const tags::TagSet& required,
                                                        const tags::TagSet& ignored,
                                                        WeakObjectRef<Object> target,
                                                        bool once) noexcept {
    return WaitTags(
        *this, world_, "WaitTagsMatch", required, ignored,
        {.until = WaitTagQueryTask::Until::Matches, .target = target.Handle(), .once = once});
}

WeakObjectRef<AbilityWait> Ability::ScriptWaitTagsFail(const tags::TagSet& required,
                                                       const tags::TagSet& ignored,
                                                       WeakObjectRef<Object> target,
                                                       bool once) noexcept {
    return WaitTags(
        *this, world_, "WaitTagsFail", required, ignored,
        {.until = WaitTagQueryTask::Until::Fails, .target = target.Handle(), .once = once});
}

// --- 수치 ---

WeakObjectRef<AbilityAttributeWait>
Ability::ScriptWaitAttributeChange(const AttributeRef& attribute, WeakObjectRef<Object> target,
                                   bool once) noexcept {
    return SystemWaits::Begin<AbilityAttributeWait>(
        *this, "WaitAttributeChange", once,
        [&](Ability& owner,
            const SystemWaits::Ref& ref) noexcept -> StartedTask<WaitAttributeChangeTask> {
            const auto key = detail::AbilitySystemScript::Key(*world_, attribute);
            if (!key) {
                return StartedTask<WaitAttributeChangeTask>::Failure(key.Error());
            }

            return WaitAttributeChangeTask::Start(
                owner, {.attribute = key.Value(), .target = target.Handle(), .once = once},
                SystemWaits::HearInto<AbilityAttributeWait>(ref));
        });
}

WeakObjectRef<AbilityWait> Ability::ScriptWaitAttribute(const AttributeRef& attribute,
                                                        AttributeComparison until, float value,
                                                        WeakObjectRef<Object> target,
                                                        bool once) noexcept {
    return SystemWaits::Begin<AbilityWait>(
        *this, "WaitAttribute", once,
        [&](Ability& owner,
            const SystemWaits::Ref& ref) noexcept -> StartedTask<WaitAttributeTask> {
            const auto key = detail::AbilitySystemScript::Key(*world_, attribute);
            if (!key) {
                return StartedTask<WaitAttributeTask>::Failure(key.Error());
            }

            return WaitAttributeTask::Start(owner,
                                            {.attribute = key.Value(),
                                             .until = until,
                                             .value = value,
                                             .target = target.Handle(),
                                             .once = once},
                                            SystemWaits::HearNothing(ref));
        });
}

WeakObjectRef<AbilityWait> Ability::ScriptWaitAttributeRatio(const AttributeRef& numerator,
                                                             const AttributeRef& denominator,
                                                             AttributeComparison until, float ratio,
                                                             WeakObjectRef<Object> target,
                                                             bool once) noexcept {
    return SystemWaits::Begin<AbilityWait>(
        *this, "WaitAttributeRatio", once,
        [&](Ability& owner,
            const SystemWaits::Ref& ref) noexcept -> StartedTask<WaitAttributeRatioTask> {
            const auto above = detail::AbilitySystemScript::Key(*world_, numerator);
            const auto below = detail::AbilitySystemScript::Key(*world_, denominator);
            if (!above || !below) {
                return StartedTask<WaitAttributeRatioTask>::Failure(!above ? above.Error()
                                                                           : below.Error());
            }

            return WaitAttributeRatioTask::Start(owner,
                                                 {.numerator = above.Value(),
                                                  .denominator = below.Value(),
                                                  .until = until,
                                                  .ratio = ratio,
                                                  .target = target.Handle(),
                                                  .once = once},
                                                 SystemWaits::HearNothing(ref));
        });
}

// --- 효과 ---

WeakObjectRef<AbilityEffectWait>
Ability::ScriptWaitEffectReceived(const AbilityScriptEffectQuery& query, bool periodic,
                                  WeakObjectRef<Object> target, bool once) noexcept {
    return WaitEffect(*this, "WaitEffectReceived", query,
                      {.when = WaitEffectTask::When::Received,
                       .periodic = periodic,
                       .target = target.Handle(),
                       .once = once});
}

WeakObjectRef<AbilityEffectWait>
Ability::ScriptWaitEffectGiven(const AbilityScriptEffectQuery& query, bool periodic,
                               WeakObjectRef<Object> target, bool once) noexcept {
    return WaitEffect(*this, "WaitEffectGiven", query,
                      {.when = WaitEffectTask::When::Given,
                       .periodic = periodic,
                       .target = target.Handle(),
                       .once = once});
}

WeakObjectRef<AbilityEffectWait>
Ability::ScriptWaitEffectBlocked(const AbilityScriptEffectQuery& query,
                                 WeakObjectRef<Object> target, bool once) noexcept {
    return WaitEffect(
        *this, "WaitEffectBlocked", query,
        {.when = WaitEffectTask::When::Blocked, .target = target.Handle(), .once = once});
}

WeakObjectRef<AbilityEffectWait>
Ability::ScriptWaitEffectStacks(const AbilityEffectHandle& effect) noexcept {
    return SystemWaits::Begin<AbilityEffectWait>(
        *this, "WaitEffectStacks", false,
        [&](Ability& owner, const SystemWaits::Ref& ref) noexcept {
            return WaitEffectStacksTask::Start(owner, effect, NoticeInto(ref));
        });
}

WeakObjectRef<AbilityEffectRemovedWait>
Ability::ScriptWaitEffectRemoved(const AbilityEffectHandle& effect) noexcept {
    return SystemWaits::Begin<AbilityEffectRemovedWait>(
        *this, "WaitEffectRemoved", true,
        [&](Ability& owner, const SystemWaits::Ref& ref) noexcept {
            return WaitEffectRemovedTask::Start(
                owner, effect, SystemWaits::HearInto<AbilityEffectRemovedWait>(ref));
        });
}

// --- 능력 ---

WeakObjectRef<AbilityUseWait> Ability::ScriptWaitAbilityStarted(const tags::Tag& with,
                                                                const tags::Tag& without,
                                                                bool includeTriggered,
                                                                WeakObjectRef<Object> target,
                                                                bool once) noexcept {
    return WaitUse(*this, world_, "WaitAbilityStarted", with, without,
                   {.when = WaitAbilityTask::When::Started,
                    .includeTriggered = includeTriggered,
                    .target = target.Handle(),
                    .once = once});
}

WeakObjectRef<AbilityUseWait> Ability::ScriptWaitAbilityCommitted(const tags::Tag& with,
                                                                  const tags::Tag& without,
                                                                  WeakObjectRef<Object> target,
                                                                  bool once) noexcept {
    return WaitUse(
        *this, world_, "WaitAbilityCommitted", with, without,
        {.when = WaitAbilityTask::When::Committed, .target = target.Handle(), .once = once});
}

WeakObjectRef<AbilityUseWait> Ability::ScriptWaitAbilityEnded(const tags::Tag& with,
                                                              const tags::Tag& without,
                                                              WeakObjectRef<Object> target,
                                                              bool once) noexcept {
    return WaitUse(*this, world_, "WaitAbilityEnded", with, without,
                   {.when = WaitAbilityTask::When::Ended, .target = target.Handle(), .once = once});
}

} // namespace rocks
