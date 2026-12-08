#pragma once

#include <Base/Compiler.h>
#include <AnimationRuntime/BoneVisibility.h>
#include <Core/Containers/Array.h>
#include <Mesh/SkeletalMesh/SkinnedAsset.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Core/Memory/SharedPtr.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/SocketSpace.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.h>

namespace rocks {

struct ComponentAssetReady;

// 본으로 변형하는 메시 컴포넌트의 기반이다(UE USkinnedMeshComponent — Docs/Design/EngineRuntime
// 38장). 메시 참조는 SoftObjectRef<SkinnedAsset>다. 이 단계(CM7a)는 영속 데이터와 setter다. 메시
// 로드·pose·LOD·skinning·leader pose는 CM7b–c3이 붙이고, 렌더 proxy는 RS12다.
//
// 규약: setter는 값 검증 실패면 InvalidArgument이고 값을 바꾸지 않는다. Mobility는 보지 않는다(UE
// SetSkinnedAsset에 AreDynamicDataChangesAllowed가 없다). 바뀌면 Render 다시 보내기를 표시한다.
//
// 사용 예(구체 타입은 SkeletalMeshComponent):
//   auto mesh = world.AddComponent<SkeletalMeshComponent>(actor);
//   world.With<SkeletalMeshComponent>(mesh.Value(), [&](SkeletalMeshComponent& component) noexcept
//   {
//       SoftObjectRef<SkinnedAsset> hero(allocator);
//       (void)hero.TryAssign(heroAsset, {});
//       return component.SetSkinnedAsset(hero);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_WORLDINTEGRATION_API SkinnedMeshComponent : public MeshComponent {
    ROCKS_GENERATED_BODY()

public:
    // 클래스 기본 충돌 profile(UE SkinnedMeshComponent.cpp:476 NoCollision)이다.
    static constexpr const char* SkinnedMeshCollisionProfileName = "NoCollision";
    // UE 생성자 기본값(SkinnedMeshComponent.cpp:463–537)이다.
    static constexpr float DefaultCapsuleIndirectShadowMinVisibility = 0.1f;

    explicit SkinnedMeshComponent(Allocator& allocator) noexcept;

    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView(SkinnedMeshCollisionProfileName);
    }

    // --- 메시 ---

    const SoftObjectRef<SkinnedAsset>& GetSkinnedAsset() const noexcept {
        return skinnedAsset_;
    }

    // 메시를 바꾼다(같은 값이면 아무것도 하지 않는다). 바뀌면 로드 사본을 지우고, 등록된 동안이면
    // 옛 요청을 놓고 새 메시를 요청한다(33.3절 — null이면 놓기만). 오류: 잘못된 soft 참조 값, 할당
    // 실패. 요청 실패는 오류가 아니다(Warning 뒤 사본 없이 둔다 — 33.4절).
    Result<void> SetSkinnedAsset(const SoftObjectRef<SkinnedAsset>& asset) noexcept;

    // 로드 사본(공유 값)을 넣는다(38.5절). 로드 통지가 요청한 에셋(requested)과 함께 부른다.
    // 공유 값을 쥐기만 하고 복사하지 않는다(ERD106). 넣으면 메시 교체 초기화(38.5절)를 한다.
    // 오류: requested가 null이거나 지금 skinnedAsset(경로 없는 대표 에셋)과 다름, shared가 null
    // (InvalidArgument — 값 유지).
    Result<void> ApplyLoadedSkinnedMesh(AssetId requested,
                                        SharedPtr<const SkinnedMeshShared> shared) noexcept;

    // 로드 사본을 놓는다(메시 교체 초기화 — 38.5절).
    void ClearLoadedSkinnedMesh() noexcept;

    // 로드 사본이다(없으면 nullptr).
    const SkinnedMeshShared* LoadedSkinnedMesh() const noexcept {
        return loaded_.Get();
    }

    // 메시 요청이 통지를 기다리는지다(IsReadyToStart가 본다 — 33.4절). World 밖·등록 전·loader
    // 없음이면 거짓이다.
    bool IsMeshLoadPending() const noexcept;

    // 메시 요청이 대기 중이면 거짓이다(17.4절 — 소유 Actor 시작을 미룬다).
    bool IsReadyToStart() const noexcept override {
        return !IsMeshLoadPending() && MeshComponent::IsReadyToStart();
    }

    // 로드 사본이 있으면 메시 슬롯 수, 없으면 0이다(UE GetNumMaterials).
    usize NumMaterials() const noexcept override;

    // 메시 슬롯 slot을 그리는 머티리얼 에셋이다(30.3절 StaticMesh와 같은 순서): 비어 있지 않은
    // override, 아니면 로드 사본의 메시 슬롯 머티리얼, 둘 다 없으면 null.
    AssetId RenderMaterialAsset(uint32 slot) const noexcept;

    // UE CalcBounds(SkinnedMeshComponent.cpp:2169 — physics asset 없는 CalcMeshBound): 메시 확장
    // bounds를 옮기고 extent·반지름에 boundsScale을 곱한다. includeComponentLocationIntoBounds면
    // 컴포넌트 위치 상자(extent 1, 반지름 1)와 합친다. 사본이 없으면 위치의 점(과 그 합치기)이다.
    ComponentBounds CalcBounds(const Transform& world) const noexcept override;

    // --- pose(38.6절) ---

    // 본 수(가상 본 포함)다. 사본이 없으면 0이다(UE GetNumBones).
    uint32 NumBones() const noexcept;

    // 이름의 본 번호(가상 본 포함)다. 없거나 사본이 없으면 −1이다(UE GetBoneIndex).
    int32 BoneIndex(Name bone) const noexcept;

    // 본 이름이다. 범위 밖이면 None이다(UE GetBoneName).
    Name BoneName(uint32 bone) const noexcept;

    // component 공간 본 변환이다(본 수 길이 — 사본이 없으면 빈다). pose가 바뀌면 무효다.
    Span<const Transform3f> ComponentSpaceTransforms() const noexcept {
        return componentSpace_.View();
    }

    // 본의 component 공간 변환이다. 오류: 범위 밖(InvalidArgument).
    Result<Transform> BoneComponentTransform(uint32 bone) const noexcept;

    // 본의 월드 변환이다(UE GetBoneTransform — component 공간 × 컴포넌트 월드 변환, UE
    // FTransform처럼 성분별 합성). 오류: 범위 밖(InvalidArgument).
    Result<Transform> BoneWorldTransform(uint32 bone) const noexcept;

    // 같은 이름 소켓이나 본이 있는지다(UE DoesSocketExist).
    bool DoesSocketExist(Name socket) const noexcept;

    // 소켓의 space 변환이다(UE GetSocketTransform — 38.6절): 같은 이름 소켓, 없으면 같은 이름 본,
    // 둘 다 없으면 컴포넌트 자신(이때 ParentBone은 World와 같다 — UE). 실패하지 않는다.
    //
    // 사용 예:
    //   const Transform hand = mesh.SocketTransform(gripName, SocketSpace::World);
    Transform SocketTransform(Name socket, SocketSpace space) const noexcept;

    // 이름 원문의 소켓·본이 있는지다(부착 hook — 원문은 사본의 이름 pool에서 찾는다).
    bool HasSocket(StringView socket) const noexcept override;

    // 부착 hook이다: SocketTransform(원문 이름, World·Component). 실패하지 않는다.
    Result<Transform> GetSocketTransform(StringView socket,
                                         TransformSpace space) const noexcept override;

    // --- 본 숨기기(38.6절 — UE HideBone·UnHideBone) ---

    // 메시 본 bone을 숨긴다(자손은 HiddenByParent). 오류: 사본 없음, 메시 본 범위 밖(가상 본 포함 —
    // InvalidArgument).
    Result<void> HideBone(uint32 bone) noexcept;

    // 숨김을 푼다(숨은 부모 아래면 HiddenByParent로 남는다). 오류: HideBone과 같다.
    Result<void> UnHideBone(uint32 bone) noexcept;

    // 본이 Visible이 아닌지다(범위 밖이면 거짓 — UE IsBoneHidden).
    bool IsBoneHidden(uint32 bone) const noexcept;

    bool IsBoneHiddenByName(Name bone) const noexcept;

    // 메시 본 수 길이의 보이기 상태다(사본이 없으면 빈다 — skinning이 읽는다). 숨김은 사본을
    // 놓아도 남고, 다시 넣을 때 메시 본 수가 같으면 그대로 쓴다(UE).
    Span<const BoneVisibility> BoneVisibilityStates() const noexcept {
        return loaded_ ? boneVisibility_.View() : Span<const BoneVisibility>{};
    }

    // LOD lod의 skin cache 사용이다(배열 밖이면 Auto).
    rocks::SkinCacheUsage SkinCacheUsageAt(int32 lod) const noexcept;

    usize NumSkinCacheUsages() const noexcept {
        return skinCacheUsage_.Size();
    }

    // 배열이 짧으면 Auto로 늘린다. 오류: lod < 0 또는 ≥ SkeletalMeshMaxLods, 할당 실패.
    Result<void> SetSkinCacheUsage(int32 lod, rocks::SkinCacheUsage usage) noexcept;

    // --- LOD ---

    int32 ForcedLodModel() const noexcept {
        return forcedLodModel_;
    }

    // 0 = 자동, n ≥ 1 = LOD n − 1 고정. 메시 LOD 수로 자르기는 LOD를 고를 때다(ERD105). 오류:
    // 음수. minLodModel도 같다.
    Result<void> SetForcedLodModel(int32 model) noexcept;

    int32 MinLodModel() const noexcept {
        return minLodModel_;
    }

    Result<void> SetMinLodModel(int32 lod) noexcept;

    bool OverridesMinLod() const noexcept {
        return overrideMinLod_;
    }

    void SetOverrideMinLod(bool enabled) noexcept {
        Change(overrideMinLod_, enabled);
    }

    bool SyncsAttachParentLod() const noexcept {
        return syncAttachParentLod_;
    }

    void SetSyncAttachParentLod(bool sync) noexcept {
        Change(syncAttachParentLod_, sync);
    }

    bool IgnoresLeaderPoseComponentLod() const noexcept {
        return ignoreLeaderPoseComponentLod_;
    }

    void SetIgnoreLeaderPoseComponentLod(bool ignore) noexcept {
        Change(ignoreLeaderPoseComponentLod_, ignore);
    }

    // --- 메시 동작 ---

    bool SkinWeightProfileOnRenderThread() const noexcept {
        return skinWeightProfileOnRenderThread_;
    }

    void SetSkinWeightProfileOnRenderThread(bool renderThread) noexcept {
        Change(skinWeightProfileOnRenderThread_, renderThread);
    }

    bool UsesBoundsFromLeaderPoseComponent() const noexcept {
        return useBoundsFromLeaderPoseComponent_;
    }

    void SetUseBoundsFromLeaderPoseComponent(bool use) noexcept {
        Change(useBoundsFromLeaderPoseComponent_, use);
    }

    bool IncludesComponentLocationIntoBounds() const noexcept {
        return includeComponentLocationIntoBounds_;
    }

    // bounds를 다시 계산하게 한다(위치 상자 합치기가 바뀐다).
    void SetIncludeComponentLocationIntoBounds(bool include) noexcept {
        if (includeComponentLocationIntoBounds_ != include) {
            includeComponentLocationIntoBounds_ = include;
            InvalidateBounds();
            MarkRenderStateDirtyIfPresent();
        }
    }

    bool DisablesMorphTarget() const noexcept {
        return disableMorphTarget_;
    }

    void SetDisableMorphTarget(bool disable) noexcept {
        Change(disableMorphTarget_, disable);
    }

    bool HidesSkin() const noexcept {
        return hideSkin_;
    }

    void SetHideSkin(bool hide) noexcept {
        Change(hideSkin_, hide);
    }

    bool PerBoneMotionBlur() const noexcept {
        return perBoneMotionBlur_;
    }

    void SetPerBoneMotionBlur(bool perBone) noexcept {
        Change(perBoneMotionBlur_, perBone);
    }

    float StreamingDistanceMultiplier() const noexcept {
        return streamingDistanceMultiplier_;
    }

    // 오류: 음수·비유한(Rocks 결정 — UE는 검증이 없고 음수도 받는다, StaticMesh와 같은 규칙).
    Result<void> SetStreamingDistanceMultiplier(float multiplier) noexcept;

    // --- 최적화 ---

    rocks::VisibilityBasedPoseTick VisibilityBasedPoseTick() const noexcept {
        return visibilityBasedPoseTick_;
    }

    void SetVisibilityBasedPoseTick(rocks::VisibilityBasedPoseTick option) noexcept {
        Change(visibilityBasedPoseTick_, option);
    }

    bool ComponentUsesFixedSkeletonBounds() const noexcept {
        return componentUseFixedSkeletonBounds_;
    }

    void SetComponentUseFixedSkeletonBounds(bool fixed) noexcept {
        Change(componentUseFixedSkeletonBounds_, fixed);
    }

    bool ConsidersAllBodiesForBounds() const noexcept {
        return considerAllBodiesForBounds_;
    }

    void SetConsiderAllBodiesForBounds(bool consider) noexcept {
        Change(considerAllBodiesForBounds_, consider);
    }

    bool UsesScreenRenderStateForUpdate() const noexcept {
        return useScreenRenderStateForUpdate_;
    }

    void SetUseScreenRenderStateForUpdate(bool use) noexcept {
        Change(useScreenRenderStateForUpdate_, use);
    }

    bool EnablesUpdateRateOptimizations() const noexcept {
        return enableUpdateRateOptimizations_;
    }

    void SetEnableUpdateRateOptimizations(bool enable) noexcept {
        Change(enableUpdateRateOptimizations_, enable);
    }

    bool DisplaysDebugUpdateRateOptimizations() const noexcept {
        return displayDebugUpdateRateOptimizations_;
    }

    void SetDisplayDebugUpdateRateOptimizations(bool display) noexcept {
        Change(displayDebugUpdateRateOptimizations_, display);
    }

    bool RendersStatic() const noexcept {
        return renderStatic_;
    }

    void SetRenderStatic(bool renderStatic) noexcept {
        Change(renderStatic_, renderStatic);
    }

    // --- 그리기 ---

    int32 WorldPositionOffsetDisableDistance() const noexcept {
        return worldPositionOffsetDisableDistance_;
    }

    // 0 = 끄지 않음(cm). 오류: 음수.
    Result<void> SetWorldPositionOffsetDisableDistance(int32 distance) noexcept;

    bool EvaluatesWorldPositionOffset() const noexcept {
        return evaluateWorldPositionOffset_;
    }

    void SetEvaluateWorldPositionOffset(bool evaluate) noexcept {
        Change(evaluateWorldPositionOffset_, evaluate);
    }

    bool DisallowsNanite() const noexcept {
        return disallowNanite_;
    }

    void SetDisallowNanite(bool disallow) noexcept {
        Change(disallowNanite_, disallow);
    }

    bool ForcesDisableNanite() const noexcept {
        return forceDisableNanite_;
    }

    void SetForceDisableNanite(bool disable) noexcept {
        Change(forceDisableNanite_, disable);
    }

    float NanitePixelProgrammableDistance() const noexcept {
        return nanitePixelProgrammableDistance_;
    }

    // 0 = 끄지 않음(cm). 오류: 음수·비유한.
    Result<void> SetNanitePixelProgrammableDistance(float distance) noexcept;

    bool ForcesWireframe() const noexcept {
        return forceWireframe_;
    }

    void SetForceWireframe(bool force) noexcept {
        Change(forceWireframe_, force);
    }

#if ROCKS_WITH_EDITOR_DATA
    // 본 디버그 표시다(UE WITH_EDITORONLY_DATA bDisplayBones).
    bool DisplaysBones() const noexcept {
        return displayBones_;
    }

    void SetDisplayBones(bool display) noexcept {
        Change(displayBones_, display);
    }
#endif

    // --- 조명 ---

    bool CastsCapsuleDirectShadow() const noexcept {
        return castCapsuleDirectShadow_;
    }

    void SetCastCapsuleDirectShadow(bool cast) noexcept {
        Change(castCapsuleDirectShadow_, cast);
    }

    bool CastsCapsuleIndirectShadow() const noexcept {
        return castCapsuleIndirectShadow_;
    }

    void SetCastCapsuleIndirectShadow(bool cast) noexcept {
        Change(castCapsuleIndirectShadow_, cast);
    }

    float CapsuleIndirectShadowMinVisibility() const noexcept {
        return capsuleIndirectShadowMinVisibility_;
    }

    // 오류: [0, 1] 밖·비유한(UE는 UIMin·UIMax).
    Result<void> SetCapsuleIndirectShadowMinVisibility(float visibility) noexcept;

    bool SortsTriangles() const noexcept {
        return sortTriangles_;
    }

    void SetSortTriangles(bool sort) noexcept {
        Change(sortTriangles_, sort);
    }

protected:
    // 로드 사본이 있으면 메시 슬롯 수, 없으면 메시 슬롯 상한(30.2절 ERD62).
    usize SlotOverlayLimit() const noexcept override;

    // 사본의 확장 bounds × boundsScale이다. 사본이 없거나 includeComponentLocationIntoBounds면
    // 거짓(CalcBounds가 계산한다).
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;

    // 등록 때 메시를 요청한다(33.3절 1). 기반 등록이 먼저다.
    Result<void> OnRegister() noexcept override;
    // 해제 때 메시 요청·lease를 놓고 사본을 지운다(33.3절 4).
    void OnUnregister() noexcept override;

private:
    // 메시 로드 통지 함수다(33.4절 — 에셋 범위에서 공유 사본, World 범위에서 넣기).
    static void OnMeshReady(const ComponentAssetReady& ready) noexcept;
    // skinnedAsset을 요청한다(null이면 요청 없음). 실패는 Warning이고 대기하지 않는다(33.4절).
    void RequestMeshLoad() noexcept;
    // 메시 요청을 놓는다(대기 해제·lease 놓기).
    void ReleaseMeshLoad() noexcept;
    // 사본이 바뀐 뒤 메시 교체 초기화를 한다(38.5절 — pose·숨김·bounds·렌더·소켓 자식·물리).
    // 오류: pose 상태 할당 실패(사본을 놓고 계속한다).
    Result<void> OnLoadedMeshChanged() noexcept;
    // 사본의 참조 pose와 모두 Visible로 pose 상태를 다시 잡는다(사본이 없으면 비운다). 오류: 할당
    // 실패(비운 채 둔다).
    Result<void> ResetPoseState() noexcept;
    // 숨김 배열을 본 번호(부모 먼저) 순으로 다시 계산한다(UE RebuildVisibilityArray).
    void RebuildBoneVisibility() noexcept;
    // 본의 월드 변환이다(component 공간 × componentWorld — UE GetBoneTransform 성분별 합성).
    // bone은 componentSpace_ 범위 안이다.
    Transform3d BoneWorld(uint32 bone, const Transform3d& componentWorld) const noexcept;
    // UE GetComponentTransform이다(월드 회전·위치·scale을 따로 — 행렬 분해 없음).
    Transform ComponentWorldTransform() const noexcept;
    // 소유 Actor root의 월드 변환을 out에 쓴다. 소유자·root가 없으면 거짓이다.
    bool TryOwnerRootTransform(Transform& out) const noexcept;
    // 이름 원문을 사본의 이름 pool에서 찾는다(없으면 None — intern하지 않는다).
    Name FindPoseName(StringView text) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Name = "skinnedAsset", Edit, Category = "Mesh")
    SoftObjectRef<SkinnedAsset> skinnedAsset_;
    ROCKS_PROPERTY(ReadOnly, Name = "skinCacheUsage", Edit, Category = "Mesh",
                   Help = "GPU skin cache use per LOD. Missing entries mean Auto.")
    Array<rocks::SkinCacheUsage> skinCacheUsage_;
    ROCKS_PROPERTY(ReadOnly, Name = "forcedLodModel", Edit, Advanced, Category = "LOD", Min = 0,
                   Help = "LOD to draw plus one. Zero picks the LOD by screen size.")
    int32 forcedLodModel_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "minLodModel", Edit, Advanced, Category = "LOD", Min = 0,
                   EnableIf = "overrideMinLod", DisplayName = "Min LOD Model")
    int32 minLodModel_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "overrideMinLod", Edit, Advanced, Category = "LOD",
                   DisplayName = "Override Min LOD")
    bool overrideMinLod_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "streamingDistanceMultiplier", Edit, Advanced,
                   Category = "Skeletal Mesh", Min = 0,
                   Help = "Scale of the texture streaming distance. Higher values stream more "
                          "detail.")
    float streamingDistanceMultiplier_ = 1.0f;
    ROCKS_PROPERTY(ReadOnly, Name = "nanitePixelProgrammableDistance", Edit, Advanced,
                   Category = "Rendering", Min = 0, Units = "Centimeters")
    float nanitePixelProgrammableDistance_ = 0.0f;
    ROCKS_PROPERTY(
        ReadOnly, Name = "worldPositionOffsetDisableDistance", Edit, Advanced,
        Category = "Rendering", Min = 0, Units = "Centimeters",
        Help = "Distance beyond which world position offset is off. Zero means no limit.")
    int32 worldPositionOffsetDisableDistance_ = 0;
    ROCKS_PROPERTY(ReadOnly, Name = "evaluateWorldPositionOffset", Edit, Advanced,
                   Category = "Rendering")
    bool evaluateWorldPositionOffset_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "disallowNanite", Edit, Advanced, Category = "Rendering")
    bool disallowNanite_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "forceDisableNanite") bool forceDisableNanite_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "visibilityBasedPoseTick", Edit, Advanced,
                   Category = "Optimization",
                   Help = "How the pose ticks and bones refresh when the mesh is not rendered.")
    rocks::VisibilityBasedPoseTick visibilityBasedPoseTick_ =
        rocks::VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones;
    ROCKS_PROPERTY(ReadOnly, Name = "skinWeightProfileOnRenderThread", Edit, Advanced,
                   Category = "Skeletal Mesh")
    bool skinWeightProfileOnRenderThread_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "useBoundsFromLeaderPoseComponent", Edit, Advanced,
                   Category = "Skeletal Mesh")
    bool useBoundsFromLeaderPoseComponent_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "includeComponentLocationIntoBounds", Edit, Advanced,
                   Category = "Skeletal Mesh")
    bool includeComponentLocationIntoBounds_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "forceWireframe") bool forceWireframe_ = false;
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(ReadOnly, EditorOnly, Name = "displayBones", Edit, Advanced,
                   Category = "Rendering")
    bool displayBones_ = false;
#endif
    ROCKS_PROPERTY(ReadOnly, Name = "disableMorphTarget", Edit, Advanced,
                   Category = "Skeletal Mesh")
    bool disableMorphTarget_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "hideSkin") bool hideSkin_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "perBoneMotionBlur", Edit, Advanced, Category = "Skeletal Mesh")
    bool perBoneMotionBlur_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "componentUseFixedSkeletonBounds", Edit, Advanced,
                   Category = "Optimization")
    bool componentUseFixedSkeletonBounds_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "considerAllBodiesForBounds", Edit, Advanced,
                   Category = "Optimization")
    bool considerAllBodiesForBounds_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "syncAttachParentLod", Edit, Advanced, Category = "Rendering",
                   DisplayName = "Sync Attach Parent LOD")
    bool syncAttachParentLod_ = true;
    ROCKS_PROPERTY(ReadOnly, Name = "castCapsuleDirectShadow", Edit, Advanced,
                   Category = "Lighting", EnableIf = "castShadow",
                   DisplayName = "Capsule Direct Shadow")
    bool castCapsuleDirectShadow_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "castCapsuleIndirectShadow", Edit, Advanced,
                   Category = "Lighting", EnableIf = "castShadow",
                   DisplayName = "Capsule Indirect Shadow")
    bool castCapsuleIndirectShadow_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "capsuleIndirectShadowMinVisibility", Edit, Advanced,
                   Category = "Lighting", Min = 0, Max = 1, EnableIf = "castCapsuleIndirectShadow",
                   DisplayName = "Capsule Indirect Shadow Min Visibility")
    float capsuleIndirectShadowMinVisibility_ = DefaultCapsuleIndirectShadowMinVisibility;
    ROCKS_PROPERTY(ReadOnly, Name = "useScreenRenderStateForUpdate", Edit, Advanced,
                   Category = "Optimization")
    bool useScreenRenderStateForUpdate_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "enableUpdateRateOptimizations", Edit, Advanced,
                   Category = "Optimization")
    bool enableUpdateRateOptimizations_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "displayDebugUpdateRateOptimizations", Edit, Advanced,
                   Category = "Optimization")
    bool displayDebugUpdateRateOptimizations_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "renderStatic", Edit, Advanced, Category = "Optimization")
    bool renderStatic_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "ignoreLeaderPoseComponentLod", Edit, Advanced,
                   Category = "LOD", DisplayName = "Ignore Leader Pose Component LOD")
    bool ignoreLeaderPoseComponentLod_ = false;
    ROCKS_PROPERTY(ReadOnly, Name = "sortTriangles", Edit, Advanced, Category = "Lighting")
    bool sortTriangles_ = false;

    // 로드 사본(공유 값 — 저장하지 않는다, ERD106).
    ROCKS_NATIVE() SharedPtr<const SkinnedMeshShared> loaded_;
    // component 공간 본 변환(사본 본 수 — 38.6절)이다.
    ROCKS_NATIVE() Array<Transform3f> componentSpace_;
    // 메시 본 보이기 상태(사본 메시 본 수)다.
    ROCKS_NATIVE() Array<BoneVisibility> boneVisibility_;
};

} // namespace rocks
