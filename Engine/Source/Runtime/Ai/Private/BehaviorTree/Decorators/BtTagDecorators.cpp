#include "../../AiLog.h"
#include "../BtNodeText.h"
#include "../BtSelectorRules.h"
#include "../BtTagText.h"
#include "../Values/ValueOrBlackboardKeyRules.h"
#include "BtRuntimeCheckGameplayTagsOnActor.h"
#include "BtRuntimeSetTagCooldown.h"
#include "BtRuntimeTagCooldown.h"

#include <Ai/BehaviorTree/BehaviorTreeComponent.generated.h>
#include <Ai/BehaviorTree/BehaviorTreeComponent.h>
#include <Ai/BehaviorTree/BehaviorTreeTemplate.h>
#include <Ai/BehaviorTree/BehaviorTreeTypes.generated.h>
#include <Ai/BehaviorTree/BtBuildContext.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorCheckGameplayTagsOnActor.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorSetTagCooldown.h>
#include <Ai/BehaviorTree/Decorators/BtDecoratorTagCooldown.h>
#include <Ai/BehaviorTree/Runtime/BtSearchData.h>
#include <Ai/Blackboard/BlackboardComponent.generated.h>
#include <Ai/Blackboard/BlackboardComponent.h>
#include <Core/Move.h>
#include <Gameplay/FindTagOwner.h>
#include <Object/Interface.h>
#include <Tags/ITagOwner.generated.h>
#include <Tags/ITagOwner.h>
#include <Tags/TagDictionary.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// AI4c1 태그 decorator다(UE BTDecorator_TagCooldown·_SetTagCooldown·_CheckGameplayTagsOnActor —
// Docs/Design/AiRuntime 8.19절).
namespace rocks {

namespace {

// 결과 이름이다(UE DescribeNodeResult — TagCooldown 설명).
constexpr StringView BtTagCooldownFailedName = "Failed";

double BtTagNow(const BehaviorTreeComponent& owner) noexcept {
    return owner.GetWorld().Clock().GameTimeSeconds();
}

// 태그 cooldown을 늘리거나 정하고 실패면 Warning을 남긴다(비유한 key 값·할당 실패).
void AddTagCooldownOrWarn(BehaviorTreeComponent& owner, const BtRuntimeNode& node,
                          const tags::Tag& tag, float duration, bool addToExisting) noexcept {
    if (auto added = owner.AddCooldownTagDuration(tag, duration, addToExisting); !added) {
        Log::Warning(LogBehaviorTree,
                     "Behavior tree ({Asset}) node ({Node}) could not set the tag cooldown "
                     "({Error})",
                     node.OwnerTemplate().AssetName(), node.NodeName(),
                     ErrorCodeName(added.Error()));
    }
}

// UE ToMatchingText의 문구다(반전·All 조합).
StringView BtTagMatchingText(tags::TagMatchType match, bool inverse) noexcept {
    if (match == tags::TagMatchType::All) {
        return inverse ? StringView("Does not have all tags in set: ")
                       : StringView("Has all tags in set: ");
    }

    return inverse ? StringView("Does not have any tags in set: ")
                   : StringView("Has any tags in set: ");
}

} // namespace

// --- BtRuntimeTagCooldown ---

BtRuntimeTagCooldown::BtRuntimeTagCooldown(const tags::Tag& tag,
                                           const ValueOrBlackboardKeyFloat& duration,
                                           const ValueOrBlackboardKeyBool& addToExisting,
                                           const ValueOrBlackboardKeyBool& activatesCooldown,
                                           bool tick, String description) noexcept
    : tag_(tag), duration_(duration), addToExisting_(addToExisting),
      activatesCooldown_(activatesCooldown), description_(Move(description)) {
    notifyDeactivation_ = true;
    notifyTick_ = tick;
}

bool BtRuntimeTagCooldown::HasCooldownFinished(const BehaviorTreeComponent& owner) const noexcept {
    const double endTime = owner.TagCooldownEndTime(tag_);
    // UE: 끝 시각이 아직 없으면(0) 끝난 것이다.
    if (endTime == 0.0) {
        return true;
    }

    return BtTagNow(owner) >= endTime;
}

void BtRuntimeTagCooldown::InitializeMemory(BehaviorTreeComponent& owner, uint8* memory,
                                            BtMemoryInit reason) const noexcept {
    (void)owner;
    BtNodeMemory<Memory>::Initialize(memory, reason).requestedRestart = false;
}

bool BtRuntimeTagCooldown::CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                                      uint8* memory) const noexcept {
    (void)memory;
    return HasCooldownFinished(owner);
}

void BtRuntimeTagCooldown::OnNodeDeactivation(BtSearchData& search,
                                              BtNodeResult result) const noexcept {
    (void)result;
    BtNodeMemory<Memory>::Get(search.NodeMemory(*this)).requestedRestart = false;
    BehaviorTreeComponent& owner = search.Owner();
    if (activatesCooldown_.GetValue(owner)) {
        AddTagCooldownOrWarn(owner, *this, tag_, duration_.GetValue(owner),
                             addToExisting_.GetValue(owner));
    }
}

void BtRuntimeTagCooldown::TickNode(BehaviorTreeComponent& owner, uint8* memory,
                                    float deltaSeconds) const noexcept {
    (void)deltaSeconds;
    Memory& state = BtNodeMemory<Memory>::Get(memory);
    if (!state.requestedRestart && HasCooldownFinished(owner)) {
        state.requestedRestart = true;
        owner.RequestBranchEvaluation(*this);
    }
}

Result<void> BtRuntimeTagCooldown::StaticDescription(String& out) const noexcept {
    // UE "%s %s: lock for %s s after execution and return %s"(Super·태그·시간·결과).
    auto base = BtRuntimeNode::StaticDescription(out);
    if (!base) {
        return base;
    }

    auto separated = out.TryAppend(" ");
    if (!separated) {
        return separated;
    }

    return out.TryAppend(description_.View());
}

Result<void> BtRuntimeTagCooldown::DescribeRuntimeValues(const BehaviorTreeComponent& owner,
                                                         const uint8* memory,
                                                         String& out) const noexcept {
    (void)memory;
    auto described = out.TryAppend("tag: ");
    if (described) {
        described = bt_tag_text::AppendTagName(out, owner.GetWorld(), tag_.id);
    }

    // UE는 남은 시간을 duration - (지금 - 끝 시각)으로 보인다. Rocks는 끝 시각 - 지금이다(8.22절
    // 6).
    const double endTime = owner.TagCooldownEndTime(tag_);
    const double remaining = endTime - BtTagNow(owner);
    if (!described || endTime <= 0.0 || !(remaining > 0.0)) {
        return described;
    }

    described =
        out.TryAppend(FlowAbortMode() == BtFlowAbortMode::None ? ", unlock in " : ", restart in ");
    if (described) {
        described = value_or_key::AppendFormatted(out, "{}", remaining);
    }

    if (described) {
        described = out.TryAppend("s");
    }

    return described;
}

BtDecoratorTagCooldown::BtDecoratorTagCooldown(Allocator& allocator) noexcept
    : BtDecorator(allocator) {
    (void)nodeName.TryAssign("Tag Cooldown");
    cooldownDuration.defaultValue = 5.0f;
    activatesCooldown.defaultValue = true;
    // UE: 자식 중단은 뜻이 없다(cooldown은 가지를 떠난 뒤 시작한다).
    allowAbortChildNodes_ = false;
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorTagCooldown::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    ValueOrBlackboardKeyFloat duration = cooldownDuration;
    ValueOrBlackboardKeyBool addToExisting = addToExistingDuration;
    ValueOrBlackboardKeyBool activates = activatesCooldown;
    (void)duration.ResolveKey(context, "cooldownDuration");
    (void)addToExisting.ResolveKey(context, "addToExistingDuration");
    (void)activates.ResolveKey(context, "activatesCooldown");
    String description(context.NodeAllocator());
    auto described = bt_tag_text::AppendTagId(description, cooldownTag.id);
    if (described) {
        described = description.TryAppend(": lock for ");
    }

    if (described) {
        described = duration.Describe(context, description);
    }

    if (described) {
        described = bt_text::AppendDecoratorTexts(description, " s after execution and return ",
                                                  BtTagCooldownFailedName);
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    // UE PostLoad: bNotifyTick = FlowAbortMode != None(에셋 값 — 만들기 고침 전).
    return context.MakeNode<BtRuntimeTagCooldown>(cooldownTag, duration, addToExisting, activates,
                                                  flowAbortMode != BtFlowAbortMode::None,
                                                  Move(description));
}

// --- BtRuntimeSetTagCooldown ---

BtRuntimeSetTagCooldown::BtRuntimeSetTagCooldown(const tags::Tag& tag,
                                                 const ValueOrBlackboardKeyFloat& duration,
                                                 const ValueOrBlackboardKeyBool& addToExisting,
                                                 String description) noexcept
    : tag_(tag), duration_(duration), addToExisting_(addToExisting),
      description_(Move(description)) {
    notifyDeactivation_ = true;
}

void BtRuntimeSetTagCooldown::OnNodeDeactivation(BtSearchData& search,
                                                 BtNodeResult result) const noexcept {
    (void)result;
    BehaviorTreeComponent& owner = search.Owner();
    AddTagCooldownOrWarn(owner, *this, tag_, duration_.GetValue(owner),
                         addToExisting_.GetValue(owner));
}

Result<void> BtRuntimeSetTagCooldown::StaticDescription(String& out) const noexcept {
    return out.TryAppend(description_.View());
}

BtDecoratorSetTagCooldown::BtDecoratorSetTagCooldown(Allocator& allocator) noexcept
    : BtDecorator(allocator) {
    (void)nodeName.TryAssign("Set Tag Cooldown");
    cooldownDuration.defaultValue = 5.0f;
    allowAbortLowerPriority_ = false;
    allowAbortChildNodes_ = false;
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorSetTagCooldown::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    ValueOrBlackboardKeyFloat duration = cooldownDuration;
    ValueOrBlackboardKeyBool addToExisting = addToExistingDuration;
    (void)duration.ResolveKey(context, "cooldownDuration");
    (void)addToExisting.ResolveKey(context, "addToExistingDuration");
    // UE "%s: set to %s s after execution"(태그·시간 — 기반 글자 없음).
    String description(context.NodeAllocator());
    auto described = bt_tag_text::AppendTagId(description, cooldownTag.id);
    if (described) {
        described = description.TryAppend(": set to ");
    }

    if (described) {
        described = duration.Describe(context, description);
    }

    if (described) {
        described = description.TryAppend(" s after execution");
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeSetTagCooldown>(cooldownTag, duration, addToExisting,
                                                     Move(description));
}

// --- BtRuntimeCheckGameplayTagsOnActor ---

BtRuntimeCheckGameplayTagsOnActor::BtRuntimeCheckGameplayTagsOnActor(BlackboardKey key,
                                                                     tags::TagMatchType match,
                                                                     Span<const Guid> tags,
                                                                     String description) noexcept
    : key_(key), match_(match), description_(Move(description)) {
    for (const Guid& tag : tags) {
        tags_[tagCount_++] = tag;
    }
}

bool BtRuntimeCheckGameplayTagsOnActor::CalculateRawConditionValue(BehaviorTreeComponent& owner,
                                                                   uint8* memory) const noexcept {
    (void)memory;
    // UE: blackboard가 없거나 key 객체가 interface를 구현하지 않으면 거짓.
    ObjectHandle object;
    auto read = owner.WithBlackboard([&](BlackboardComponent& blackboard) noexcept {
        object = blackboard.GetValueAsObject(key_);
    });
    if (!read || object.IsNull() || !owner.HasWorld()) {
        return false;
    }

    World& world = owner.GetWorld();
    const tags::TagDictionary* dictionary = world.Tags();
    if (dictionary == nullptr) {
        return false;
    }

    tags::TagId wanted[BtDecoratorCheckGameplayTagsOnActor::MaxCheckedTags];
    usize wantedCount = 0;
    bool missing = false;
    for (usize index = 0; index < tagCount_; ++index) {
        const tags::TagId id = dictionary->FindById(tags_[index]);
        if (!id.IsValid()) {
            if (unknownTagWarned_.Exchange<platform::MemoryOrder::Relaxed>(1u) == 0u) {
                Log::Warning(LogBehaviorTree,
                             "Behavior tree ({Asset}) decorator ({Node}) tag ({Tag}) is not in "
                             "the tag dictionary",
                             OwnerTemplate().AssetName(), NodeName(), tags_[index]);
            }

            missing = true;
            continue;
        }

        wanted[wantedCount++] = id;
    }

    // 가질 수 없는 태그가 있으면 All은 거짓이다.
    if (missing && match_ == tags::TagMatchType::All) {
        return false;
    }

    auto borrow = world.Resolve<Object>(FindTagOwner(world, object));
    if (!borrow) {
        return false;
    }

    auto cast = ObjectCast<tags::ITagOwner>(borrow.Value());
    if (!cast || cast.Value() == nullptr) {
        return false;
    }

    const Span<const tags::TagId> list(wanted, wantedCount);
    return match_ == tags::TagMatchType::All ? cast.Value()->HasAllMatchingTags(list)
                                             : cast.Value()->HasAnyMatchingTags(list);
}

Result<void> BtRuntimeCheckGameplayTagsOnActor::StaticDescription(String& out) const noexcept {
    return bt_text::AppendDecoratorDescription(*this, description_.View(), out);
}

Result<void> BtRuntimeCheckGameplayTagsOnActor::DescribeRuntimeValues(
    const BehaviorTreeComponent& owner, const uint8* memory, String& out) const noexcept {
    (void)memory;
    auto described = out.TryAppend("tags: ");
    for (usize index = 0; described && index < tagCount_; ++index) {
        if (index != 0) {
            described = out.TryAppend(", ");
        }

        if (described) {
            described = bt_tag_text::AppendTagName(out, owner.GetWorld(), tags_[index]);
        }
    }

    return described;
}

BtDecoratorCheckGameplayTagsOnActor::BtDecoratorCheckGameplayTagsOnActor(
    Allocator& allocator) noexcept
    : BtDecorator(allocator), actorToCheck(allocator), gameplayTags(allocator) {
    (void)nodeName.TryAssign("Gameplay Tag Condition");
    (void)actorToCheck.AddObjectFilter(TypeIdOf<Actor>());
    // UE: 중단 모드를 고르지 못한다(None뿐).
    allowAbortLowerPriority_ = false;
    allowAbortChildNodes_ = false;
}

Result<UniquePtr<BtRuntimeNode>>
BtDecoratorCheckGameplayTagsOnActor::CreateRuntimeNode(BtBuildContext& context) const noexcept {
    using Created = Result<UniquePtr<BtRuntimeNode>>;
    BlackboardKeySelector resolved(context.NodeAllocator());
    if (auto selected = bt_selector::ResolveSelectorOrSelf(context, actorToCheck, resolved);
        !selected) {
        return Created::Failure(selected.Error());
    }

    const usize count = gameplayTags.tags.Size();
    // 앞의 것만 쓰면 All·Any 판정 뜻이 바뀌므로 만들기를 실패로 끝낸다(UE는 컨테이너 전체를 본다).
    if (count > MaxCheckedTags) {
        Log::Error(LogBehaviorTree,
                   "Behavior tree ({Asset}) decorator ({Node}) checks {Count} tags; the limit is "
                   "{Max}",
                   context.TreeName(), context.NodeName(), count, MaxCheckedTags);
        return Created::Failure(ErrorCode::CapacityExceeded);
    }

    Guid ids[MaxCheckedTags];
    const usize used = count;
    for (usize index = 0; index < used; ++index) {
        ids[index] = gameplayTags.tags[index].id;
    }

    // UE "%s: %s"(Super·ToMatchingText — 태그는 안정 id 글자).
    String description(context.NodeAllocator());
    auto described = description.TryAppend(BtTagMatchingText(tagsToMatch, inverseCondition));
    for (usize index = 0; described && index < used; ++index) {
        if (index != 0) {
            described = description.TryAppend(", ");
        }

        if (described) {
            described = bt_tag_text::AppendTagId(description, ids[index]);
        }
    }

    if (!described) {
        return Created::Failure(described.Error());
    }

    return context.MakeNode<BtRuntimeCheckGameplayTagsOnActor>(
        resolved.SelectedKeyId(), tagsToMatch, Span<const Guid>(ids, used), Move(description));
}

} // namespace rocks
