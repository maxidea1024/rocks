#pragma once

#include <Base/Compiler.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>
#include <Object/SoftObjectRef.h>
#include <World/Environment/HeterogeneousVolumeSparseVolumeInfo.h>
#include <World/Primitives/PrimitiveComponent.h>

namespace rocks {

// 이종 볼륨이다(UE UHeterogeneousVolumeComponent — ComponentCatalog CM11, Docs/Design/Renderer
// 47.5a절 HV1). voxel 해상도만큼의 상자(voxel 하나 = 1 unit) 안을 Volume 영역 머티리얼이 정한
// 매질(소멸·albedo·발광)로 ray march해 그린다. UE는 UMeshComponent(머티리얼 slot 0) 파생이지만
// Rocks MeshComponent는 메시 인스턴스 경로라 PrimitiveComponent를 잇고 머티리얼은 속성 하나다
// (47.2절). castShadow·광원 채널·holdout·보임은 PrimitiveComponent 값이다.
//   (void)volume.SetVolumeResolution(IntVec3(64, 64, 64));
//   (void)volume.SetMaterial(smokeMaterial);   // Volume 영역
//
// 렌더 상태는 광원과 같은 RenderLightScene에 들어간다. 값이 바뀌면 Render 상태를 다시 만들고(UE
// MarkRenderStateDirty), 변환만 바뀌면 값을 다시 보낸다. setter는 범위 밖·유한하지 않은 값을
// InvalidArgument로 거부한다(바뀌지 않는다).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Heterogeneous Volume", Category = "Rendering")
class ROCKS_WORLD_API HeterogeneousVolumeComponent : public PrimitiveComponent {
    ROCKS_GENERATED_BODY()

public:
    // UE 생성자 기본값이다(HeterogeneousVolumeComponent.cpp:247–274).
    static constexpr int32 DefaultVolumeResolution = 128;
    static constexpr float DefaultFrameRate = 24.0f;
    static constexpr float DefaultStepFactor = 1.0f;
    static constexpr float DefaultShadowStepFactor = 2.0f;
    static constexpr float DefaultShadowBiasFactor = 0.5f;
    static constexpr float DefaultLightingDownsampleFactor = 2.0f;
    // 편집한 배율(step·shadow·bias·downsample)의 최소다(0보다 커야 한다).
    static constexpr float MinEditedFactor = 0.01f;

    explicit HeterogeneousVolumeComponent(Allocator& allocator) noexcept;

    // voxel 해상도다(각 축 ≥ 1 — UE VolumeResolution). bounds 반 크기는 해상도 ÷ 2다.
    const IntVec3& VolumeResolution() const noexcept {
        return volumeResolution_;
    }

    // 오류: 축 하나라도 1 미만, SVT가 해상도를 정하고 있음(WrongContext — 47.5g절 5).
    Result<void> SetVolumeResolution(const IntVec3& resolution) noexcept;

    // voxel 격자 → local 변환이다(UE FrameTransform — SVT 프레임이 쓴다, HV8).
    const Transform& FrameTransform() const noexcept {
        return frameTransform_;
    }

    // 오류: 유한하지 않은 값.
    Result<void> SetFrameTransform(const Transform& transform) noexcept;

    // SVT 프레임 애니메이션 값이다(UE Frame·FrameRate·StartFrame·EndFrame·bPlaying·bLooping —
    // 47.5g절 4·5). SVT가 있으면 Frame은 [Start, End], Start는 [0, End], End는 [Start, 프레임 수
    // − 1]로 자른다(UE 편집 자르기). 렌더러는 Frame의 정수 프레임을 표본한다. 오류: 유한하지 않음,
    // frameRate < 0.
    float Frame() const noexcept {
        return frame_;
    }

    Result<void> SetFrame(float frame) noexcept;

    float FrameRate() const noexcept {
        return frameRate_;
    }

    Result<void> SetFrameRate(float frameRate) noexcept;

    float StartFrame() const noexcept {
        return startFrame_;
    }

    Result<void> SetStartFrame(float frame) noexcept;

    float EndFrame() const noexcept {
        return endFrame_;
    }

    Result<void> SetEndFrame(float frame) noexcept;

    bool IsPlaying() const noexcept {
        return playing_;
    }

    Result<void> SetPlaying(bool playing) noexcept;

    bool IsLooping() const noexcept {
        return looping_;
    }

    Result<void> SetLooping(bool looping) noexcept;

    // SVT streaming mip bias와 blocking 요청이다(UE StreamingMipBias·bIssueBlockingRequests —
    // HV8b가 요청에 쓴다).
    // 오류: 유한하지 않음.
    float StreamingMipBias() const noexcept {
        return streamingMipBias_;
    }

    Result<void> SetStreamingMipBias(float bias) noexcept;

    bool IssuesBlockingRequests() const noexcept {
        return issueBlockingRequests_;
    }

    Result<void> SetIssueBlockingRequests(bool blocking) noexcept;

    // local bounds 중심이 원점인가다(UE bPivotAtCentroid — 거짓이면 한 모서리가 원점).
    bool IsPivotAtCentroid() const noexcept {
        return pivotAtCentroid_;
    }

    Result<void> SetPivotAtCentroid(bool pivot) noexcept;

    // ray march 계수다(UE StepFactor·ShadowStepFactor·ShadowBiasFactor·LightingDownsampleFactor).
    // 오류: 유한하지 않거나 0 이하(0 이하 step은 끝나지 않는다).
    float StepFactor() const noexcept {
        return stepFactor_;
    }

    Result<void> SetStepFactor(float factor) noexcept;

    float ShadowStepFactor() const noexcept {
        return shadowStepFactor_;
    }

    Result<void> SetShadowStepFactor(float factor) noexcept;

    float ShadowBiasFactor() const noexcept {
        return shadowBiasFactor_;
    }

    Result<void> SetShadowBiasFactor(float factor) noexcept;

    float LightingDownsampleFactor() const noexcept {
        return lightingDownsampleFactor_;
    }

    Result<void> SetLightingDownsampleFactor(float factor) noexcept;

    // Volume 영역 머티리얼이다(UE GetMaterial(0) — 비면 그리지 않는다).
    const SoftObjectRef<Object>& Material() const noexcept {
        return material_;
    }

    // 오류: 잘못된 참조(SoftObjectRef::Validate).
    Result<void> SetMaterial(const SoftObjectRef<Object>& material) noexcept;

    // 렌더러가 표본할 정수 프레임이다(47.5g절 2 — UE static_cast<int32>, 0 쪽 버림). 유한하지
    // 않거나 |frame| ≥ 2^31이면 −1(없음 binding)이다.
    static int32 SparseVolumeTextureFrameIndex(float frame) noexcept;

    // 소비하는 SVT다(없으면 null — ApplySparseVolumeTexture가 정한다).
    const AssetId& SparseVolumeTexture() const noexcept {
        return sparseVolumeTexture_;
    }

    // SVT 프레임 수다(SVT가 없으면 0).
    uint32 SparseVolumeTextureFrameCount() const noexcept {
        return sparseVolumeTextureFrameCount_;
    }

    // 소비하는 SVT를 정한다(47.5g절 3 — UE OnSparseVolumeTextureChanged). 이전과 같은 SVT면
    // 아무것도 하지 않는다. 다른 SVT면 해상도 = SVT 해상도, Start = 0, End = 프레임 수 − 1,
    // Frame을 그 범위로 자르고 애니메이션 tick을 켠다. null이면 Frame·Start·End = 0이고 tick을
    // 끈다(해상도는 그대로).
    //
    // 사용 예(HV8b — 머티리얼의 첫 SVT 파라미터):
    //   HeterogeneousVolumeSparseVolumeInfo info;
    //   info.sparseVolumeTexture = svtAsset;
    //   info.volumeResolution = IntVec3(256, 256, 128);
    //   info.frameCount = 48;
    //   (void)volume.ApplySparseVolumeTexture(&info);
    //
    // 오류: null id·해상도 축 < 1·프레임 수 0 → InvalidArgument(바뀌지 않음).
    Result<void> ApplySparseVolumeTexture(const HeterogeneousVolumeSparseVolumeInfo* info) noexcept;

    // 현재 SVT 프레임의 해상도와 voxel 격자 변환을 넣는다(47.5g절 3 — UE tick의 프레임 해상도·
    // FrameTransform). 다르면 bounds를 무효로 하고 렌더 값을 다시 보낸다. 오류: SVT 없음
    // WrongContext, 해상도 축 < 1·잘못된 변환 InvalidArgument.
    Result<void> ApplySparseVolumeTextureFrame(const IntVec3& resolution,
                                               const Transform& transform) noexcept;

protected:
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
    void OnTransformUpdated() noexcept override;
    // SVT 프레임 애니메이션이다(47.5g절 4 — UE TickComponent).
    void OnTick(const TickContext& context) noexcept override;
    // local bounds다(UE CalcBounds — 해상도 ÷ 2를 FrameTransform으로 옮긴 상자).
    bool TryLocalBounds(ComponentBounds& bounds) const noexcept override;
    void OnCustomPrimitiveDataChanged() noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    bool CanEditField(const EditQuery& query) const noexcept override;
    Result<void> AddLinkedFields(Guid field, EditCompanions& out) const noexcept override;
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    // 유한하고 minimum보다 크면(exclusive면 초과, 아니면 이상) 넣는다.
    void OnVolumeBoundsAssigned() noexcept;
    // 정수 프레임이 바뀔 때만 값을 다시 보낸다(47.5g절 2).
    void OnFrameAssigned() noexcept;
    // Frame을 넣고 정수 프레임이 바뀌었으면 렌더 값을 다시 보낸다(47.5g절 2).
    void AdvanceFrame(float frame) noexcept;
    // 렌더 상태를 다시 만들지 않고 desc 값만 다시 보낸다(47.5g절 2·3). 같은 프레임의 정수 프레임과
    // 해상도·변환이 한 packet에 실린다.
    void ResendRenderValues() noexcept;

    bool HasSparseVolumeTexture() const noexcept {
        return sparseVolumeTextureFrameCount_ != 0;
    }

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnVolumeBoundsAssigned", Name = "volumeResolution",
                   Edit, Category = "Volume",
                   Help = "Voxel resolution of the volume; one voxel is one unit.")
    IntVec3 volumeResolution_{DefaultVolumeResolution, DefaultVolumeResolution,
                              DefaultVolumeResolution};
    ROCKS_SETTER(AssignVolumeResolution, volumeResolution_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnVolumeBoundsAssigned", Name = "frameTransform",
                   Edit, Advanced, Category = "Animation",
                   Help = "Transform from the voxel grid to the component.")
    Transform frameTransform_;
    ROCKS_SETTER(AssignFrameTransform, frameTransform_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnFrameAssigned", Name = "frame", Edit,
                   Category = "Animation", EnableIf = "!playing",
                   Help = "Current frame of the sparse volume texture animation.")
    float frame_ = 0.0f;
    ROCKS_SETTER(AssignFrame, frame_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "frameRate",
                   Edit, Category = "Animation", Min = 0,
                   Help = "Frames per second of the animation.")
    float frameRate_ = DefaultFrameRate;
    ROCKS_SETTER(AssignFrameRate, frameRate_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "startFrame", Edit, Category = "Animation",
                   Help = "First frame of the animation.")
    float startFrame_ = 0.0f;
    ROCKS_SETTER(AssignStartFrame, startFrame_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "endFrame", Edit, Category = "Animation",
                   Help = "Last frame of the animation.")
    float endFrame_ = 0.0f;
    ROCKS_SETTER(AssignEndFrame, endFrame_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "playing",
                   Edit, Category = "Animation", Help = "Advance the animation every frame.")
    bool playing_ = false;
    ROCKS_SETTER(AssignPlaying, playing_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "looping",
                   Edit, Category = "Animation",
                   Help = "Restart the animation after the last frame.")
    bool looping_ = false;
    ROCKS_SETTER(AssignLooping, looping_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "streamingMipBias", Edit, Advanced,
                   Category = "Sparse Volume Texture Streaming",
                   Help = "Bias added to the mip level the volume streams at.")
    float streamingMipBias_ = 0.0f;
    ROCKS_SETTER(AssignStreamingMipBias, streamingMipBias_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "issueBlockingRequests", Edit,
                   Category = "Sparse Volume Texture Streaming",
                   Help = "Wait for the requested mip levels before rendering.")
    bool issueBlockingRequests_ = false;
    ROCKS_SETTER(AssignIssueBlockingRequests, issueBlockingRequests_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnVolumeBoundsAssigned", Name = "pivotAtCentroid",
                   Edit, Category = "Volume",
                   Help = "Center the volume on the component origin instead of a corner.")
    bool pivotAtCentroid_ = false;
    ROCKS_SETTER(AssignPivotAtCentroid, pivotAtCentroid_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "stepFactor",
                   Edit, Category = "Lighting",
                   Help = "Scale of the ray march step relative to the voxel size.")
    float stepFactor_ = DefaultStepFactor;
    ROCKS_SETTER(AssignStepFactor, stepFactor_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "shadowStepFactor", Edit, Category = "Lighting",
                   Help = "Scale of the shadow ray march step relative to the voxel size.")
    float shadowStepFactor_ = DefaultShadowStepFactor;
    ROCKS_SETTER(AssignShadowStepFactor, shadowStepFactor_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "shadowBiasFactor", Edit, Category = "Lighting",
                   Help = "Bias of shadow rays in lighting cache voxels.")
    float shadowBiasFactor_ = DefaultShadowBiasFactor;
    ROCKS_SETTER(AssignShadowBiasFactor, shadowBiasFactor_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "lightingDownsampleFactor", Edit, Category = "Lighting",
                   Help = "Downsample factor of the lighting cache.")
    float lightingDownsampleFactor_ = DefaultLightingDownsampleFactor;
    ROCKS_SETTER(AssignLightingDownsampleFactor, lightingDownsampleFactor_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "material",
                   Edit, Category = "Materials", Help = "Volume material that defines the medium.")
    SoftObjectRef<Object> material_;
    ROCKS_SETTER(AssignMaterial, material_)
    // 렌더 장면 항목(RenderLightScene — generation 0이면 없음)이다.
    ROCKS_NATIVE() uint32 renderVolumeIndex_ = 0;
    ROCKS_NATIVE() uint32 renderVolumeGeneration_ = 0;
    // 렌더러가 가진 정수 프레임이다.
    ROCKS_NATIVE() int32 sentFrameIndex_ = 0;
    // 소비하는 SVT와 그 프레임 수다(UE PreviousSVT — 0이면 SVT 없음, 47.5g절 3).
    ROCKS_NATIVE() AssetId sparseVolumeTexture_;
    ROCKS_NATIVE() uint32 sparseVolumeTextureFrameCount_ = 0;
};

} // namespace rocks
