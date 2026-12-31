#include "PlumeRendererStates.h"

#include <Core/Math/MathUtility.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeSystemInstance.h>

namespace rocks {

namespace {

// 입자가 아닌 binding 가운데 slot 자리가 있는가.
bool RendererStateHasParameter(const PlumeRuntimeSpriteRenderer& sprite,
                               PlumeSpriteLayoutSlot slot) noexcept {
    for (const PlumeRendererParameterBinding& binding : sprite.layout.ParameterBindings()) {
        if (binding.slot == static_cast<uint32>(slot)) {
            return true;
        }
    }

    return false;
}

// Automatic의 "값이 묶였는가"다: Particles 소스는 열, Emitter 소스는 매개변수 binding(NRS:111–119).
bool RendererStateBound(const PlumeRuntimeSpriteRenderer& sprite,
                        PlumeSpriteLayoutSlot slot) noexcept {
    if (sprite.settings.sourceMode == PlumeRendererSourceMode::Particles) {
        return sprite.layout.Column(slot).Found();
    }

    return RendererStateHasParameter(sprite, slot);
}

render::RenderSpriteAlignment
RendererStateAlignment(const PlumeRuntimeSpriteRenderer& sprite) noexcept {
    switch (sprite.settings.alignment) {
    case PlumeSpriteAlignment::Unaligned:
        return render::RenderSpriteAlignment::Unaligned;
    case PlumeSpriteAlignment::VelocityAligned:
        return render::RenderSpriteAlignment::VelocityAligned;
    case PlumeSpriteAlignment::CustomAlignment:
        return render::RenderSpriteAlignment::CustomAlignment;
    case PlumeSpriteAlignment::Automatic:
        break;
    }

    return RendererStateBound(sprite, PlumeSpriteLayoutSlot::Alignment)
               ? render::RenderSpriteAlignment::CustomAlignment
               : render::RenderSpriteAlignment::Unaligned;
}

render::RenderSpriteFacing RendererStateFacing(const PlumeRuntimeSpriteRenderer& sprite) noexcept {
    switch (sprite.settings.facing) {
    case PlumeSpriteFacing::FaceCamera:
        return render::RenderSpriteFacing::FaceCamera;
    case PlumeSpriteFacing::FaceCameraPlane:
        return render::RenderSpriteFacing::FaceCameraPlane;
    case PlumeSpriteFacing::CustomFacingVector:
        return render::RenderSpriteFacing::CustomFacingVector;
    case PlumeSpriteFacing::FaceCameraPosition:
        return render::RenderSpriteFacing::FaceCameraPosition;
    case PlumeSpriteFacing::FaceCameraDistanceBlend:
        return render::RenderSpriteFacing::FaceCameraDistanceBlend;
    case PlumeSpriteFacing::Automatic:
        break;
    }

    return RendererStateBound(sprite, PlumeSpriteLayoutSlot::Facing)
               ? render::RenderSpriteFacing::CustomFacingVector
               : render::RenderSpriteFacing::FaceCamera;
}

} // namespace

Result<void> PlumeBuildRendererStates(const PlumeSystemRuntimeData& data, bool defaultPixelCoverage,
                                      Array<PlumeRendererState>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(data.spriteRenderers.Size()); !reserved) {
        return reserved;
    }

    Allocator& allocator = out.GetAllocator();
    for (usize index = 0; index < data.spriteRenderers.Size(); ++index) {
        const PlumeRuntimeSpriteRenderer& sprite = data.spriteRenderers[index];
        PlumeRendererState state(allocator);
        state.sprite = static_cast<uint32>(index);
        state.alignment = RendererStateAlignment(sprite);
        state.facing = RendererStateFacing(sprite);
        state.pixelCoverage = sprite.settings.pixelCoverageMode;
        // 프로젝트 기본값이 Enabled가 아니면 Automatic은 끈다(NRS:113–117).
        if (state.pixelCoverage == PlumePixelCoverageMode::Automatic && !defaultPixelCoverage) {
            state.pixelCoverage = PlumePixelCoverageMode::Disabled;
        }

        state.pixelCoverageBlend = math::Clamp(sprite.settings.pixelCoverageBlend, 0.0f, 1.0f);
        if (!state.values.TryResize(sprite.parameters.Count()) ||
            !state.userIndices.TryResize(sprite.parameters.Count())) {
            out.Clear();
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)out.TryPushBack(Move(state));
    }

    return Result<void>::Success();
}

void PlumeReadRendererStates(const PlumeSystemRuntimeData& data,
                             const PlumeSystemInstance& instance, uint64 nextBuild,
                             Array<PlumeRendererState>& states) noexcept {
    const PlumeParameterStore& users = instance.Users();
    // 인스턴스마다 고유한 tick 표지 시작점(PlumeSystemBatch — 아래 32bit는 tick 수)이다.
    const uint64 instanceMark = instance.TickSerial() >> 32;
    const PlumeInstanceDataRow at = instance.InstanceDataRow();
    for (PlumeRendererState& state : states) {
        const PlumeRuntimeSpriteRenderer& sprite = data.spriteRenderers[state.sprite];
        const bool hasEnabled = sprite.enabled.Count() == 1;
        const bool hasTag = sprite.visibilityTag.Count() == 1;
        if (!state.usersResolved || state.usersInstance != instanceMark ||
            state.usersVersion != users.LayoutVersion()) {
            sprite.parameters.ResolveUsers(users, state.userIndices.View());
            if (hasEnabled) {
                sprite.enabled.ResolveUsers(users, Span<int32>(&state.enabledUserIndex, 1));
            }

            if (hasTag) {
                sprite.visibilityTag.ResolveUsers(users,
                                                  Span<int32>(&state.visibilityTagUserIndex, 1));
            }

            state.usersVersion = users.LayoutVersion();
            state.usersInstance = instanceMark;
            state.usersResolved = true;
        }

        sprite.parameters.Read(at.buffer, at.row, &instance.Frame(), &users,
                               state.userIndices.View(), state.values.View());
        if (hasEnabled) {
            sprite.enabled.Read(at.buffer, at.row, &instance.Frame(), &users,
                                Span<const int32>(&state.enabledUserIndex, 1),
                                Span<PlumeRendererParameterValue>(&state.enabledValue, 1));
        }

        if (hasTag) {
            sprite.visibilityTag.Read(
                at.buffer, at.row, &instance.Frame(), &users,
                Span<const int32>(&state.visibilityTagUserIndex, 1),
                Span<PlumeRendererParameterValue>(&state.visibilityTagValue, 1));
        }

        state.hasValues = true;
        state.tickDeltaSeconds = instance.Frame().deltaTime;
        state.tickedBuild = nextBuild;
    }
}

void PlumeResolveSpritePixelCoverage(PlumePixelCoverageMode mode, float blend,
                                     const BlendMode* materialBlend, bool& enabled,
                                     Vec4& colorBlend) noexcept {
    enabled = true;
    switch (mode) {
    case PlumePixelCoverageMode::Disabled:
        break;
    case PlumePixelCoverageMode::Enabled:
        colorBlend = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
        return;
    case PlumePixelCoverageMode::EnabledRgba:
        colorBlend = Vec4(blend, blend, blend, blend);
        return;
    case PlumePixelCoverageMode::EnabledRgb:
        colorBlend = Vec4(blend, blend, blend, 0.0f);
        return;
    case PlumePixelCoverageMode::EnabledA:
        colorBlend = Vec4(0.0f, 0.0f, 0.0f, blend);
        return;
    case PlumePixelCoverageMode::Automatic:
        // 머티리얼 실효 blend로 푼다(NRS:614–633 — 반투명 전용은 alpha, Additive는 RGBA).
        if (materialBlend != nullptr && *materialBlend == BlendMode::Translucent) {
            colorBlend = Vec4(0.0f, 0.0f, 0.0f, blend);
            return;
        }

        if (materialBlend != nullptr && *materialBlend == BlendMode::Additive) {
            colorBlend = Vec4(blend, blend, blend, blend);
            return;
        }

        break;
    }

    enabled = false;
    colorBlend = Vec4(0.0f, 0.0f, 0.0f, 0.0f);
}

} // namespace rocks
