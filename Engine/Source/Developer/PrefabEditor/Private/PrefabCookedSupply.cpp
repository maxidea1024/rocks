#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ClassDefaults.h>
#include <Object/ObjectAccessContext.h>
#include <Prefab/PrefabCookFlatten.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabResolve.h>
#include <PrefabEditor/PrefabCookedSupply.h>

#include "PrefabCookShared.h"
#include "PrefabPlacementShape.h"

namespace rocks {

namespace prefab_cooked_supply {

constexpr LogCategory LogPrefabCookedSupply{"Prefab"};

} // namespace prefab_cooked_supply

using prefab_cooked_supply::LogPrefabCookedSupply;

PrefabCookedSupply::PrefabCookedSupply(Allocator& allocator, EditorPackageSet& packages) noexcept
    : allocator_(allocator), packages_(packages), cache_(allocator), sources_(allocator) {
    editor_.set = &packages;
    editor_.cache = &cache_;
    editor_.allocator = &allocator;
}

PrefabCookedSupply::~PrefabCookedSupply() = default;

ClassDefaultsConfiguration PrefabCookedSupply::Configuration() const noexcept {
    return ClassDefaultsConfiguration::Cooked;
}

Result<void> PrefabCookedSupply::Bind(PrefabArchetypeCache&, TypeRegistry& types,
                                      NamePool* names) noexcept {
    if (names == nullptr || names != packages_.Registry().Names()) {
        Log::Error(LogPrefabCookedSupply,
                   "Edited prefabs cannot be expanded in a world that does not share the name pool "
                   "of the editor packages");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    editor_.types = &types;
    names_ = names;
    return Result<void>::Success();
}

Result<PrefabPlacementSource> PrefabCookedSupply::Resolve(AssetId asset,
                                                          AssetDiagnostic* failure) noexcept {
    auto source = Find(asset, failure);
    if (!source) {
        return Result<PrefabPlacementSource>::Failure(source.Error());
    }

    PrefabPlacementSource placement;
    placement.archetype = source.Value()->cooked;
    return Result<PrefabPlacementSource>::Success(Move(placement));
}

Result<void> PrefabCookedSupply::Adapt(PrefabPlacement& placement,
                                       AssetDiagnostic* failure) noexcept {
    const AssetId prefab = placement.prefab.asset;
    // 빈 prefab은 배치를 펼치는 쪽이 거부한다.
    if (prefab.IsNull()) {
        return Result<void>::Success();
    }

    auto found = Find(prefab, failure);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const prefab_cook::PlacementSource base{found.Value()->editor, found.Value()->cooked,
                                            found.Value()->cookedKey};
    bool cooked = placement.baseRevision == base.cookedKey;
    Array<prefab_cook::PlacementSource> layers(allocator_);
    for (const PrefabAddedNode& node : placement.overrides.added) {
        if (node.kind != PrefabAddedNodeKind::NestedInstance) {
            continue;
        }

        if (node.prefab.asset.IsNull()) {
            Log::Error(LogPrefabCookedSupply,
                       "Prefab {Prefab} placement {Instance} has a nested instance without a "
                       "prefab",
                       prefab.value, placement.instanceGuid);
            return FailAsset<void>(failure, AssetDiagnosticCode::PrefabOverridePathInvalid,
                                   ErrorCode::InvalidArgument, prefab);
        }

        auto layer = Find(node.prefab.asset, failure);
        if (!layer) {
            return Result<void>::Failure(layer.Error());
        }

        cooked = cooked && layers.Size() < placement.layerRevisions.Size() &&
                 placement.layerRevisions[layers.Size()] == layer.Value()->cookedKey;
        if (auto pushed = layers.TryPushBack(prefab_cook::PlacementSource{
                layer.Value()->editor, layer.Value()->cooked, layer.Value()->cookedKey});
            !pushed) {
            return pushed;
        }
    }

    // 쿠킹한 레벨에서 온 배치는 이미 맞춰져 있다.
    if (cooked) {
        return Result<void>::Success();
    }

    if (placement.baseRevision != base.editor->ResolvedRevision()) {
        Log::Warning(LogPrefabCookedSupply,
                     "Prefab {Prefab} placement {Instance} was saved against another revision; "
                     "expanding the current revision (PrefabPlacementRevisionChanged)",
                     prefab.value, placement.instanceGuid);
    }

    // 펼치는 쪽이 다른 World의 접근 scope 안에서 부른다.
    ObjectAccessScope scope(packages_.Access());
    AssetDiagnostic diagnostic;
    prefab_cook::PlacementShapeReport report;
    const prefab_cook::PlacementShapeInput input{allocator_, *editor_.types, *names_,
                                                 {},         base,           layers.View()};
    auto shaped = prefab_cook::ShapePlacement(input, placement, report, diagnostic);
    if (!shaped) {
        // 맞지 않는 override의 진단은 펼칠 때 나온다.
        Log::Error(LogPrefabCookedSupply,
                   "Prefab {Prefab} placement {Instance} could not be prepared at step '{Step}': "
                   "{Error} ({Code})",
                   prefab.value, placement.instanceGuid, StringView(report.failedStep),
                   ErrorCodeName(shaped.Error()), AssetDiagnosticName(diagnostic.code));
        if (failure != nullptr) {
            *failure = diagnostic;
        }
    }

    return shaped;
}

bool PrefabCookedSupply::AcceptsStaleOverrides() const noexcept {
    return true;
}

Result<void> PrefabCookedSupply::AppendClassTypes(AssetId prefab, Array<TypeId>& out) noexcept {
    AssetDiagnostic diagnostic;
    auto source = Find(prefab, &diagnostic);
    return source ? out.TryAppend(source.Value()->classTypes.View())
                  : Result<void>::Failure(source.Error());
}

Result<const PrefabCookedSupply::Source*>
PrefabCookedSupply::Find(AssetId prefab, AssetDiagnostic* failure) noexcept {
    using Out = Result<const Source*>;
    if (names_ == nullptr) {
        return Out::Failure(ErrorCode::WrongContext);
    }

    ObjectAccessScope scope(packages_.Access());
    auto editor =
        GetPrefabArchetypeById(cache_, MakeEditorPrefabResolveSources(editor_), allocator_,
                               *editor_.types, ClassDefaultsConfiguration::Editor, prefab, failure);
    if (!editor) {
        return Out::Failure(editor.Error());
    }

    Source* existing = sources_.Find(prefab.value);
    if (existing != nullptr &&
        existing->editor->ResolvedRevision() == editor.Value()->ResolvedRevision()) {
        return Out::Success(existing);
    }

    auto made = Make(prefab, Move(editor.Value()), failure);
    if (!made) {
        return Out::Failure(made.Error());
    }

    if (existing != nullptr) {
        *existing = Move(made.Value());
        return Out::Success(existing);
    }

    auto inserted = sources_.Insert(prefab.value, Move(made.Value()));
    return inserted ? Out::Success(sources_.Find(prefab.value)) : Out::Failure(inserted.Error());
}

Result<PrefabCookedSupply::Source> PrefabCookedSupply::Make(AssetId prefab,
                                                            SharedPtr<const PrefabArchetype> editor,
                                                            AssetDiagnostic* failure) noexcept {
    using Out = Result<Source>;
    for (const PrefabArchetypeIssue& found : editor->ResolveIssues()) {
        if (IsPrefabCookedRejectedIssue(found.issue.code)) {
            Log::Warning(LogPrefabCookedSupply,
                         "Prefab {Prefab} is tried out with an override that does not apply, and "
                         "cooking it will fail: {Kind} {Code} at entry {Entry}",
                         prefab.value, prefab_cook::EntryKindName(found.issue.kind),
                         AssetDiagnosticName(found.issue.code), found.issue.entry);
        }
    }

    auto revision = ComputePrefabCookedRevision(MakeEditorPrefabResolveSources(editor_), allocator_,
                                                *editor_.types, prefab, failure);
    if (!revision) {
        return Out::Failure(revision.Error());
    }

    PrefabCookedArchetype cooked(allocator_);
    if (auto made = CookPrefabArchetype(allocator_, *editor_.types, names_, *editor,
                                        revision.Value(), cooked, failure);
        !made) {
        return Out::Failure(made.Error());
    }

    Source source(allocator_);
    if (auto listed = prefab_cook::AppendCookedClassTypes(cooked, source.classTypes); !listed) {
        return Out::Failure(listed.Error());
    }

    source.editor = Move(editor);
    source.cooked = Move(cooked.archetype);
    source.cookedKey = revision.Value();
    return Out::Success(Move(source));
}

} // namespace rocks
