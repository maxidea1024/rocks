#include <UiWorld/WorldWidgetComponent.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include "WidgetSurfaceMaterials.h"
#include "WidgetSurfaceShape.h"

// WorldWidgetComponent가 장면에 보이는 면이다(Docs/Design/UiToolkit 53.11.7절 UH6e3): 모양의 장면
// 메시와, 보관 타깃·색을 받는 동적 머티리얼.
namespace rocks::ui {

namespace {

constexpr LogCategory LogWidgetSurface{"UiWorld.WorldWidget"};
constexpr LinearColor DefaultTint(1.0f, 1.0f, 1.0f, 1.0f);
constexpr float DefaultOpacityFromTexture = 1.0f;

// 이 이름으로 넣은 값이다(없으면 null).
const SceneMaterialInstance::Parameter* FindValue(const SceneMaterialInstance& instance,
                                                  StringView name) noexcept {
    for (const SceneMaterialInstance::Parameter& parameter : instance.Parameters()) {
        if (parameter.name.View() == name) {
            return &parameter;
        }
    }

    return nullptr;
}

// 그림 파라미터가 texture인지다(다른 위젯이 바꿔 넣었으면 거짓).
bool HoldsTexture(const SceneMaterialInstance& instance,
                  render::RenderTextureRef texture) noexcept {
    const auto* held = FindValue(instance, WidgetTextureParameter);
    return held != nullptr && held->usesRenderTexture && held->renderTexture == texture;
}

// 넣어 둔 texture를 뺀다(다른 위젯이 넣은 것은 둔다).
void ClearTexture(SceneMaterialInstance& instance, render::RenderTextureRef texture) noexcept {
    if (HoldsTexture(instance, texture)) {
        // 이미 있는 값을 바꾸는 것이라 할당하지 않는다.
        (void)instance.SetTexture(WidgetTextureParameter, AssetId{});
    }
}

// 엔진의 불투명 위젯 머티리얼인지다. 불투명도 파라미터가 없다.
bool IsOpaqueWidgetMaterial(AssetId parent) noexcept {
    return parent == WidgetSurfaceMaterialId(WidgetBlendMode::Opaque, false) ||
           parent == WidgetSurfaceMaterialId(WidgetBlendMode::Opaque, true);
}

} // namespace

void WorldWidgetComponent::SetBlendMode(WidgetBlendMode mode) noexcept {
    if (blendMode_ != mode) {
        blendMode_ = mode;
        MarkRenderStateDirtyIfPresent();
    }
}

WidgetBlendMode WorldWidgetComponent::BlendMode() const noexcept {
    return blendMode_;
}

void WorldWidgetComponent::SetTwoSided(bool twoSided) noexcept {
    if (twoSided_ != twoSided) {
        twoSided_ = twoSided;
        MarkRenderStateDirtyIfPresent();
    }
}

bool WorldWidgetComponent::IsTwoSided() const noexcept {
    return twoSided_;
}

Result<void> WorldWidgetComponent::SetBackgroundColor(const LinearColor& color) noexcept {
    if (!color.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    backgroundColor_ = color;
    return Result<void>::Success();
}

LinearColor WorldWidgetComponent::BackgroundColor() const noexcept {
    return backgroundColor_;
}

Result<void> WorldWidgetComponent::SetTintColorAndOpacity(const LinearColor& color) noexcept {
    if (!color.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    tintColorAndOpacity_ = color;
    ApplySurfaceColors();
    return Result<void>::Success();
}

LinearColor WorldWidgetComponent::TintColorAndOpacity() const noexcept {
    return tintColorAndOpacity_;
}

Result<void> WorldWidgetComponent::SetOpacityFromTexture(float amount) noexcept {
    if (!math::IsFinite(amount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    opacityFromTexture_ = math::Clamp(amount, 0.0f, 1.0f);
    ApplySurfaceColors();
    return Result<void>::Success();
}

float WorldWidgetComponent::OpacityFromTexture() const noexcept {
    return opacityFromTexture_;
}

LinearColor WorldWidgetComponent::SurfaceClearColor() const noexcept {
    switch (blendMode_) {
    case WidgetBlendMode::Opaque:
        return backgroundColor_.WithAlpha(1.0f);
    case WidgetBlendMode::Masked:
        return LinearColor(0.0f, 0.0f, 0.0f, 0.0f);
    case WidgetBlendMode::Transparent:
        break;
    }

    const float alpha = backgroundColor_.a;
    return LinearColor(backgroundColor_.r * alpha, backgroundColor_.g * alpha,
                       backgroundColor_.b * alpha, alpha);
}

AssetId WorldWidgetComponent::RenderMaterialAsset(uint32 slot) const noexcept {
    const AssetId chosen = MeshComponent::RenderMaterialAsset(slot);
    return chosen.IsNull() && slot == 0 ? WidgetSurfaceMaterialId(blendMode_, twoSided_) : chosen;
}

SharedPtr<SceneMaterialInstance>
WorldWidgetComponent::MaterialInstance(uint32 index) const noexcept {
    SharedPtr<SceneMaterialInstance> chosen = MeshComponent::MaterialInstance(index);
    return chosen || index != 0 ? chosen : surfaceMaterial_;
}

Result<SharedPtr<SceneMaterialInstance>>
WorldWidgetComponent::CreateMaterialInstance(int32 index) noexcept {
    return index == 0 ? EnsureSurfaceMaterial() : MeshComponent::CreateMaterialInstance(index);
}

SharedPtr<SceneMesh> WorldWidgetComponent::RuntimeMesh() const noexcept {
    return surfaceMesh_;
}

Result<SharedPtr<SceneMaterialInstance>> WorldWidgetComponent::EnsureSurfaceMaterial() noexcept {
    using Ensured = Result<SharedPtr<SceneMaterialInstance>>;
    if (SharedPtr<SceneMaterialInstance> chosen = MeshComponent::MaterialInstance(0)) {
        surfaceMaterial_.Reset();
        return Ensured::Success(Move(chosen));
    }

    const AssetId parent = RenderMaterialAsset(0);
    if (!surfaceMaterial_ || !(surfaceMaterial_->Parent() == parent)) {
        auto made = SceneMaterialInstance::TryCreate(parent);
        if (!made) {
            return made;
        }

        surfaceMaterial_ = Move(made.Value());
    }

    return Ensured::Success(surfaceMaterial_);
}

bool WorldWidgetComponent::IsSurfaceCurrent() const noexcept {
    return HasSystemState(SystemStateKind::Render) && surfaceMesh_ && !surfaceMeshStale_ &&
           shownMaterial_ && shownMaterial_ == MaterialInstance(0) &&
           shownMaterial_->Parent() == RenderMaterialAsset(0);
}

Result<void> WorldWidgetComponent::ApplySurfaceMaterial() noexcept {
    auto material = EnsureSurfaceMaterial();
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    SceneMaterialInstance& instance = *material.Value();
    if (auto set =
            instance.SetRenderTexture(WidgetTextureParameter, surfaceTexture_, surfaceExtent_);
        !set) {
        return set;
    }

    // 앞 머티리얼은 새 머티리얼이 준비될 때까지 장면이 그릴 수 있다. 기억하지 못하면 타깃을 뺀다.
    if (shownMaterial_ && shownMaterial_ != material.Value() &&
        !replacedMaterials_.TryPushBack(shownMaterial_)) {
        ClearTexture(*shownMaterial_, shownTexture_);
    }

    shownMaterial_ = Move(material.Value());
    UpdateReplacedMaterials();
    shownTexture_ = surfaceTexture_;
    // 기본값은 머티리얼에 맡긴다. 그 파라미터가 없는 머티리얼(불투명 머티리얼, 사용자가 건 것)에
    // 없는 값을 넣어 Warning을 남기지 않는다.
    if (tintColorAndOpacity_ != DefaultTint ||
        FindValue(instance, WidgetTintParameter) != nullptr) {
        if (auto set = instance.SetVector(WidgetTintParameter, tintColorAndOpacity_); !set) {
            return set;
        }
    }

    // 저장된 값은 setter를 거치지 않는다.
    const float opacity = math::Clamp(opacityFromTexture_, 0.0f, 1.0f);
    if (!IsOpaqueWidgetMaterial(instance.Parent()) &&
        (opacity != DefaultOpacityFromTexture ||
         FindValue(instance, WidgetOpacityParameter) != nullptr)) {
        return instance.SetScalar(WidgetOpacityParameter, opacity);
    }

    return Result<void>::Success();
}

void WorldWidgetComponent::ReleaseShownTexture() noexcept {
    if (shownMaterial_) {
        ClearTexture(*shownMaterial_, shownTexture_);
        shownMaterial_.Reset();
    }

    for (const SharedPtr<SceneMaterialInstance>& replaced : replacedMaterials_) {
        ClearTexture(*replaced, shownTexture_);
    }

    replacedMaterials_.Clear();
    shownTexture_ = {};
}

void WorldWidgetComponent::UpdateReplacedMaterials() noexcept {
    const auto* scene = HasWorld() ? GetWorld().GetSubsystem<RenderSceneSubsystem>() : nullptr;
    for (usize index = replacedMaterials_.Size(); index-- > 0;) {
        SceneMaterialInstance& instance = *replacedMaterials_[index];
        // 다시 건 머티리얼은 이미 지금 타깃을 가졌고, 다른 위젯이 바꿔 넣은 것은 그 위젯이 맡는다.
        const bool ours =
            replacedMaterials_[index] != shownMaterial_ && HoldsTexture(instance, shownTexture_);
        if (ours && scene != nullptr && scene->UsesMaterialInstance(instance)) {
            // 이미 있는 값을 바꾸는 것이라 할당하지 않는다.
            (void)instance.SetRenderTexture(WidgetTextureParameter, surfaceTexture_,
                                            surfaceExtent_);
            continue;
        }

        if (ours) {
            ClearTexture(instance, shownTexture_);
        }

        (void)replacedMaterials_.TryRemoveAt(index);
    }
}

void WorldWidgetComponent::ReleaseReplacedMaterials() noexcept {
    if (!replacedMaterials_.IsEmpty()) {
        UpdateReplacedMaterials();
    }
}

void WorldWidgetComponent::ApplySurfaceColors() noexcept {
    // 머티리얼을 바꾸는 중이면 Render 상태를 다시 만들 때 넣는다.
    if (!IsSurfaceCurrent()) {
        return;
    }

    if (auto applied = ApplySurfaceMaterial(); !applied) {
        Log::Warning(LogWidgetSurface,
                     "World widget component #{Slot} could not change its surface color: {Error}",
                     Handle().slot, ErrorCodeName(applied.Error()));
    }
}

bool WorldWidgetComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    if (kind == SystemStateKind::Render) {
        return !surfaceTexture_.IsNull() && !IsScreenSpace() && currentDrawSize_.x > 0 &&
               currentDrawSize_.y > 0;
    }

    return MeshComponent::WantsSystemState(kind);
}

Result<void> WorldWidgetComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return MeshComponent::CreateSystemState(kind);
    }

    if (!surfaceMesh_ || surfaceMeshStale_) {
        WidgetSurfaceShape shape;
        shape.size = {static_cast<float>(surfaceExtent_.x), static_cast<float>(surfaceExtent_.y)};
        shape.pivot = pivot_;
        shape.mode = geometryMode_;
        shape.arcDegrees = cylinderArcAngle_;
        auto made = MakeWidgetSurfaceMesh(shape);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        surfaceMesh_ = Move(made.Value());
        surfaceMeshStale_ = false;
    }

    if (auto applied = ApplySurfaceMaterial(); !applied) {
        return applied;
    }

    return CreateRenderPrimitive(true);
}

void WorldWidgetComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind == SystemStateKind::Render) {
        DestroyRenderPrimitive();
    } else {
        MeshComponent::DestroySystemState(kind);
    }
}

Result<void> WorldWidgetComponent::ShowSurface(render::RenderTextureRef texture,
                                               const render::RenderTextureExtent& extent) noexcept {
    if (texture.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    surfaceTexture_ = texture;
    if (surfaceExtent_.x != extent.x || surfaceExtent_.y != extent.y) {
        surfaceMeshStale_ = true;
    }

    surfaceExtent_ = extent;
    if (!WantsSystemState(SystemStateKind::Render)) {
        HideSurface();
        return Result<void>::Success();
    }

    auto shown = IsSurfaceCurrent() ? ApplySurfaceMaterial()
                                    : RecreateSystemStateNow(SystemStateKind::Render);
    // 파괴를 기다리는 컴포넌트는 장면 상태를 바꾸지 못한다. 앞 타깃은 이미 놓였을 수 있으므로
    // 머티리얼에서 뺀다.
    if (!shown || !IsSurfaceCurrent()) {
        HideSurface();
    }

    return shown;
}

void WorldWidgetComponent::HideSurface() noexcept {
    if (surfaceTexture_.IsNull()) {
        return;
    }

    surfaceTexture_ = {};
    surfaceExtent_ = {};
    ReleaseShownTexture();

    // WantsSystemState가 거짓이 됐으므로 지우기만 한다.
    if (HasSystemState(SystemStateKind::Render)) {
        (void)RecreateSystemStateNow(SystemStateKind::Render);
    }
}

render::RenderTextureRef WorldWidgetComponent::SurfaceTexture() const noexcept {
    return surfaceTexture_;
}

bool WorldWidgetComponent::IsSurfaceShown() const noexcept {
    return !surfaceTexture_.IsNull() && HasSystemState(SystemStateKind::Render);
}

} // namespace rocks::ui
