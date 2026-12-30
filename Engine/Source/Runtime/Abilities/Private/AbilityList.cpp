#include "AbilityList.h"

#include "AbilityListScopes.h"
#include "AbilitySystemState.h"
#include "AbilityTrace.h"
#include "AttributeSolver.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/Ability.generated.h>
#include <Abilities/Ability.h>
#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <World/ScriptObjectPrepare.h>
#include <World/World.h>

// 능력의 부여, 회수, 객체의 수명이다. 시작과 끝은 AbilityListRun.cpp에, 비용과 재사용 대기는
// AbilityListCosts.cpp에, 효과가 주는 능력은 AbilityListEffects.cpp에, AbilityKit이 주는 능력은
// AbilityListKits.cpp에, 다시 저장한 에셋은 AbilityListRefresh.cpp에 있다.
namespace rocks::detail {

AbilityList::AbilityList(AbilitySystemState& owner, const SharedPtr<AbilityWorldState>& world,
                         const tags::TagDictionary* dictionary, Allocator& allocator) noexcept
    : owner_(owner), world_(world), allocator_(&allocator), component_(owner.Component().Handle()),
      pressedInputs_(allocator), blockedInputs_(allocator), grants_(allocator),
      changes_(allocator) {
    if (dictionary != nullptr) {
        blocks_.Emplace(*dictionary, allocator);
    }
}

Result<void> AbilityList::CheckUse() const noexcept {
    if (closed_ || !world_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    if (!blocks_.HasValue()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 저장한 상태로 바꾸는 가운데 받은 것은 곧 버려진다.
    return AttributeSolver::IsSolving() || owner_.IsReplacing()
               ? Result<void>::Failure(ErrorCode::Busy)
               : Result<void>::Success();
}

AbilityHandle AbilityList::HandleOf(const AbilityGrant& grant) const noexcept {
    return AbilityHandle{component_, grant.serial};
}

void AbilityList::Notify(AbilityEvent event, const AbilityGrant& grant) noexcept {
    event.ability = HandleOf(grant);
    event.definition = grant.asset;
    event.tags = grant.knowsTags ? &grant.tags : nullptr;
    TraceAbility(owner_, event, grant);
    owner_.NotifyAbility(event);
}

void AbilityList::ReportGrant(const AbilityGrant& grant, const char* problem) const noexcept {
    const AbilitySystemComponent& component = owner_.Component();
    Log::Error(LogAbilities,
               "The ability system of actor {Owner} can't use Ability {Asset}: {Problem}",
               component.GetWorld().GetEntityId(component.GetOwner()), grant.asset, problem);
}

bool AbilityList::HasAuthority() const noexcept {
    const auto* const gameplay =
        owner_.Component().GetWorld().GetSubsystem<GameplayWorldSubsystem>();
    return gameplay == nullptr || gameplay->HasAuthority();
}

const AbilityGrant* AbilityList::Find(uint64 serial) const noexcept {
    return FindShared(serial, false).Get();
}

SharedPtr<AbilityGrant> AbilityList::FindShared(uint64 serial, bool includeWaiting) const noexcept {
    for (const SharedPtr<AbilityGrant>& grant : grants_) {
        if (grant->serial == serial) {
            return grant;
        }
    }

    if (includeWaiting) {
        for (const Change& change : changes_) {
            if (change.kind == Change::Kind::Give && change.grant->serial == serial) {
                return change.grant;
            }
        }
    }

    return {};
}

// --- 부여와 회수 ---

Result<uint64> AbilityList::Give(AssetId asset, AbilityTemplateLease&& lease,
                                 const SharedPtr<const AbilityTemplateSet>& templates, float level,
                                 const AbilityGrantOptions& options) noexcept {
    auto made = MakeGrant(asset, level, options);
    if (!made) {
        return Result<uint64>::Failure(made.Error());
    }

    made.Value()->lease = Move(lease);
    made.Value()->templates = templates;
    return QueueGrant(Move(made.Value()));
}

Result<Optional<uint64>>
AbilityList::Restore(AssetId asset, const SharedPtr<const AbilityTemplateSet>& templates,
                     float level, const AbilityGrantOptions& options,
                     Span<const EffectSpecState::CallerValue> callerValues) noexcept {
    using Restored = Result<Optional<uint64>>;
    auto made = MakeGrant(asset, level, options);
    if (!made) {
        return Restored::Failure(made.Error());
    }

    const SharedPtr<AbilityGrant> grant = Move(made.Value());
    grant->templates = templates;
    if (auto copied = grant->callerValues.TryAppend(callerValues); !copied) {
        return Restored::Failure(copied.Error());
    }

    if (auto queued = QueueGrant(SharedPtr<AbilityGrant>(grant)); !queued) {
        return Restored::Failure(queued.Error());
    }

    // 받은 뒤 게임 코드가 뺀 것은 받은 것이다. 태그를 아는 것은 객체까지 만들었다는 뜻이다.
    return Restored::Success(grant->knowsTags || !grant->gone ? Optional<uint64>(grant->serial)
                                                              : Optional<uint64>{});
}

bool AbilityList::IsKept(const AbilityGrant& grant) const noexcept {
    if (grant.gone || grant.IsLeaving()) {
        return false;
    }

    for (const Change& change : changes_) {
        if (change.kind == Change::Kind::Remove && change.grant.Get() == &grant) {
            return false;
        }
    }

    return true;
}

Result<SharedPtr<AbilityGrant>>
AbilityList::MakeGrant(AssetId asset, float level, const AbilityGrantOptions& options) noexcept {
    using Made = Result<SharedPtr<AbilityGrant>>;
    if (auto usable = CheckUse(); !usable) {
        return Made::Failure(usable.Error());
    }

    const tags::TagDictionary& dictionary = blocks_.Value().Dictionary();
    auto made = SharedPtr<AbilityGrant>::TryMake(*allocator_, dictionary, *allocator_);
    if (!made) {
        return made;
    }

    AbilityGrant& grant = *made.Value();
    for (const tags::TagId tag : options.dynamicTags) {
        if (!dictionary.Contains(tag)) {
            return Made::Failure(ErrorCode::InvalidArgument);
        }

        if (auto added = grant.dynamicTags.TryAdd(tag); !added) {
            return Made::Failure(added.Error());
        }
    }

    if (auto copied = grant.tags.TryCopyFrom(grant.dynamicTags); !copied) {
        return Made::Failure(copied.Error());
    }

    if (options.inputTag.IsValid() && !dictionary.Contains(options.inputTag)) {
        return Made::Failure(ErrorCode::InvalidArgument);
    }

    grant.asset = asset;
    grant.level = level;
    grant.inputTag = options.inputTag;
    grant.sourceObject = options.sourceObject;
    grant.removeAfterActivation = options.removeAfterActivation;
    return made;
}

Result<uint64> AbilityList::QueueGrant(SharedPtr<AbilityGrant>&& grant) noexcept {
    using Given = Result<uint64>;
    // 미룬 부여를 할 때는 실패하지 않게 자리를 미리 잡는다.
    if (auto reserved = grants_.TryReserve(grants_.Size() + changes_.Size() + 1); !reserved) {
        return Given::Failure(reserved.Error());
    }

    const Lock lock(*this);
    grant->serial = lastSerial_ + 1;
    Change change;
    change.kind = Change::Kind::Give;
    change.grant = Move(grant);
    if (auto queued = Queue(Move(change)); !queued) {
        return Given::Failure(queued.Error());
    }

    return Given::Success(++lastSerial_);
}

Result<void> AbilityList::Remove(uint64 serial, AbilityRemoval how) noexcept {
    if (auto usable = CheckUse(); !usable) {
        return usable;
    }

    Change change;
    change.kind = Change::Kind::Remove;
    change.how = how;
    change.grant = FindShared(serial, true);
    if (!change.grant) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Lock lock(*this);
    return Queue(Move(change));
}

Result<void> AbilityList::Queue(Change&& change) noexcept {
    return exhausted_ ? Result<void>::Failure(ErrorCode::CapacityExceeded)
                      : changes_.TryPushBack(Move(change));
}

void AbilityList::RunChanges() noexcept {
    uint32 done = 0;
    while (hasEnded_ || !changes_.IsEmpty()) {
        if (hasEnded_) {
            hasEnded_ = false;
            SettleEnded();
            continue;
        }

        const usize next = FindNextChange();
        if (next == changes_.Size()) {
            // 스크립트가 돌아오면 다시 온다.
            break;
        }

        const Change change = Move(changes_[next]);
        (void)changes_.TryRemoveAt(next);
        if (++done == MaxChanges) {
            exhausted_ = true;
            ReportGrant(*change.grant, "abilities give, remove or restart each other without end; "
                                       "new changes are refused until this one is done");
        }

        RunChange(change);
    }

    exhausted_ = false;
}

void AbilityList::RunChange(const Change& change) noexcept {
    const SharedPtr<AbilityGrant>& grant = change.grant;
    switch (change.kind) {
    case Change::Kind::Give:
        if (grant->IsLeaving()) {
            // 준 효과나 AbilityKit이 그 사이에 거두었다.
            grant->gone = true;
            Notify({.kind = AbilityEventKind::Removed}, *grant);
            return;
        }

        // 자리는 Give가 잡았다.
        (void)grants_.TryPushBack(grant);
        StartReading(grant);
        return;
    case Change::Kind::Remove:
        if (change.how == AbilityRemoval::WhenEnded && grant->IsActive()) {
            grant->Leave(AbilityGrant::Leaving::WhenEnded);
        } else {
            Retire(grant);
        }

        return;
    case Change::Kind::Start: {
        grant->startWaiting = false;
        if (grant->gone || grant->IsLeaving()) {
            return;
        }

        if (grant->scriptReturns > MaxScriptRestarts && grant->scriptReturnFrame == world_->frame) {
            ReportGrant(*grant, "it restarts itself every time its script returns; it is not "
                                "started again in this frame");
            return;
        }

        if (change.cause == AbilityStartCause::Input && !grant->inputPressed &&
            StartsWhileHeld(*grant)) {
            // 기다리는 사이에 뗐다.
            return;
        }

        if (change.cause == AbilityStartCause::TagPresent) {
            // 기다리는 사이에 태그를 모두 잃었거나 이미 돌고 있으면 시작할 까닭이 없다.
            StartSelf(grant);
        } else {
            (void)StartAndReport(grant, {change.cause, change.event.Get()});
        }

        return;
    }
    }
}

bool AbilityList::ChangeWaits(usize index) const noexcept {
    const Change& change = changes_[index];
    const AbilityGrant& grant = *change.grant;
    if (grant.gone || !grant.primary || !grant.primary->waitsForScripts) {
        return false;
    }

    if (change.kind == Change::Kind::Start) {
        return true;
    }

    // 끝난 뒤에 빼라는 것은 앞서 기다리는 시작을 앞지르지 않는다.
    if (change.kind != Change::Kind::Remove || change.how != AbilityRemoval::WhenEnded) {
        return false;
    }

    for (usize earlier = 0; earlier < index; ++earlier) {
        if (changes_[earlier].kind == Change::Kind::Start &&
            changes_[earlier].grant.Get() == &grant) {
            return true;
        }
    }

    return false;
}

usize AbilityList::FindNextChange() const noexcept {
    for (usize index = 0; index < changes_.Size(); ++index) {
        if (!ChangeWaits(index)) {
            return index;
        }
    }

    return changes_.Size();
}

AbilityList::Change* AbilityList::FindWaitingStart(const AbilityGrant& grant) noexcept {
    for (Change& change : changes_) {
        if (change.kind == Change::Kind::Start && change.grant.Get() == &grant) {
            return &change;
        }
    }

    return nullptr;
}

void AbilityList::SettleEnded() noexcept {
    // 하나를 빼거나 바꾸는 동안 부른 게임 코드가 목록을 비울 수 있다.
    usize index = 0;
    while (index < grants_.Size()) {
        const SharedPtr<AbilityGrant> grant = grants_[index];
        if (grant->IsLeaving() &&
            (grant->leaving == AbilityGrant::Leaving::Now || !grant->IsActive())) {
            Retire(grant);
        } else if (CanRenew(*grant)) {
            // 끝나면 적어 둔 것이 없으므로 다시 보고 넘어간다.
            Renew(grant);
        } else {
            ++index;
        }
    }
}

void AbilityList::Retire(const SharedPtr<AbilityGrant>& grant) noexcept {
    if (grant->gone) {
        return;
    }

    // 아래의 부르기마다 컴포넌트가 World를 떠나 Close가 이 함수를 다시 부를 수 있다. 그때는 안쪽이
    // 남은 일을 마저 하고, 바깥은 gone을 보고 그만둔다.
    grant->Leave(AbilityGrant::Leaving::Now);
    if (const SharedPtr<AbilityInstance> primary = grant->primary) {
        EndNow(primary, true);
        FinishEnd(primary);
    }

    while (!grant->gone && !grant->executions.IsEmpty()) {
        const SharedPtr<AbilityInstance> instance = grant->executions.Last();
        EndNow(instance, true);
        FinishEnd(instance);
    }

    if (!grant->gone && grant->prepared) {
        grant->prepared = false;
        (void)Call(*grant->primary, [](Ability& ability) noexcept { ability.OnRemoved(); });
    }

    if (grant->gone) {
        return;
    }

    grant->gone = true;
    for (usize index = 0; index < grants_.Size(); ++index) {
        if (grants_[index].Get() == grant.Get()) {
            (void)grants_.TryRemoveAt(index);
            break;
        }
    }

    if (grant->primary) {
        ReleaseInstance(*grant->primary);
    }

    if (grant->nextPrimary) {
        ReleaseInstance(*grant->nextPrimary);
    }

    Notify({.kind = AbilityEventKind::Removed}, *grant);
}

// --- 준비 ---

void AbilityList::StartReading(const SharedPtr<AbilityGrant>& grant) noexcept {
    if (grant->templates) {
        // 다시 저장하기 전에 붙은 효과가 준 것이면 옛 사본이다.
        if (FindNextTemplates(*grant)) {
            grant->templates = Move(grant->nextTemplates);
            grant->nextTemplates.Reset();
            grant->definition = grant->nextDefinition;
        }

        Prepare(grant);
        return;
    }

    auto waiter = AbilityTemplateLease::Finished::TryCreate(
        *allocator_, [weak = WeakPtr<AbilitySystemState>(owner_.SharedFromThis()),
                      serial = grant->serial](ErrorCode error) noexcept {
            if (const SharedPtr<AbilitySystemState> state = weak.Lock()) {
                state->Abilities().OnRead(serial, error);
            }
        });
    // 이미 다 읽은 사본이면 여기서 바로 준비한다.
    const Result<void> waiting = waiter ? grant->lease.OnFinished(Move(waiter.Value()))
                                        : Result<void>::Failure(waiter.Error());
    if (!waiting) {
        OnRead(grant->serial, waiting.Error());
    }
}

void AbilityList::OnRead(uint64 serial, ErrorCode error) noexcept {
    const SharedPtr<AbilityGrant> grant = FindShared(serial, false);
    if (!grant) {
        return;
    }

    const Lock lock(*this);
    if (error != ErrorCode::None) {
        ReportGrant(*grant, ErrorCodeName(error));
        Retire(grant);
        return;
    }

    grant->templates = grant->lease.Templates();
    Prepare(grant);
}

void AbilityList::Prepare(const SharedPtr<AbilityGrant>& grant) noexcept {
    const auto made = [&]() noexcept -> Result<void> {
        if (auto resolved = ResolveClass(*grant); !resolved) {
            return resolved;
        }

        auto instance = MakeInstance(*grant);
        if (!instance) {
            return Result<void>::Failure(instance.Error());
        }

        if (grant->gone) {
            ReleaseInstance(*instance.Value());
            return Result<void>::Success();
        }

        grant->primary = Move(instance.Value());
        return Result<void>::Success();
    }();
    if (grant->gone) {
        // 객체를 만드는 가운데 컴포넌트가 World를 떠났다.
        return;
    }

    if (!made) {
        ReportGrant(*grant, ErrorCodeName(made.Error()));
        Retire(grant);
        return;
    }

    grant->prepared = true;
    grant->knowsTags = true;
    if (TellGranted(grant)) {
        grant->granted = true;
        Notify({.kind = AbilityEventKind::Granted}, *grant);
        if (!grant->startCancelled) {
            StartSelf(grant);
        }

        grant->startCancelled = false;
    }
}

bool AbilityList::TellGranted(const SharedPtr<AbilityGrant>& grant) noexcept {
    const Using use(grant->primary);
    (void)Call(*grant->primary, [](Ability& ability) noexcept { ability.OnGranted(); });
    return !grant->gone;
}

Result<void> AbilityList::ResolveClass(AbilityGrant& grant) noexcept {
    const AbilityDefinitionTemplate& data = grant.Definition();
    for (const tags::TagId tag : data.abilityTags.Tags()) {
        if (auto added = grant.tags.TryAdd(tag); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    TypeRegistry& types = owner_.Component().GetWorld().Objects().Types();
    auto type = types.AcquireDerivedClass(data.ability, TypeIdOf<Ability>());
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    grant.type = Move(type.Value());
    return LinkParameters(grant);
}

Result<void> AbilityList::RefreshClass(AbilityGrant& grant) noexcept {
    World& world = owner_.Component().GetWorld();
    auto type = world.Objects().Types().AcquireDerivedClass(grant.type.Id(), TypeIdOf<Ability>());
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (type.Value().Revision() == grant.type.Revision()) {
        return Result<void>::Success();
    }

    // 실패하면 다음에 다시 잇도록 앞의 클래스를 남긴다.
    TypeLease previousType = Move(grant.type);
    Array<PropertyBagObjectLink> previousLinks = Move(grant.links);
    grant.type = Move(type.Value());
    grant.links = Array<PropertyBagObjectLink>(*allocator_);
    auto linked = LinkParameters(grant);
    if (!linked) {
        grant.type = Move(previousType);
        grant.links = Move(previousLinks);
    }

    return linked;
}

Result<void> AbilityList::LinkParameters(AbilityGrant& grant) noexcept {
    const AbilityDefinitionTemplate& data = grant.Definition();
    World& world = owner_.Component().GetWorld();
    ObjectRegistry& registry = world.Objects();
    const Span<const PropertyBagPropertyDesc> descs = data.parameters.Descs();
    if (auto reserved = grant.links.TryReserve(descs.Size()); !reserved) {
        return reserved;
    }

    for (const PropertyBagPropertyDesc& desc : descs) {
        auto link = PropertyBagObjectLink::ToObject(registry, world.Access(), grant.type,
                                                    data.parameters, desc);
        if (!link) {
            return Result<void>::Failure(link.Error());
        }

        (void)grant.links.TryPushBack(Move(link.Value()));
    }

    return Result<void>::Success();
}

// --- 객체 ---

Result<SharedPtr<AbilityInstance>> AbilityList::MakeInstance(AbilityGrant& grant) noexcept {
    using Made = Result<SharedPtr<AbilityInstance>>;
    World& world = owner_.Component().GetWorld();
    ObjectRegistry& registry = world.Objects();
    const bool isScript = grant.type.Ops().externalInstance.lifecycle != nullptr;
    auto object = MakeObject(grant, isScript);
    if (!object) {
        return Made::Failure(object.Error());
    }

    const ObjectHandle handle = object.Value().Handle();
    auto instance =
        SharedPtr<AbilityInstance>::TryMake(*allocator_, *allocator_, *this, grant, handle);
    if (!instance) {
        if (isScript) {
            world.DestroyScriptObject(handle);
        }

        return instance;
    }

    instance.Value()->isScript = isScript;

    // 참조 배열은 그 주인을 쥔 동안에만 바꿀 수 있다.
    auto held =
        world.With<AbilitySystemComponent>(component_, [&](AbilitySystemComponent& owner) noexcept {
            return registry.AddReference(world.Access(), owner.Handle(), owner.abilityObjects_,
                                         handle);
        });
    if (!held) {
        if (isScript) {
            world.DestroyScriptObject(handle);
        }

        return Made::Failure(held.Error());
    }

    AbilityInstance& made = *instance.Value();
    if (!Call(made, [&](Ability& ability) noexcept {
            ability.instance_ = &made;
            ability.world_ = &world;
        })) {
        ReleaseInstance(made);
        return Made::Failure(ErrorCode::Destroyed);
    }

    return instance;
}

Result<RootRef<Object>> AbilityList::MakeObject(AbilityGrant& grant, bool isScript) noexcept {
    using Made = Result<RootRef<Object>>;
    World& world = owner_.Component().GetWorld();
    if (!isScript) {
        auto object = world.Objects().NewObject<Object>(world.Access(), grant.type.Id());
        if (!object) {
            return object;
        }

        auto written = WriteParameters(world, grant, object.Value().Handle());
        return written ? Move(object) : Made::Failure(written.Error());
    }

    if (!world_->scriptFunctions.HasValue()) {
        auto found = AbilityScriptFunctions::Find(world.Objects().Types());
        if (!found) {
            return Made::Failure(found.Error());
        }

        world_->scriptFunctions.Emplace(found.Value());
    }

    if (auto refreshed = RefreshClass(grant); !refreshed) {
        return Made::Failure(refreshed.Error());
    }

    // 필드의 초기값을 정한 뒤에 쓴다.
    ScriptObjectPrepare prepare;
    prepare.run = [](void* context, World& target, ObjectHandle object) noexcept {
        return WriteParameters(target, *static_cast<const AbilityGrant*>(context), object);
    };
    prepare.context = &grant;
    return world.CreateScriptObject(grant.type.Id(), ObjectHandle{}, prepare);
}

Result<void> AbilityList::WriteParameters(World& world, const AbilityGrant& grant,
                                          ObjectHandle object) noexcept {
    const ObjectAccessScope scope(world.Access());
    for (const PropertyBagObjectLink& link : grant.links) {
        if (auto written =
                link.Write(world.Objects(), world.Access(), object, grant.Definition().parameters);
            !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

void AbilityList::ReleaseInstance(AbilityInstance& instance) noexcept {
    if (instance.grant == nullptr) {
        return;
    }

    (void)Call(instance, [](Ability& ability) noexcept { ability.instance_ = nullptr; });
    instance.grant = nullptr;
    instance.scriptObjects.Clear();
    instance.priceObject.Reset();
    World& world = owner_.Component().GetWorld();
    auto released =
        world.With<AbilitySystemComponent>(component_, [&](AbilitySystemComponent& owner) noexcept {
            return world.Objects().RemoveReference(world.Access(), owner.Handle(),
                                                   owner.abilityObjects_, instance.object);
        });
    if (!released) {
        Log::Warning(LogAbilities, "Could not release an ability object: {Error}",
                     ErrorCodeName(released.Error()));
    }

    if (instance.isScript) {
        // 기다리던 실행을 취소하고, 스크립트 안이면 그것이 돌아온 뒤에 없앤다.
        world.DestroyScriptObject(instance.object);
    }
}

// --- 컴포넌트가 부르는 것 ---

void AbilityList::Begin() noexcept {
    begun_ = true;
    const Lock lock(*this);
    for (usize index = 0; index < grants_.Size(); ++index) {
        const SharedPtr<AbilityGrant> grant = grants_[index];
        if (grant->prepared) {
            StartSelf(grant);
        }
    }
}

void AbilityList::OnAvatarSet() noexcept {
    const auto tell = [this](const SharedPtr<AbilityInstance>& instance) noexcept {
        const Using use(instance);
        (void)Call(*instance, [](Ability& ability) noexcept { ability.OnAvatarSet(); });
    };
    if (closed_) {
        return;
    }

    const Lock lock(*this);
    for (usize index = 0; index < grants_.Size(); ++index) {
        const SharedPtr<AbilityGrant> grant = grants_[index];
        if (!grant->prepared) {
            continue;
        }

        tell(SharedPtr<AbilityInstance>(grant->primary));
        // 부르는 동안 끝난 것은 목록에서 빠지므로 뒤에서부터 본다.
        for (usize left = grant->executions.Size(); left != 0; --left) {
            if (left <= grant->executions.Size()) {
                tell(SharedPtr<AbilityInstance>(grant->executions[left - 1]));
            }
        }

        if (!grant->gone) {
            StartSelf(grant);
        }
    }
}

uint32 AbilityList::RemapHandles(ActorRegenerationRemap remap, void* user) noexcept {
    uint32 changed = 0;
    for (const SharedPtr<AbilityGrant>& grant : grants_) {
        changed += RemapRegenerationHandle(grant->sourceObject, remap, user);
    }

    return changed;
}

void AbilityList::Close() noexcept {
    if (closed_) {
        return;
    }

    closed_ = true;
    pressedInputs_.Clear();
    RemoveAll();
}

void AbilityList::RemoveAll() noexcept {
    const Lock lock(*this);
    const Array<Change> waiting = Move(changes_);
    for (const Change& change : waiting) {
        if (change.kind == Change::Kind::Give) {
            change.grant->gone = true;
            Notify({.kind = AbilityEventKind::Removed}, *change.grant);
        }
    }

    while (!grants_.IsEmpty()) {
        Retire(SharedPtr<AbilityGrant>(grants_[0]));
    }
}

} // namespace rocks::detail
