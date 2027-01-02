#include <Base/Compiler.h>
#include <Core/Math/MathUtility.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Environment/HeterogeneousVolumeComponent.generated.h>
#include <World/Environment/HeterogeneousVolumeComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/ComponentValueChecks.h>
#include <World/Lights/RenderLightScene.h>
#include <World/World.h>

// 이종 볼륨 컴포넌트다(Docs/Design/Renderer 47.5a절 HV1·47.5g절 HV8a).
namespace rocks {

namespace {

// UE FMath::Clamp다(min > max면 x < min이면 min, 아니면 max).
float ClampFrame(float value, float minimum, float maximum) noexcept {
    if (value < minimum) {
        return minimum;
    }

    return value < maximum ? value : maximum;
}

// UE FMath::Fmod가 0으로 보는 나눗수 크기다(SMALL_NUMBER).
constexpr float FrameRangeEpsilon = 1.0e-8f;
// int32로 나타낼 수 있는 프레임의 끝(2^31)이다.
constexpr float FrameIndexLimit = 2147483648.0f;

} // namespace

HeterogeneousVolumeComponent::HeterogeneousVolumeComponent(Allocator& allocator) noexcept
    : PrimitiveComponent(allocator), material_(allocator) {
    // SVT가 있을 때만 애니메이션 tick을 켠다(47.5g절 4 — UE bCanEverTick).
    PrimaryTick().tick = true;
    (void)SetTickEnabled(false);
}

int32 HeterogeneousVolumeComponent::SparseVolumeTextureFrameIndex(float frame) noexcept {
    if (!math::IsFinite(frame) || frame >= FrameIndexLimit || frame <= -FrameIndexLimit) {
        return -1;
    }

    return static_cast<int32>(frame);
}

void HeterogeneousVolumeComponent::AdvanceFrame(float frame) noexcept {
    frame_ = frame;
    OnFrameAssigned();
}

void HeterogeneousVolumeComponent::OnFrameAssigned() noexcept {
    const int32 index = SparseVolumeTextureFrameIndex(frame_);
    if (renderVolumeGeneration_ == 0 || !HasWorld() || index == sentFrameIndex_) {
        return;
    }

    sentFrameIndex_ = index;
    ResendRenderValues();
}

void HeterogeneousVolumeComponent::ResendRenderValues() noexcept {
    if (renderVolumeGeneration_ == 0 || !HasWorld()) {
        return;
    }

    if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
        scene->MarkLightValuesDirty(SlotHandle{renderVolumeIndex_, renderVolumeGeneration_});
    }
}

void HeterogeneousVolumeComponent::OnCustomPrimitiveDataChanged() noexcept {
    ResendRenderValues();
}

void HeterogeneousVolumeComponent::OnVolumeBoundsAssigned() noexcept {
    // bounds가 해상도, 프레임 변환, pivot에서 온다(UE OnSparseVolumeTextureChanged →
    // MarkRenderStateDirty).
    InvalidateBounds();
    MarkRenderStateDirtyIfPresent();
}

Result<void> HeterogeneousVolumeComponent::SetVolumeResolution(const IntVec3& resolution) noexcept {
    if (resolution.x < 1 || resolution.y < 1 || resolution.z < 1) {
        return component_checks::Invalid();
    }

    // SVT가 해상도를 정한다(47.5g절 5 — UE는 조용히 되돌린다).
    if (HasSparseVolumeTexture()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    return AssignVolumeResolution(resolution);
}

Result<void> HeterogeneousVolumeComponent::SetFrameTransform(const Transform& transform) noexcept {
    // 성분 유한·rotation 단위(Transform::IsValid)여야 한다.
    if (!transform.IsValid()) {
        return component_checks::Invalid();
    }

    return AssignFrameTransform(transform);
}

Result<void> HeterogeneousVolumeComponent::SetFrame(float frame) noexcept {
    if (!math::IsFinite(frame)) {
        return component_checks::Invalid();
    }

    return AssignFrame(HasSparseVolumeTexture() ? ClampFrame(frame, startFrame_, endFrame_)
                                                : frame);
}

Result<void> HeterogeneousVolumeComponent::SetFrameRate(float frameRate) noexcept {
    if (!component_checks::NonNegative(frameRate)) {
        return component_checks::Invalid();
    }

    return AssignFrameRate(frameRate);
}

Result<void> HeterogeneousVolumeComponent::SetStartFrame(float frame) noexcept {
    if (!math::IsFinite(frame)) {
        return component_checks::Invalid();
    }

    if (!HasSparseVolumeTexture()) {
        return AssignStartFrame(frame);
    }

    // UE PostEditChangeProperty(:564–571)다.
    auto assigned = AssignStartFrame(ClampFrame(frame, 0.0f, endFrame_));
    auto moved = AssignFrame(ClampFrame(frame_, startFrame_, endFrame_));
    return assigned ? Move(moved) : Move(assigned);
}

Result<void> HeterogeneousVolumeComponent::SetEndFrame(float frame) noexcept {
    if (!math::IsFinite(frame)) {
        return component_checks::Invalid();
    }

    if (!HasSparseVolumeTexture()) {
        return AssignEndFrame(frame);
    }

    // UE PostEditChangeProperty(:574–582)다.
    const float last = static_cast<float>(sparseVolumeTextureFrameCount_ - 1);
    auto assigned = AssignEndFrame(ClampFrame(frame, startFrame_, last));
    auto moved = AssignFrame(ClampFrame(frame_, startFrame_, endFrame_));
    return assigned ? Move(moved) : Move(assigned);
}

Result<void> HeterogeneousVolumeComponent::SetPlaying(bool playing) noexcept {
    return AssignPlaying(playing);
}

Result<void> HeterogeneousVolumeComponent::SetLooping(bool looping) noexcept {
    return AssignLooping(looping);
}

Result<void> HeterogeneousVolumeComponent::SetStreamingMipBias(float bias) noexcept {
    if (!math::IsFinite(bias)) {
        return component_checks::Invalid();
    }

    return AssignStreamingMipBias(bias);
}

Result<void> HeterogeneousVolumeComponent::SetIssueBlockingRequests(bool blocking) noexcept {
    return AssignIssueBlockingRequests(blocking);
}

Result<void> HeterogeneousVolumeComponent::SetPivotAtCentroid(bool pivot) noexcept {
    return AssignPivotAtCentroid(pivot);
}

Result<void> HeterogeneousVolumeComponent::SetStepFactor(float factor) noexcept {
    if (!math::IsFinite(factor) || factor <= 0.0f) {
        return component_checks::Invalid();
    }

    return AssignStepFactor(factor);
}

Result<void> HeterogeneousVolumeComponent::SetShadowStepFactor(float factor) noexcept {
    if (!math::IsFinite(factor) || factor <= 0.0f) {
        return component_checks::Invalid();
    }

    return AssignShadowStepFactor(factor);
}

Result<void> HeterogeneousVolumeComponent::SetShadowBiasFactor(float factor) noexcept {
    if (!math::IsFinite(factor) || factor <= 0.0f) {
        return component_checks::Invalid();
    }

    return AssignShadowBiasFactor(factor);
}

Result<void> HeterogeneousVolumeComponent::SetLightingDownsampleFactor(float factor) noexcept {
    if (!math::IsFinite(factor) || factor <= 0.0f) {
        return component_checks::Invalid();
    }

    return AssignLightingDownsampleFactor(factor);
}

Result<void>
HeterogeneousVolumeComponent::SetMaterial(const SoftObjectRef<Object>& material) noexcept {
    if (auto valid = material.Validate(); !valid) {
        return valid;
    }

    return AssignMaterial(material);
}

Result<void> HeterogeneousVolumeComponent::ApplySparseVolumeTexture(
    const HeterogeneousVolumeSparseVolumeInfo* info) noexcept {
    if (info != nullptr) {
        const IntVec3& resolution = info->volumeResolution;
        if (info->sparseVolumeTexture.IsNull() || info->frameCount == 0 || resolution.x < 1 ||
            resolution.y < 1 || resolution.z < 1) {
            return component_checks::Invalid();
        }
    }

    // 같은 SVT면 아무것도 하지 않는다(UE SparseVolumeTexture != PreviousSVT).
    const bool same = info == nullptr ? !HasSparseVolumeTexture()
                                      : HasSparseVolumeTexture() &&
                                            sparseVolumeTexture_ == info->sparseVolumeTexture;
    if (same) {
        return Result<void>::Success();
    }

    if (info == nullptr) {
        sparseVolumeTexture_ = AssetId{};
        sparseVolumeTextureFrameCount_ = 0;
        startFrame_ = 0.0f;
        endFrame_ = 0.0f;
        AdvanceFrame(0.0f);
        (void)SetTickEnabled(false);
        return Result<void>::Success();
    }

    sparseVolumeTexture_ = info->sparseVolumeTexture;
    sparseVolumeTextureFrameCount_ = info->frameCount;
    startFrame_ = 0.0f;
    endFrame_ = static_cast<float>(info->frameCount - 1);
    AdvanceFrame(ClampFrame(frame_, startFrame_, endFrame_));
    if (!(volumeResolution_ == info->volumeResolution)) {
        volumeResolution_ = info->volumeResolution;
        InvalidateBounds();
        ResendRenderValues();
    }

    (void)SetTickEnabled(true);
    return Result<void>::Success();
}

Result<void>
HeterogeneousVolumeComponent::ApplySparseVolumeTextureFrame(const IntVec3& resolution,
                                                            const Transform& transform) noexcept {
    if (!HasSparseVolumeTexture()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (resolution.x < 1 || resolution.y < 1 || resolution.z < 1 || !transform.IsValid()) {
        return component_checks::Invalid();
    }

    const bool sameTransform = frameTransform_.rotation == transform.rotation &&
                               frameTransform_.translation == transform.translation &&
                               frameTransform_.scale == transform.scale;
    if (volumeResolution_ == resolution && sameTransform) {
        return Result<void>::Success();
    }

    volumeResolution_ = resolution;
    frameTransform_ = transform;
    InvalidateBounds();
    ResendRenderValues();
    return Result<void>::Success();
}

void HeterogeneousVolumeComponent::OnTick(const TickContext& context) noexcept {
    PrimitiveComponent::OnTick(context);
    if (!HasSparseVolumeTexture()) {
        return;
    }

    // UE TickComponent(:652–665)다.
    float frame = frame_;
    if (playing_) {
        frame += static_cast<float>(context.deltaSeconds) * frameRate_;
    }

    if (looping_) {
        const float range = endFrame_ - startFrame_ + 1.0f;
        const float wrapped =
            math::Abs(range) <= FrameRangeEpsilon ? 0.0f : math::Fmod(frame - startFrame_, range);
        frame = wrapped + startFrame_;
    } else {
        frame = ClampFrame(frame, startFrame_, endFrame_);
    }

    AdvanceFrame(frame);
}

bool HeterogeneousVolumeComponent::TryLocalBounds(ComponentBounds& bounds) const noexcept {
    // UE CalcBounds(:371–386): 반 크기 = 해상도 ÷ 2, 중심 = pivot이면 0, 아니면 반 크기를
    // FrameTransform으로 옮긴다(world는 호출자가 곱한다).
    const Vec3d extent(static_cast<double>(volumeResolution_.x) * 0.5,
                       static_cast<double>(volumeResolution_.y) * 0.5,
                       static_cast<double>(volumeResolution_.z) * 0.5);
    ComponentBounds grid;
    grid.origin = pivotAtCentroid_ ? Vec3d(0.0, 0.0, 0.0) : extent;
    grid.boxExtent = extent;
    grid.sphereRadius = extent.Length();
    bounds = TransformComponentBounds(grid, frameTransform_.ToMatrix());
    return true;
}

bool HeterogeneousVolumeComponent::WantsSystemState(SystemStateKind kind) const noexcept {
    return kind == SystemStateKind::Render || PrimitiveComponent::WantsSystemState(kind);
}

Result<void> HeterogeneousVolumeComponent::CreateSystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        return PrimitiveComponent::CreateSystemState(kind);
    }

    // 보이는 볼륨만 장면에 넣는다(UE ShouldComponentAddToScene).
    RenderLightScene* scene = HasWorld() ? GetWorld().GetRenderLightScene() : nullptr;
    if (scene == nullptr || !IsVisible()) {
        return Result<void>::Success();
    }

    auto added = scene->AddLight(Handle());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    renderVolumeIndex_ = added.Value().index;
    renderVolumeGeneration_ = added.Value().generation;
    sentFrameIndex_ = SparseVolumeTextureFrameIndex(frame_);
    return Result<void>::Success();
}

void HeterogeneousVolumeComponent::DestroySystemState(SystemStateKind kind) noexcept {
    if (kind != SystemStateKind::Render) {
        PrimitiveComponent::DestroySystemState(kind);
        return;
    }

    if (renderVolumeGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->RemoveLight(SlotHandle{renderVolumeIndex_, renderVolumeGeneration_});
        }
    }

    renderVolumeIndex_ = 0;
    renderVolumeGeneration_ = 0;
}

void HeterogeneousVolumeComponent::OnTransformUpdated() noexcept {
    PrimitiveComponent::OnTransformUpdated();
    // 변환은 값 교체로 보낸다(UE SendRenderTransform — 47.5a절).
    if (renderVolumeGeneration_ != 0 && HasWorld()) {
        if (RenderLightScene* scene = GetWorld().GetRenderLightScene()) {
            scene->MarkLightTransformDirty(SlotHandle{renderVolumeIndex_, renderVolumeGeneration_});
        }
    }
}

#if ROCKS_WITH_EDITOR_DATA
bool HeterogeneousVolumeComponent::CanEditField(const EditQuery& query) const noexcept {
    // 스파스 볼륨이 해상도와 변환을 정한다(47.5g절 5).
    using Type = GeneratedType<HeterogeneousVolumeComponent>;
    if (HasSparseVolumeTexture() &&
        (query.memberField == Type::NotifyId<&HeterogeneousVolumeComponent::volumeResolution_>() ||
         query.memberField == Type::NotifyId<&HeterogeneousVolumeComponent::frameTransform_>())) {
        return false;
    }

    return PrimitiveComponent::CanEditField(query);
}

Result<void> HeterogeneousVolumeComponent::AddLinkedFields(Guid field,
                                                           EditCompanions& out) const noexcept {
    using Type = GeneratedType<HeterogeneousVolumeComponent>;
    const bool range = field == Type::NotifyId<&HeterogeneousVolumeComponent::startFrame_>() ||
                       field == Type::NotifyId<&HeterogeneousVolumeComponent::endFrame_>();
    if (range && HasSparseVolumeTexture()) {
        // 범위가 지금 프레임도 옮긴다.
        if (auto added = out.Add(Type::NotifyId<&HeterogeneousVolumeComponent::frame_>()); !added) {
            return added;
        }
    }

    return PrimitiveComponent::AddLinkedFields(field, out);
}

Result<void> HeterogeneousVolumeComponent::SettleEditedField(Guid field) noexcept {
    using Type = GeneratedType<HeterogeneousVolumeComponent>;
    if (field == Type::NotifyId<&HeterogeneousVolumeComponent::frameRate_>()) {
        return AssignFrameRate(math::Max(frameRate_, 0.0f));
    }

    if (field == Type::NotifyId<&HeterogeneousVolumeComponent::stepFactor_>()) {
        return AssignStepFactor(math::Max(stepFactor_, MinEditedFactor));
    }

    if (field == Type::NotifyId<&HeterogeneousVolumeComponent::shadowStepFactor_>()) {
        return AssignShadowStepFactor(math::Max(shadowStepFactor_, MinEditedFactor));
    }

    if (field == Type::NotifyId<&HeterogeneousVolumeComponent::shadowBiasFactor_>()) {
        return AssignShadowBiasFactor(math::Max(shadowBiasFactor_, MinEditedFactor));
    }

    if (field == Type::NotifyId<&HeterogeneousVolumeComponent::lightingDownsampleFactor_>()) {
        return AssignLightingDownsampleFactor(
            math::Max(lightingDownsampleFactor_, MinEditedFactor));
    }

    // 스파스 볼륨이 있으면 재생 범위와 프레임을 맞춘다(UE PostEditChangeProperty).
    if (field == Type::NotifyId<&HeterogeneousVolumeComponent::frame_>()) {
        return SetFrame(frame_);
    }

    if (field == Type::NotifyId<&HeterogeneousVolumeComponent::startFrame_>()) {
        return SetStartFrame(startFrame_);
    }

    if (field == Type::NotifyId<&HeterogeneousVolumeComponent::endFrame_>()) {
        return SetEndFrame(endFrame_);
    }

    if (field == Type::NotifyId<&HeterogeneousVolumeComponent::volumeResolution_>()) {
        return AssignVolumeResolution(IntVec3{math::Max(volumeResolution_.x, 1),
                                              math::Max(volumeResolution_.y, 1),
                                              math::Max(volumeResolution_.z, 1)});
    }

    return PrimitiveComponent::SettleEditedField(field);
}
#endif

} // namespace rocks
