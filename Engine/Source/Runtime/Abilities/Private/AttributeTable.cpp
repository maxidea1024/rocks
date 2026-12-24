#include "AttributeTable.h"

#include "AbilitySystemState.h"
#include "AttributeFields.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AttributeSet.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectFieldEdit.h>
#include <Object/ObjectFieldView.h>
#include <Object/RuntimeTypeOps.h>
#include <Platform/PlatformMath.h>
#include <World/World.h>

namespace rocks::detail {

AttributeTable::AttributeTable(AbilitySystemState& owner, AbilitySystemComponent& component,
                               Allocator& allocator) noexcept
    : owner_(owner), component_(component), allocator_(&allocator), sets_(allocator),
      nodes_(allocator), index_(allocator), solver_(allocator), dirty_(allocator) {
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
        if (set->type.IsA(type.Id()) || type.IsA(set->type.Id())) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    // 같은 기반을 둔 두 묶음은 기반의 수치가 겹친다.
    for (const FieldSchema& field : type.Schema().fields) {
        if (IsAttributeField(field) && Find(AttributeKey{field.id}) != nullptr) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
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

    auto made = registry.NewObject<AttributeSet>(world.Access(), type);
    if (!made) {
        return Added::Failure(made.Error());
    }

    const ObjectHandle object = made.Value().Handle();
    auto record = UniquePtr<AttributeSetRecord>::TryMake(
        *allocator_, AttributeSetRecord{Move(lease.Value()), object});
    if (!record) {
        return Added::Failure(record.Error());
    }

    if (auto reserved = sets_.TryReserve(sets_.Size() + 1); !reserved) {
        return Added::Failure(reserved.Error());
    }

    AttributeSetRecord& set = *record.Value();
    if (auto held = registry.AddReference(world.Access(), component_.Handle(),
                                          component_.attributeSetObjects_, object);
        !held) {
        return Added::Failure(held.Error());
    }

    auto attached = AttachFields(set);
    if (attached) {
        ApplyInitial(set, initial);
        attached = WriteInitial(set);
    }

    if (!attached) {
        DetachFields(set);
        ReleaseObject(set);
        return Added::Failure(attached.Error());
    }

    (void)sets_.TryPushBack(Move(record.Value()));
    SettleInitial(set);
    return Added::Success(object);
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
        const RuntimeFieldOps* const ops = set.type.FieldOps(index);
        if (!set.type.IsExternalField(index) && (ops == nullptr || ops->getter == nullptr)) {
            if (auto pushed = members.TryPushBack(AttributeSet::Member{key, value}); !pushed) {
                return pushed;
            }
        }

        AttributeNode& attribute = *node.Value();
        attribute.set = &set;
        attribute.name = AttributeFieldName(field);
        attribute.value = *value;
        attribute.base = value->baseValue;
        attribute.rule = AttributeStackRule::All;
    }

    AbilitySystemComponent* const component = &component_;
    const bool prepared = CallSet(set, [&](AttributeSet& object) noexcept {
        object.members_ = Move(members);
        object.component_ = component;
    });
    if (!prepared) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    for (const UniquePtr<AttributeNode>& node : nodes_) {
        if (node->set == &set) {
            (void)CallSet(set, [&](AttributeSet& object) noexcept {
                node->rule = object.StackRule(node->key);
            });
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
        node->value.baseValue = entry.value;
        node->value.currentValue = entry.value;
    }
}

Result<void> AttributeTable::WriteInitial(const AttributeSetRecord& set) noexcept {
    for (const UniquePtr<AttributeNode>& node : nodes_) {
        if (node->set != &set) {
            continue;
        }

        node->value.currentValue = node->base;
        if (auto written = WriteField(*node, node->value); !written) {
            return written;
        }
    }

    return Result<void>::Success();
}

void AttributeTable::SettleInitial(const AttributeSetRecord& set) noexcept {
    for (const UniquePtr<AttributeNode>& node : nodes_) {
        if (node->set != &set) {
            continue;
        }

        float clamped = node->base;
        (void)CallSet(set, [&](AttributeSet& object) noexcept {
            clamped = object.ClampBase(node->key, node->base);
        });
        node->base = platform::PlatformMath::IsFinite(clamped) ? clamped : node->base;
        node->dirty = true;
        // 앞의 수치를 자른 결과를 뒤의 수치가 본다.
        Evaluate(*node);
        node->dirty = true;
        // 묶음이 생긴 것은 값이 바뀐 것이 아니다.
        node->reported = node->value.currentValue;
    }

    if (auto settled = Settle(); !settled) {
        Log::Error(LogAbilities, "Could not update the attributes of {Set}: {Error}",
                   set.type.Name(), ErrorCodeName(settled.Error()));
    }
}

void AttributeTable::DetachFields(const AttributeSetRecord& set) noexcept {
    for (const UniquePtr<AttributeNode>& node : nodes_) {
        if (node->set == &set) {
            node->set = nullptr;
            node->name = {};
            node->dirty = false;
        }
    }

    (void)CallSet(set, [](AttributeSet& object) noexcept {
        object.members_.Empty();
        object.component_ = nullptr;
    });
}

void AttributeTable::ReleaseObject(const AttributeSetRecord& set) noexcept {
    World& world = component_.GetWorld();
    if (auto released = world.Objects().RemoveReference(
            world.Access(), component_.Handle(), component_.attributeSetObjects_, set.object);
        !released) {
        Log::Warning(LogAbilities, "Could not release attribute set {Set}: {Error}",
                     set.type.Name(), ErrorCodeName(released.Error()));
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

void AttributeTable::Close() noexcept {
    ROCKS_ASSERT(!IsInHook());
    for (const UniquePtr<AttributeSetRecord>& set : sets_) {
        DetachFields(*set);
        ReleaseObject(*set);
    }

    firstPending_ = nullptr;
    lastPending_ = nullptr;
    dirty_.Clear();
    index_.Clear();
    nodes_.Clear();
    sets_.Clear();
}

// --- 값 ---

const AttributeNode* AttributeTable::Find(const AttributeKey& key) const noexcept {
    AttributeNode* const* const found = index_.Find(key);
    return found != nullptr && (*found)->HasValue() ? *found : nullptr;
}

Result<AttributeNode*> AttributeTable::FindOrAdd(const AttributeKey& key) noexcept {
    using Found = Result<AttributeNode*>;
    if (AttributeNode* const* const found = index_.Find(key)) {
        return Found::Success(*found);
    }

    auto node = UniquePtr<AttributeNode>::TryMake(*allocator_, *this, key, *allocator_);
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
    if (auto opened = edit.Open(registry, world.Access(), node.set->object, node.set->type.Id(),
                                node.key.field);
        !opened) {
        return opened;
    }

    *static_cast<AttributeValue*>(edit.Value()) = value;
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
        return;
    }

    node.value = next;
    if (next.currentValue != node.reported) {
        MarkPending(node);
    }
}

Result<void> AttributeTable::SolveDirty(Array<SharedPtr<AbilitySystemState>>& others) noexcept {
    if (solving_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    dirty_.Clear();
    for (const UniquePtr<AttributeNode>& node : nodes_) {
        if (node->dirty) {
            (void)dirty_.TryPushBack(node.Get());
        }
    }

    return solver_.Solve(owner_, dirty_.View(), others);
}

Result<void> AttributeTable::Settle() noexcept {
    Array<SharedPtr<AbilitySystemState>> others(*allocator_);
    if (auto solved = SolveDirty(others); !solved) {
        return solved;
    }

    owner_.Flush();
    for (const SharedPtr<AbilitySystemState>& other : others) {
        other->Flush();
    }

    return Result<void>::Success();
}

Result<void> AttributeTable::SetBase(const AttributeKey& key, float value) noexcept {
    if (solving_) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (!platform::PlatformMath::IsFinite(value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto* const node = const_cast<AttributeNode*>(Find(key));
    if (node == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const AttributeSetRecord& set = *node->set;
    if (hookDepth_ >= MaxHookDepth) {
        Log::Error(LogAbilities,
                   "The hooks of {Set}.{Attribute} change attributes more than {Limit} levels "
                   "deep; the change is refused",
                   set.type.Name(), node->name, MaxHookDepth);
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    float clamped = value;
    if (!CallSet(set,
                 [&](AttributeSet& object) noexcept { clamped = object.ClampBase(key, value); })) {
        return Result<void>::Failure(ErrorCode::Destroyed);
    }

    if (!platform::PlatformMath::IsFinite(clamped)) {
        Log::Error(LogAbilities,
                   "ClampBase of {Set}.{Attribute} did not return a finite number; the previous "
                   "value stays",
                   set.type.Name(), node->name);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const float old = node->value.baseValue;
    if (clamped == old) {
        return Result<void>::Success();
    }

    node->base = clamped;
    node->dirty = true;
    Array<SharedPtr<AbilitySystemState>> others(*allocator_);
    if (auto solved = SolveDirty(others); !solved) {
        node->base = old;
        return solved;
    }

    const bool changed = node->value.baseValue != old;
    if (changed) {
        (void)CallSet(
            set, [&](AttributeSet& object) noexcept { object.OnBaseChanged(key, old, clamped); });
    }

    owner_.Flush();
    for (const SharedPtr<AbilitySystemState>& other : others) {
        other->Flush();
    }

    // 필드에 적지 못했다. 까닭은 로그에 있다.
    return changed ? Result<void>::Success() : Result<void>::Failure(ErrorCode::DependencyFailed);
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

// --- 살아 있는 변경 ---

Result<uint64>
AttributeTable::AddContribution(AttributeNode& node,
                                const AttributeAggregate::Contribution& contribution) noexcept {
    auto added = node.aggregate.Add(contribution);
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

AttributeNode* AttributeTable::PopChanged(float& old) noexcept {
    while (firstPending_ != nullptr) {
        AttributeNode& node = *firstPending_;
        firstPending_ = node.nextPending;
        if (firstPending_ == nullptr) {
            lastPending_ = nullptr;
        }

        node.pending = false;
        node.nextPending = nullptr;
        // 알리기 전에 원래 값으로 돌아왔거나 묶음이 떨어졌다.
        if (node.HasValue() && node.value.currentValue != node.reported) {
            old = node.reported;
            node.reported = node.value.currentValue;
            return &node;
        }
    }

    return nullptr;
}

void AttributeTable::NotifyCurrentChanged(AttributeNode& node, float old, float now) noexcept {
    (void)CallSet(*node.set, [&](AttributeSet& object) noexcept {
        object.OnCurrentChanged(node.key, old, now);
    });
}

} // namespace rocks::detail
