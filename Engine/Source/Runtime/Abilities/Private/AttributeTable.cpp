#include "AttributeTable.h"

#include "AbilitySystemState.h"
#include "AbilityWorldState.h"
#include "AttributeFields.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AttributeSet.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectFieldEdit.h>
#include <Object/ObjectFieldView.h>
#include <Object/RuntimeTypeOps.h>
#include <Platform/PlatformMath.h>
#include <World/ScriptObjectHost.h>
#include <World/World.h>

namespace rocks::detail {

AttributeTable::AttributeTable(AbilitySystemState& owner, AbilitySystemComponent& component,
                               Allocator& allocator) noexcept
    : owner_(owner), component_(component), allocator_(&allocator), sets_(allocator),
      parked_(allocator), nodes_(allocator), index_(allocator), solver_(allocator),
      dirty_(allocator) {
}

// 묶음 객체를 빌려 function을 부른다. 반환: 불렀는지. 부르는 동안 묶음을 붙이고 떼는 일은
// Busy다.
template <class Function>
bool AttributeTable::CallSet(const AttributeSetRecord& set, Function&& function) noexcept {
    ++hookDepth_;
    const bool called =
        component_.GetWorld().With<AttributeSet>(set.object, Forward<Function>(function)).IsOk();
    --hookDepth_;
    return called;
}

// --- 묶음 ---

Result<void> AttributeTable::CheckAttachable(const TypeLease& type) const noexcept {
    if (HasFlag(type.Schema().flags, TypeFlags::Abstract)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const UniquePtr<AttributeSetRecord>& set : sets_) {
        if (Conflicts(*set, type)) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return Result<void>::Success();
}

bool AttributeTable::Conflicts(const AttributeSetRecord& set,
                               const TypeLease& type) const noexcept {
    if (set.type.IsA(type.Id()) || type.IsA(set.type.Id())) {
        return true;
    }

    // 같은 기반을 둔 두 묶음은 기반의 수치가 겹친다.
    for (const FieldSchema& field : type.Schema().fields) {
        const AttributeNode* const node =
            IsAttributeField(field) ? Find(AttributeKey{field.id}) : nullptr;
        if (node != nullptr && node->set == &set) {
            return true;
        }
    }

    return false;
}

Result<void> AttributeTable::FindConflicts(TypeId type, Array<ObjectHandle>& out) const noexcept {
    const auto lease = component_.GetWorld().Objects().Types().Acquire(type);
    if (!lease) {
        return lease.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Result<void>::Success();
    }

    for (const UniquePtr<AttributeSetRecord>& set : sets_) {
        if (!Conflicts(*set, lease.Value())) {
            continue;
        }

        if (auto added = out.TryPushBack(set->object); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<ObjectHandle> AttributeTable::AddSet(TypeId type,
                                            Span<const AttributeInitial> initial) noexcept {
    using Added = Result<ObjectHandle>;
    if (IsInHook()) {
        return Added::Failure(ErrorCode::Busy);
    }

    World& world = component_.GetWorld();
    ObjectRegistry& registry = world.Objects();
    auto lease = registry.Types().AcquireDerivedClass(type, TypeIdOf<AttributeSet>());
    if (!lease) {
        return Added::Failure(lease.Error());
    }

    if (auto checked = CheckAttachable(lease.Value()); !checked) {
        return Added::Failure(checked.Error());
    }

    const bool isScript = lease.Value().Ops().externalInstance.lifecycle != nullptr;
    auto record = UniquePtr<AttributeSetRecord>::TryMake(
        *allocator_, AttributeSetRecord{Move(lease.Value()), ObjectHandle{}, this, isScript});
    if (!record) {
        return Added::Failure(record.Error());
    }

    if (auto reserved = sets_.TryReserve(sets_.Size() + 1); !reserved) {
        return Added::Failure(reserved.Error());
    }

    AttributeSetRecord& set = *record.Value();
    auto made = MakeObject(set);
    auto attached =
        made ? HoldObject(set, made.Value().Handle()) : Result<void>::Failure(made.Error());
    if (attached) {
        attached = AttachSet(Move(record.Value()), initial);
    }

    // 붙이지 못했어도 스크립트가 바꾼 것이 있을 수 있다.
    Array<SharedPtr<AbilitySystemState>> others(*allocator_);
    FlushWith(others);
    return attached ? Added::Success(made.Value().Handle()) : Added::Failure(attached.Error());
}

Result<RootRef<Object>> AttributeTable::MakeObject(const AttributeSetRecord& set) noexcept {
    using Made = Result<RootRef<Object>>;
    World& world = component_.GetWorld();
    if (!set.isScript) {
        return world.Objects().NewObject<Object>(world.Access(), set.type.Id());
    }

    const SharedPtr<AbilityWorldState>& state = owner_.WorldState();
    if (!state) {
        return Made::Failure(ErrorCode::NotReady);
    }

    // 스크립트에 수치를 이름으로 준다.
    if (world.Objects().Names() == nullptr) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    if (!state->attributeFunctions.HasValue()) {
        auto found = AttributeScriptFunctions::Find(world.Objects().Types());
        if (!found) {
            return Made::Failure(found.Error());
        }

        state->attributeFunctions.Emplace(found.Value());
    }

    return world.CreateScriptObject(set.type.Id(), ObjectHandle{}, ScriptObjectPrepare{});
}

Result<void> AttributeTable::HoldObject(AttributeSetRecord& set, ObjectHandle object) noexcept {
    World& world = component_.GetWorld();
    // 참조 배열은 그 주인을 쥔 동안에만 바꿀 수 있다.
    auto held = world.With<AbilitySystemComponent>(
        component_.Handle(), [&](AbilitySystemComponent& owner) noexcept {
            return world.Objects().AddReference(world.Access(), owner.Handle(),
                                                owner.attributeSetObjects_, object);
        });
    if (held) {
        set.object = object;
    } else if (set.isScript) {
        world.DestroyScriptObject(object);
    }

    return held;
}

Result<void> AttributeTable::AttachSet(UniquePtr<AttributeSetRecord> record,
                                       Span<const AttributeInitial> initial) noexcept {
    AttributeSetRecord& set = *record;
    auto attached = AttachFields(set);
    if (attached) {
        attached = ApplyDefaults(set);
    }

    if (attached) {
        ApplyInitial(set, initial);
        attached = WriteInitial(set);
    }

    // 자리는 위에서 잡았다. hook이 묶음을 찾을 수 있게 세기 전에 넣는다.
    (void)sets_.TryPushBack(Move(record));
    if (attached) {
        attached = SettleInitial(set);
    }

    if (!attached) {
        DetachFields(set);
        ReleaseObject(set);
        // 묶음을 붙이고 떼는 일은 hook 안에서 Busy라 끝의 것이 이 묶음이다.
        (void)sets_.TryPopBack();
    }

    return attached;
}

Result<void> AttributeTable::AttachFields(AttributeSetRecord& set) noexcept {
    World& world = component_.GetWorld();
    ObjectRegistry& registry = world.Objects();
    const TypeSchema& schema = set.type.Schema();
    Array<AttributeSet::Member> members(*allocator_);
    for (usize index = 0; index < schema.fields.Size(); ++index) {
        const FieldSchema& field = schema.fields[index];
        if (!IsAttributeField(field)) {
            continue;
        }

        const StringView name = AttributeFieldName(field);
        const RuntimeFieldOps* const ops = set.type.FieldOps(index);
        if (HasFlag(field.flags, FieldFlags::ReadOnly) &&
            (ops == nullptr || ops->setter == nullptr)) {
            Log::Error(LogAbilities,
                       "Attribute {Set}.{Attribute} is read-only, so the set cannot be attached; "
                       "declare it with 'var' in Sparks and without ReadOnly in C++",
                       set.type.Name(), name);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }

        const AttributeKey key{field.id};
        auto node = FindOrAdd(key);
        if (!node) {
            return Result<void>::Failure(node.Error());
        }

        ObjectFieldView view(*allocator_);
        if (auto opened = view.Open(registry, world.Access(), set.object, set.type.Id(), field.id);
            !opened) {
            return opened;
        }

        const auto* const value = static_cast<const AttributeValue*>(view.Value());
        // 값의 자리가 객체 안에 있는 C++ 필드만 주소로 찾을 수 있다.
        if (!set.type.IsExternalField(index) && (ops == nullptr || ops->getter == nullptr)) {
            if (auto pushed = members.TryPushBack(AttributeSet::Member{key, value}); !pushed) {
                return pushed;
            }
        }

        AttributeNode& attribute = *node.Value();
        attribute.set = &set;
        attribute.name = name;
        attribute.shape = ObjectFieldShape::Of(set.type, index);
        attribute.value = *value;
        attribute.base = value->baseValue;
        attribute.rule = AttributeStackRule::All;
        if (NamePool* const names = registry.Names(); names != nullptr && set.isScript) {
            const auto interned = names->TryIntern(name);
            if (!interned) {
                return Result<void>::Failure(interned.Error());
            }

            attribute.scriptName = interned.Value();
        }
    }

    const bool prepared = CallSet(set, [&](AttributeSet& object) noexcept {
        object.members_ = Move(members);
        object.record_ = &set;
    });
    if (!prepared) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    for (const SharedPtr<AttributeNode>& node : nodes_) {
        if (node->set == &set) {
            (void)CallSet(set, [&](AttributeSet& object) noexcept {
                node->rule = object.StackRule(node->key);
            });
        }
    }

    return Result<void>::Success();
}

void AttributeTable::Refresh(AttributeSetRecord& set) noexcept {
    if (!set.isScript) {
        return;
    }

    World& world = component_.GetWorld();
    if (const uint32 revision = world.ScriptRevision(); revision != set.scriptRevision) {
        // 함수 본문만 바뀌면 클래스의 revision은 그대로다.
        set.scriptRevision = revision;
        set.reportedScripts = 0;
        set.reportedUnattached = false;
    }

    ObjectRegistry& registry = world.Objects();
    auto type = registry.Types().Acquire(set.type.Id());
    if (!type || type.Value().Revision() == set.type.Revision()) {
        return;
    }

    const auto fieldOf = [](const TypeLease& owner, const Guid& id) noexcept {
        const FieldSchema* found = nullptr;
        for (const FieldSchema& field : owner.Schema().fields) {
            found = field.id == id ? &field : found;
        }

        return found;
    };
    // 이름을 모두 넣은 뒤에 바꾼다. 넣지 못하면 다음에 다시 한다. 이름 pool은 묶음을 만들 때
    // 보았다.
    NamePool& names = *registry.Names();
    for (const SharedPtr<AttributeNode>& node : nodes_) {
        const FieldSchema* const field =
            node->set == &set ? fieldOf(type.Value(), node->key.field) : nullptr;
        if (field != nullptr && !names.TryIntern(AttributeFieldName(*field))) {
            return;
        }
    }

    if (!set.attached.IsValid()) {
        set.attached = Move(set.type);
    }

    set.type = Move(type.Value());
    for (const SharedPtr<AttributeNode>& node : nodes_) {
        if (node->set != &set) {
            continue;
        }

        if (const FieldSchema* const field = fieldOf(set.type, node->key.field)) {
            node->name = AttributeFieldName(*field);
            node->scriptName = names.TryIntern(node->name).Value();
        } else {
            // 없어진 수치도 로그에는 이름이 나온다. 붙어 있는 수치는 모두 이 클래스에 있었다.
            node->name = AttributeFieldName(*fieldOf(set.attached, node->key.field));
        }
    }
}

Result<void> AttributeTable::ApplyDefaults(const AttributeSetRecord& set) noexcept {
    const SharedPtr<AbilityWorldState>& state = owner_.WorldState();
    if (!state || state->attributeDefaults.IsEmpty()) {
        return Result<void>::Success();
    }

    // 묶음의 클래스부터 기반으로 올라간다.
    TypeRegistry& types = component_.GetWorld().Objects().Types();
    Array<TypeId> classes(*allocator_);
    for (TypeId current = set.type.Id();
         current != TypeId{} && current != TypeIdOf<AttributeSet>();) {
        const auto type = types.Acquire(current);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (auto added = classes.TryPushBack(current); !added) {
            return added;
        }

        current = type.Value().Schema().baseType;
    }

    for (usize left = classes.Size(); left != 0; --left) {
        for (const WeakPtr<const AttributeDefaultsGroup>& weak : state->attributeDefaults) {
            const SharedPtr<const AttributeDefaultsGroup> group = weak.Lock();
            if (!group) {
                continue;
            }

            for (const AttributeSetEntry& entry : group->entries) {
                if (entry.set.Id() == classes[left - 1]) {
                    ApplyInitial(set, entry.initial.View());
                }
            }
        }
    }

    return Result<void>::Success();
}

void AttributeTable::ApplyInitial(const AttributeSetRecord& set,
                                  Span<const AttributeInitial> initial) noexcept {
    NamePool* const names = component_.GetWorld().Objects().Names();
    for (const AttributeInitial& entry : initial) {
        NameLease name;
        if (names != nullptr) {
            if (auto acquired = names->Acquire(entry.attribute)) {
                name = Move(acquired.Value());
            }
        }

        auto* const node =
            const_cast<AttributeNode*>(Find(AttributeKey::Find(set.type.Schema(), name.View())));
        if (node == nullptr) {
            Log::Error(
                LogAbilities,
                "Attribute set {Set} has no attribute {Attribute}; its initial value is ignored",
                set.type.Name(), name.View());
            continue;
        }

        if (!platform::PlatformMath::IsFinite(entry.value)) {
            Log::Error(
                LogAbilities,
                "The initial value of {Set}.{Attribute} is not a finite number; it is ignored",
                set.type.Name(), node->name);
            continue;
        }

        node->base = entry.value;
    }
}

Result<void> AttributeTable::WriteInitial(const AttributeSetRecord& set) noexcept {
    for (const SharedPtr<AttributeNode>& node : nodes_) {
        if (node->set != &set) {
            continue;
        }

        const AttributeValue first{node->base, node->base};
        if (auto written = WriteField(*node, first); !written) {
            return written;
        }

        node->value = first;
    }

    return Result<void>::Success();
}

Result<void> AttributeTable::EvaluateSet(const AttributeSetRecord* set) noexcept {
    usize count = 0;
    for (const SharedPtr<AttributeNode>& node : nodes_) {
        count += IsIn(*node, set) ? 1u : 0u;
    }

    // 수치마다 앞의 하나를 읽는 사슬이면 수치의 수만큼 돌아야 끝난다.
    bool changed = true;
    for (usize pass = 0; changed && pass <= count; ++pass) {
        for (const SharedPtr<AttributeNode>& node : nodes_) {
            if (IsIn(*node, set)) {
                node->dirty = true;
                node->attachValue = node->value.currentValue;
            }
        }

        Array<SharedPtr<AbilitySystemState>> others(*allocator_);
        if (auto solved = SolveDirty(others); !solved) {
            return solved;
        }

        // 묶음을 다 붙인 뒤에 알린다.
        for (const SharedPtr<AbilitySystemState>& other : others) {
            AttributeSolver::FlushLater(*other);
        }

        changed = false;
        for (const SharedPtr<AttributeNode>& node : nodes_) {
            if (!IsIn(*node, set)) {
                continue;
            }

            if (node->dirty) {
                // 까닭은 로그에 있다. 할당 실패는 부르는 쪽이 되돌릴 수 있게 그대로 알린다.
                return Result<void>::Failure(writeError_ == ErrorCode::OutOfMemory
                                                 ? ErrorCode::OutOfMemory
                                                 : ErrorCode::DependencyFailed);
            }

            changed = changed || node->value.currentValue != node->attachValue;
        }
    }

    return Result<void>::Success();
}

bool AttributeTable::ClampOnce(const AttributeSetRecord* set) noexcept {
    bool changed = false;
    for (const SharedPtr<AttributeNode>& node : nodes_) {
        if (!IsIn(*node, set)) {
            continue;
        }

        float clamped = node->base;
        (void)CallSet(*node->set, [&](AttributeSet& object) noexcept {
            clamped = object.ClampBase(node->key, node->base);
        });
        if (platform::PlatformMath::IsFinite(clamped)) {
            const bool cut = clamped != node->base;
            node->baseClamped = node->baseClamped || cut;
            changed = changed || cut;
            node->base = clamped;
        } else {
            ReportClampBase(*node);
        }
    }

    return changed;
}

Result<uint32> AttributeTable::ClampSettled(const AttributeSetRecord* set) noexcept {
    using Clamped = Result<uint32>;
    usize count = 0;
    for (const SharedPtr<AttributeNode>& node : nodes_) {
        node->baseClamped = false;
        count += IsIn(*node, set) ? 1u : 0u;
    }

    // 수치마다 앞의 하나에 잘리는 사슬이면 수치의 수만큼 돌아야 끝난다.
    bool changed = true;
    for (usize pass = 0; changed && pass <= count; ++pass) {
        changed = ClampOnce(set);
        if (changed) {
            if (auto evaluated = EvaluateSet(set); !evaluated) {
                return Clamped::Failure(evaluated.Error());
            }
        }
    }

    if (changed) {
        Log::Error(LogAbilities,
                   "The ClampBase functions of actor {Owner} keep changing each other's attributes",
                   component_.GetWorld().GetEntityId(component_.GetOwner()));
    }

    uint32 clamped = 0;
    for (const SharedPtr<AttributeNode>& node : nodes_) {
        clamped += node->baseClamped ? 1u : 0u;
    }

    return Clamped::Success(clamped);
}

Result<void> AttributeTable::SettleInitial(const AttributeSetRecord& set) noexcept {
    // 살아 있는 효과가 최대 체력을 올리고 있을 수 있다. 바탕값을 자르기 전에 지금 값을 먼저 세야
    // 체력이 옛 최대에 잘리지 않는다.
    if (auto evaluated = EvaluateSet(&set); !evaluated) {
        return evaluated;
    }

    // 대상에 이 묶음이 없어 크기를 셈하지 못했던 변경도 자르기 전에 듣게 한다.
    if (owner_.Effects().OnAttributesAppeared()) {
        if (auto evaluated = EvaluateSet(&set); !evaluated) {
            return evaluated;
        }
    }

    if (auto clamped = ClampSettled(&set); !clamped) {
        return Result<void>::Failure(clamped.Error());
    }

    // 묶음이 생긴 것은 값이 바뀐 것이 아니다.
    for (const SharedPtr<AttributeNode>& node : nodes_) {
        if (node->set == &set) {
            node->reported = node->value.currentValue;
        }
    }

    return Result<void>::Success();
}

void AttributeTable::DetachFields(const AttributeSetRecord& set) noexcept {
    for (const SharedPtr<AttributeNode>& node : nodes_) {
        if (node->set == &set) {
            node->set = nullptr;
            node->name = {};
            node->dirty = false;
        }
    }

    (void)CallSet(set, [](AttributeSet& object) noexcept {
        object.members_.Empty();
        object.record_ = nullptr;
    });
}

void AttributeTable::ReleaseObject(const AttributeSetRecord& set) noexcept {
    World& world = component_.GetWorld();
    auto released = world.With<AbilitySystemComponent>(
        component_.Handle(), [&](AbilitySystemComponent& owner) noexcept {
            return world.Objects().RemoveReference(world.Access(), owner.Handle(),
                                                   owner.attributeSetObjects_, set.object);
        });
    if (!released) {
        Log::Warning(LogAbilities, "Could not release attribute set {Set}: {Error}",
                     set.type.Name(), ErrorCodeName(released.Error()));
    }

    if (set.isScript) {
        // 기다리던 실행을 취소하고, 스크립트 안이면 그것이 돌아온 뒤에 없앤다.
        world.DestroyScriptObject(set.object);
    }
}

Result<void> AttributeTable::RemoveSet(TypeId type) noexcept {
    if (IsInHook()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    for (usize index = 0; index < sets_.Size(); ++index) {
        if (!sets_[index]->type.IsA(type)) {
            continue;
        }

        DetachFields(*sets_[index]);
        ReleaseObject(*sets_[index]);
        return sets_.TryRemoveAt(index);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

ObjectHandle AttributeTable::FindSet(TypeId type) const noexcept {
    for (const UniquePtr<AttributeSetRecord>& set : sets_) {
        if (set->type.IsA(type)) {
            return set->object;
        }
    }

    return {};
}

bool AttributeTable::HasExactSet(TypeId type) const noexcept {
    for (const UniquePtr<AttributeSetRecord>& set : sets_) {
        if (set->type.Id() == type) {
            return true;
        }
    }

    return false;
}

Result<void> AttributeTable::Park(ObjectHandle object) noexcept {
    for (usize index = 0; index < sets_.Size(); ++index) {
        AttributeSetRecord* const set = sets_[index].Get();
        if (!(set->object == object)) {
            continue;
        }

        ParkedAttributeSet parked(*allocator_);
        for (const SharedPtr<AttributeNode>& node : nodes_) {
            if (node->set != set) {
                continue;
            }

            if (auto added = parked.attributes.TryPushBack({.node = node.Get(),
                                                            .name = node->name,
                                                            .scriptName = node->scriptName,
                                                            .shape = node->shape,
                                                            .value = node->value,
                                                            .base = node->base,
                                                            .reported = node->reported,
                                                            .rule = node->rule});
                !added) {
                return added;
            }
        }

        if (auto reserved = parked_.TryReserve(parked_.Size() + 1); !reserved) {
            return reserved;
        }

        for (const ParkedAttributeSet::Attribute& attribute : parked.attributes) {
            attribute.node->set = nullptr;
            attribute.node->name = {};
            attribute.node->dirty = false;
        }

        parked.record = Move(sets_[index]);
        (void)parked_.TryPushBack(Move(parked));
        return sets_.TryRemoveAt(index);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

void AttributeTable::UnparkAll() noexcept {
    while (!parked_.IsEmpty()) {
        ParkedAttributeSet parked = Move(parked_.Last());
        (void)parked_.TryPopBack();
        AttributeSetRecord& set = *parked.record;
        for (const ParkedAttributeSet::Attribute& attribute : parked.attributes) {
            AttributeNode& node = *attribute.node;
            node.set = &set;
            node.name = attribute.name;
            node.scriptName = attribute.scriptName;
            node.shape = attribute.shape;
            node.value = attribute.value;
            node.base = attribute.base;
            node.reported = attribute.reported;
            node.rule = attribute.rule;
        }

        // 내리기 전의 자리가 남아 있어 할당하지 않는다.
        (void)sets_.TryPushBack(Move(parked.record));
        // 그 사이 효과가 셈하지 못했던 변경을 더했을 수 있다.
        (void)EvaluateSet(&set);
    }
}

void AttributeTable::DiscardParked() noexcept {
    for (const ParkedAttributeSet& parked : parked_) {
        DetachFields(*parked.record);
        ReleaseObject(*parked.record);
    }

    parked_.Clear();
}

void AttributeTable::Close() noexcept {
    ROCKS_ASSERT(!IsInHook());
    DiscardParked();
    for (const UniquePtr<AttributeSetRecord>& set : sets_) {
        DetachFields(*set);
        ReleaseObject(*set);
    }

    firstPending_ = nullptr;
    lastPending_ = nullptr;
    dirty_.Clear();
    index_.Clear();
    for (const SharedPtr<AttributeNode>& node : nodes_) {
        node->table = nullptr;
    }

    nodes_.Clear();
    sets_.Clear();
}

// --- 값 ---

const AttributeNode* AttributeTable::Find(const AttributeKey& key) const noexcept {
    AttributeNode* const* const found = index_.Find(key);
    return found != nullptr && (*found)->HasValue() ? *found : nullptr;
}

SharedPtr<AttributeNode> AttributeTable::Share(const AttributeKey& key) const noexcept {
    const AttributeNode* const found = Find(key);
    for (const SharedPtr<AttributeNode>& node : nodes_) {
        if (node.Get() == found) {
            return node;
        }
    }

    return {};
}

Result<AttributeNode*> AttributeTable::FindOrAdd(const AttributeKey& key) noexcept {
    using Found = Result<AttributeNode*>;
    if (AttributeNode* const* const found = index_.Find(key)) {
        return Found::Success(*found);
    }

    auto node = SharedPtr<AttributeNode>::TryMake(*allocator_, *this, key, *allocator_);
    if (!node) {
        return Found::Failure(node.Error());
    }

    if (auto reserved = nodes_.TryReserve(nodes_.Size() + 1); !reserved) {
        return Found::Failure(reserved.Error());
    }

    if (auto reserved = dirty_.TryReserve(nodes_.Size() + 1); !reserved) {
        return Found::Failure(reserved.Error());
    }

    AttributeNode* const added = node.Value().Get();
    if (auto inserted = index_.Insert(key, added); !inserted) {
        return Found::Failure(inserted.Error());
    }

    (void)nodes_.TryPushBack(Move(node.Value()));
    return Found::Success(added);
}

Result<void> AttributeTable::DescribeAttribute(const AttributeNode& node,
                                               StringBuilderBase& out) const noexcept {
    return node.HasValue() ? out.TryAppendFormat("{}.{}", node.set->type.Name(), node.name)
                           : out.TryAppendFormat("{}", node.key.field);
}

Result<void> AttributeTable::WriteField(const AttributeNode& node,
                                        const AttributeValue& value) noexcept {
    World& world = component_.GetWorld();
    ObjectRegistry& registry = world.Objects();
    ObjectFieldEdit edit(registry.ObjectAllocator());
    // 다시 읽은 스크립트에서 필드가 다른 형식이 되었으면 쓰지 않는다.
    if (auto opened = edit.Open(registry, world.Access(), node.set->object, node.set->type.Id(),
                                node.key.field, &node.shape);
        !opened) {
        return opened;
    }

    auto& field = *static_cast<AttributeValue*>(edit.Value());
    if (field.baseValue != node.value.baseValue || field.currentValue != node.value.currentValue) {
        Log::Error(LogAbilities,
                   "The field of {Set}.{Attribute} was written directly; that value is replaced. "
                   "Change attributes with the AbilitySystemComponent functions",
                   node.set->type.Name(), node.name);
    }

    field = value;
    return edit.Commit();
}

void AttributeTable::Evaluate(AttributeNode& node) noexcept {
    node.dirty = false;
    if (!node.HasValue()) {
        return;
    }

    const AttributeSetRecord& set = *node.set;
    const AttributeAggregate::Evaluation evaluated = node.aggregate.Evaluate(node.base, node.rule);
    if (evaluated.dividedByZero && !node.dividedByZero) {
        Log::Warning(LogAbilities,
                     "The Divide modifiers of {Set}.{Attribute} add up to zero; they are ignored",
                     set.type.Name(), node.name);
    }

    node.dividedByZero = evaluated.dividedByZero;
    float current = evaluated.value;
    if (platform::PlatformMath::IsFinite(current)) {
        (void)CallSet(set, [&](AttributeSet& object) noexcept {
            current = object.ClampCurrent(node.key, evaluated.value);
        });
    }

    if (!platform::PlatformMath::IsFinite(current)) {
        Log::Error(
            LogAbilities,
            "The value of {Set}.{Attribute} is not a finite number; the previous value stays",
            set.type.Name(), node.name);
        current = node.value.currentValue;
    }

    const AttributeValue next{node.base, current};
    if (next.baseValue == node.value.baseValue && next.currentValue == node.value.currentValue) {
        return;
    }

    if (auto written = WriteField(node, next); !written) {
        // 정본과 필드가 어긋나지 않게 둘 다 앞의 값을 지킨다.
        Log::Error(LogAbilities,
                   "Could not write {Set}.{Attribute}: {Error}; the previous value stays",
                   set.type.Name(), node.name, ErrorCodeName(written.Error()));
        node.base = node.value.baseValue;
        node.dirty = true;
        writeError_ = written.Error();
        return;
    }

    node.value = next;
    if (next.currentValue != node.reported) {
        MarkPending(node);
    }
}

Result<void> AttributeTable::SolveDirty(Array<SharedPtr<AbilitySystemState>>& others) noexcept {
    if (AttributeSolver::IsSolving()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    dirty_.Clear();
    for (const SharedPtr<AttributeNode>& node : nodes_) {
        if (node->dirty) {
            (void)dirty_.TryPushBack(node.Get());
        }
    }

    return solver_.Solve(owner_, dirty_.View(), others);
}

Result<void> AttributeTable::Settle() noexcept {
    Array<SharedPtr<AbilitySystemState>> others(*allocator_);
    auto solved = SolveDirty(others);
    FlushWith(others);
    return solved;
}

void AttributeTable::FlushWith(const Array<SharedPtr<AbilitySystemState>>& others) noexcept {
    owner_.Flush();
    for (const SharedPtr<AbilitySystemState>& other : others) {
        other->Flush();
    }

    AttributeSolver::FlushWaiting();
}

void AttributeTable::ReportClampBase(const AttributeNode& node) const noexcept {
    Log::Error(LogAbilities,
               "ClampBase of {Set}.{Attribute} did not return a finite number; its result is "
               "ignored",
               node.set->type.Name(), node.name);
}

Result<void> AttributeTable::SetBase(const AttributeKey& key, float value) noexcept {
    if (AttributeSolver::IsSolving()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!platform::PlatformMath::IsFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto* const node = const_cast<AttributeNode*>(Find(key));
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!CheckHookDepth(*node)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    Array<SharedPtr<AbilitySystemState>> others(*allocator_);
    auto written = WriteBase(*node, value, nullptr, others);
    // 이 값을 바꾸지 못했어도 hook이 바꾼 것이 있을 수 있다.
    FlushWith(others);
    return written;
}

bool AttributeTable::CheckHookDepth(const AttributeNode& node) const noexcept {
    if (hookDepth_ < MaxHookDepth) {
        return true;
    }

    Log::Error(LogAbilities,
               "The hooks of {Set}.{Attribute} change attributes more than {Limit} levels "
               "deep; the change is refused",
               node.set->type.Name(), node.name, MaxHookDepth);
    return false;
}

Result<bool> AttributeTable::Execute(AttributeExecution& execution, const AttributeCause& cause,
                                     Array<SharedPtr<AbilitySystemState>>& others) noexcept {
    using Executed = Result<bool>;
    // hook이 고칠 수 있는 것은 크기뿐이다.
    const AttributeKey key = execution.attribute;
    const AttributeOp op = execution.op;
    auto* const node = const_cast<AttributeNode*>(Find(key));
    if (node == nullptr) {
        return Executed::Success(false);
    }

    if (!CheckHookDepth(*node)) {
        return Executed::Failure(ErrorCode::CapacityExceeded);
    }

    // 묶음을 붙이고 떼는 일은 hook 안에서 Busy라 이 함수가 도는 동안 묶음이 그대로다.
    const AttributeSetRecord& set = *node->set;
    bool allowed = false;
    (void)CallSet(set,
                  [&](AttributeSet& object) noexcept { allowed = object.CanExecute(execution); });
    if (!allowed) {
        return Executed::Success(false);
    }

    execution.attribute = key;
    execution.op = op;
    execution.old = node->value.baseValue;
    const float value = ApplyAttributeOp(op, execution.old, execution.magnitude);
    if (!platform::PlatformMath::IsFinite(execution.magnitude) ||
        !platform::PlatformMath::IsFinite(value)) {
        Log::Error(LogAbilities,
                   "Ability Effect ({Asset}) would make {Set}.{Attribute} a number that is not "
                   "finite; the modifier is skipped",
                   execution.data.name, set.type.Name(), node->name);
        return Executed::Failure(ErrorCode::InvalidArgument);
    }

    if (auto written = WriteBase(*node, value, &cause, others); !written) {
        Log::Error(
            LogAbilities, "Ability Effect ({Asset}) could not change {Set}.{Attribute}: {Error}",
            execution.data.name, set.type.Name(), node->name, ErrorCodeName(written.Error()));
        return Executed::Failure(written.Error());
    }

    execution.now = node->value.baseValue;
    (void)CallSet(set, [&](AttributeSet& object) noexcept { object.OnEffectExecuted(execution); });
    return Executed::Success(true);
}

Result<void> AttributeTable::WriteBase(AttributeNode& node, float value,
                                       const AttributeCause* cause,
                                       Array<SharedPtr<AbilitySystemState>>& others) noexcept {
    const AttributeSetRecord& set = *node.set;
    float clamped = value;
    if (!CallSet(set, [&](AttributeSet& object) noexcept {
            clamped = object.ClampBase(node.key, value);
        })) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (!platform::PlatformMath::IsFinite(clamped)) {
        ReportClampBase(node);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const float old = node.value.baseValue;
    if (clamped == old) {
        return Result<void>::Success();
    }

    node.base = clamped;
    node.dirty = true;
    if (auto solved = SolveDirty(others); !solved) {
        node.base = old;
        return solved;
    }

    if (node.value.baseValue == old) {
        // 필드에 적지 못했다. 까닭은 로그에 있다.
        return Result<void>::Failure(ErrorCode::DependencyFailed);
    }

    node.cause.Reset();
    if (cause != nullptr && node.pending) {
        node.cause = *cause;
    }

    (void)CallSet(
        set, [&](AttributeSet& object) noexcept { object.OnBaseChanged(node.key, old, clamped); });
    return Result<void>::Success();
}

Result<void> AttributeTable::Apply(const AttributeKey& key, AttributeOp op,
                                   float magnitude) noexcept {
    if (!platform::PlatformMath::IsFinite(magnitude)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AttributeNode* const node = Find(key);
    return node != nullptr ? SetBase(key, ApplyAttributeOp(op, node->value.baseValue, magnitude))
                           : Result<void>::Failure(ErrorCode::NotFound);
}

// --- 저장한 상태로 바꾸기 ---

bool AttributeTable::RestoreBase(const AttributeKey& key, float value) noexcept {
    auto* const node = const_cast<AttributeNode*>(Find(key));
    if (node == nullptr) {
        return false;
    }

    node->base = value;
    node->dirty = true;
    node->cause.Reset();
    return true;
}

Result<uint32> AttributeTable::SettleRestored() noexcept {
    if (auto evaluated = EvaluateSet(nullptr); !evaluated) {
        return Result<uint32>::Failure(evaluated.Error());
    }

    return ClampSettled(nullptr);
}

void AttributeTable::MarkRestored() noexcept {
    for (AttributeNode* node = firstPending_; node != nullptr; node = node->nextPending) {
        node->restored.Emplace(node->value.currentValue);
    }
}

// --- 살아 있는 변경 ---

Result<uint64> AttributeTable::AddContribution(AttributeNode& node,
                                               const AttributeAggregate::Contribution& contribution,
                                               uint64 before) noexcept {
    auto added = node.aggregate.Add(contribution, before);
    node.dirty = node.dirty || added.IsOk();
    return added;
}

void AttributeTable::RemoveContribution(AttributeNode& node, uint64 id) noexcept {
    node.dirty = node.aggregate.Remove(id) || node.dirty;
}

void AttributeTable::UpdateContribution(AttributeNode& node, uint64 id, float magnitude,
                                        bool active) noexcept {
    node.dirty = node.aggregate.Update(id, magnitude, active) || node.dirty;
}

void AttributeTable::SetContributionActive(AttributeNode& node, uint64 id, bool active) noexcept {
    node.dirty = node.aggregate.SetActive(id, active) || node.dirty;
}

// --- 알림 ---

void AttributeTable::MarkPending(AttributeNode& node) noexcept {
    if (node.pending) {
        return;
    }

    node.pending = true;
    node.nextPending = nullptr;
    if (lastPending_ == nullptr) {
        firstPending_ = &node;
    } else {
        lastPending_->nextPending = &node;
    }

    lastPending_ = &node;
}

AttributeNode* AttributeTable::PopChanged(AttributeChange& change) noexcept {
    while (firstPending_ != nullptr) {
        AttributeNode& node = *firstPending_;
        firstPending_ = node.nextPending;
        if (firstPending_ == nullptr) {
            lastPending_ = nullptr;
        }

        node.pending = false;
        node.nextPending = nullptr;
        const Optional<AttributeCause> cause = node.cause;
        node.cause.Reset();
        // 알리기 전에 원래 값으로 돌아왔거나 묶음이 떨어졌다. 복구한 값에서 바뀌어 원래 값이
        // 되었으면 묶음은 알아야 한다.
        const float now = node.value.currentValue;
        if (node.HasValue() && (now != node.reported || node.restored.ValueOr(now) != now)) {
            change = AttributeChange{node.key, node.reported, now, cause};
            node.reported = now;
            return &node;
        }

        node.restored.Reset();
    }

    return nullptr;
}

void AttributeTable::NotifyCurrentChanged(AttributeNode& node, float old, float now) noexcept {
    const float from = node.restored.ValueOr(old);
    node.restored.Reset();
    if (from == now) {
        return;
    }

    (void)CallSet(*node.set, [&](AttributeSet& object) noexcept {
        object.OnCurrentChanged(node.key, from, now);
    });
}

} // namespace rocks::detail
