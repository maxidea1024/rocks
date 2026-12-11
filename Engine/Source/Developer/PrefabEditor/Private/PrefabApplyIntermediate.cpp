#include "PrefabApplyIntermediate.h"

#include <AssetRuntime/Package.generated.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabOverride.generated.h>
#include <Prefab/PrefabRevision.h>
#include <PrefabEditor/PrefabOverrideMerge.h>
#include <World/World.h>

// Apply 사이 층 미리 빼기다(Docs/Design/Prefab/20-Pf7c3Inner.ko.md 16.29.13절 사이 층 빼기).
namespace rocks::prefab_editor_detail {

namespace {

constexpr LogCategory LogPrefabApplyMid{"Prefab"};

Result<void> MidFail(AssetDiagnostic* failure, ErrorCode error, AssetId asset) noexcept {
    if (failure != nullptr && failure->error == ErrorCode::None) {
        failure->error = error;
        if (failure->asset.IsNull()) {
            failure->asset = asset;
        }
    }

    return Result<void>::Failure(error);
}

// 목표 표가 저장물과 맞지 않는다(plan 뒤 사이 층이 바뀌었다).
Result<void> MidStale(AssetDiagnostic* failure, AssetId asset, const char* what) noexcept {
    Log::Error(LogPrefabApplyMid,
               "Prefab {Prefab} no longer matches the apply plan of an inner target: {What}; plan "
               "the apply again",
               asset.value, StringView(what));
    return MidFail(failure, ErrorCode::InvalidArgument, asset);
}

// set의 asset 저장물을 열기와 같은 부품(CopyPrefabArchetypeInput)으로 out에 복사한다.
Result<void> MidCopyAsset(EditorPackageSet& set, AssetId asset, PrefabArchetypeInput& out,
                          AssetDiagnostic* failure) noexcept {
    ObjectHandle package;
    if (const EditorPackageInfo* info = set.Find(asset)) {
        package = info->package;
    } else {
        auto opened = set.Open(asset, nullptr, failure);
        if (!opened) {
            return MidFail(failure, opened.Error(), asset);
        }

        package = opened.Value();
    }

    ObjectRegistry& registry = set.Registry();
    const ObjectAccessContext access = set.Access();
    auto representative = registry.FindChild(access, package, StringView());
    if (!representative) {
        Log::Error(LogPrefabApplyMid,
                   "Prefab {Prefab} could not be read for apply: its package has no "
                   "representative object: {Error}",
                   asset.value, ErrorCodeName(representative.Error()));
        return MidFail(failure, representative.Error(), asset);
    }

    auto owner = registry.Resolve<Package>(access, package);
    if (!owner) {
        Log::Error(LogPrefabApplyMid,
                   "Prefab {Prefab} could not be read for apply: its package could not be read: "
                   "{Error}",
                   asset.value, ErrorCodeName(owner.Error()));
        return MidFail(failure, owner.Error(), asset);
    }

    auto borrowed = registry.Resolve<PrefabAsset>(access, representative.Value());
    if (!borrowed) {
        Log::Error(LogPrefabApplyMid,
                   "Prefab {Prefab} could not be read for apply: its asset could not be read: "
                   "{Error}",
                   asset.value, ErrorCodeName(borrowed.Error()));
        return MidFail(failure, borrowed.Error(), asset);
    }

    auto ownerPointer = owner.Value().Get();
    if (!ownerPointer) {
        return MidFail(failure, ownerPointer.Error(), asset);
    }

    auto assetPointer = borrowed.Value().Get();
    if (!assetPointer) {
        return MidFail(failure, assetPointer.Error(), asset);
    }

    if (auto copied = CopyPrefabArchetypeInput(*ownerPointer.Value(), *assetPointer.Value(), asset,
                                               ContentHash{}, out, failure);
        !copied) {
        return MidFail(failure, copied.Error(), asset);
    }

    return Result<void>::Success();
}

bool MidHasNestedInstance(const PrefabOverrideSet& set) noexcept {
    for (const PrefabAddedNode& node : set.added) {
        if (node.kind == PrefabAddedNodeKind::NestedInstance) {
            return true;
        }
    }

    return false;
}

// T plan 집합의 원형 칸 주소를 X 자리 주소 체계로 옮겨 빼기 집합 D에 담는다. 주소 경로는 T 접두의
// strip 뒤 부분 + T 안 경로다.
class MidEraseBuilder {
public:
    MidEraseBuilder(Allocator& allocator, const PrefabOverrideSet& set, Span<const Guid> prefix,
                    PrefabOverrideSet& out) noexcept
        : set_(set), prefix_(prefix), out_(out), numbers_(allocator) {
    }

    // T plan 주소 번호 address의 D 주소 번호다(처음이면 D 주소 표에 더한다).
    Result<uint32> Map(uint32 address) noexcept {
        if (const uint32* found = numbers_.Find(address)) {
            return Result<uint32>::Success(*found);
        }

        const PrefabNodeAddress& source = set_.addresses[address - 1];
        PrefabNodeAddress moved(out_.addresses.GetAllocator());
        moved.node = source.node;
        if (!moved.instancePath.TryAppend(prefix_) ||
            !moved.instancePath.TryAppend(source.instancePath.View())) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto pushed = out_.addresses.TryPushBack(Move(moved)); !pushed) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }

        const uint32 number = static_cast<uint32>(out_.addresses.Size());
        out_.archetypeNodes = number;
        if (!numbers_.Insert(address, number)) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<uint32>::Success(number);
    }

    // closed의 값·key·삭제 항목 가운데 원형 칸 주소인 것을 담는다(payload는 담지 않는다 — 빼기는
    // 주소·경로·key만 본다).
    Result<void> Build(Span<const PrefabOverrideEntryRef> closed) noexcept {
        Allocator& allocator = out_.values.GetAllocator();
        for (const PrefabOverrideEntryRef& ref : closed) {
            switch (ref.kind) {
            case PrefabOverrideEntryKind::Value: {
                const PrefabValueOverride& value = set_.values[ref.entry];
                if (!Archetypal(value.address)) {
                    break;
                }

                auto number = Map(value.address);
                if (!number) {
                    return Result<void>::Failure(number.Error());
                }

                PrefabValueOverride erased(allocator);
                erased.address = number.Value();
                erased.wireType = value.wireType;
                if (!erased.path.TryAppend(value.path.View())) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                if (auto pushed = out_.values.TryPushBack(Move(erased)); !pushed) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                break;
            }

            case PrefabOverrideEntryKind::Key: {
                const PrefabKeyOverride& key = set_.keys[ref.entry];
                if (!Archetypal(key.address)) {
                    break;
                }

                auto number = Map(key.address);
                if (!number) {
                    return Result<void>::Failure(number.Error());
                }

                PrefabKeyOverride erased(allocator);
                erased.address = number.Value();
                erased.keyKind = key.keyKind;
                erased.removed = key.removed;
                if (!erased.path.TryAppend(key.path.View()) ||
                    !erased.key.TryAppend(key.key.View())) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                if (auto pushed = out_.keys.TryPushBack(Move(erased)); !pushed) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                break;
            }

            case PrefabOverrideEntryKind::Removed: {
                const uint32 address = set_.removed[ref.entry];
                if (!Archetypal(address)) {
                    break;
                }

                auto number = Map(address);
                if (!number) {
                    return Result<void>::Failure(number.Error());
                }

                if (auto pushed = out_.removed.TryPushBack(number.Value()); !pushed) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                break;
            }

            case PrefabOverrideEntryKind::Added:
            case PrefabOverrideEntryKind::CrossReference:
                break;
            }
        }

        return Result<void>::Success();
    }

private:
    bool Archetypal(uint32 address) const noexcept {
        return address >= 1 && address <= set_.archetypeNodes;
    }

    const PrefabOverrideSet& set_;
    Span<const Guid> prefix_;
    PrefabOverrideSet& out_;
    HashMap<uint32, uint32> numbers_;
};

// 사이 층 X 하나를 미리 뺀다(16.29.13절 미리 빼기). child는 X에서 온 걸음의 자식 목표다. 뺄 것이
// 있으면 out 끝에 X 저장 입력을 더한다.
Result<void> MidPrepareOne(Allocator& allocator, PrefabLevelPlacements& placements,
                           EditorPackageSet& set, const PrefabApplyPlan& plan, uint32 child,
                           Span<const PrefabOverrideEntryRef> closed,
                           Array<PrefabApplyIntermediate>& out, Array<PrefabOverrideIssue>* issues,
                           AssetDiagnostic* failure) noexcept {
    const PrefabApplyTarget& target = plan.targets[plan.target];
    const PrefabApplyTarget& next = plan.targets[child];
    const PrefabApplyTarget& parent = plan.targets[next.parent];
    const AssetId asset = parent.asset;
    PrefabWorld& prefabs = placements.Prefabs();
    World& world = prefabs.GetWorld();
    NamePool* names = world.Objects().Names();
    if (names == nullptr) {
        Log::Error(LogPrefabApplyMid,
                   "Prefab {Prefab} apply needs a name pool to hash an intermediate layer",
                   asset.value);
        return MidFail(failure, ErrorCode::InvalidArgument, asset);
    }

    PrefabArchetypeInput copied(allocator);
    if (auto read = MidCopyAsset(set, asset, copied, failure); !read) {
        return read;
    }

    const bool variant = !copied.base.IsNull();
    if (variant != parent.variant) {
        return MidStale(failure, asset, "its variant flag differs");
    }

    // O와 저장 전 층 원형이다.
    const bool nested = next.step == PrefabApplyTargetStep::Nested;
    const PrefabOverrideSet* saved = nullptr;
    SharedPtr<const PrefabArchetype> layer;
    Guid head;
    if (nested) {
        if (variant || next.prefix.Size() != parent.prefix.Size() + 1) {
            return MidStale(failure, asset, "a nested step does not leave a non-variant prefab");
        }

        head = next.prefix[next.prefix.Size() - 1];
        const PrefabPlacement* placement = nullptr;
        for (const PrefabPlacement& candidate : copied.nested) {
            if (candidate.instanceGuid == head) {
                placement = &candidate;
            }
        }

        if (placement == nullptr || placement->prefab.asset != next.asset) {
            return MidStale(failure, asset, "its nested placement is gone or holds another prefab");
        }

        auto resolved = ResolvePrefabPlacement(placements, *placement, failure);
        if (!resolved) {
            return MidFail(failure, resolved.Error(), asset);
        }

        layer = resolved.Value().Spawned();
        saved = &placement->overrides;
    } else {
        if (!variant || (next.step == PrefabApplyTargetStep::Base && copied.base != next.asset)) {
            return MidStale(failure, asset, "its variant base differs");
        }

        const PrefabPlacementArchetypes& archetypes = placements.Archetypes();
        auto source = archetypes.resolve(copied.base, failure, archetypes.user);
        if (!source) {
            Log::Error(LogPrefabApplyMid,
                       "Prefab {Prefab} apply could not get the archetype of its variant base "
                       "{Base}: {Error}",
                       asset.value, copied.base.value, ErrorCodeName(source.Error()));
            return MidFail(failure, source.Error(), asset);
        }

        layer = source.Value().archetype;
        if (layer.Get() == nullptr || layer->Asset() != copied.base) {
            Log::Error(LogPrefabApplyMid,
                       "Prefab {Prefab} apply was supplied no archetype or another asset's "
                       "archetype for its variant base {Base}",
                       asset.value, copied.base.value);
            return MidFail(failure, ErrorCode::InvalidArgument, asset);
        }

        // V가 더한 추가 중첩은 층 원형으로 붙인다(열기 variant 병합과 같은 원형).
        if (MidHasNestedInstance(copied.overrides)) {
            auto made = MakePlacementLayeredArchetype(placements, layer, copied.overrides, failure);
            if (!made) {
                return MidFail(failure, made.Error(), asset);
            }

            layer = Move(made.Value());
        }

        saved = &copied.overrides;
    }

    // D: T 접두에서 그 자리 접두를 벗긴다(Nested면 자식 접두, Base·VariantAdded면 X 접두 — V는
    // 경로 머리 h를 지닌다).
    const usize strip = nested ? next.prefix.Size() : parent.prefix.Size();
    if (strip > target.prefix.Size()) {
        return MidStale(failure, asset, "the target prefix is shorter than its ancestor's");
    }

    PrefabOverrideSet erase(allocator);
    {
        MidEraseBuilder builder(allocator, plan.set, target.prefix.View().Mid(strip), erase);
        if (auto built = builder.Build(closed); !built) {
            return MidFail(failure, built.Error(), asset);
        }
    }

    PrefabOverrideSet subtracted(allocator);
    if (auto made = SubtractPrefabOverrideSet(allocator, world.Objects().Types(), *layer, *saved,
                                              erase, subtracted, issues);
        !made) {
        return MidFail(failure, made.Error(), asset);
    }

    // 빼기는 항목을 버리기만 하므로 항목 수가 같으면 O' = O다(저장하지 않는다).
    if (subtracted.values.Size() == saved->values.Size() &&
        subtracted.keys.Size() == saved->keys.Size() &&
        subtracted.added.Size() == saved->added.Size() &&
        subtracted.removed.Size() == saved->removed.Size()) {
        return Result<void>::Success();
    }

    ContentHasher hasher;
    if (auto hashed = HashPrefabOverrideSet(hasher, *names, *saved); !hashed) {
        return MidFail(failure, hashed.Error(), asset);
    }

    PrefabApplyIntermediate intermediate(allocator);
    intermediate.asset = asset;
    intermediate.layers.variant = variant;
    PrefabApplyLayer body(allocator);
    if (nested) {
        PrefabApplyLayer replaced(allocator);
        replaced.head = head;
        replaced.replaced = true;
        replaced.base = Move(subtracted);
        replaced.baseHash = hasher.Finish();
        if (auto pushed = intermediate.layers.layers.TryPushBack(Move(body)); !pushed) {
            return MidFail(failure, ErrorCode::OutOfMemory, asset);
        }

        if (auto pushed = intermediate.layers.layers.TryPushBack(Move(replaced)); !pushed) {
            return MidFail(failure, ErrorCode::OutOfMemory, asset);
        }
    } else {
        body.replaced = true;
        body.base = Move(subtracted);
        body.baseHash = hasher.Finish();
        if (auto pushed = intermediate.layers.layers.TryPushBack(Move(body)); !pushed) {
            return MidFail(failure, ErrorCode::OutOfMemory, asset);
        }
    }

    if (auto pushed = out.TryPushBack(Move(intermediate)); !pushed) {
        return MidFail(failure, ErrorCode::OutOfMemory, asset);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> PreparePrefabApplyIntermediates(Allocator& allocator,
                                             PrefabLevelPlacements& placements,
                                             EditorPackageSet& set, const PrefabApplyPlan& plan,
                                             Span<const PrefabOverrideEntryRef> closed,
                                             Array<PrefabApplyIntermediate>& out,
                                             Array<PrefabOverrideIssue>* issues,
                                             AssetDiagnostic* failure) noexcept {
    out.Clear();
    if (plan.target == 0) {
        return Result<void>::Success();
    }

    if (plan.target >= plan.targets.Size()) {
        Log::Error(LogPrefabApplyMid, "Prefab {Prefab} apply plan target is outside its table",
                   plan.asset.value);
        return MidFail(failure, ErrorCode::InvalidArgument, plan.asset);
    }

    // 자식에서 부모로 올라간다(안쪽부터). 부모 번호는 늘 자식보다 작다(너비 우선 표).
    for (uint32 child = plan.target; child != 0; child = plan.targets[child].parent) {
        const PrefabApplyTarget& next = plan.targets[child];
        if (next.parent >= child) {
            Log::Error(LogPrefabApplyMid,
                       "Prefab {Prefab} apply plan target table is not ordered parent first",
                       plan.asset.value);
            out.Clear();
            return MidFail(failure, ErrorCode::InvalidArgument, plan.asset);
        }

        // I가 더한 추가 중첩은 사이 층이 없다(I 집합 자신 — 다시 수집이 지운다).
        if (next.step == PrefabApplyTargetStep::InstanceAdded) {
            continue;
        }

        if (auto prepared = MidPrepareOne(allocator, placements, set, plan, child, closed, out,
                                          issues, failure);
            !prepared) {
            out.Clear();
            return prepared;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::prefab_editor_detail
