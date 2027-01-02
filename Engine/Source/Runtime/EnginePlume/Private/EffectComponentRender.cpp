#include <EnginePlume/EffectComponent.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/MathUtility.h>
#include <EnginePlume/PlumeSceneBridge.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Plume/PlumeSystemInstance.h>
#include <World/World.h>

#include "EnginePlumeLog.h"

// 효과 컴포넌트의 렌더 몫이다(Docs/Design/Plume/10-Renderers/10.18-Pu6cRenderData.ko.md 10.18.4절
// PU6c2): Render 상태(장면 표현 bridge), 렌더 경계 규칙(PUD424 — UE NC:1767–1780·2453–2476),
// 시스템 자산 렌더 덮어쓰기(PUD433 — UE NC:4676–4686, stencil 값·mask가 서로 바뀐 UE 결함은 고침).
namespace rocks {

namespace {

// 자산의 stencil 쓰기 mask를 컴포넌트 값으로 옮긴다(두 enum은 UE ERendererStencilMask와 같은 차례).
bool ToRendererStencilMask(PlumeStencilWriteMask mask, RendererStencilMask& out) noexcept {
    switch (mask) {
    case PlumeStencilWriteMask::Default:
        out = RendererStencilMask::Default;
        return true;
    case PlumeStencilWriteMask::All:
        out = RendererStencilMask::Mask255;
        return true;
    case PlumeStencilWriteMask::Bit1:
        out = RendererStencilMask::Mask1;
        return true;
    case PlumeStencilWriteMask::Bit2:
        out = RendererStencilMask::Mask2;
        return true;
    case PlumeStencilWriteMask::Bit4:
        out = RendererStencilMask::Mask4;
        return true;
    case PlumeStencilWriteMask::Bit8:
        out = RendererStencilMask::Mask8;
        return true;
    case PlumeStencilWriteMask::Bit16:
        out = RendererStencilMask::Mask16;
        return true;
    case PlumeStencilWriteMask::Bit32:
        out = RendererStencilMask::Mask32;
        return true;
    case PlumeStencilWriteMask::Bit64:
        out = RendererStencilMask::Mask64;
        return true;
    case PlumeStencilWriteMask::Bit128:
        out = RendererStencilMask::Mask128;
        return true;
    }

    return false;
}

// p가 bounds 안(경계 포함)인가다(UE FBox::IsInsideOrOn).
bool IsInsideOrOn(const PlumeBounds& bounds, const Vec3d& p) noexcept {
    return p.x >= bounds.min.x && p.x <= bounds.max.x && p.y >= bounds.min.y &&
           p.y <= bounds.max.y && p.z >= bounds.min.z && p.z <= bounds.max.z;
}

// 상자의 box·sphere 경계다(UE FBoxSphereBounds(FBox) — 반지름은 extent 길이).
ComponentBounds BoundsOfBox(const Vec3d& min, const Vec3d& max) noexcept {
    ComponentBounds out;
    out.origin = (min + max) * 0.5;
    out.boxExtent = (max - min) * 0.5;
    out.sphereRadius = out.boxExtent.Length();
    return out;
}

} // namespace

PlumeSceneBridge* EffectComponent::SceneBridge() const noexcept {
    const PlumeWorldSubsystem* subsystem = Subsystem();
    return subsystem != nullptr ? subsystem->SceneBridge() : nullptr;
}

bool EffectComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    if (kind == SystemStateKind::Render) {
        // 행 여부는 장면 표현이 정한다: 상태가 없으면 숨김 해제·연결 붙음이 다시 만들 길이 없다.
        return SceneBridge() != nullptr;
    }

    return PrimitiveComponent::WantsSystemState(kind);
}

Result<void> EffectComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return PrimitiveComponent::CreateSystemState(kind);
    }

    PlumeSceneBridge* bridge = SceneBridge();
    if (bridge == nullptr) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return bridge->AddEffect(Handle());
}

void EffectComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        PrimitiveComponent::DestroySystemState(kind);
        return;
    }

    // bridge가 먼저 떨어졌으면 장면 표현이 행을 이미 뺐다.
    if (PlumeSceneBridge* bridge = SceneBridge()) {
        bridge->RemoveEffect(Handle());
    }
}

void EffectComponent::OnTransformUpdated() noexcept {
    PrimitiveComponent::OnTransformUpdated();
    if (!HasSystemState(SystemStateKind::Render)) {
        return;
    }

    if (PlumeSceneBridge* bridge = SceneBridge()) {
        bridge->MarkTransformDirty(Handle());
    }
}

void EffectComponent::OnCustomPrimitiveDataChanged() noexcept {
    // 행이 없으면 만들 때 지금 값을 싣는다.
    if (!HasSystemState(SystemStateKind::Render)) {
        return;
    }

    if (PlumeSceneBridge* bridge = SceneBridge()) {
        bridge->MarkCustomPrimitiveDataDirty(Handle());
    }
}

bool EffectComponent::UpdateSceneBounds(double worldDeltaSeconds, uint64 frameIndex) noexcept {
    const PlumeSystemInstance* instance = CurrentInstance();
    if (instance == nullptr) {
        return false;
    }

    // solo·전진이 한 프레임에 여러 번 불러도 World delta는 한 번 더한다.
    if (boundsFrame_ != frameIndex + 1) {
        boundsFrame_ = frameIndex + 1;
        forceUpdateTime_ += worldDeltaSeconds;
    }

    // UE 조건 그대로다: 지금 경계가 없으면 tick마다 바꾼다. 새 경계가 없으면 UE 빈 FBox
    // (ForceInit — min·max 원점)처럼 원점 한 점으로 본다.
    const PlumeBounds& next = instance->LocalBounds();
    const Vec3d nextMin = next.valid ? next.min : Vec3d::Zero();
    const Vec3d nextMax = next.valid ? next.max : Vec3d::Zero();
    const bool replace = !sceneBounds_.valid || !IsInsideOrOn(sceneBounds_, nextMin) ||
                         !IsInsideOrOn(sceneBounds_, nextMax) ||
                         forceUpdateTime_ > static_cast<double>(maxTimeBeforeForceUpdateTransform);

    if (!replace) {
        return false;
    }

    sceneBounds_ = next;
    forceUpdateTime_ = 0.0;
    // 컴포넌트 경계(TryLocalBounds)도 바뀌었다.
    InvalidateBounds();
    return true;
}

ComponentBounds EffectComponent::SceneBounds() const noexcept {
    if (sceneBounds_.valid) {
        ComponentBounds out = BoundsOfBox(sceneBounds_.min, sceneBounds_.max);
        const double scale = static_cast<double>(BoundsScale());
        out.boxExtent = out.boxExtent * scale;
        out.sphereRadius *= scale;
        return out;
    }

    if (fixedBounds_.HasValue()) {
        return BoundsOfBox(fixedBounds_.Value().min, fixedBounds_.Value().max);
    }

    if (data_ && data_->settings.fixedBounds.valid) {
        return BoundsOfBox(data_->settings.fixedBounds.min, data_->settings.fixedBounds.max);
    }

    // UE FBoxSphereBounds(FVector::ZeroVector, FVector(1.0f), 1.0f).
    ComponentBounds out;
    out.origin = Vec3d::Zero();
    out.boxExtent = Vec3d(1.0, 1.0, 1.0);
    out.sphereRadius = 1.0;
    return out;
}

bool EffectComponent::TryLocalBounds(ComponentBounds& out) const noexcept {
    out = SceneBounds();
    return true;
}

void EffectComponent::ApplyRenderOverrides() noexcept {
    if (!data_) {
        return;
    }

    const PlumeRenderOverrides& overrides = data_->renderOverrides;
    if (overrides.castShadow.HasValue()) {
        SetCastShadow(overrides.castShadow.Value());
    }

    if (overrides.receivesDecals.HasValue()) {
        SetReceivesDecals(overrides.receivesDecals.Value());
    }

    if (overrides.renderCustomDepth.HasValue()) {
        SetRenderCustomDepth(overrides.renderCustomDepth.Value());
    }

    // UE는 두 칸의 켬 플래그를 서로 바꿔 읽는다(NC:4681–4682). 칸마다 자기 값을 쓴다(PUD349).
    if (overrides.customDepthStencilValue.HasValue()) {
        const int32 value = overrides.customDepthStencilValue.Value();
        if (auto set = SetCustomDepthStencilValue(value); !set) {
            Log::Warning(LogEnginePlume,
                         "Plume system {System} custom depth stencil value {Value} was not applied "
                         "to the effect component ({Error})",
                         data_->name.View(), value, ErrorCodeName(set.Error()));
        }
    }

    if (overrides.customDepthStencilWriteMask.HasValue()) {
        RendererStencilMask mask = RendererStencilMask::Default;
        if (!ToRendererStencilMask(overrides.customDepthStencilWriteMask.Value(), mask)) {
            Log::Warning(LogEnginePlume,
                         "Plume system {System} custom depth stencil write mask {Mask} is not a "
                         "known mask; the effect component keeps its mask",
                         data_->name.View(),
                         static_cast<uint32>(overrides.customDepthStencilWriteMask.Value()));
        } else if (auto set = SetCustomDepthStencilWriteMask(mask); !set) {
            Log::Warning(LogEnginePlume,
                         "Plume system {System} custom depth stencil write mask was not applied to "
                         "the effect component ({Error})",
                         data_->name.View(), ErrorCodeName(set.Error()));
        }
    }

    if (overrides.translucencySortPriority.HasValue()) {
        SetTranslucencySortPriority(overrides.translucencySortPriority.Value());
    }

    if (overrides.translucencySortDistanceOffset.HasValue()) {
        const float offset = overrides.translucencySortDistanceOffset.Value();
        if (auto set = SetTranslucencySortDistanceOffset(offset); !set) {
            Log::Warning(LogEnginePlume,
                         "Plume system {System} translucency sort distance offset {Offset} was not "
                         "applied to the effect component ({Error})",
                         data_->name.View(), offset, ErrorCodeName(set.Error()));
        }
    }
}

} // namespace rocks
