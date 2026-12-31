#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Prefab/PrefabSpawn.h>
#include "PrefabApplyPlanInternal.h"
#include "PrefabOverrideEntityRemap.h"
#include "PrefabOverrideOrder.h"
#include "PrefabOverrideRenumber.h"

// Apply 안쪽 목표다(Docs/Design/Prefab/20-Pf7c3Inner.ko.md 16.29.13절): 목표 표(I가 쓰는 층 원형
// 나무), 항목마다 닿는 가장 안쪽 목표, 목표 기준 plan(목표에 닿는 항목만 목표 주소 체계로 옮김).
namespace rocks::prefab_editor_detail {

namespace {

constexpr LogCategory LogPrefabApplyTargets{"Prefab"};

// 사슬이 더 가지 않는다는 표지다.
constexpr uint32 ApplyTargetNone = NumericLimits<uint32>::Max();

// 목표 표를 만드는 동안의 목표 하나다(발견 순 — 끝에 정렬한다).
struct ApplyTargetNode {
    explicit ApplyTargetNode(Allocator& allocator) noexcept : prefix(allocator) {
    }

    AssetId asset{};
    Array<Guid> prefix;
    uint32 parent = 0;
    uint32 depth = 0;
    PrefabApplyTargetStep step = PrefabApplyTargetStep::Root;
    SharedPtr<const PrefabArchetype> archetype;
    bool used = false;
};

// 공급에서 얻은 원형이다(같은 asset을 두 번 풀지 않는다).
struct ApplyTargetCached {
    AssetId asset{};
    SharedPtr<const PrefabArchetype> archetype;
};

// archetype 경로 표에서 path 행이다(없으면 null).
const PrefabArchetypePath* FindApplyTargetRow(const PrefabArchetype& archetype,
                                              Span<const Guid> path) noexcept {
    for (const PrefabArchetypePath& row : archetype.Paths()) {
        if (OverrideSamePath(row.path.View(), path)) {
            return &row;
        }
    }

    return nullptr;
}

// 목표 표·닿는 목표를 만든다(16.29.13절 목표 표·닿는 목표).
class ApplyTargetBuilder {
public:
    ApplyTargetBuilder(Allocator& allocator, const PrefabPlacementArchetypes& archetypes,
                       const PrefabArchetype& instance, PrefabApplyPlan& plan,
                       Span<const PrefabApplyReference> references) noexcept
        : allocator_(allocator), archetypes_(archetypes), instance_(instance), plan_(plan),
          set_(plan.set), references_(references), nodes_(allocator), cache_(allocator),
          addressEnds_(allocator), groups_(allocator), groupReach_(allocator),
          valueReach_(allocator), keyReach_(allocator), removedReach_(allocator) {
    }

    Result<void> Run() noexcept;

private:
    Result<SharedPtr<const PrefabArchetype>> Resolve(AssetId asset) noexcept;
    Result<uint32> Child(uint32 parent, AssetId asset, Span<const Guid> prefix,
                         PrefabApplyTargetStep step,
                         const SharedPtr<const PrefabArchetype>& archetype) noexcept;
    // current에서 (path, node)로 한 걸음 간 목표다(node null은 부모 없는 추가 항목 — 기준 걸음만).
    Result<uint32> StepFrom(uint32 current, Span<const Guid> path, const Guid* node) noexcept;
    Result<uint32> ChainEnd(Span<const Guid> path, const Guid* node) noexcept;
    Result<bool> Has(const PrefabArchetype& archetype, Span<const Guid> path,
                     const Guid& node) const noexcept;
    bool InstanceLayer(const Guid& head) const noexcept;
    uint32 Lca(uint32 left, uint32 right) const noexcept;
    bool IsCarried(PrefabOverrideEntryKind kind, usize entry) const noexcept;
    // 주소 번호의 닿는 목표다(원형 칸은 사슬 끝, 추가 칸은 그 묶음).
    uint32 AddressReach(uint32 address) const noexcept;
    // 추가 칸 주소 번호의 묶음(최상위 추가 조상 위치)이다.
    uint32 GroupOfAddress(uint32 address) const noexcept {
        return groups_[address - set_.archetypeNodes - 1];
    }

    Result<void> BuildEnds() noexcept;
    Result<void> BuildGroups() noexcept;
    Result<void> Settle() noexcept;
    Result<void> Emit() noexcept;

    Allocator& allocator_;
    const PrefabPlacementArchetypes& archetypes_;
    const PrefabArchetype& instance_;
    PrefabApplyPlan& plan_;
    const PrefabOverrideSet& set_;
    Span<const PrefabApplyReference> references_;
    Array<ApplyTargetNode> nodes_;
    Array<ApplyTargetCached> cache_;
    // 원형 칸마다 사슬 끝 목표다.
    Array<uint32> addressEnds_;
    // 추가 항목마다 묶음(최상위 추가 조상 위치)과 묶음마다 닿는 목표다(묶음 위치에만 뜻이 있다).
    Array<uint32> groups_;
    Array<uint32> groupReach_;
    // 묶음 밖 항목의 닿는 목표다(추가 칸 주소의 값·key는 묶음을 따른다).
    Array<uint32> valueReach_;
    Array<uint32> keyReach_;
    Array<uint32> removedReach_;
};

Result<SharedPtr<const PrefabArchetype>> ApplyTargetBuilder::Resolve(AssetId asset) noexcept {
    using Out = Result<SharedPtr<const PrefabArchetype>>;
    for (const ApplyTargetCached& cached : cache_) {
        if (cached.asset == asset) {
            return Out::Success(cached.archetype);
        }
    }

    auto source = archetypes_.resolve(asset, nullptr, archetypes_.user);
    if (!source) {
        Log::Error(LogPrefabApplyTargets,
                   "Prefab {Prefab} apply targets could not resolve prefab {Target}: {Error}",
                   plan_.asset.value, asset.value, ErrorCodeName(source.Error()));
        return Out::Failure(source.Error());
    }

    const SharedPtr<const PrefabArchetype>& archetype = source.Value().archetype;
    if (archetype.Get() == nullptr || archetype->Asset() != asset) {
        Log::Error(LogPrefabApplyTargets,
                   "Prefab {Prefab} apply targets were supplied no archetype or another asset's "
                   "archetype for prefab {Target}",
                   plan_.asset.value, asset.value);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 편집기 공급만 받는다(상주 lease는 Apply 수명을 따르지 않는다).
    if (source.Value().lease.IsValid()) {
        Log::Error(LogPrefabApplyTargets,
                   "Prefab {Prefab} apply targets got a resident (leased) archetype supply for "
                   "prefab {Target}",
                   plan_.asset.value, asset.value);
        return Out::Failure(ErrorCode::Unsupported);
    }

    ApplyTargetCached cached;
    cached.asset = asset;
    cached.archetype = archetype;
    if (auto pushed = cache_.TryPushBack(Move(cached)); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(archetype);
}

Result<uint32>
ApplyTargetBuilder::Child(uint32 parent, AssetId asset, Span<const Guid> prefix,
                          PrefabApplyTargetStep step,
                          const SharedPtr<const PrefabArchetype>& archetype) noexcept {
    for (usize index = 1; index < nodes_.Size(); ++index) {
        const ApplyTargetNode& node = nodes_[index];
        if (node.parent == parent && node.asset == asset &&
            OverrideSamePath(node.prefix.View(), prefix)) {
            return Result<uint32>::Success(static_cast<uint32>(index));
        }
    }

    ApplyTargetNode node(allocator_);
    node.asset = asset;
    node.parent = parent;
    node.depth = nodes_[parent].depth + 1;
    node.step = step;
    node.archetype = archetype;
    if (!node.prefix.TryAppend(prefix)) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    if (auto pushed = nodes_.TryPushBack(Move(node)); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(static_cast<uint32>(nodes_.Size() - 1));
}

Result<bool> ApplyTargetBuilder::Has(const PrefabArchetype& archetype, Span<const Guid> path,
                                     const Guid& node) const noexcept {
    auto found = archetype.FindNode(path, node);
    if (found) {
        return Result<bool>::Success(true);
    }

    if (found.Error() == ErrorCode::NotFound) {
        return Result<bool>::Success(false);
    }

    return Result<bool>::Failure(found.Error());
}

bool ApplyTargetBuilder::InstanceLayer(const Guid& head) const noexcept {
    for (const PrefabLayeredNested& layer : instance_.LayeredNested()) {
        if (layer.node == head) {
            return true;
        }
    }

    return false;
}

Result<uint32> ApplyTargetBuilder::StepFrom(uint32 current, Span<const Guid> path,
                                            const Guid* node) noexcept {
    // 걸음이 nodes_를 늘리므로 지금 목표 칸은 사본으로 둔다.
    Array<Guid> prefix(allocator_);
    if (!prefix.TryAppend(nodes_[current].prefix.View())) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    const SharedPtr<const PrefabArchetype> archetype = nodes_[current].archetype;
    if (path.Size() < prefix.Size()) {
        return Result<uint32>::Success(ApplyTargetNone);
    }

    const Span<const Guid> rel(path.Data() + prefix.Size(), path.Size() - prefix.Size());
    const AssetId base = archetype->VariantBase();
    SharedPtr<const PrefabArchetype> baseArchetype;
    if (!base.IsNull()) {
        auto resolved = Resolve(base);
        if (!resolved) {
            return Result<uint32>::Failure(resolved.Error());
        }

        baseArchetype = Move(resolved.Value());
        bool has = node == nullptr;
        if (!has) {
            auto found = Has(*baseArchetype, rel, *node);
            if (!found) {
                return Result<uint32>::Failure(found.Error());
            }

            has = found.Value();
        }

        if (has) {
            return Child(current, base, prefix.View(), PrefabApplyTargetStep::Base, baseArchetype);
        }
    }

    if (node == nullptr || rel.IsEmpty()) {
        return Result<uint32>::Success(ApplyTargetNone);
    }

    const Guid head = rel[0];
    Array<Guid> full(allocator_);
    if (!full.TryAppend(prefix.View()) || !full.TryPushBack(head)) {
        return Result<uint32>::Failure(ErrorCode::OutOfMemory);
    }

    const PrefabArchetypePath* row = FindApplyTargetRow(instance_, full.View());
    if (row == nullptr || row->prefab.IsNull()) {
        return Result<uint32>::Success(ApplyTargetNone);
    }

    const AssetId nested = row->prefab;
    auto nestedArchetype = Resolve(nested);
    if (!nestedArchetype) {
        return Result<uint32>::Failure(nestedArchetype.Error());
    }

    auto inside =
        Has(*nestedArchetype.Value(), Span<const Guid>(rel.Data() + 1, rel.Size() - 1), *node);
    if (!inside) {
        return Result<uint32>::Failure(inside.Error());
    }

    if (!inside.Value()) {
        return Result<uint32>::Success(ApplyTargetNone);
    }

    // 걸음 가리기(앞이 이긴다 — I가 더한 G가 V 걸음으로 가면 V에 엉뚱한 빼기가 걸린다).
    PrefabApplyTargetStep step = PrefabApplyTargetStep::Root;
    const Span<const Guid> headPath(&head, 1);
    if (current == 0 && InstanceLayer(head)) {
        step = PrefabApplyTargetStep::InstanceAdded;
    } else if (FindApplyTargetRow(*archetype, headPath) == nullptr) {
        return Result<uint32>::Success(ApplyTargetNone);
    } else if (base.IsNull()) {
        step = PrefabApplyTargetStep::Nested;
    } else if (FindApplyTargetRow(*baseArchetype, headPath) == nullptr) {
        step = PrefabApplyTargetStep::VariantAdded;
    } else {
        // h는 기준의 중첩이다 — 노드가 기준에 없으니 V가 그 중첩 안에 더한 노드다.
        return Result<uint32>::Success(ApplyTargetNone);
    }

    return Child(current, nested, full.View(), step, nestedArchetype.Value());
}

Result<uint32> ApplyTargetBuilder::ChainEnd(Span<const Guid> path, const Guid* node) noexcept {
    uint32 current = 0;
    for (;;) {
        auto next = StepFrom(current, path, node);
        if (!next) {
            return next;
        }

        if (next.Value() == ApplyTargetNone) {
            return Result<uint32>::Success(current);
        }

        current = next.Value();
    }
}

uint32 ApplyTargetBuilder::Lca(uint32 left, uint32 right) const noexcept {
    while (nodes_[left].depth > nodes_[right].depth) {
        left = nodes_[left].parent;
    }

    while (nodes_[right].depth > nodes_[left].depth) {
        right = nodes_[right].parent;
    }

    while (left != right) {
        left = nodes_[left].parent;
        right = nodes_[right].parent;
    }

    return left;
}

bool ApplyTargetBuilder::IsCarried(PrefabOverrideEntryKind kind, usize entry) const noexcept {
    const PrefabOverrideEntryRef wanted{kind, static_cast<uint32>(entry)};
    for (const PrefabOverrideEntryRef& carried : plan_.carried) {
        if (carried == wanted) {
            return true;
        }
    }

    return false;
}

uint32 ApplyTargetBuilder::AddressReach(uint32 address) const noexcept {
    if (address == 0 || address > set_.addresses.Size()) {
        return 0;
    }

    if (address <= set_.archetypeNodes) {
        return addressEnds_[address - 1];
    }

    return groupReach_[GroupOfAddress(address)];
}

Result<void> ApplyTargetBuilder::BuildEnds() noexcept {
    if (!addressEnds_.TryResize(set_.archetypeNodes)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < set_.archetypeNodes; ++index) {
        const PrefabNodeAddress& address = set_.addresses[index];
        // 원형에 없는 주소(옮긴 고아)는 P에만 닿는다.
        auto inInstance = Has(instance_, address.instancePath.View(), address.node);
        if (!inInstance) {
            return Result<void>::Failure(inInstance.Error());
        }

        if (!inInstance.Value()) {
            addressEnds_[index] = 0;
            continue;
        }

        auto end = ChainEnd(address.instancePath.View(), &address.node);
        if (!end) {
            return Result<void>::Failure(end.Error());
        }

        addressEnds_[index] = end.Value();
    }

    return Result<void>::Success();
}

Result<void> ApplyTargetBuilder::BuildGroups() noexcept {
    const usize count = set_.added.Size();
    if (!groups_.TryResize(count) || !groupReach_.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 부모 없는 추가 항목의 사슬(P와 기준 사슬 — 노드 검사 없음)이다.
    auto top = ChainEnd(Span<const Guid>(), nullptr);
    if (!top) {
        return Result<void>::Failure(top.Error());
    }

    for (usize index = 0; index < count; ++index) {
        // 부모는 늘 앞 주소다(검증이 본다) — 추가 부모의 묶음은 이미 정해졌다.
        const uint32 parent = set_.added[index].parent;
        if (parent > set_.archetypeNodes) {
            groups_[index] = groups_[parent - set_.archetypeNodes - 1];
            continue;
        }

        groups_[index] = static_cast<uint32>(index);
        groupReach_[index] = parent == 0 ? top.Value() : addressEnds_[parent - 1];
    }

    for (usize index = 0; index < count; ++index) {
        if (IsCarried(PrefabOverrideEntryKind::Added, index)) {
            groupReach_[groups_[index]] = 0;
        }
    }

    return Result<void>::Success();
}

Result<void> ApplyTargetBuilder::Settle() noexcept {
    if (!valueReach_.TryResize(set_.values.Size()) || !keyReach_.TryResize(set_.keys.Size()) ||
        !removedReach_.TryResize(set_.removed.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < set_.values.Size(); ++index) {
        const uint32 address = set_.values[index].address;
        valueReach_[index] =
            IsCarried(PrefabOverrideEntryKind::Value, index) ? 0 : AddressReach(address);
        if (address > set_.archetypeNodes && valueReach_[index] == 0) {
            groupReach_[GroupOfAddress(address)] = 0;
        }
    }

    for (usize index = 0; index < set_.keys.Size(); ++index) {
        const uint32 address = set_.keys[index].address;
        keyReach_[index] =
            IsCarried(PrefabOverrideEntryKind::Key, index) ? 0 : AddressReach(address);
        if (address > set_.archetypeNodes && keyReach_[index] == 0) {
            groupReach_[GroupOfAddress(address)] = 0;
        }
    }

    for (usize index = 0; index < set_.removed.Size(); ++index) {
        removedReach_[index] = AddressReach(set_.removed[index]);
    }

    // 참조 대상과의 공통 조상으로 내린다(묶음 원소는 묶음째). 번호는 뿌리 쪽으로만 가므로 끝난다.
    bool changed = true;
    while (changed) {
        changed = false;
        for (const PrefabApplyReference& reference : references_) {
            const uint32 target = AddressReach(reference.address);
            uint32* reach = nullptr;
            const usize entry = reference.from.entry;
            switch (reference.from.kind) {
            case PrefabOverrideEntryKind::Value: {
                const uint32 address = set_.values[entry].address;
                reach = address > set_.archetypeNodes ? &groupReach_[GroupOfAddress(address)]
                                                      : &valueReach_[entry];
                break;
            }

            case PrefabOverrideEntryKind::Added:
                reach = &groupReach_[groups_[entry]];
                break;
            case PrefabOverrideEntryKind::Key:
            case PrefabOverrideEntryKind::Removed:
            case PrefabOverrideEntryKind::CrossReference:
                break;
            }

            if (reach == nullptr) {
                continue;
            }

            const uint32 next = Lca(*reach, target);
            if (next != *reach) {
                *reach = next;
                changed = true;
            }
        }
    }

    // 묶음 원소의 값·key는 묶음 번호다.
    for (usize index = 0; index < set_.values.Size(); ++index) {
        const uint32 address = set_.values[index].address;
        if (address > set_.archetypeNodes) {
            valueReach_[index] = groupReach_[GroupOfAddress(address)];
        }
    }

    for (usize index = 0; index < set_.keys.Size(); ++index) {
        const uint32 address = set_.keys[index].address;
        if (address > set_.archetypeNodes) {
            keyReach_[index] = groupReach_[GroupOfAddress(address)];
        }
    }

    return Result<void>::Success();
}

Result<void> ApplyTargetBuilder::Emit() noexcept {
    const auto mark = [&](uint32 target) noexcept {
        while (!nodes_[target].used) {
            nodes_[target].used = true;
            if (target == 0) {
                break;
            }

            target = nodes_[target].parent;
        }
    };
    mark(0);
    for (const uint32 target : valueReach_) {
        mark(target);
    }

    for (const uint32 target : keyReach_) {
        mark(target);
    }

    for (const uint32 group : groups_) {
        mark(groupReach_[group]);
    }

    for (const uint32 target : removedReach_) {
        mark(target);
    }

    // 너비 우선, 같은 부모 아래 (접두, asset) 순이다.
    Array<uint32> order(allocator_);
    Array<uint32> renumber(allocator_);
    if (!order.TryPushBack(0) || !renumber.TryResize(nodes_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize cursor = 0; cursor < order.Size(); ++cursor) {
        const usize first = order.Size();
        for (usize index = 1; index < nodes_.Size(); ++index) {
            if (nodes_[index].used && nodes_[index].parent == order[cursor]) {
                if (auto pushed = order.TryPushBack(static_cast<uint32>(index)); !pushed) {
                    return pushed;
                }
            }
        }

        Span<uint32> children(order.Data() + first, order.Size() - first);
        algo::Sort(children, [&](uint32 left, uint32 right) noexcept {
            const ApplyTargetNode& a = nodes_[left];
            const ApplyTargetNode& b = nodes_[right];
            if (OverridePathLess(a.prefix.View(), b.prefix.View())) {
                return true;
            }

            if (OverridePathLess(b.prefix.View(), a.prefix.View())) {
                return false;
            }

            return GuidLess(a.asset.value, b.asset.value);
        });
    }

    for (usize index = 0; index < order.Size(); ++index) {
        renumber[order[index]] = static_cast<uint32>(index);
    }

    Allocator& tableAllocator = plan_.targets.GetAllocator();
    for (const uint32 index : order) {
        const ApplyTargetNode& node = nodes_[index];
        PrefabApplyTarget target(tableAllocator);
        target.asset = node.asset;
        target.revision = node.archetype->ResolvedRevision();
        target.parent = index == 0 ? 0 : renumber[node.parent];
        target.step = node.step;
        target.variant = !node.archetype->VariantBase().IsNull();
        if (!target.prefix.TryAppend(node.prefix.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto pushed = plan_.targets.TryPushBack(Move(target)); !pushed) {
            return pushed;
        }
    }

    const auto fill = [&](Array<uint32>& out, Span<const uint32> reach) noexcept {
        if (!out.TryResize(reach.Size())) {
            return false;
        }

        for (usize index = 0; index < reach.Size(); ++index) {
            out[index] = renumber[reach[index]];
        }

        return true;
    };
    if (!fill(plan_.valueTargets, valueReach_.View()) ||
        !fill(plan_.keyTargets, keyReach_.View()) ||
        !fill(plan_.removedTargets, removedReach_.View()) ||
        !plan_.addedTargets.TryResize(groups_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < groups_.Size(); ++index) {
        plan_.addedTargets[index] = renumber[groupReach_[groups_[index]]];
    }

    return Result<void>::Success();
}

Result<void> ApplyTargetBuilder::Run() noexcept {
    auto root = Resolve(plan_.asset);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    if (plan_.variant != !root.Value()->VariantBase().IsNull()) {
        Log::Error(LogPrefabApplyTargets,
                   "Prefab {Prefab} apply plan input says variant {Variant} but its archetype "
                   "disagrees",
                   plan_.asset.value, plan_.variant);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ApplyTargetNode node(allocator_);
    node.asset = plan_.asset;
    node.archetype = Move(root.Value());
    if (auto pushed = nodes_.TryPushBack(Move(node)); !pushed) {
        return pushed;
    }

    if (auto ok = BuildEnds(); !ok) {
        return ok;
    }

    if (auto ok = BuildGroups(); !ok) {
        return ok;
    }

    if (auto ok = Settle(); !ok) {
        return ok;
    }

    return Emit();
}

// 목표 기준 plan을 만든다(16.29.13절 목표 기준 plan 2–7).
class ApplyRetargeter {
public:
    ApplyRetargeter(Allocator& allocator, World& world, const PrefabApplyRetargetInput& input,
                    PrefabApplyPlan& out, Array<PrefabOverrideIssue>* issues) noexcept
        : allocator_(allocator), world_(world), types_(world.Objects().Types()), input_(input),
          base_(*input.base), set_(input.base->set), out_(out), issues_(issues),
          keepValues_(allocator), keepKeys_(allocator), keepAdded_(allocator),
          keepRemoved_(allocator), keepAddresses_(allocator), map_(allocator), nodeOf_(allocator),
          addedTypes_(allocator), nodeTypes_(allocator), usedTypes_(allocator) {
    }

    Result<void> Run() noexcept;

private:
    bool Under(uint32 reach) const noexcept;
    Result<void> Keep() noexcept;
    Result<void> ReadTypes() noexcept;
    Result<void> EmitAddresses() noexcept;
    Result<void> EmitEntries() noexcept;
    Result<void> RemapEntities() noexcept;
    Result<void> Classify() noexcept;
    Result<void> NoteType(const TypeLease* lease) noexcept;
    const TypeLease* TypeOf(uint32 address) const noexcept;
    Result<void> NeedsReview(PrefabOverrideEntryRef ref, uint32 address) noexcept;

    Allocator& allocator_;
    World& world_;
    TypeRegistry& types_;
    const PrefabApplyRetargetInput& input_;
    const PrefabApplyPlan& base_;
    const PrefabOverrideSet& set_;
    PrefabApplyPlan& out_;
    Array<PrefabOverrideIssue>* issues_;
    Array<uint8> keepValues_;
    Array<uint8> keepKeys_;
    Array<uint8> keepAdded_;
    Array<uint8> keepRemoved_;
    Array<uint8> keepAddresses_;
    // P 주소 번호 - 1 → 목표 주소 번호(남기지 않으면 0)다.
    Array<uint32> map_;
    // P 원형 칸마다 A 노드 번호다(없으면 최대값).
    Array<uint32> nodeOf_;
    Array<TypeLease> addedTypes_;
    PrefabNodeTypeTable nodeTypes_;
    Array<Guid> usedTypes_;
};

bool ApplyRetargeter::Under(uint32 reach) const noexcept {
    const uint32 target = input_.targetIndex;
    for (;;) {
        if (reach == target) {
            return true;
        }

        if (reach == 0) {
            return false;
        }

        reach = base_.targets[reach].parent;
    }
}

const TypeLease* ApplyRetargeter::TypeOf(uint32 address) const noexcept {
    if (address == 0 || address > set_.addresses.Size()) {
        return nullptr;
    }

    if (address <= set_.archetypeNodes) {
        const uint32 node = nodeOf_[address - 1];
        return node != NumericLimits<uint32>::Max() ? &nodeTypes_.Type(node) : nullptr;
    }

    const TypeLease& lease = addedTypes_[address - set_.archetypeNodes - 1];
    return lease.IsValid() ? &lease : nullptr;
}

Result<void> ApplyRetargeter::NoteType(const TypeLease* lease) noexcept {
    if (lease == nullptr) {
        return Result<void>::Success();
    }

    const Guid type = lease->Schema().id;
    for (const Guid& seen : usedTypes_) {
        if (seen == type) {
            return Result<void>::Success();
        }
    }

    return usedTypes_.TryPushBack(type);
}

Result<void> ApplyRetargeter::NeedsReview(PrefabOverrideEntryRef ref, uint32 address) noexcept {
    Log::Error(LogPrefabApplyTargets,
               "Prefab {Prefab} apply: references in an entry of node {Node} cannot be renumbered "
               "for prefab {Target}; re-save the prefab first",
               base_.asset.value, set_.addresses[address - 1].node,
               base_.targets[input_.targetIndex].asset.value);
    if (issues_ != nullptr) {
        PrefabOverrideIssue issue;
        issue.code = AssetDiagnosticCode::PrefabOverrideNeedsReview;
        issue.kind = ref.kind;
        issue.entry = ref.entry;
        issue.node = set_.addresses[address - 1].node;
        if (auto pushed = issues_->TryPushBack(issue); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<void> ApplyRetargeter::Keep() noexcept {
    if (!keepValues_.TryResize(set_.values.Size()) || !keepKeys_.TryResize(set_.keys.Size()) ||
        !keepAdded_.TryResize(set_.added.Size()) || !keepRemoved_.TryResize(set_.removed.Size()) ||
        !keepAddresses_.TryResize(set_.addresses.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint8& keep : keepAddresses_) {
        keep = 0;
    }

    for (usize index = 0; index < set_.values.Size(); ++index) {
        keepValues_[index] = Under(base_.valueTargets[index]) ? 1 : 0;
        if (keepValues_[index] != 0) {
            keepAddresses_[set_.values[index].address - 1] = 1;
        }
    }

    for (usize index = 0; index < set_.keys.Size(); ++index) {
        keepKeys_[index] = Under(base_.keyTargets[index]) ? 1 : 0;
        if (keepKeys_[index] != 0) {
            keepAddresses_[set_.keys[index].address - 1] = 1;
        }
    }

    for (usize index = 0; index < set_.added.Size(); ++index) {
        keepAdded_[index] = Under(base_.addedTargets[index]) ? 1 : 0;
        if (keepAdded_[index] != 0) {
            keepAddresses_[set_.archetypeNodes + index] = 1;
            if (set_.added[index].parent != 0) {
                keepAddresses_[set_.added[index].parent - 1] = 1;
            }
        }
    }

    for (usize index = 0; index < set_.removed.Size(); ++index) {
        keepRemoved_[index] = Under(base_.removedTargets[index]) ? 1 : 0;
        if (keepRemoved_[index] != 0) {
            keepAddresses_[set_.removed[index] - 1] = 1;
        }
    }

    // 남긴 항목이 가리키는 주소다(닿는 목표 규칙 덕에 늘 목표 안이다).
    for (const PrefabApplyReference& reference : input_.references) {
        bool kept = false;
        switch (reference.from.kind) {
        case PrefabOverrideEntryKind::Value:
            kept = keepValues_[reference.from.entry] != 0;
            break;
        case PrefabOverrideEntryKind::Added:
            kept = keepAdded_[reference.from.entry] != 0;
            break;
        case PrefabOverrideEntryKind::Key:
        case PrefabOverrideEntryKind::Removed:
        case PrefabOverrideEntryKind::CrossReference:
            break;
        }

        if (kept && reference.address != 0 && reference.address <= set_.addresses.Size()) {
            keepAddresses_[reference.address - 1] = 1;
        }
    }

    // 남긴 원형 칸은 목표 접두 아래여야 한다(어기면 목표 표·닿는 목표가 어긋났다).
    const Span<const Guid> prefix = base_.targets[input_.targetIndex].prefix.View();
    for (usize index = 0; index < set_.archetypeNodes; ++index) {
        if (keepAddresses_[index] != 0 &&
            !OverridePathStartsWith(set_.addresses[index].instancePath.View(), prefix)) {
            Log::Error(LogPrefabApplyTargets,
                       "Prefab {Prefab} apply target plan keeps node {Node} outside the prefix of "
                       "prefab {Target}",
                       base_.asset.value, set_.addresses[index].node,
                       base_.targets[input_.targetIndex].asset.value);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<void> ApplyRetargeter::ReadTypes() noexcept {
    const PrefabArchetype& instance = *input_.instance;
    if (auto read = nodeTypes_.Read(types_, instance); !read) {
        Log::Error(LogPrefabApplyTargets,
                   "Prefab {Prefab} apply target plan: archetype node types are not usable",
                   base_.asset.value);
        return read;
    }

    if (!nodeOf_.TryResize(set_.archetypeNodes) || !addedTypes_.TryResize(set_.added.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < set_.archetypeNodes; ++index) {
        auto found = instance.FindNode(set_.addresses[index]);
        if (!found && found.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(found.Error());
        }

        nodeOf_[index] = found ? found.Value() : NumericLimits<uint32>::Max();
    }

    for (usize index = 0; index < set_.added.Size(); ++index) {
        const PrefabAddedNode& node = set_.added[index];
        auto lease = AcquirePrefabAddedNodeType(types_, node,
                                                node.parent != 0 ? TypeOf(node.parent) : nullptr);
        if (!lease) {
            Log::Error(LogPrefabApplyTargets,
                       "Prefab {Prefab} apply target plan: added node {Node} type is not usable: "
                       "{Error}",
                       base_.asset.value, set_.addresses[set_.archetypeNodes + index].node,
                       ErrorCodeName(lease.Error()));
            return Result<void>::Failure(lease.Error());
        }

        addedTypes_[index] = Move(lease.Value());
    }

    return Result<void>::Success();
}

Result<void> ApplyRetargeter::EmitAddresses() noexcept {
    PrefabOverrideSet& target = out_.set;
    const usize skip = base_.targets[input_.targetIndex].prefix.Size();
    if (!map_.TryResize(set_.addresses.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < set_.addresses.Size(); ++index) {
        map_[index] = 0;
        if (keepAddresses_[index] == 0) {
            continue;
        }

        // 원형 칸은 목표 접두를 벗기고, 추가 칸(빈 경로 주소)은 그대로다.
        const PrefabNodeAddress& source = set_.addresses[index];
        const Span<const Guid> path = source.instancePath.View();
        const usize from = index < set_.archetypeNodes ? skip : 0;
        PrefabNodeAddress address(target.addresses.GetAllocator());
        address.node = source.node;
        if (!address.instancePath.TryAppend(
                Span<const Guid>(path.Data() + from, path.Size() - from)) ||
            !target.addresses.TryPushBack(Move(address))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        map_[index] = static_cast<uint32>(target.addresses.Size());
        if (index < set_.archetypeNodes) {
            target.archetypeNodes = static_cast<uint32>(target.addresses.Size());
        }
    }

    return Result<void>::Success();
}

Result<void> ApplyRetargeter::EmitEntries() noexcept {
    PrefabOverrideSet& target = out_.set;
    Allocator& setAllocator = target.values.GetAllocator();
    for (usize index = 0; index < set_.values.Size(); ++index) {
        if (keepValues_[index] == 0) {
            continue;
        }

        const PrefabValueOverride& value = set_.values[index];
        PrefabValueOverride copy(setAllocator);
        copy.address = map_[value.address - 1];
        copy.wireType = value.wireType;
        if (!copy.path.TryAppend(value.path.View()) ||
            !copy.payload.TryAppend(value.payload.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const TypeLease* lease = TypeOf(value.address);
        auto safe = RenumberPrefabValueReferences(allocator_, types_, copy, lease,
                                                  set_.typeVersions.View(), map_.View());
        if (!safe) {
            return Result<void>::Failure(safe.Error());
        }

        if (!safe.Value()) {
            return NeedsReview({PrefabOverrideEntryKind::Value, static_cast<uint32>(index)},
                               value.address);
        }

        if (auto noted = NoteType(lease); !noted) {
            return noted;
        }

        if (!out_.valueOrigins.TryPushBack(static_cast<uint32>(index)) ||
            !out_.valueTargets.TryPushBack(base_.valueTargets[index]) ||
            !target.values.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (usize index = 0; index < set_.keys.Size(); ++index) {
        if (keepKeys_[index] == 0) {
            continue;
        }

        // key 값은 참조가 될 수 없다(IsPrefabKeyedMapValueKind) — 번호를 다시 쓰지 않는다.
        const PrefabKeyOverride& key = set_.keys[index];
        PrefabKeyOverride copy(setAllocator);
        copy.address = map_[key.address - 1];
        copy.keyKind = key.keyKind;
        copy.removed = key.removed;
        copy.valueWireType = key.valueWireType;
        if (!copy.path.TryAppend(key.path.View()) || !copy.key.TryAppend(key.key.View()) ||
            !copy.value.TryAppend(key.value.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto noted = NoteType(TypeOf(key.address)); !noted) {
            return noted;
        }

        if (!out_.keyOrigins.TryPushBack(static_cast<uint32>(index)) ||
            !out_.keyTargets.TryPushBack(base_.keyTargets[index]) ||
            !target.keys.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (usize index = 0; index < set_.added.Size(); ++index) {
        if (keepAdded_[index] == 0) {
            continue;
        }

        const PrefabAddedNode& node = set_.added[index];
        const uint32 address = static_cast<uint32>(set_.archetypeNodes + index + 1);
        PrefabAddedNode copy(setAllocator);
        copy.kind = node.kind;
        copy.parent = node.parent != 0 ? map_[node.parent - 1] : 0;
        copy.subobject = node.subobject;
        copy.type = node.type;
        copy.name = node.name;
        copy.schemaVersion = node.schemaVersion;
        copy.transform = node.transform;
        if (!copy.record.TryAppend(node.record.View()) || !copy.prefab.TryAssign(node.prefab)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto safe = RenumberPrefabRecordReferences(allocator_, types_, copy.record,
                                                   node.record.View(), map_.View());
        if (!safe) {
            return Result<void>::Failure(safe.Error());
        }

        if (!safe.Value()) {
            return NeedsReview({PrefabOverrideEntryKind::Added, static_cast<uint32>(index)},
                               address);
        }

        if (auto noted = NoteType(TypeOf(address)); !noted) {
            return noted;
        }

        if (!out_.addedOrigins.TryPushBack(static_cast<uint32>(index)) ||
            !out_.addedTargets.TryPushBack(base_.addedTargets[index]) ||
            !target.added.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (usize index = 0; index < set_.removed.Size(); ++index) {
        if (keepRemoved_[index] == 0) {
            continue;
        }

        if (!out_.removedOrigins.TryPushBack(static_cast<uint32>(index)) ||
            !out_.removedTargets.TryPushBack(base_.removedTargets[index]) ||
            !target.removed.TryPushBack(map_[set_.removed[index] - 1])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // 수집은 typeVersions에 값·key를 둔 노드의 타입 행만 쓴다 — 남긴 항목 노드 타입 행만 둔다.
    for (const PrefabTypeVersion& row : set_.typeVersions) {
        for (const Guid& type : usedTypes_) {
            if (type == row.type) {
                if (auto pushed = target.typeVersions.TryPushBack(row); !pushed) {
                    return pushed;
                }

                break;
            }
        }
    }

    // 원형 칸 번호는 P 순서를 따르므로(남긴 칸은 같은 접두 아래라 벗겨도 순서가 같다) 값·key는
    // 이미 집합 순서다. 정렬하면 origins·targets가 항목과 어긋나므로 정렬하지 않고 확인만 한다.
    for (usize index = 1; index < target.values.Size(); ++index) {
        if (ValueOverrideLess(target.values[index], target.values[index - 1])) {
            Log::Error(LogPrefabApplyTargets,
                       "Prefab {Prefab} target plan values lost the set order", base_.asset.value);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    for (usize index = 1; index < target.keys.Size(); ++index) {
        if (KeyOverrideLess(target.keys[index], target.keys[index - 1])) {
            Log::Error(LogPrefabApplyTargets, "Prefab {Prefab} target plan keys lost the set order",
                       base_.asset.value);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

Result<void> ApplyRetargeter::RemapEntities() noexcept {
    const Span<const Guid> prefix = base_.targets[input_.targetIndex].prefix.View();
    if (prefix.IsEmpty()) {
        return Result<void>::Success();
    }

    // 원형 노드 값은 인스턴스 원형의 Entity → 대상 원형의 Entity다(틀이 없으면 AddressEntity(p +
    // rel, X) → AddressEntity(rel, X) — 추가 노드 값 X는 그대로).
    Array<EntityRemap> table(allocator_);
    for (usize index = 0; index < set_.archetypeNodes; ++index) {
        if (map_[index] == 0) {
            continue;
        }

        // 값은 인스턴스 지역 Entity다: 두 원형이 주소를 Entity로 계산한다(찾은 노드는 그
        // NodeEntity, 옮긴 고아는 가장 긴 접두 경로 행의 Entity 경로 — Docs/Design/Prefab/
        // 24-Pf7e3OneLevel.ko.md 16.33.3절).
        const PrefabNodeAddress& source = set_.addresses[index];
        const PrefabNodeAddress& target = out_.set.addresses[map_[index] - 1];
        const Guid from = input_.instance->AddressEntity(source.instancePath.View(), source.node);
        const Guid to = input_.target->AddressEntity(target.instancePath.View(), target.node);

        const EntityRemap remap{from, to};
        if (auto pushed = table.TryPushBack(remap); !pushed) {
            return pushed;
        }
    }

    table.Sort([](const EntityRemap& left, const EntityRemap& right) noexcept {
        return GuidLess(left.from, right.from);
    });
    return RemapPrefabOverrideSetEntities(allocator_, out_.set, table.View());
}

Result<void> ApplyRetargeter::Classify() noexcept {
    // 살아 있는 handle 표와 최상위 root를 목표 번호로 옮긴다.
    HashMap<ObjectHandle, uint32> numbers(allocator_);
    Result<void> mapped = Result<void>::Success();
    input_.numbers->ForEach([&](const ObjectHandle& handle, const uint32& number) noexcept {
        if (!mapped || number == 0 || number > map_.Size() || map_[number - 1] == 0) {
            return;
        }

        if (auto inserted = numbers.InsertOrAssign(handle, map_[number - 1]); !inserted) {
            mapped = Result<void>::Failure(inserted.Error());
        }
    });
    if (!mapped) {
        return mapped;
    }

    // 목표의 빈 경로 최상위 root는 P 최상위 root 가운데 목표 접두를 벗기면 빈 경로인 칸이다.
    Array<uint32> topRoots(allocator_);
    for (const uint32 top : input_.topRoots) {
        if (top == 0 || top > set_.archetypeNodes || map_[top - 1] == 0) {
            continue;
        }

        const uint32 next = map_[top - 1];
        if (out_.set.addresses[next - 1].instancePath.IsEmpty()) {
            if (auto pushed = topRoots.TryPushBack(next); !pushed) {
                return pushed;
            }
        }
    }

    topRoots.Sort();
    const PrefabApplyTarget& chosen = base_.targets[input_.targetIndex];
    out_.variant = chosen.variant;
    out_.instanceGuid = base_.instanceGuid;
    out_.asset = base_.asset;
    out_.resolvedRevision = base_.resolvedRevision;
    out_.target = input_.targetIndex;
    if (!out_.skippedStates.TryAppend(base_.skippedStates.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Allocator& tableAllocator = out_.targets.GetAllocator();
    for (const PrefabApplyTarget& source : base_.targets) {
        PrefabApplyTarget copy(tableAllocator);
        copy.asset = source.asset;
        copy.revision = source.revision;
        copy.parent = source.parent;
        copy.step = source.step;
        copy.variant = source.variant;
        if (!copy.prefix.TryAppend(source.prefix.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto pushed = out_.targets.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return ClassifyPrefabApplyPlan(allocator_, world_, *input_.target, out_, numbers,
                                   topRoots.View(), nullptr);
}

Result<void> ApplyRetargeter::Run() noexcept {
    if (auto ok = Keep(); !ok) {
        return ok;
    }

    if (auto ok = ReadTypes(); !ok) {
        return ok;
    }

    if (auto ok = EmitAddresses(); !ok) {
        return ok;
    }

    if (auto ok = EmitEntries(); !ok) {
        return ok;
    }

    if (auto ok = RemapEntities(); !ok) {
        return ok;
    }

    AssetDiagnostic failure;
    if (auto valid =
            ValidatePrefabOverrideSet(allocator_, out_.set, PrefabOverrideSource::Caller, &failure);
        !valid) {
        Log::Error(LogPrefabApplyTargets,
                   "Prefab {Prefab} apply target plan for prefab {Target} made an invalid set "
                   "({Code})",
                   base_.asset.value, base_.targets[input_.targetIndex].asset.value,
                   static_cast<uint32>(failure.code));
        return valid;
    }

    return Classify();
}

} // namespace

Result<void> BuildPrefabApplyTargets(Allocator& allocator,
                                     const PrefabPlacementArchetypes& archetypes,
                                     const PrefabArchetype& instance, PrefabApplyPlan& plan,
                                     Span<const PrefabApplyReference> references) noexcept {
    plan.targets.Clear();
    ApplyTargetBuilder builder(allocator, archetypes, instance, plan, references);
    return builder.Run();
}

Result<void> RetargetPrefabApplyPlan(Allocator& allocator, World& world,
                                     const PrefabApplyRetargetInput& input, PrefabApplyPlan& out,
                                     Array<PrefabOverrideIssue>* issues) noexcept {
    ApplyRetargeter retargeter(allocator, world, input, out, issues);
    return retargeter.Run();
}

} // namespace rocks::prefab_editor_detail
