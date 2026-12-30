#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <RenderData/RenderDecalDesc.h>

#include "RenderLightReader.h"

// decal 장면 전달(Docs/Design/Renderer 30.5절 RS7d)의 RenderSceneSubsystem 몫이다. decal은 광원
// 목록에 살고(역할 Decal) id도 광원 id 공간에서 받는다 — 렌더러 테이블은 따로다. 머티리얼 대기와
// packet 받아들임은 이종 볼륨과 같은 규칙이다.
namespace rocks {

namespace {

inline constexpr LogCategory LogRenderSceneDecals{"WorldIntegration.RenderScene"};

constexpr uint8 DecalRole = static_cast<uint8>(RenderLightRole::Decal);

} // namespace

void RenderSceneSubsystem::QueueDecalRemove(render::RenderDecalId decal) noexcept {
    if (!decalRemoves_.TryPushBack(decal)) {
        // 제거를 잃으면 렌더러에 decal이 남는다 — 계약을 지킬 수 없다.
        Log::Fatal(LogRenderSceneDecals, "Render scene could not queue a decal removal");
    }
}

Result<void> RenderSceneSubsystem::BuildDecalChanges(FrameArena& arena,
                                                     render::SceneChangeList& out) noexcept {
    usize addCount = 0;
    usize updateCount = 0;
    for (const Light& light : lights_) {
        if (!light.live || light.role != DecalRole) {
            continue;
        }

        addCount += light.addSent ? 0u : 1u;
        updateCount += light.addSent && (light.valuesDirty || light.transformDirty) ? 1u : 0u;
    }

    auto adds = arena.TryNewArray<render::RenderDecalAdd>(addCount);
    auto updates = arena.TryNewArray<render::RenderDecalUpdate>(updateCount);
    auto removes = arena.TryNewArray<render::RenderDecalId>(decalRemoves_.Size());
    if (!adds || !updates || !removes) {
        return Result<void>::Failure(!adds      ? adds.Error()
                                     : !updates ? updates.Error()
                                                : removes.Error());
    }

    for (usize index = 0; index < decalRemoves_.Size(); ++index) {
        removes.Value()[index] = decalRemoves_[index];
    }

    usize add = 0;
    usize update = 0;
    for (Light& light : lights_) {
        if (!light.live || light.role != DecalRole) {
            continue;
        }

        const bool needsAdd = !light.addSent;
        const bool needsUpdate = light.addSent && (light.valuesDirty || light.transformDirty);
        if (!needsAdd && !needsUpdate) {
            continue;
        }

        const RenderLightRead read = ReadRenderLight(*world_, light.component);
        if (read.role != RenderLightRole::Decal) {
            if (!light.readReported) {
                light.readReported = true;
                Log::Warning(LogRenderSceneDecals,
                             "A decal component could not be read; the decal is not sent");
            }

            unreadLights_ += light.addSent ? 1u : 0u;
            continue;
        }

        // 머티리얼이 올라오는 중이면 값을 아직 보내지 않는다(마커를 그대로 둔다).
        render::RenderDecalDesc desc = read.decal;
        const LightTextureState material = ResolveLightMaterial(light, read, desc.material);
        if (material == LightTextureState::Loading) {
            ++pendingTextures_;
            continue;
        }

        light.material.inFlight =
            material == LightTextureState::Ready ? light.material.material : AssetId{};
        light.material.hasInFlight = true;
        const render::RenderDecalId id{light.id.slot};
        if (needsAdd) {
            adds.Value()[add++] = render::RenderDecalAdd{id, desc};
            light.addInFlight = true;
        } else {
            updates.Value()[update++] = render::RenderDecalUpdate{id, desc};
            light.valuesInFlight = light.valuesDirty;
            light.transformInFlight = light.transformDirty;
        }

        light.valuesDirty = false;
        light.transformDirty = false;
    }

    decalRemovesInFlight_ = decalRemoves_.Size();
    out.decalAdds = Span<const render::RenderDecalAdd>(adds.Value().Data(), add);
    out.decalUpdates = Span<const render::RenderDecalUpdate>(updates.Value().Data(), update);
    out.decalRemoves =
        Span<const render::RenderDecalId>(removes.Value().Data(), decalRemovesInFlight_);
    return Result<void>::Success();
}

void RenderSceneSubsystem::CommitDecals(bool accepted) noexcept {
    if (accepted) {
        // 실은 앞부분만 지운다(BuildChanges 뒤에 쌓인 제거는 남는다).
        Array<render::RenderDecalId> kept(allocator_);
        for (usize index = decalRemovesInFlight_; index < decalRemoves_.Size(); ++index) {
            (void)kept.TryPushBack(decalRemoves_[index]);
        }

        decalRemoves_ = Move(kept);
    }

    decalRemovesInFlight_ = 0;
}

} // namespace rocks
