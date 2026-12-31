#include <WorldIntegration/Rendering/RenderPrimitiveReadiness.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <WorldIntegration/Materials/MaterialRenderInfo.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>

// 프리미티브 하나를 지금 그릴 수 있는지의 판정이다(Docs/Design/Terrain 6.8.8절). 규칙은 공개 헤더
// 주석을 따른다.
namespace rocks {

RenderPrimitiveReadiness
RenderSceneSubsystem::PrimitiveReadiness(RenderPrimitiveId primitive) const noexcept {
    const Primitive* const found = Find(primitive);
    if (found == nullptr) {
        return RenderPrimitiveReadiness{};
    }

    RenderPrimitiveReadiness own = JudgePrimitive(*found);
    if (own.state == RenderPrimitiveReadinessState::Drawn || found->predecessor == NoPrimitive) {
        return own;
    }

    // 앞 모습도 아직 올라가는 중일 수 있으므로 같은 규칙으로 본다.
    RenderPrimitiveReadiness shown = JudgePrimitive(primitives_[found->predecessor]);
    if (shown.state != RenderPrimitiveReadinessState::Drawn) {
        return own;
    }

    // 앞 모습의 LOD와 대체 머티리얼은 더 준비하지 않는다. 새 모습이 끝내 오지 않으면 기다릴 것이
    // 없다.
    const bool isComing = own.state == RenderPrimitiveReadinessState::Waiting;
    shown.lodsPending = shown.lodsPending && isComing;
    shown.overridesPending = shown.overridesPending && isComing;
    shown.error = own.error;
    return shown;
}

RenderPrimitiveReadiness
RenderSceneSubsystem::JudgePrimitive(const Primitive& primitive) const noexcept {
    RenderPrimitiveReadiness out;
    out.state = RenderPrimitiveReadinessState::Waiting;
    if (primitive.state == PrimitiveState::Pending) {
        if (primitive.stalled || primitive.prepareError != ErrorCode::None) {
            out.state = RenderPrimitiveReadinessState::Unavailable;
            out.error = primitive.prepareError;
        }

        return out;
    }

    const bool isParticles = primitive.kind == render::RenderInstanceKind::Particles;
    // 추가를 보낸 뒤에도 메시 버퍼는 올라가는 중이거나 실패할 수 있다. 실행 중 만든 메시의 버퍼는
    // 추가를 실은 packet보다 먼저 만든다.
    if (!isParticles && !primitive.sceneMesh) {
        MeshRenderInfo mesh;
        const bool found = connection_->FindMesh(primitive.mesh, mesh);
        if (found &&
            (mesh.state == MeshRenderState::Failed || mesh.state == MeshRenderState::Empty)) {
            out.state = RenderPrimitiveReadinessState::Unavailable;
            out.error = mesh.error;
            return out;
        }

        if (!found || mesh.state != MeshRenderState::Ready) {
            return out;
        }
    }

    if (!primitive.IsDrawn()) {
        return out;
    }

    out.usesDefaultMaterial = primitive.lacksMaterial;
    for (usize section = 0; section < primitive.materials.Size(); ++section) {
        const SceneMaterialRef& material = primitive.materials[section];
        if (material.IsNull()) {
            continue;
        }

        MaterialRenderInfo info;
        const bool found = connection_->FindMaterial(material, info);
        // 실패한 머티리얼은 셰이더도 끝내 오지 않는다.
        if (primitive.materialIds[section].IsNull() ||
            (found && info.state == MaterialRenderState::Failed)) {
            out.usesDefaultMaterial = true;
            continue;
        }

        const RenderSceneShaderReadiness shaders = connection_->ShaderReadinessOf(material);
        if (!found || info.state != MaterialRenderState::Ready ||
            shaders == RenderSceneShaderReadiness::Waiting) {
            return out;
        }

        out.usesDefaultMaterial = out.usesDefaultMaterial || IsRenderSceneShaderFatal(shaders);
    }

    out.state = RenderPrimitiveReadinessState::Drawn;
    out.error = primitive.instanceLodsError;
    out.lodsPending = out.error == ErrorCode::None && AwaitsInstanceLods(primitive);
    JudgePolyteOverrides(primitive, out);
    return out;
}

void RenderSceneSubsystem::JudgePolyteOverrides(const Primitive& primitive,
                                                RenderPrimitiveReadiness& out) const noexcept {
    const auto fail = [&out]() noexcept {
        out.error = out.error == ErrorCode::None ? ErrorCode::DependencyFailed : out.error;
    };
    if (primitive.polyteOverridesDirty) {
        // 프레임을 만들고도 남았으면 고르다가 실패한 것이다. 원래 머티리얼로 그리고 다시 한다.
        fail();
        return;
    }

    if (primitive.polyteOverrides == nullptr) {
        return;
    }

    const PolyteOverrideSections& overrides = *primitive.polyteOverrides;
    out.overridesPending = overrides.isWaiting || overrides.HasUnsent();
    for (const SceneMaterialRef& material : overrides.materials) {
        MaterialRenderInfo info;
        if (material.IsNull() || !connection_->FindMaterial(material, info)) {
            continue;
        }

        if (info.state == MaterialRenderState::Failed) {
            fail();
        } else if (info.state == MaterialRenderState::Ready) {
            out.usesDefaultMaterial =
                out.usesDefaultMaterial ||
                IsRenderSceneShaderFatal(connection_->ShaderReadinessOf(material));
        }
    }
}

bool RenderSceneSubsystem::AwaitsInstanceLods(const Primitive& primitive) const noexcept {
    const uint32 list = primitive.instanceLods;
    if (list == InstanceLodLists::None) {
        return false;
    }

    // 모두 실패한 목록은 보내지 않고 인스턴스의 메시로 그린다.
    return !instanceLods_.IsComplete(list) ||
           (instanceLods_.HasLods(list) &&
            (list != primitive.instanceLodsSent ||
             instanceLods_.RevisionOf(list) != primitive.instanceLodsRevisionSent));
}

} // namespace rocks
