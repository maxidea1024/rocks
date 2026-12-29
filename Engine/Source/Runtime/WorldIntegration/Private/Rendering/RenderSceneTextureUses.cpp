#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Material/EngineMaterialIds.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/MeshComponent.generated.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.generated.h>
#include <WorldIntegration/Components/SkinnedMeshComponent.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Materials/RuntimeMaterialRenderCache.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Textures/TextureUseRecorder.h>

// 프리미티브가 어느 텍스처를 얼마나 크게 쓰는지 적는다(Docs/Design/TextureStreaming 5.7.4절).
// 컴포넌트 하나가 사용자 하나다. 렌더러에 보내는 프리미티브만 적고, 대신할 것을 기다리며 아직
// 그리는 옛 모습도 놓을 때까지 남는다.
namespace rocks {

namespace {

constexpr LogCategory LogTextureUses{"WorldIntegration.TextureUses"};

// 물체의 배율이 0이거나 매우 커도 기록할 수 있는 계수로 자른다. 배율이 0인 물체는 가장 작은 mip이면
// 된다.
constexpr double SmallestTexelFactor = 1.0e-6;
constexpr double LargestTexelFactor = 1.0e12;

// 옛 모습을 두고 새 텍스처를 기다리는 프레임 수의 상한이다. 읽기가 밀리거나, 매 프레임 새로 만들어
// 기록이 자리 잡지 못하는 물체도 이만큼 뒤에는 바뀐다(초당 60프레임에서 2초).
constexpr uint32 MaxTextureWaitFrames = 120;

Box<double> BoxOf(const ComponentBounds& bounds) noexcept {
    return Box<double>(bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent);
}

bool IsSamePlace(const TextureUserPlace& left, const TextureUserPlace& right) noexcept {
    return left.bounds.min == right.bounds.min && left.bounds.max == right.bounds.max &&
           left.margin == right.margin;
}

// 렌더러가 bounds를 키우는 식(RenderScene::UpdatePaddedBounds)처럼 변위만 물체의 배율을 따른다.
// 인스턴스와 스플라인의 배율도 곱한 값을 받으므로 렌더러의 여유와 같거나 그보다 넓다.
float MarginOf(float worldOffsetReach, float displacementReach, double scale) noexcept {
    constexpr double Largest = NumericLimits<float>::Max();
    const double margin =
        static_cast<double>(worldOffsetReach) + static_cast<double>(displacementReach) * scale;
    return static_cast<float>(math::Min(margin, Largest));
}

double LargestScaleOf(const SceneComponent& component) noexcept {
    return component.WorldScale3D().MaxAbsComponent();
}

// 같은 텍스처는 하나로 합친다. 요구가 가장 큰 종류가 이긴다.
Result<void> AddTextureUse(Array<TextureUse>& uses, const TextureUse& use) noexcept {
    for (TextureUse& known : uses) {
        if (known.texture == use.texture) {
            known.texelFactor = math::Max(known.texelFactor, use.texelFactor);
            known.kind = use.kind > known.kind ? use.kind : known.kind;
            return Result<void>::Success();
        }
    }

    return uses.TryPushBack(use);
}

// 섹션의 메시가 잰 UV 채널의 밀도다. 재지 않은 채널은 0이다.
double UvDensityOf(const MeshRenderInfo& mesh, usize section, uint8 channel) noexcept {
    if (section >= mesh.sectionUvDensities.Size() || channel >= MeshUvDensityChannels) {
        return 0.0;
    }

    const double density = mesh.sectionUvDensities[section].localUvDensities[channel];
    return math::IsFinite(density) && density > 0.0 ? density : 0.0;
}

} // namespace

void RenderSceneSubsystem::NoteRuntimeTexturesChanged(
    const RuntimeMaterialRenderCache& materials) noexcept {
    changedRuntimeMaterials_ = &materials;
}

bool RenderSceneSubsystem::HasChangedRuntimeTextures(
    Span<const SceneMaterialRef> materials) const noexcept {
    if (changedRuntimeMaterials_ == nullptr) {
        return false;
    }

    for (const SceneMaterialRef& material : materials) {
        if (material.IsRuntime() &&
            changedRuntimeMaterials_->HaveTexturesChanged(material.runtime)) {
            return true;
        }
    }

    return false;
}

bool RenderSceneSubsystem::HasChangedRuntimeTextures(const Primitive& primitive) const noexcept {
    return (primitive.usesRuntimeMaterial &&
            HasChangedRuntimeTextures(primitive.materials.View())) ||
           HasChangedRuntimeTextures(instanceLods_.MaterialsOf(primitive.instanceLods)) ||
           HasChangedRuntimeTextures(instanceLods_.MaterialsOf(primitive.instanceLodsSent));
}

void RenderSceneSubsystem::RecordTextureUse(TextureUseRecorder& recorder, Primitive& primitive,
                                            ErrorCode& failure) noexcept {
    // LOD는 나눠 도착한다. 여러 프리미티브가 나눠 쓰는 목록은 다른 프리미티브가 준비했을 수 있다.
    if (primitive.instanceLods != InstanceLodLists::None) {
        const uint32 revision = instanceLods_.TextureRevisionOf(primitive.instanceLods);
        primitive.textures.usesDirty =
            primitive.textures.usesDirty || revision != primitive.instanceLodsTextureRevision;
        primitive.instanceLodsTextureRevision = revision;
    }

    // 인스턴스와 자세는 알리지 않고 bounds를 바꾼다. 적은 것이 있으면 늘 다시 본다.
    const bool changesQuietly =
        !primitive.textures.user.IsNull() &&
        (primitive.kind == render::RenderInstanceKind::InstancedStaticMesh ||
         primitive.kind == render::RenderInstanceKind::SkinnedMesh);
    if (!primitive.textures.usesDirty && !primitive.textures.moved && !changesQuietly) {
        return;
    }

    // 실패하면 다음 프레임에 다시 적는다. 기록자를 끝낸 뒤에는 적을 곳이 없을 뿐이다.
    if (auto written = WriteTextureUse(recorder, primitive);
        !written && written.Error() != ErrorCode::ShuttingDown) {
        failure = written.Error();
    }
}

void RenderSceneSubsystem::ReportTextureUseFailure(ErrorCode failure) noexcept {
    if (failure != ErrorCode::None && !textureUseFailureReported_) {
        Log::Error(LogTextureUses,
                   "A render scene could not record how large its textures are drawn ({Error}); "
                   "it is retried every frame",
                   ErrorCodeName(failure));
    }

    textureUseFailureReported_ = failure != ErrorCode::None;
}

Result<void> RenderSceneSubsystem::WriteTextureUse(TextureUseRecorder& recorder,
                                                   Primitive& primitive) noexcept {
    TextureUserSections sections;
    // 실행 중 만든 메시는 밀도를 재지 않는다.
    sections.mesh = primitive.sceneMesh ? nullptr : &primitive.mesh;
    sections.materials = primitive.materials.View();
    sections.drawn = primitive.materialIds.View();
    sections.instanceLods = primitive.instanceLods;
    sections.instanceLodsSent = primitive.instanceLodsSent;
    return WriteTextureUse(recorder, primitive.component, primitive.kind, sections,
                           primitive.textures);
}

Result<void> RenderSceneSubsystem::WriteTextureUse(TextureUseRecorder& recorder,
                                                   ObjectHandle component,
                                                   render::RenderInstanceKind kind,
                                                   const TextureUserSections& sections,
                                                   TextureUserRecord& record) noexcept {
    TextureUserValues values;
    if (!ReadTextureUser(component, kind, values)) {
        // 컴포넌트가 사라졌다. 마지막으로 적은 것이 남는다.
        record.usesDirty = false;
        record.moved = false;
        return Result<void>::Success();
    }

    // 아래에서 실패하면 다음 프레임에 다시 적도록 먼저 표시한다.
    const bool added = !record.user.IsNull();
    record.moved = false;
    record.usesDirty = record.usesDirty || !added || record.scale != values.scale;
    if (record.usesDirty) {
        if (auto collected = CollectTextureUses(sections, values, record); !collected) {
            return collected;
        }
    }

    // 머티리얼이 바뀌면 자리의 여유도 바뀐다.
    const TextureUserPlace place{
        .bounds = values.bounds,
        .margin = MarginOf(record.worldOffsetReach, record.displacementReach, values.worldScale)};
    if (added && !IsSamePlace(record.place, place)) {
        if (auto moved = recorder.MoveUser(record.user, place); !moved) {
            record.moved = true;
            return moved;
        }

        record.place = place;
    }

    if (!record.usesDirty) {
        return Result<void>::Success();
    }

    if (added) {
        if (auto set = recorder.SetUses(record.user, textureUses_.View()); !set) {
            return set;
        }
    } else if (!textureUses_.IsEmpty()) {
        auto user = recorder.AddUser(TextureWorld(), place, textureUses_.View());
        if (!user) {
            return Result<void>::Failure(user.Error());
        }

        record.user = user.Value();
        record.place = place;
    }

    record.scale = values.scale;
    record.usesDirty = false;
    return Result<void>::Success();
}

bool RenderSceneSubsystem::ReadTextureUser(ObjectHandle component, render::RenderInstanceKind kind,
                                           TextureUserValues& out) noexcept {
    if (kind == render::RenderInstanceKind::SkinnedMesh) {
        return world_
            ->With<SkinnedMeshComponent>(
                component,
                [&out](SkinnedMeshComponent& mesh) noexcept {
                    out.bounds = BoxOf(mesh.Bounds());
                    out.worldScale = LargestScaleOf(mesh);
                    out.scale =
                        out.worldScale * static_cast<double>(mesh.StreamingDistanceMultiplier());
                })
            .IsOk();
    }

    const bool found = world_
                           ->With<MeshComponent>(component,
                                                 [&out](MeshComponent& mesh) noexcept {
                                                     out.bounds = BoxOf(mesh.Bounds());
                                                     out.worldScale = LargestScaleOf(mesh);
                                                 })
                           .IsOk();
    if (kind == render::RenderInstanceKind::InstancedStaticMesh) {
        (void)world_->With<InstancedStaticMeshComponent>(
            component, [&out](InstancedStaticMeshComponent& mesh) noexcept {
                out.worldScale *= static_cast<double>(mesh.LargestInstanceScale());
            });
    } else if (kind == render::RenderInstanceKind::SplineMesh) {
        (void)world_->With<SplineMeshComponent>(component,
                                                [&out](SplineMeshComponent& mesh) noexcept {
                                                    out.worldScale *= mesh.Curve().LargestStretch();
                                                });
    }

    out.scale = out.worldScale;
    // 실행 중 만든 메시의 컴포넌트에는 스트리밍 설정이 없다.
    (void)world_->With<StaticMeshComponent>(component, [&out](StaticMeshComponent& mesh) noexcept {
        out.scale *= static_cast<double>(mesh.StreamingDistanceMultiplier());
        out.ignored = mesh.IgnoresInstanceForTextureStreaming();
    });
    return found;
}

Result<void> RenderSceneSubsystem::CollectTextureUses(const TextureUserSections& sections,
                                                      const TextureUserValues& values,
                                                      TextureUserRecord& record) noexcept {
    textureUses_.Clear();
    record.worldOffsetReach = 0.0f;
    record.displacementReach = 0.0f;
    if (auto added = AddTextureUses(sections, values, record); !added) {
        return added;
    }

    const auto addLod = [&](const RenderMeshKey& mesh, Span<const SceneMaterialRef> materials,
                            Span<const render::RenderMaterialId> drawn) noexcept {
        TextureUserSections lod;
        lod.mesh = &mesh;
        lod.materials = materials;
        lod.drawn = drawn;
        return AddTextureUses(lod, values, record);
    };
    if (auto added = instanceLods_.ForEachUsedLod(sections.instanceLods, addLod); !added) {
        return added;
    }

    // 새 목록을 보낼 때까지는 앞에 보낸 목록으로 그린다.
    return sections.instanceLodsSent != sections.instanceLods
               ? instanceLods_.ForEachUsedLod(sections.instanceLodsSent, addLod)
               : Result<void>::Success();
}

Result<void> RenderSceneSubsystem::AddTextureUses(const TextureUserSections& sections,
                                                  const TextureUserValues& values,
                                                  TextureUserRecord& record) noexcept {
    MeshRenderInfo mesh;
    if (sections.mesh != nullptr) {
        (void)connection_->FindMesh(*sections.mesh, mesh);
    }

    for (usize section = 0; section < sections.materials.Size(); ++section) {
        SceneMaterialRef material = sections.materials[section];
        MaterialRenderInfo info;
        bool found = !material.IsNull() && connection_->FindMaterial(material, info);
        // 머티리얼이 없거나 준비하지 못한 section은 엔진 기본 머티리얼로 그린다.
        const bool draws = sections.drawn.IsEmpty()
                               ? found && info.state != MaterialRenderState::Failed
                               : !sections.drawn[section].IsNull();
        if (!draws) {
            material = SceneMaterialRef(EngineDefaultSurfaceMaterialId);
            info = MaterialRenderInfo{};
            found = connection_->FindMaterial(material, info);
        }

        if (!found) {
            continue;
        }

        record.worldOffsetReach = math::Max(record.worldOffsetReach, info.worldOffsetReach);
        record.displacementReach = math::Max(record.displacementReach, info.displacementReach);
        for (const MaterialTextureScale& scale : info.textureScales) {
            const AssetId texture = info.textureAssets[scale.texture];
            if (texture.IsNull()) {
                continue;
            }

            // 메시의 밀도나 머티리얼의 배율을 모르면 모든 mip이 필요하다.
            const double density = UvDensityOf(mesh, section, scale.uvChannel);
            TextureUse use;
            use.texture = texture;
            if (values.ignored) {
                use.kind = TextureUseKind::Ignored;
            } else if (density > 0.0 && scale.scale > 0.0) {
                use.kind = TextureUseKind::Measured;
                use.texelFactor = static_cast<float>(math::Clamp(
                    density * values.scale / scale.scale, SmallestTexelFactor, LargestTexelFactor));
            } else {
                use.kind = TextureUseKind::FullMips;
            }

            if (auto added = AddTextureUse(textureUses_, use); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void RenderSceneSubsystem::ReleaseTextureUser(TextureUserRecord& record) noexcept {
    record.usesDirty = true;
    if (record.user.IsNull()) {
        return;
    }

    if (TextureUseRecorder* recorder = connection_->TextureUses(); recorder != nullptr) {
        recorder->RemoveUser(record.user);
    }

    record.user = TextureUserId{};
}

// ---- 바꾸기 전에 기다리기 ----

bool RenderSceneSubsystem::AwaitsTextures(Primitive& primitive) noexcept {
    // 대신할 옛 모습이 없으면 흐리더라도 바로 그린다.
    if (primitive.predecessor == NoPrimitive) {
        return false;
    }

    // 메시가 바뀐 스킨 메시는 여기서 기다리지 않는다. 기다리는 동안 옛 메시의 자세가 멈춘다. 화면
    // 크기로 고르는 LOD는 바꾸기 전에 기다렸다(AwaitsPreloadTextures). 고정 LOD와 에셋을 바꾼 것은
    // 기다리지 않고 바로 바뀐다.
    Primitive& drawn = primitives_[primitive.predecessor];
    if (primitive.kind == render::RenderInstanceKind::SkinnedMesh && drawn.mesh != primitive.mesh) {
        return false;
    }

    TextureUseRecorder* recorder = connection_->TextureUses();
    if (recorder == nullptr || drawn.textureWaitFrames >= MaxTextureWaitFrames ||
        !WriteTextureUse(*recorder, primitive) ||
        recorder->IsUserSettled(primitive.textures.user, drawn.textures.user)) {
        return false;
    }

    ++drawn.textureWaitFrames;
    return true;
}

bool RenderSceneSubsystem::AwaitsPreloadTextures(ObjectHandle component,
                                                 SkinnedLodPreload& preload) noexcept {
    TextureUseRecorder* recorder = connection_->TextureUses();
    if (recorder == nullptr) {
        return false;
    }

    // 다 기다린 뒤에도 적어 둔다. 바꿀 때까지 텍스처가 내려가지 않는다.
    preload.textures.usesDirty =
        preload.textures.usesDirty || HasChangedRuntimeTextures(preload.materials.View());
    TextureUserSections sections;
    sections.mesh = &preload.mesh;
    sections.materials = preload.materials.View();
    if (!WriteTextureUse(*recorder, component, render::RenderInstanceKind::SkinnedMesh, sections,
                         preload.textures)) {
        return false;
    }

    const Primitive* drawn = DrawnPrimitiveOf(component);
    if (preload.textureWaitFrames >= MaxTextureWaitFrames ||
        recorder->IsUserSettled(preload.textures.user,
                                drawn != nullptr ? drawn->textures.user : TextureUserId{})) {
        return false;
    }

    ++preload.textureWaitFrames;
    return true;
}

RenderSceneSubsystem::Primitive*
RenderSceneSubsystem::DrawnPrimitiveOf(ObjectHandle component) noexcept {
    SlotHandle slot;
    (void)world_->With<MeshComponent>(
        component, [&slot](MeshComponent& mesh) noexcept { slot = mesh.RenderPrimitiveSlot(); });
    Primitive* primitive = Find(RenderPrimitiveId{slot});
    if (primitive == nullptr || primitive->IsDrawn()) {
        return primitive;
    }

    return primitive->predecessor != NoPrimitive ? &primitives_[primitive->predecessor] : nullptr;
}

} // namespace rocks
