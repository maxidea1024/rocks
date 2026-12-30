#include <UiWorld/WorldWidgetComponent.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/NamePool.h>
#include <World/World.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

#include "WidgetSurfaceMaterials.h"
#include "WidgetSurfaceShape.h"

// WorldWidgetComponent가 장면에 보이는 면이다(Docs/Design/UiToolkit 53.11.7절 UH6e3): 모양의 장면
// 메시와, 보관 타깃·색을 받는 런타임 머티리얼.
namespace rocks::ui {

namespace {

constexpr LogCategory LogWidgetSurface{"UiWorld.WorldWidget"};

render::RenderHandle LaneHandle(render::RenderTextureRef texture) noexcept {
    return render::RenderHandle{texture.slot};
}

// 그림 파라미터가 texture인지다(다른 위젯이 바꿔 넣었으면 거짓).
bool HoldsTexture(const RuntimeMaterialStore& store, RuntimeMaterialId material, Name parameter,
                  render::RenderTextureRef texture) noexcept {
    const RuntimeMaterialValue* held = store.FindValue(material, parameter);
    return held != nullptr && !texture.IsNull() && held->texture.lane == LaneHandle(texture);
}

} // namespace

void WorldWidgetComponent::SetBlendMode(WidgetBlendMode mode) noexcept {
    ChangeField(&WorldWidgetComponent::AssignBlendMode, mode);
}

WidgetBlendMode WorldWidgetComponent::BlendMode() const noexcept {
    return blendMode_;
}

void WorldWidgetComponent::SetTwoSided(bool twoSided) noexcept {
    ChangeField(&WorldWidgetComponent::AssignTwoSided, twoSided);
}

bool WorldWidgetComponent::IsTwoSided() const noexcept {
    return twoSided_;
}

Result<void> WorldWidgetComponent::SetBackgroundColor(const LinearColor& color) noexcept {
    if (!color.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ChangeField(&WorldWidgetComponent::AssignBackgroundColor, color);
    return Result<void>::Success();
}

LinearColor WorldWidgetComponent::BackgroundColor() const noexcept {
    return backgroundColor_;
}

Result<void> WorldWidgetComponent::SetTintColorAndOpacity(const LinearColor& color) noexcept {
    if (!color.IsFinite()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ChangeField(&WorldWidgetComponent::AssignTintColorAndOpacity, color);
    return Result<void>::Success();
}

LinearColor WorldWidgetComponent::TintColorAndOpacity() const noexcept {
    return tintColorAndOpacity_;
}

Result<void> WorldWidgetComponent::SetOpacityFromTexture(float amount) noexcept {
    if (!math::IsFinite(amount)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ChangeField(&WorldWidgetComponent::AssignOpacityFromTexture, math::Clamp(amount, 0.0f, 1.0f));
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

AssetId WorldWidgetComponent::MeshSlotMaterial(uint32 slot) const noexcept {
    return slot == 0 ? WidgetSurfaceMaterialId(blendMode_, twoSided_) : AssetId{};
}

SceneMaterialRef WorldWidgetComponent::RenderMaterial(uint32 slot) const noexcept {
    const SceneMaterialRef chosen = MeshComponent::RenderMaterial(slot);
    const bool own = slot == 0 && !chosen.IsRuntime() && !surfaceMaterial_.IsNull() &&
                     chosen.asset == surfaceParent_;
    return own ? SceneMaterialRef(surfaceMaterial_) : chosen;
}

Result<RuntimeMaterialId> WorldWidgetComponent::CreateRuntimeMaterial(int32 index,
                                                                      AssetId source) noexcept {
    using Created = Result<RuntimeMaterialId>;
    if (index != 0) {
        return MeshComponent::CreateRuntimeMaterial(index, source);
    }

    if (!IsRegistered()) {
        return Created::Failure(ErrorCode::NotReady);
    }

    if (!source.IsNull()) {
        SoftObjectRef<MaterialBase> material(replacedMaterials_.GetAllocator());
        material.asset = source;
        if (auto assigned = SetMaterial(0, material); !assigned) {
            return Created::Failure(assigned.Error());
        }
    }

    return EnsureSurfaceMaterial();
}

SharedPtr<SceneMesh> WorldWidgetComponent::RuntimeMesh() const noexcept {
    return surfaceMesh_;
}

RuntimeMaterialStore* WorldWidgetComponent::SurfaceMaterialStore() const noexcept {
    auto* scene = HasWorld() ? GetWorld().GetSubsystem<RenderSceneSubsystem>() : nullptr;
    return scene != nullptr ? &scene->RuntimeMaterials() : nullptr;
}

Result<RuntimeMaterialId> WorldWidgetComponent::EnsureSurfaceMaterial() noexcept {
    using Ensured = Result<RuntimeMaterialId>;
    RuntimeMaterialStore* store = SurfaceMaterialStore();
    if (store == nullptr) {
        return Ensured::Failure(ErrorCode::NotReady);
    }

    const SceneMaterialRef drawn = RenderMaterial(0);
    if (drawn.IsRuntime()) {
        if (!(drawn.runtime == surfaceMaterial_)) {
            ReleaseSurfaceMaterial();
        }

        return Ensured::Success(drawn.runtime);
    }

    auto made = store->Create(drawn.asset);
    if (made) {
        ReleaseSurfaceMaterial();
        surfaceMaterial_ = made.Value();
        surfaceParent_ = drawn.asset;
    }

    return made;
}

void WorldWidgetComponent::ReleaseSurfaceMaterial() noexcept {
    if (RuntimeMaterialStore* store = SurfaceMaterialStore()) {
        // null 번호는 무동작이다.
        (void)store->Release(surfaceMaterial_);
    }

    surfaceMaterial_ = {};
    surfaceParent_ = {};
}

bool WorldWidgetComponent::IsSurfaceCurrent() const noexcept {
    return HasSystemState(SystemStateKind::Render) && surfaceMesh_ && !surfaceMeshStale_ &&
           !shownMaterial_.IsNull() && RenderMaterial(0) == SceneMaterialRef(shownMaterial_);
}

Result<void> WorldWidgetComponent::InternSurfaceNames() noexcept {
    if (textureName_.IsValid() && !textureName_.IsNone()) {
        return Result<void>::Success();
    }

    NamePool* names = GetWorld().Objects().Names();
    if (names == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto tint = names->TryIntern(WidgetTintParameter);
    auto opacity = names->TryIntern(WidgetOpacityParameter);
    auto texture = names->TryIntern(WidgetTextureParameter);
    if (!tint || !opacity || !texture) {
        return Result<void>::Failure(!tint      ? tint.Error()
                                     : !opacity ? opacity.Error()
                                                : texture.Error());
    }

    tintName_ = tint.Value();
    opacityName_ = opacity.Value();
    textureName_ = texture.Value();
    return Result<void>::Success();
}

Result<void> WorldWidgetComponent::ApplySurfaceMaterial() noexcept {
    auto material = EnsureSurfaceMaterial();
    if (!material) {
        return Result<void>::Failure(material.Error());
    }

    if (auto named = InternSurfaceNames(); !named) {
        return named;
    }

    // EnsureSurfaceMaterial이 성공했으므로 저장소가 있다.
    RuntimeMaterialStore& store = *SurfaceMaterialStore();
    const RuntimeMaterialId id = material.Value();
    if (auto set = store.SetTexture(
            id, textureName_, RuntimeMaterialTexture(LaneHandle(surfaceTexture_), surfaceExtent_));
        !set) {
        return set;
    }

    if (!(shownMaterial_ == id)) {
        if (auto added = store.AddUser(id); !added) {
            return added;
        }

        // 앞 머티리얼은 새 머티리얼이 준비될 때까지 장면이 그릴 수 있다. 기억하지 못하면 타깃을
        // 뺀다.
        if (!shownMaterial_.IsNull() && !replacedMaterials_.TryPushBack(shownMaterial_)) {
            LeaveMaterial(store, shownMaterial_);
        }

        shownMaterial_ = id;
    }

    UpdateReplacedMaterials();
    shownTexture_ = surfaceTexture_;
    // 색 파라미터가 없는 머티리얼(불투명 머티리얼, 사용자가 건 것)에는 조용히 넣지 않는다.
    constexpr bool Optional = true;
    if (auto set = store.SetVector(id, tintName_, tintColorAndOpacity_, Optional); !set) {
        return set;
    }

    // 저장된 값은 setter를 거치지 않는다.
    return store.SetScalar(id, opacityName_, math::Clamp(opacityFromTexture_, 0.0f, 1.0f),
                           Optional);
}

void WorldWidgetComponent::LeaveMaterial(RuntimeMaterialStore& store,
                                         RuntimeMaterialId material) noexcept {
    if (HoldsTexture(store, material, textureName_, shownTexture_)) {
        (void)store.Clear(material, textureName_);
    }

    (void)store.Release(material);
}

void WorldWidgetComponent::ReleaseShownTexture() noexcept {
    if (RuntimeMaterialStore* store = SurfaceMaterialStore()) {
        if (!shownMaterial_.IsNull()) {
            LeaveMaterial(*store, shownMaterial_);
        }

        for (const RuntimeMaterialId replaced : replacedMaterials_) {
            LeaveMaterial(*store, replaced);
        }
    }

    shownMaterial_ = {};
    replacedMaterials_.Clear();
    shownTexture_ = {};
}

void WorldWidgetComponent::UpdateReplacedMaterials() noexcept {
    const auto* scene = HasWorld() ? GetWorld().GetSubsystem<RenderSceneSubsystem>() : nullptr;
    RuntimeMaterialStore* store = SurfaceMaterialStore();
    if (scene == nullptr || store == nullptr) {
        return;
    }

    for (usize index = replacedMaterials_.Size(); index-- > 0;) {
        const RuntimeMaterialId replaced = replacedMaterials_[index];
        // 다시 건 머티리얼은 이미 지금 타깃을 가졌고, 다른 위젯이 바꿔 넣은 것은 그 위젯이 맡는다.
        const bool ours = !(replaced == shownMaterial_) &&
                          HoldsTexture(*store, replaced, textureName_, shownTexture_);
        if (ours && scene->UsesRuntimeMaterial(replaced)) {
            // 이미 있는 값을 바꾼다. 실패하면(할당) 앞 타깃을 남기지 않고 뺀다.
            if (store->SetTexture(
                    replaced, textureName_,
                    RuntimeMaterialTexture(LaneHandle(surfaceTexture_), surfaceExtent_))) {
                continue;
            }
        }

        if (replaced == shownMaterial_) {
            (void)store->Release(replaced);
        } else {
            LeaveMaterial(*store, replaced);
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
