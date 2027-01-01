#include <AssetDatabase/AssetIndex.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabResolve.h>
#include <PrefabEditor/PrefabCook.h>

#include "PrefabCookShared.h"
#include "PrefabPlacementShape.h"

// 레벨 배치 prefab 쿠킹이다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B1·B3·B5, 추가 중첩
// 배치는 B9 6).
namespace rocks {

namespace prefab_placement_cook {

// 레벨 쿠킹 진단으로 돌린다: prefab 쪽 진단의 asset(원인)을 related로, asset을 레벨로 둔다.
void AttributeToLevel(CookContext& context, AssetId prefab) noexcept {
    if (context.failure == nullptr || context.entry == nullptr) {
        return;
    }

    AssetDiagnostic& failure = *context.failure;
    if (!(failure.asset == context.entry->id)) {
        failure.related = failure.asset.IsNull() ? prefab : failure.asset;
        failure.asset = context.entry->id;
        return;
    }

    if (failure.related.IsNull()) {
        failure.related = prefab;
    }
}

} // namespace prefab_placement_cook

Result<void> PrefabCookProcessor::WritePlacementKey(NuggetKeyWriter& writer,
                                                    const AssetIndexEntry& level,
                                                    const AssetIndex& index) const noexcept {
    // 배치 prefab은 레벨의 Hard 의존이다(본문 Soft 값 — 14.7절). 대표 타입 거르기는 걷기가 한다.
    Array<AssetId> starts(*allocator_);
    for (const PackageDependencyEntry& dependency : level.dependencies) {
        if (dependency.kind != PackageDependencyKind::Hard) {
            continue;
        }

        if (auto pushed = starts.TryPushBack(dependency.asset); !pushed) {
            return pushed;
        }
    }

    return WriteClosureKey(writer, starts.View(), index, level.id);
}

Result<LevelStalePlacement>
PrefabCookProcessor::FindStalePlacement(CookContext& context,
                                        const InstancedStruct<>& element) const noexcept {
    LevelStalePlacement stale;
    const PrefabPlacement* placement = element.Get<PrefabPlacement>();
    // 갖추지 못한 문맥과 잘못된 원소는 CookPlacement가 진단한다.
    if (types_ == nullptr || context.index == nullptr || context.dependencies == nullptr ||
        placement == nullptr || placement->prefab.asset.IsNull()) {
        return Result<LevelStalePlacement>::Success(stale);
    }

    const AssetId prefab = placement->prefab.asset;
    if (auto found = context.index->FindById(prefab); !found) {
        return found.Error() == ErrorCode::NotFound
                   ? Result<LevelStalePlacement>::Success(stale)
                   : Result<LevelStalePlacement>::Failure(found.Error());
    }

    auto prepared = PrepareSource(context, prefab);
    if (!prepared) {
        prefab_placement_cook::AttributeToLevel(context, prefab);
        return Result<LevelStalePlacement>::Failure(prepared.Error());
    }

    if (!(placement->baseRevision == prepared.Value()->editor->ResolvedRevision())) {
        stale.asset = prefab;
        stale.instance = placement->instanceGuid;
    }

    return Result<LevelStalePlacement>::Success(stale);
}

Result<void> PrefabCookProcessor::CookPlacement(CookContext& context,
                                                InstancedStruct<>& element) const noexcept {
    using prefab_cook::Fail;
    using prefab_cook::Forward;
    using prefab_placement_cook::AttributeToLevel;
    if (types_ == nullptr || context.allocator == nullptr || context.registry == nullptr ||
        context.entry == nullptr || context.index == nullptr || context.dependencies == nullptr) {
        Log::Error(prefab_cook::LogPrefabCook,
                   "Level {Level} prefab placement cook needs a registered prefab cook processor "
                   "and a complete cook context",
                   context.entry != nullptr ? context.entry->id.value : Guid{});
        return Fail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    Allocator& allocator = *context.allocator;
    const AssetId level = context.entry->id;
    PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        Log::Error(prefab_cook::LogPrefabCook,
                   "Level {Level} placement element given to the prefab placement cooker is not "
                   "a prefab placement",
                   level.value);
        return Fail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // 1: 빈 prefab은 로드 검증과 같은 계약 위반이다.
    const AssetId prefab = placement->prefab.asset;
    if (prefab.IsNull()) {
        Log::Error(prefab_cook::LogPrefabCook,
                   "Level {Level} placement {Placement} has no prefab; it cannot be cooked",
                   level.value, placement->instanceGuid);
        return Fail(context, AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    // 2: 색인에 없는 prefab은 그대로 둔다(의존 분류가 MissingDependency Warning을 낸다).
    if (auto found = context.index->FindById(prefab); !found) {
        if (found.Error() != ErrorCode::NotFound) {
            return Fail(context, AssetDiagnosticCode::None, found.Error(), prefab);
        }

        Log::Debug(prefab_cook::LogPrefabCook,
                   "Level {Level} placement {Placement} prefab {Prefab} is not in the cook index; "
                   "the placement is copied as saved",
                   level.value, placement->instanceGuid, prefab.value);
        return Result<void>::Success();
    }

    // 3: 쿠킹 원천(prefab 쿠킹과 같은 기억 — 돌려준 포인터는 다음 PrepareSource까지라 값을 옮겨
    // 둔다).
    auto prepared = PrepareSource(context, prefab);
    if (!prepared) {
        AttributeToLevel(context, prefab);
        return Result<void>::Failure(prepared.Error());
    }

    const prefab_cook::PlacementSource base{prepared.Value()->editor, prepared.Value()->cooked,
                                            prepared.Value()->cookedKey};

    // 3(B9 6): NestedInstance 추가 노드마다 G의 쿠킹 원천(E_G·K_G·C_G). G가 색인에 없으면 원소를
    // 그대로 둔다(게임 진단은 기준 불일치 — 여기 Warning이 G를 적는다).
    PrefabOverrideSet& set = placement->overrides;
    Array<prefab_cook::PlacementSource> layers(allocator);
    Array<SharedPtr<const PrefabArchetype>> cookedLayers(allocator);
    for (const PrefabAddedNode& node : set.added) {
        if (node.kind != PrefabAddedNodeKind::NestedInstance) {
            continue;
        }

        const AssetId nested = node.prefab.asset;
        if (nested.IsNull()) {
            Log::Error(prefab_cook::LogPrefabCook,
                       "Level {Level} placement {Placement} of prefab {Prefab} has a nested "
                       "instance without a prefab",
                       level.value, placement->instanceGuid, prefab.value);
            return Fail(context, AssetDiagnosticCode::PrefabOverridePathInvalid,
                        ErrorCode::InvalidArgument, prefab);
        }

        if (auto found = context.index->FindById(nested); !found) {
            if (found.Error() != ErrorCode::NotFound) {
                return Fail(context, AssetDiagnosticCode::None, found.Error(), nested);
            }

            Log::Warning(
                prefab_cook::LogPrefabCook,
                "Level {Level} placement {Placement} of prefab {Prefab} adds nested prefab "
                "{Nested}, which is not in the cook index; the placement is copied as "
                "saved and the game will not spawn it",
                level.value, placement->instanceGuid, prefab.value, nested.value);
            return Result<void>::Success();
        }

        auto layer = PrepareSource(context, nested);
        if (!layer) {
            AttributeToLevel(context, nested);
            return Result<void>::Failure(layer.Error());
        }

        if (!cookedLayers.TryPushBack(layer.Value()->cooked) ||
            !layers.TryPushBack(prefab_cook::PlacementSource{
                layer.Value()->editor, layer.Value()->cooked, layer.Value()->cookedKey})) {
            return Fail(context, AssetDiagnosticCode::None, ErrorCode::OutOfMemory, prefab);
        }
    }

    // 4–8: 쿠킹 원형에 맞춘다(Tryout과 같은 부품).
    const bool hasOverrides = !IsEmptyPrefabOverrideSet(set);
    AssetDiagnostic diagnostic;
    prefab_cook::PlacementShapeReport report;
    const prefab_cook::PlacementShapeInput input{
        allocator, *types_,      *context.registry->Names(), prefab_cook::ProfileIdOf(context),
        base,      layers.View()};
    auto shaped = prefab_cook::ShapePlacement(input, *placement, report, diagnostic);
    if (report.expanded) {
        for (const PrefabArchetypeIssue& found : report.expanded->ResolveIssues()) {
            Log::Warning(prefab_cook::LogPrefabCook,
                         "Level {Level} placement {Placement} of prefab {Prefab}: {Kind} {Code} "
                         "at entry {Entry}",
                         level.value, placement->instanceGuid, prefab.value,
                         prefab_cook::EntryKindName(found.issue.kind),
                         AssetDiagnosticName(found.issue.code), found.issue.entry);
        }
    }

    if (!shaped) {
        Log::Error(prefab_cook::LogPrefabCook,
                   "Level {Level} placement {Placement} of prefab {Prefab} could not be cooked at "
                   "step '{Step}': {Error} ({Code})",
                   level.value, placement->instanceGuid, prefab.value,
                   StringView(report.failedStep), ErrorCodeName(shaped.Error()),
                   AssetDiagnosticName(diagnostic.code));
        (void)Forward(context, diagnostic, shaped.Error());
        AttributeToLevel(context, prefab);
        return shaped;
    }

    if (!hasOverrides) {
        return Result<void>::Success();
    }

    // 9: 쿠킹 검사 — 게임 spawn과 같은 적용 부품이다.
    auto expanded = ExpandPrefabOverrideSet(allocator, *types_, context.registry->Names(),
                                            base.cooked, set, cookedLayers.View(), &diagnostic);
    if (!expanded) {
        Log::Error(prefab_cook::LogPrefabCook,
                   "Level {Level} placement {Placement} does not apply to the cooked prefab "
                   "{Prefab} ({Code})",
                   level.value, placement->instanceGuid, prefab.value,
                   AssetDiagnosticName(diagnostic.code));
        (void)Forward(context, diagnostic, expanded.Error());
        AttributeToLevel(context, prefab);
        return Result<void>::Failure(expanded.Error());
    }

    // 10.
    if (report.counts.pruned) {
        Log::Debug(prefab_cook::LogPrefabCook,
                   "Level {Level} placement {Placement} dropped {Values} values, {Keys} keys, "
                   "{Added} added nodes and {Versions} type versions and stripped {Records} added "
                   "records for editor-only data of prefab {Prefab}",
                   level.value, placement->instanceGuid, report.counts.values, report.counts.keys,
                   report.counts.added, report.counts.typeVersions, report.counts.recordFields,
                   prefab.value);
    }

    return Result<void>::Success();
}

Result<void> RegisterPrefabPlacementCooker(LevelCookProcessor& level,
                                           PrefabCookProcessor& prefab) noexcept {
    return level.AddPlacementCooker(GeneratedType<PrefabPlacement>::Id(), prefab);
}

} // namespace rocks
