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

// 배율이 0이거나 매우 커도 기록할 수 있는 계수로 자른다. 배율이 0인 물체는 가장 작은 mip이면 된다.
constexpr double SmallestTexelFactor = 1.0e-6;
constexpr double LargestTexelFactor = 1.0e12;

// 텍스처의 좌표를 모르므로 UV 0의 밀도를 쓴다(UE와 같다).
constexpr uint32 AssumedUvChannel = 0;

Box<double> BoxOf(const ComponentBounds& bounds) noexcept {
    return Box<double>(bounds.origin - bounds.boxExtent, bounds.origin + bounds.boxExtent);
}

double LargestScaleOf(const SceneComponent& component) noexcept {
    return component.WorldScale3D().MaxAbsComponent();
}

// 같은 텍스처는 하나로 합친다. 크기를 재지 않은 쓰임이 하나라도 있으면 재지 않은 것이다.
Result<void> AddTextureUse(Array<TextureUse>& uses, const TextureUse& use) noexcept {
    for (TextureUse& known : uses) {
        if (known.texture == use.texture) {
            known.texelFactor = math::Max(known.texelFactor, use.texelFactor);
            known.measured = known.measured && use.measured;
            return Result<void>::Success();
        }
    }

    return uses.TryPushBack(use);
}

} // namespace

void RenderSceneSubsystem::NoteRuntimeTexturesChanged(
    const RuntimeMaterialRenderCache& materials) noexcept {
    for (Primitive& primitive : primitives_) {
        if (primitive.state != PrimitiveState::Live || primitive.textureUsesDirty) {
            continue;
        }

        for (const SceneMaterialRef& material : primitive.materials) {
            if (material.IsRuntime() && materials.HaveTexturesChanged(material.runtime)) {
                primitive.textureUsesDirty = true;
                break;
            }
        }
    }
}

void RenderSceneSubsystem::RecordTextureUses() noexcept {
    TextureUseRecorder* recorder = connection_->TextureUses();
    if (recorder == nullptr) {
        return;
    }

    ErrorCode failure = ErrorCode::None;
    for (Primitive& primitive : primitives_) {
        // 인스턴스와 자세는 알리지 않고 bounds를 바꾼다. 적은 것이 있으면 늘 다시 본다.
        const bool changesQuietly =
            !primitive.textureUser.IsNull() &&
            (primitive.kind == render::RenderInstanceKind::InstancedStaticMesh ||
             primitive.kind == render::RenderInstanceKind::SkinnedMesh);
        if (primitive.state != PrimitiveState::Live ||
            (!primitive.textureUsesDirty && !primitive.textureMoved && !changesQuietly)) {
            continue;
        }

        auto recorded = RecordTextureUse(*recorder, primitive);
        if (recorded) {
            primitive.textureUsesDirty = false;
            primitive.textureMoved = false;
        } else if (recorded.Error() == ErrorCode::ShuttingDown) {
            return;
        } else {
            // 다음 프레임에 다시 적는다.
            failure = recorded.Error();
        }
    }

    if (failure != ErrorCode::None && !textureUseFailureReported_) {
        Log::Error(LogTextureUses,
                   "A render scene could not record how large its textures are drawn ({Error}); "
                   "it is retried every frame",
                   ErrorCodeName(failure));
    }

    textureUseFailureReported_ = failure != ErrorCode::None;
}

Result<void> RenderSceneSubsystem::RecordTextureUse(TextureUseRecorder& recorder,
                                                    Primitive& primitive) noexcept {
    TextureUserValues values;
    if (!ReadTextureUser(primitive, values)) {
        return Result<void>::Success();
    }

    if (values.ignored) {
        ReleaseTextureUser(primitive);
        return Result<void>::Success();
    }

    const bool added = !primitive.textureUser.IsNull();
    if (added && (primitive.textureBounds.min != values.bounds.min ||
                  primitive.textureBounds.max != values.bounds.max)) {
        if (auto moved = recorder.MoveUser(primitive.textureUser, values.bounds); !moved) {
            return moved;
        }

        primitive.textureBounds = values.bounds;
    }

    if (added && !primitive.textureUsesDirty && primitive.textureScale == values.scale) {
        return Result<void>::Success();
    }

    if (auto collected = CollectTextureUses(primitive, values.scale); !collected) {
        return collected;
    }

    if (added) {
        if (auto set = recorder.SetUses(primitive.textureUser, textureUses_.View()); !set) {
            return set;
        }
    } else if (!textureUses_.IsEmpty()) {
        auto user = recorder.AddUser(values.bounds, textureUses_.View());
        if (!user) {
            return Result<void>::Failure(user.Error());
        }

        primitive.textureUser = user.Value();
        primitive.textureBounds = values.bounds;
    }

    primitive.textureScale = values.scale;
    return Result<void>::Success();
}

bool RenderSceneSubsystem::ReadTextureUser(const Primitive& primitive,
                                           TextureUserValues& out) noexcept {
    if (primitive.kind == render::RenderInstanceKind::SkinnedMesh) {
        return world_
            ->With<SkinnedMeshComponent>(
                primitive.component,
                [&out](SkinnedMeshComponent& component) noexcept {
                    out.bounds = BoxOf(component.Bounds());
                    out.scale = LargestScaleOf(component) *
                                static_cast<double>(component.StreamingDistanceMultiplier());
                })
            .IsOk();
    }

    const bool found = world_
                           ->With<MeshComponent>(primitive.component,
                                                 [&out](MeshComponent& component) noexcept {
                                                     out.bounds = BoxOf(component.Bounds());
                                                     out.scale = LargestScaleOf(component);
                                                 })
                           .IsOk();
    // 실행 중 만든 메시의 컴포넌트에는 스트리밍 설정이 없다.
    (void)world_->With<StaticMeshComponent>(
        primitive.component, [&out](StaticMeshComponent& component) noexcept {
            out.scale *= static_cast<double>(component.StreamingDistanceMultiplier());
            out.ignored = component.IgnoresInstanceForTextureStreaming();
        });
    if (primitive.kind == render::RenderInstanceKind::InstancedStaticMesh) {
        (void)world_->With<InstancedStaticMeshComponent>(
            primitive.component, [&out](InstancedStaticMeshComponent& component) noexcept {
                out.scale *= static_cast<double>(component.LargestInstanceScale());
            });
    } else if (primitive.kind == render::RenderInstanceKind::SplineMesh) {
        (void)world_->With<SplineMeshComponent>(primitive.component,
                                                [&out](SplineMeshComponent& component) noexcept {
                                                    out.scale *= component.Curve().LargestStretch();
                                                });
    }

    return found;
}

Result<void> RenderSceneSubsystem::CollectTextureUses(const Primitive& primitive,
                                                      double scale) noexcept {
    textureUses_.Clear();
    // 실행 중 만든 메시는 밀도를 재지 않는다.
    MeshRenderInfo mesh;
    if (!primitive.sceneMesh) {
        (void)connection_->FindMesh(primitive.mesh, mesh);
    }

    for (usize section = 0; section < primitive.materials.Size(); ++section) {
        // 머티리얼이 없거나 준비하지 못한 section은 엔진 기본 머티리얼로 그린다.
        const SceneMaterialRef material = primitive.materialIds[section].IsNull()
                                              ? SceneMaterialRef(EngineDefaultSurfaceMaterialId)
                                              : primitive.materials[section];
        MaterialRenderInfo info;
        if (!connection_->FindMaterial(material, info)) {
            continue;
        }

        const double density =
            section < mesh.sectionUvDensities.Size()
                ? static_cast<double>(
                      mesh.sectionUvDensities[section].localUvDensities[AssumedUvChannel])
                : 0.0;
        TextureUse use;
        use.measured = math::IsFinite(density) && density > 0.0;
        use.texelFactor = use.measured
                              ? static_cast<float>(math::Clamp(density * scale, SmallestTexelFactor,
                                                               LargestTexelFactor))
                              : 0.0f;
        for (const AssetId texture : info.textureAssets) {
            if (texture.IsNull()) {
                continue;
            }

            use.texture = texture;
            if (auto added = AddTextureUse(textureUses_, use); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

void RenderSceneSubsystem::ReleaseTextureUser(Primitive& primitive) noexcept {
    primitive.textureUsesDirty = true;
    if (primitive.textureUser.IsNull()) {
        return;
    }

    if (TextureUseRecorder* recorder = connection_->TextureUses(); recorder != nullptr) {
        recorder->RemoveUser(primitive.textureUser);
    }

    primitive.textureUser = TextureUserId{};
}

} // namespace rocks
