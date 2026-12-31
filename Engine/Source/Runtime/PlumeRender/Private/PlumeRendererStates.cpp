#include "PlumeRendererStates.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <EnginePlume/PlumeSystemRuntimeData.h>
#include <Plume/PlumeInstanceDataRow.h>
#include <Plume/PlumeParameterStore.h>
#include <Plume/PlumeSystemInstance.h>

#include "PlumeRenderLog.h"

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

// 머티리얼 상태의 목록 크기를 실행 설정 사본에 맞춘다(10.18.6절). 할당 실패면 거짓이다.
bool BuildRendererMaterialState(const PlumeRendererMaterialSettings& settings, uint32 slot,
                                PlumeRendererMaterialState& out) noexcept {
    out.slot = slot;
    const usize entries = settings.entries.Size();
    if (!out.values.TryResize(settings.values.Count()) ||
        !out.valueUserIndices.TryResize(settings.values.Count()) ||
        !out.objects.TryResize(settings.objects.Count()) ||
        !out.objectUserIndices.TryResize(settings.objects.Count()) ||
        !out.textureAssets.TryResize(entries) || !out.parameters.TryResize(entries) ||
        !out.flags.TryResize(entries)) {
        return false;
    }

    for (usize index = 0; index < entries; ++index) {
        out.textureAssets[index] = AssetId();
        out.parameters[index] = -1;
        out.flags[index] = 0;
    }

    return true;
}

// 머티리얼 binding의 User 번호를 푼다(User 머티리얼 리더는 늘 원소 하나).
void ResolveRendererMaterialUsers(const PlumeRendererMaterialSettings& settings,
                                  const PlumeParameterStore& users,
                                  PlumeRendererMaterialState& state) noexcept {
    settings.user.ResolveUsers(users, Span<int32>(&state.userIndex, 1));
    settings.values.ResolveUsers(users, state.valueUserIndices.View());
    settings.objects.ResolveUsers(users, state.objectUserIndices.View());
}

// tick 직후 머티리얼 binding 값을 읽는다(User 머티리얼, 수 binding, 텍스처 binding).
void ReadRendererMaterialValues(const PlumeRendererMaterialSettings& settings,
                                const PlumeSystemInstance& instance, const PlumeInstanceDataRow& at,
                                PlumeRendererMaterialState& state) noexcept {
    const PlumeParameterStore& users = instance.Users();
    state.user = settings.user.ReadValue(&users, Span<const int32>(&state.userIndex, 1), 0);
    settings.values.Read(at.buffer, at.row, &instance.Frame(), &users,
                         state.valueUserIndices.View(), state.values.View());
    for (usize index = 0; index < state.objects.Size(); ++index) {
        state.objects[index] =
            settings.objects.ReadValue(&users, state.objectUserIndices.View(), index);
    }
}

// Sprite 렌더러 상태의 종류별 값과 목록 크기를 정한다. slot은 행 자원 묶음 번호(렌더러 상태
// 번호)다. 할당 실패면 거짓이다.
bool BuildSpriteRendererState(const PlumeRuntimeSpriteRenderer& sprite, bool defaultPixelCoverage,
                              uint32 slot, PlumeRendererState& state) noexcept {
    PlumeSpriteRendererState& out = state.sprite;
    out.alignment = RendererStateAlignment(sprite);
    out.facing = RendererStateFacing(sprite);
    out.pixelCoverage = sprite.settings.pixelCoverageMode;
    // 프로젝트 기본값이 Enabled가 아니면 Automatic은 끈다(NRS:113–117).
    if (out.pixelCoverage == PlumePixelCoverageMode::Automatic && !defaultPixelCoverage) {
        out.pixelCoverage = PlumePixelCoverageMode::Disabled;
    }

    out.pixelCoverageBlend = math::Clamp(sprite.settings.pixelCoverageBlend, 0.0f, 1.0f);
    return state.values.TryResize(sprite.parameters.Count()) &&
           state.userIndices.TryResize(sprite.parameters.Count()) &&
           BuildRendererMaterialState(sprite.material, slot, state.material);
}

// enabled 리더(원소 0개면 binding 없음)의 User 번호를 푼다.
void ResolveEnabledUser(const PlumeRendererParameterReader& enabled,
                        const PlumeParameterStore& users, PlumeRendererState& state) noexcept {
    if (enabled.Count() == 1) {
        enabled.ResolveUsers(users, Span<int32>(&state.enabledUserIndex, 1));
    }
}

// enabled 값을 읽는다(binding이 없으면 읽지 않는다 — 값은 쓰지 않는다).
void ReadEnabledValue(const PlumeRendererParameterReader& enabled,
                      const PlumeSystemInstance& instance, const PlumeInstanceDataRow& at,
                      PlumeRendererState& state) noexcept {
    if (enabled.Count() == 1) {
        enabled.Read(at.buffer, at.row, &instance.Frame(), &instance.Users(),
                     Span<const int32>(&state.enabledUserIndex, 1),
                     Span<PlumeRendererParameterValue>(&state.enabledValue, 1));
    }
}

// Sprite 렌더러의 User 번호를 푼다(입자가 아닌 binding·enabled·보이기 tag·머티리얼).
void ResolveSpriteUsers(const PlumeRuntimeSpriteRenderer& sprite, const PlumeParameterStore& users,
                        PlumeRendererState& state) noexcept {
    sprite.parameters.ResolveUsers(users, state.userIndices.View());
    ResolveEnabledUser(sprite.enabled, users, state);
    if (sprite.visibilityTag.Count() == 1) {
        sprite.visibilityTag.ResolveUsers(users, Span<int32>(&state.visibilityTagUserIndex, 1));
    }

    ResolveRendererMaterialUsers(sprite.material, users, state.material);
}

// Sprite 렌더러의 tick 직후 값을 읽는다.
void ReadSpriteValues(const PlumeRuntimeSpriteRenderer& sprite, const PlumeSystemInstance& instance,
                      const PlumeInstanceDataRow& at, PlumeRendererState& state) noexcept {
    const PlumeParameterStore& users = instance.Users();
    sprite.parameters.Read(at.buffer, at.row, &instance.Frame(), &users, state.userIndices.View(),
                           state.values.View());
    ReadEnabledValue(sprite.enabled, instance, at, state);
    if (sprite.visibilityTag.Count() == 1) {
        sprite.visibilityTag.Read(at.buffer, at.row, &instance.Frame(), &users,
                                  Span<const int32>(&state.visibilityTagUserIndex, 1),
                                  Span<PlumeRendererParameterValue>(&state.visibilityTagValue, 1));
    }

    ReadRendererMaterialValues(sprite.material, instance, at, state.material);
}

} // namespace

Result<void> PlumeBuildRendererStates(const PlumeSystemRuntimeData& data, bool defaultPixelCoverage,
                                      Array<PlumeRendererState>& out) noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(data.rendererDrawOrder.Size()); !reserved) {
        return reserved;
    }

    Allocator& allocator = out.GetAllocator();
    // 행 자원 묶음 번호는 렌더러 상태 번호다(10.21.3절 — 종류와 상관없이 상태마다 묶음 하나).
    uint32 group = 0;
    for (const PlumeRendererDrawSlot& slot : data.rendererDrawOrder) {
        PlumeRendererState state(allocator);
        state.kind = slot.kind;
        state.index = slot.index;
        if (slot.kind == PlumeRendererKind::Sprite) {
            if (!BuildSpriteRendererState(data.spriteRenderers[slot.index], defaultPixelCoverage,
                                          group, state)) {
                out.Clear();
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        } else if (slot.kind == PlumeRendererKind::Ribbon) {
            // Ribbon은 입자가 아닌 binding을 읽지 않고 머티리얼 binding만 읽는다(10.21.4절).
            if (!BuildRendererMaterialState(data.ribbonRenderers[slot.index].material, group,
                                            state.material)) {
                out.Clear();
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        } else if (slot.kind == PlumeRendererKind::Mesh) {
            // Mesh는 메시·머티리얼 User 객체를 tick 직후 읽는다(10.21.5절 — 바뀌면 다시 푼다).
            const usize objects = data.meshRenderers[slot.index].userObjects.Count();
            PlumeMeshRendererState& mesh = state.mesh;
            if (!mesh.userIndices.TryResize(objects) || !mesh.userValues.TryResize(objects)) {
                out.Clear();
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            for (int32& index : mesh.userIndices) {
                index = -1;
            }
        }

        state.material.slot = group;
        ++group;
        (void)out.TryPushBack(Move(state));
    }

    return Result<void>::Success();
}

void PlumeWarnUndrawnRenderers(const PlumeSystemRuntimeData& data) noexcept {
    for (const PlumeRendererDrawSlot& slot : data.rendererDrawOrder) {
        if (slot.kind == PlumeRendererKind::Sprite || slot.kind == PlumeRendererKind::Ribbon) {
            continue;
        }

        const StringView emitter = slot.emitter < data.compiled.emitters.Size()
                                       ? data.compiled.emitters[slot.emitter].name.View()
                                       : StringView();
        Log::Warning(LogPlumeRender,
                     "Plume {Kind} renderer {Index} of {System}.{Emitter} is not drawn yet",
                     PlumeRendererKindName(slot.kind), slot.renderer, data.name.View(), emitter);
    }
}

void PlumeReadRendererStates(const PlumeSystemRuntimeData& data,
                             const PlumeSystemInstance& instance, uint64 nextBuild,
                             Array<PlumeRendererState>& states) noexcept {
    const PlumeParameterStore& users = instance.Users();
    // 인스턴스마다 고유한 tick 표지 시작점(PlumeSystemBatch — 아래 32bit는 tick 수)이다.
    const uint64 instanceMark = instance.TickSerial() >> 32;
    const PlumeInstanceDataRow at = instance.InstanceDataRow();
    for (PlumeRendererState& state : states) {
        const bool resolve = !state.usersResolved || state.usersInstance != instanceMark ||
                             state.usersVersion != users.LayoutVersion();
        // Ribbon은 enabled와 머티리얼 binding만 읽는다(UE 리본 layout은 parameter store를 읽지
        // 않는다 — 10.21.2절, 머티리얼 binding은 모든 렌더러가 읽는다 — UE
        // ProcessMaterialParameterBindings). Mesh는 enabled와 메시·머티리얼 User 객체(10.21.5절 —
        // 속성 리더는 PU7e4c), Light 리더는 PU7e6이 읽는다.
        switch (state.kind) {
        case PlumeRendererKind::Sprite: {
            const PlumeRuntimeSpriteRenderer& sprite = data.spriteRenderers[state.index];
            if (resolve) {
                ResolveSpriteUsers(sprite, users, state);
            }

            ReadSpriteValues(sprite, instance, at, state);
            break;
        }
        case PlumeRendererKind::Ribbon: {
            const PlumeRuntimeRibbonRenderer& ribbon = data.ribbonRenderers[state.index];
            if (resolve) {
                ResolveEnabledUser(ribbon.enabled, users, state);
                ResolveRendererMaterialUsers(ribbon.material, users, state.material);
            }

            ReadEnabledValue(ribbon.enabled, instance, at, state);
            ReadRendererMaterialValues(ribbon.material, instance, at, state.material);
            break;
        }
        case PlumeRendererKind::Mesh: {
            const PlumeRuntimeMeshRenderer& mesh = data.meshRenderers[state.index];
            if (resolve) {
                ResolveEnabledUser(mesh.enabled, users, state);
                mesh.userObjects.ResolveUsers(users, state.mesh.userIndices.View());
            }

            ReadEnabledValue(mesh.enabled, instance, at, state);
            for (usize element = 0; element < state.mesh.userValues.Size(); ++element) {
                state.mesh.userValues[element] =
                    mesh.userObjects.ReadValue(&users, state.mesh.userIndices.View(), element);
            }

            break;
        }
        case PlumeRendererKind::Light:
            break;
        }

        state.usersVersion = users.LayoutVersion();
        state.usersInstance = instanceMark;
        state.usersResolved = true;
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
        // 머티리얼 실효 blend로 푼다(NRS:614–633 — 반투명 전용은 alpha, Additive는 RGBA). 반투명
        // 전용에 TranslucentColoredTransmittance를 넣는다(PUD436 — UE IsTranslucentOnlyBlendMode,
        // SubstrateMaterial.cpp:71).
        if (materialBlend != nullptr &&
            (*materialBlend == BlendMode::Translucent ||
             *materialBlend == BlendMode::TranslucentColoredTransmittance)) {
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
