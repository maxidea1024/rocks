#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Move.h>
#include <RenderData/SceneChangeList.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

// 물체를 Polyte로 그릴 때만 쓰는 대체 머티리얼을 잡아 렌더러에 보낸다(Docs/Design/Polyte 12.4절).
// 대체를 기다리느라 물체를 늦추지 않는다. 원래 머티리얼만으로 추가하고, 준비되면 배정을 보낸다.
namespace rocks {

namespace {

constexpr LogCategory LogPolyteOverride{"WorldIntegration.PolyteOverride"};

} // namespace

SceneMaterialRef
RenderSceneSubsystem::PolyteOverrideOf(const SceneMaterialRef& material) const noexcept {
    MaterialRenderInfo info;
    const bool isReady = polyteUse_.usesOverrides && !material.IsNull() &&
                         connection_->FindMaterial(material, info) &&
                         info.state == MaterialRenderState::Ready;
    return isReady && !info.polyteOverride.IsNull() ? SceneMaterialRef(info.polyteOverride)
                                                    : SceneMaterialRef{};
}

SceneMaterialRef
RenderSceneSubsystem::PolyteMaterialOf(const SceneMaterialRef& material) const noexcept {
    const SceneMaterialRef polyteOverride = PolyteOverrideOf(material);
    if (polyteOverride.IsNull()) {
        return material;
    }

    MaterialRenderInfo info;
    const bool failed = connection_->FindMaterial(polyteOverride, info) &&
                        info.state == MaterialRenderState::Failed;
    return failed ? material : polyteOverride;
}

bool RenderSceneSubsystem::UsesPolyteOverrides(ObjectHandle component,
                                               render::RenderInstanceKind kind,
                                               const MeshRenderInfo& mesh) const noexcept {
    if (!polyteUse_.usesOverrides || mesh.desc == nullptr || mesh.desc->polyte == nullptr) {
        return false;
    }

    if (kind == render::RenderInstanceKind::SkinnedMesh) {
        const Result<bool> uses =
            world_->With<SkinnedMeshComponent>(component, [](SkinnedMeshComponent& value) noexcept {
                return !value.DisallowsNanite() && !value.ForcesDisableNanite();
            });
        return polyteUse_.drawsSkinned && uses && uses.Value();
    }

    const Result<bool> uses =
        world_->With<StaticMeshComponent>(component, [](StaticMeshComponent& value) noexcept {
            return !value.DisallowsNanite() && !value.ForcesDisableNanite() &&
                   !value.DrawsOnlyAsPolyte();
        });
    return uses && uses.Value();
}

void RenderSceneSubsystem::NotePolyteUse() noexcept {
    const render::RenderPolyteUse use = connection_->PolyteUseOf(*this);
    if (use == polyteUse_) {
        return;
    }

    polyteUse_ = use;
    for (Primitive& primitive : primitives_) {
        primitive.polyteOverridesDirty = true;
    }
}

bool RenderSceneSubsystem::PreparePolyteOverrides(Primitive& primitive) noexcept {
    if (primitive.polyteOverridesDirty) {
        if (auto chosen = ChoosePolyteOverrides(primitive); !chosen) {
            // 대체 없이 그리고 다음 프레임에 다시 한다.
            if (!polyteOverrideFailureReported_) {
                polyteOverrideFailureReported_ = true;
                Log::Error(LogPolyteOverride,
                           "The Polyte override materials of component #{Slot} could not be "
                           "prepared ({Error}); its original materials are drawn until a later "
                           "frame succeeds",
                           primitive.component.slot, ErrorCodeName(chosen.Error()));
            }

            return true;
        }

        primitive.polyteOverridesDirty = false;
        polyteOverrideFailureReported_ = false;
    }

    if (primitive.polyteOverrides == nullptr) {
        return true;
    }

    PolyteOverrideSections& overrides = *primitive.polyteOverrides;
    if (overrides.isWaiting) {
        bool changed = false;
        overrides.isWaiting = !SettlePolyteOverrides(overrides, changed);
        primitive.textures.usesDirty = primitive.textures.usesDirty || changed;
    }

    if (!overrides.retired.IsEmpty() && overrides.CanReleaseRetired()) {
        for (SceneMaterialRef& material : overrides.retired) {
            ReleasePreloadMaterial(material);
        }

        overrides.retired.Clear();
    }

    return primitive.predecessor == NoPrimitive || !overrides.isWaiting;
}

Result<void> RenderSceneSubsystem::ChoosePolyteOverrides(Primitive& primitive) noexcept {
    MeshRenderInfo mesh;
    const bool uses = !primitive.sceneMesh && connection_->FindMesh(primitive.mesh, mesh) &&
                      UsesPolyteOverrides(primitive.component, primitive.kind, mesh);
    for (usize section = 0; section < primitive.materials.Size(); ++section) {
        const SceneMaterialRef next =
            uses ? PolyteOverrideOf(primitive.materials[section]) : SceneMaterialRef{};
        if (primitive.polyteOverrides == nullptr) {
            if (next.IsNull()) {
                continue;
            }

            auto made = UniquePtr<PolyteOverrideSections>::TryMake(allocator_, allocator_);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            if (auto resized = made.Value()->TryResize(primitive.materials.Size()); !resized) {
                return resized;
            }

            primitive.polyteOverrides = Move(made.Value());
        }

        PolyteOverrideSections& overrides = *primitive.polyteOverrides;
        // 살아난 것이 있을 수 있으므로 그대로인 것도 다시 정한다.
        overrides.isWaiting = true;
        if (overrides.materials[section] == next) {
            continue;
        }

        if (!next.IsNull()) {
            if (auto used = connection_->UseMaterial(next, MaterialUserKind::Measured); !used) {
                return Result<void>::Failure(used.Error());
            }
        }

        if (auto replaced = overrides.Replace(section, next); !replaced) {
            SceneMaterialRef unused = next;
            ReleasePreloadMaterial(unused);
            return replaced;
        }

        primitive.textures.usesDirty = true;
    }

    return Result<void>::Success();
}

bool RenderSceneSubsystem::SettlePolyteOverrides(PolyteOverrideSections& overrides,
                                                 bool& changed) const noexcept {
    bool settled = true;
    for (usize section = 0; section < overrides.materials.Size(); ++section) {
        const SceneMaterialRef& material = overrides.materials[section];
        if (material.IsNull()) {
            continue;
        }

        MaterialRenderInfo info;
        const bool found = connection_->FindMaterial(material, info);
        const bool isReady = found && info.state == MaterialRenderState::Ready;
        const bool failed = found && info.state == MaterialRenderState::Failed;
        // 셰이더가 없는 대체를 보내면 렌더러는 컴파일하는 동안 대체 메시로 바꿔 그린다. 그때까지
        // 앞의 것을 쓴다. 만들지 못한 셰이더는 기다리지 않는다.
        const bool isUsable = isReady && connection_->ShaderReadinessOf(material) !=
                                             RenderSceneShaderReadiness::Waiting;
        if (!isUsable && !failed) {
            settled = false;
            continue;
        }

        const render::RenderMaterialId id =
            isUsable ? connection_->MaterialIdOf(material) : render::RenderMaterialId{};
        changed = changed || overrides.ids[section] != id;
        overrides.Show(section, id);
    }

    return settled;
}

void RenderSceneSubsystem::ReleasePolyteOverrides(Primitive& primitive) noexcept {
    primitive.polyteOverridesDirty = true;
    if (primitive.polyteOverrides == nullptr) {
        return;
    }

    for (SceneMaterialRef& material : primitive.polyteOverrides->materials) {
        ReleasePreloadMaterial(material);
    }

    for (SceneMaterialRef& material : primitive.polyteOverrides->retired) {
        ReleasePreloadMaterial(material);
    }

    primitive.polyteOverrides.Reset();
}

void RenderSceneSubsystem::NotePolyteOverridesRefreshed(const RenderResourceSwap& swap) noexcept {
    const auto listed = [this](const Array<AssetId>& assets,
                               const SceneMaterialRef& material) noexcept {
        const AssetId asset = material.IsNull() ? AssetId{} : LoggedMaterialAsset(material);
        for (const AssetId changed : assets) {
            if (!asset.IsNull() && changed == asset) {
                return true;
            }
        }

        return false;
    };
    for (Primitive& primitive : primitives_) {
        for (const SceneMaterialRef& material : primitive.materials) {
            primitive.polyteOverridesDirty =
                primitive.polyteOverridesDirty || listed(swap.materials, material);
        }

        if (primitive.polyteOverrides == nullptr) {
            continue;
        }

        for (const SceneMaterialRef& material : primitive.polyteOverrides->materials) {
            primitive.polyteOverridesDirty =
                primitive.polyteOverridesDirty || listed(swap.materials, material);
        }

        for (const SceneMaterialRef& material : primitive.polyteOverrides->shown) {
            primitive.textures.usesDirty = primitive.textures.usesDirty ||
                                           listed(swap.materials, material) ||
                                           listed(swap.refilledMaterials, material);
        }
    }
}

Result<Span<const render::RenderMaterialId>>
RenderSceneSubsystem::CopyPolyteOverrides(FrameArena& arena, Primitive& primitive) noexcept {
    using Copied = Result<Span<const render::RenderMaterialId>>;
    PolyteOverrideSections* const overrides = primitive.polyteOverrides.Get();
    if (overrides == nullptr) {
        return Copied::Success({});
    }

    auto copy = arena.TryNewArray<render::RenderMaterialId>(overrides->ids.Size());
    if (!copy) {
        return Copied::Failure(copy.Error());
    }

    bool hasAny = false;
    for (usize section = 0; section < overrides->ids.Size(); ++section) {
        // 렌더러가 아직 모르는 머티리얼은 추가한 뒤에 배정으로 보낸다.
        const bool sends = connection_->IsMaterialSendable(overrides->shown[section]);
        const render::RenderMaterialId id =
            sends ? overrides->ids[section] : render::RenderMaterialId{};
        copy.Value()[section] = id;
        overrides->inFlight[section] = id;
        hasAny = hasAny || !id.IsNull();
    }

    overrides->isInFlight = true;
    return Copied::Success(hasAny ? Span<const render::RenderMaterialId>(copy.Value())
                                  : Span<const render::RenderMaterialId>{});
}

Result<void> RenderSceneSubsystem::BuildPolyteOverrides(FrameArena& arena,
                                                        render::SceneChangeList& out) noexcept {
    const auto sends = [](const Primitive& primitive) noexcept {
        // 메시를 바꾸거나 빼는 행의 목록은 새 프리미티브가 싣는다.
        return primitive.state == PrimitiveState::Live && primitive.addSent &&
               !primitive.removeInFlight && !primitive.swapOutInFlight &&
               primitive.polyteOverrides != nullptr && primitive.polyteOverrides->HasUnsent();
    };
    usize capacity = 0;
    for (const Primitive& primitive : primitives_) {
        capacity += sends(primitive) ? primitive.polyteOverrides->ids.Size() : 0;
    }

    if (capacity == 0) {
        return Result<void>::Success();
    }

    auto entries = arena.TryNewArray<render::RenderMaterialAssignment>(capacity);
    if (!entries) {
        return Result<void>::Failure(entries.Error());
    }

    usize count = 0;
    for (Primitive& primitive : primitives_) {
        if (!sends(primitive)) {
            continue;
        }

        PolyteOverrideSections& overrides = *primitive.polyteOverrides;
        for (usize section = 0; section < overrides.ids.Size(); ++section) {
            const render::RenderMaterialId id = overrides.ids[section];
            const bool isKnown =
                id.IsNull() || connection_->IsMaterialSendable(overrides.shown[section]);
            overrides.inFlight[section] = isKnown ? id : overrides.sent[section];
            if (overrides.inFlight[section] != overrides.sent[section]) {
                entries.Value()[count++] = render::RenderMaterialAssignment{
                    primitive.instance, static_cast<uint32>(section),
                    primitive.materialIds[section], id};
            }
        }

        overrides.isInFlight = true;
    }

    out.materialAssignments =
        Span<const render::RenderMaterialAssignment>(entries.Value().Data(), count);
    return Result<void>::Success();
}

} // namespace rocks
