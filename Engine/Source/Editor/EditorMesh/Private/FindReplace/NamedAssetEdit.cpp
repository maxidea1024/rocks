#include "NamedAssetEdit.h"

#include "../EditorMeshLog.h"

#include <Animation/AnimationClip.generated.h>
#include <Animation/AnimationClip.h>
#include <Animation/Composition/AnimationComposition.generated.h>
#include <Animation/Composition/AnimationComposition.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/ObjectValue.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialScalarParameterNames.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <MeshTools/MorphTargetEditing.h>
#include <Object/NativeClass.h>
#include <Object/ObjectRegistry.h>

namespace rocks::editor {

namespace named_asset_edit_file {

namespace {

StringView ReasonText(NameRefusal reason) noexcept {
    return reason == NameRefusal::Used ? StringView("another name already uses the new one")
                                       : StringView("the new name cannot be used");
}

} // namespace

} // namespace named_asset_edit_file

using namespace named_asset_edit_file;

NamedAssetEdit::NamedAssetEdit(Allocator& allocator, AssetId asset) noexcept
    : allocator_(allocator), asset_(asset), names_(allocator), morphs_(allocator),
      removedNames_(allocator), removedMorphs_(allocator), parameters_(allocator) {
}

bool NamedAssetEdit::IsMaterial() const noexcept {
    return type_ == ObjectTypeIdOf<Material>();
}

usize NamedAssetEdit::Count() const noexcept {
    if (IsMaterial()) {
        return parameters_.Size();
    }

    return names_.Changes().Size() + morphs_.Changes().Size() + removedNames_.Size() +
           removedMorphs_.Size();
}

// ---- 계획 ----

Result<void> NamedAssetEdit::Plan(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ObjectHandle object, const NameEditRule& rule) noexcept {
    const auto type = registry.AcquireType(access, object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    object_ = object;
    type_ = type.Value().Schema().id;
    kind_ = rule.kind;
    remove_ = rule.remove;
    NamePool& pool = *registry.Names();
    if (type_ == ObjectTypeIdOf<SkeletalMesh>()) {
        return rule.kind == AnimationNameKind::Curve ? PlanMesh(registry, access, rule)
                                                     : Result<void>::Success();
    }

    if (IsMaterial()) {
        return PlanMaterial(registry, access, rule);
    }

    Array<Name> source(allocator_);
    if (type_ == ObjectTypeIdOf<AnimationClip>()) {
        auto read = ReadObject<AnimationClip>(registry, access, object,
                                              [&](const AnimationClip& clip) noexcept {
                                                  return CollectClipNames(clip, rule.kind, source);
                                              });
        // 커브만 이름마다 하나다.
        return read ? PlanNames(pool, source.View(), rule, rule.kind != AnimationNameKind::Curve)
                    : Move(read);
    }

    if (type_ == ObjectTypeIdOf<AnimationComposition>()) {
        auto read = ReadObject<AnimationComposition>(
            registry, access, object, [&](const AnimationComposition& composition) noexcept {
                return CollectCompositionNames(composition, rule.kind, source);
            });
        return read ? PlanNames(pool, source.View(), rule, rule.kind != AnimationNameKind::Curve)
                    : Move(read);
    }

    if (type_ == ObjectTypeIdOf<Skeleton>() && rule.kind == AnimationNameKind::Curve) {
        auto read =
            ReadObject<Skeleton>(registry, access, object, [&](const Skeleton& value) noexcept {
                return CollectCurveInfoNames(value.curves.View(), source);
            });
        return read ? PlanNames(pool, source.View(), rule, true) : Move(read);
    }

    return Result<void>::Success();
}

Result<void> NamedAssetEdit::PlanNames(NamePool& pool, Span<const Name> source,
                                       const NameEditRule& rule, bool allowsUsed,
                                       Span<const Name> reserved) noexcept {
    if (rule.remove) {
        return CollectMatchingNames(pool, source, rule.match, removedNames_);
    }

    auto made = names_.Make(pool, source,
                            {.match = rule.match,
                             .replace = rule.replace,
                             .allowsUsed = allowsUsed,
                             .reserved = reserved});
    LogRefusals(pool, names_);
    return made;
}

Result<void> NamedAssetEdit::PlanMesh(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      const NameEditRule& rule) noexcept {
    NamePool& pool = *registry.Names();
    return ReadObject<SkeletalMesh>(
        registry, access, object_, [&](const SkeletalMesh& mesh) noexcept -> Result<void> {
            Array<Name> curves(allocator_);
            auto done = CollectCurveInfoNames(mesh.curves.View(), curves);
            if (done) {
                done = PlanNames(pool, curves.View(), rule, true);
            }

            if (!done || !rule.morphTargets) {
                return done;
            }

            Array<Name> morphs(allocator_);
            done = CollectMorphTargetNames(mesh, pool, morphs);
            if (!done) {
                return done;
            }

            if (rule.remove) {
                return CollectMatchingNames(pool, morphs.View(), rule.match, removedMorphs_);
            }

            done = morphs_.Make(pool, morphs.View(),
                                {.match = rule.match,
                                 .replace = rule.replace,
                                 .accepts = Delegate<bool(StringView)>::CreateLambda(
                                     [&mesh](StringView name) noexcept {
                                         return ValidateMorphTargetName(mesh, name).IsOk();
                                     })});
            LogRefusals(pool, morphs_);
            return done;
        });
}

Result<void> NamedAssetEdit::PlanMaterial(ObjectRegistry& registry,
                                          const ObjectAccessContext& access,
                                          const NameEditRule& rule) noexcept {
    NamePool& pool = *registry.Names();
    Array<Name> source(allocator_);
    // 다른 종류의 파라미터와 이름이 같으면 머티리얼이 번역되지 않는다.
    Array<Name> others(allocator_);
    auto done =
        ReadObject<Material>(registry, access, object_, [&](const Material& material) noexcept {
            auto read = CollectMaterialScalarParameterNames(pool, material.graph, source);
            return read ? CollectMaterialOtherParameterNames(pool, material.graph, others)
                        : Move(read);
        });
    if (done) {
        done = PlanNames(pool, source.View(), rule, false, others.View());
    }

    for (const Name name : removedNames_) {
        if (done) {
            done = parameters_.TryPushBack({.from = name});
        }
    }

    for (const NameReplacePlan::Change& change : names_.Changes()) {
        if (done) {
            done = parameters_.TryPushBack({.from = change.from, .to = change.to});
        }
    }

    return done;
}

void NamedAssetEdit::LogRefusals(NamePool& pool, const NameReplacePlan& plan) const noexcept {
    for (const NameReplacePlan::Refused& refused : plan.Refusals()) {
        const auto name = pool.Acquire(refused.name);
        Log::Warning(LogEditorMesh,
                     "The name '{Name}' in the asset {Asset} was not replaced: "
                     "{Reason}",
                     name ? name.Value().View() : StringView(), asset_, ReasonText(refused.reason));
    }
}

// ---- 고치기 ----

Result<void> NamedAssetEdit::Apply(ObjectRegistry& registry,
                                   const ObjectAccessContext& access) const noexcept {
    if (type_ == ObjectTypeIdOf<AnimationClip>()) {
        return WriteObject<AnimationClip>(
            registry, access, object_, [this](AnimationClip& clip) noexcept {
                if (remove_) {
                    RemoveClipNames(clip, kind_, removedNames_.View());
                } else {
                    ReplaceClipNames(clip, kind_, names_);
                }

                return Result<void>::Success();
            });
    }

    if (type_ == ObjectTypeIdOf<AnimationComposition>()) {
        return WriteObject<AnimationComposition>(
            registry, access, object_, [this](AnimationComposition& composition) noexcept {
                if (remove_) {
                    RemoveCompositionNames(composition, kind_, removedNames_.View());
                } else {
                    ReplaceCompositionNames(composition, kind_, names_);
                }

                return Result<void>::Success();
            });
    }

    const auto editCurves = [this](Array<SkeletonCurveInfo>& curves) noexcept {
        if (remove_) {
            RemoveCurveInfoNames(curves, removedNames_.View());
        } else {
            ReplaceCurveInfoNames(curves, names_);
        }
    };
    if (type_ == ObjectTypeIdOf<Skeleton>()) {
        return WriteObject<Skeleton>(registry, access, object_, [&](Skeleton& value) noexcept {
            editCurves(value.curves);
            return Result<void>::Success();
        });
    }

    if (type_ != ObjectTypeIdOf<SkeletalMesh>()) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    NamePool& pool = *registry.Names();
    return WriteObject<SkeletalMesh>(
        registry, access, object_, [&](SkeletalMesh& mesh) noexcept -> Result<void> {
            editCurves(mesh.curves);
            if (!removedMorphs_.IsEmpty()) {
                return RemoveMorphTargets(mesh, pool, removedMorphs_.View());
            }

            return morphs_.Changes().IsEmpty() ? Result<void>::Success()
                                               : ReplaceMorphTargetNames(mesh, pool, morphs_);
        });
}

} // namespace rocks::editor
