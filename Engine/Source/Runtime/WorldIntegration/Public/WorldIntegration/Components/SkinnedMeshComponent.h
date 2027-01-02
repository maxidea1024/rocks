#pragma once

#include <Base/Compiler.h>
#include <AnimationRuntime/BoneVisibility.h>
#include <AnimationRuntime/SkinningMatrixHistory.h>
#include <Core/Containers/Array.h>
#include <Mesh/SkeletalMesh/SkinnedAsset.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Core/Memory/SharedPtr.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>
#include <WorldIntegration/Components/MeshComponent.h>
#include <WorldIntegration/Components/SkinCacheUsage.h>
#include <WorldIntegration/Components/SkinnedMeshShared.h>
#include <WorldIntegration/Components/SocketSpace.h>
#include <WorldIntegration/Components/VisibilityBasedPoseTick.h>

namespace rocks {

struct ComponentAssetReady;

// 본으로 변형하는 메시 컴포넌트의 기반이다(UE USkinnedMeshComponent — Docs/Design/EngineRuntime
// 38장). 메시 참조는 SoftObjectRef<SkinnedAsset>다. 영속 데이터·setter(CM7a), 메시 로드(CM7b),
// pose·소켓·숨김(CM7c1), LOD·skinning·morph 자리(CM7c2), leader pose(CM7c3)다. 렌더 proxy는 RS12다.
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
    // 실패. 요청 실패는 오류가 아니다(Warning 뒤 사본 없이 둔다 — 33.4절). 바뀜 통지는 옛 사본을
    // 지우기 전에 온다. 통지를 받는 쪽은 LoadedSkinnedMesh가 아니라 참조를 본다.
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

    // 로드 사본의 공유 값이다(없으면 null). 사본을 오래 들고 있어야 하는 쪽이 쓴다: 파생 컴포넌트,
    // 천 인스턴스(Docs/Design/ClothSimulation 13.3.5절), 게임의 처리기를 부른 뒤에도 읽는 쪽, Plume
    // 공유 skinning(Docs/Design/Plume/09-DataPorts/09.21-Pu8g4SkeletalMeshPort.ko.md 9.21.5절).
    //
    // 수명: 복사한 SharedPtr가 사본을 살린다. 컴포넌트가 메시를 바꿔 사본을 놓아도 쥔 쪽의 값은
    // 그대로다(새 사본은 다른 generation·sourceMesh). 스레드: 게임 스레드에서 읽는다.
    const SharedPtr<const SkinnedMeshShared>& LoadedSkinnedMeshShared() const noexcept {
        return loaded_;
    }

    // 메시 요청이 통지를 기다리는지다(IsReadyToStart가 본다 — 33.4절). World 밖·등록 전·loader
    // 없음이면 거짓이다.
    bool IsMeshLoadPending() const noexcept;

    // 메시 요청이 대기 중이면 거짓이다(17.4절 — 소유 Actor 시작을 미룬다).
    bool IsReadyToStart() const noexcept override {
        return !IsMeshLoadPending() && !IsPhysicsAssetLoadPending() &&
               MeshComponent::IsReadyToStart();
    }

    // --- physics asset(PhysicsModule 9.3·9.5절 — UE PhysicsAssetOverride) ---

    // physics asset override다(null이면 메시의 physics asset을 쓴다).
    const SoftObjectRef<PhysicsAsset>& PhysicsAssetOverride() const noexcept {
        return physicsAssetOverride_;
    }

    // override를 바꾼다(UE SetPhysicsAsset). 같은 값이고 forceReInit이 거짓이면 무동작이다. 바뀌면
    // 옛 요청·사본을 놓고 등록된 동안 새 에셋을 요청한다. 그다음 물리 상태를 다시 만든다(로드를
    // 기다리는 동안은 물리 상태가 없다 — 값이 오면 다시 만든다). 오류: 잘못된 soft 참조 값, 할당
    // 실패(값 유지).
    //
    // 사용 예:
    //   SoftObjectRef<PhysicsAsset> ragdoll(allocator);
    //   (void)ragdoll.TryAssign(ragdollAsset, {});
    //   (void)mesh.SetPhysicsAsset(ragdoll);
    Result<void> SetPhysicsAsset(const SoftObjectRef<PhysicsAsset>& asset,
                                 bool forceReInit = false) noexcept;

    // 물리 상태가 쓸 physics asset 사본이다(UE GetPhysicsAsset). override가 있으면 그 로드
    // 사본(로드 전·실패면 nullptr — 메시 값으로 대신하지 않는다), 없으면 메시 사본의 값(없으면
    // nullptr)이다. 사본은 다음 사본 교체까지 유효하다.
    const PhysicsAssetShared* GetPhysicsAsset() const noexcept;

    // override 로드 통지가 사본을 넣는다(시험도 부른다). 넣은 뒤 물리 상태를 다시 만든다. 오류:
    // requested가 null이거나 지금 override(경로 없는 대표 에셋)와 다름, shared가 null
    // (InvalidArgument — 값 유지).
    Result<void> ApplyLoadedPhysicsAsset(AssetId requested,
                                         SharedPtr<const PhysicsAssetShared> shared) noexcept;

    // override 요청이 통지를 기다리는지다(IsReadyToStart가 본다). World 밖·등록 전·loader
    // 없음이면 거짓이다.
    bool IsPhysicsAssetLoadPending() const noexcept;

    // 로드 사본이 있으면 메시 슬롯 수, 없으면 0이다(UE GetNumMaterials).
    usize NumMaterials() const noexcept override;

    // UE CalcBounds(SkinnedMeshComponent.cpp:2169 — physics asset 없는 CalcMeshBound): 메시 확장
    // bounds를 옮기고 extent·반지름에 boundsScale을 곱한다. includeComponentLocationIntoBounds면
    // 컴포넌트 위치 상자(extent 1, 반지름 1)와 합친다. 사본이 없으면 위치의 점(과 그 합치기)이다.
    ComponentBounds CalcBounds(const Transform& world) const noexcept override;

    // 자기나 leader의 메시 정보가 없으면 그 메시의 지역 bounds를 source에 묻는다.
    bool TryBoundsFromAssets(const Transform& world, ComponentAssetBoundsSource& source,
                             ComponentBounds& bounds) const noexcept override;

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

    bool HasAnySockets() const noexcept override;

    // 소켓 다음에 본을 더한다. 메시를 읽기 전에는 더하지 않는다.
    Result<void> CollectSockets(Array<ComponentSocket>& out) const noexcept override;

    // 이름 원문의 소켓·본이 있는지다(부착 hook — 원문은 사본의 이름 pool에서 찾는다).
    bool HasSocket(StringView socket) const noexcept override;

    // 부착 hook이다: SocketTransform(원문 이름, World·Component). 실패하지 않는다.
    Result<Transform> GetSocketTransform(StringView socket,
                                         TransformSpace space) const noexcept override;

    // --- LOD(38.7절) ---

    // 평가하는 LOD다(UE GetPredictedLODLevel). 필요 본, 클립 이벤트, 애니메이션 그래프가 쓴다.
    int32 PredictedLod() const noexcept {
        return predictedLod_;
    }

    // 렌더 몫 LOD 수다(렌더 몫이 없으면 0 — UE GetNumLODs).
    int32 NumLods() const noexcept;
    // 그리는 LOD다. 메시, skinning 행렬, morph, 천이 쓴다. 보통 PredictedLod와 같고, Polyte로
    // 그리는 메시는 멀어져도 0이다(Docs/Design/Polyte 8.1.1절). 렌더 몫이 없으면 0이다.
    int32 RenderLod() const noexcept;

    // 렌더 장면이 이 메시를 Polyte로 그리는지 알린다. 다음 UpdateLodStatus가 RenderLod에 쓴다.
    // 메시가 바뀌어도 다음 알림까지 남는다. Polyte가 없는 메시와 고정 LOD에는 쓰지 않는다.
    void SetDrawsPolyteFromRender(bool draws) noexcept {
        drawsPolyteFromRender_ = draws;
    }

    bool DrawsPolyteFromRender() const noexcept {
        return drawsPolyteFromRender_;
    }

    // Polyte로 그리면 RenderLod가 0에 머물 수 있는 메시인가다. Polyte가 있고, LOD를 고정하지
    // 않았고, 최소 LOD가 0이다. 머티리얼과 렌더 설정은 보지 않는다.
    bool SupportsPolyteLod() const noexcept;

    // PredictedLod가 predicted이고 SetDrawsPolyteFromRender가 drawsPolyte일 때의 RenderLod다.
    // 렌더 장면이 그 LOD를 먼저 올린다. 바꾸지 않는다.
    int32 RenderLodFor(int32 predicted, bool drawsPolyte) const noexcept;

    // 지금 메시에 Polyte가 있는지다. 렌더 데이터가 없으면 거짓이다.
    bool HasPolyte() const noexcept;

    // 최소 LOD다(UE ComputeMinLOD — override·메시 최소·데이터 있는 첫 LOD, 38.7절).
    int32 ComputeMinLod() const noexcept;

    // PredictedLod와 RenderLod를 다시 고른다(UE UpdateLODStatus — 우선순위 38.7절). 하나라도
    // 바뀌면 skinning 갱신을 표시하고 참이다. RenderLod가 바뀌면 morph 가중치도 새 LOD의 차례로
    // 옮긴다. Tick이 부르고, 메시를 넣을 때도 부른다.
    bool UpdateLodStatus() noexcept;

    // 렌더가 화면 크기로 고른 LOD다(RS12 — UE MeshObject MinDesiredLODLevel). 음수면 값 없음이다.
    // 이때의 LOD bias(`render.skeletal_mesh.lod_bias`)를 함께 기억해 다음에 부를 때까지 쓴다.
    void SetDesiredLodFromRender(int32 lod) noexcept;

    int32 DesiredLodFromRender() const noexcept {
        return desiredLodFromRender_;
    }

    // 렌더 장면이 프레임마다 알리는 화면 크기(경계 구의 지름)다. 어느 시점에도 들지 않았으면
    // 음수다. WantsRenderedScreenSize인 메시만 듣는다(Docs/Design/AnimationBudget 6.1절).
    void SetRenderedScreenSize(float size) noexcept {
        isScreenSizeMeasured_ = true;
        if (size >= 0.0f) {
            isSeen_ = true;
            renderedScreenSize_ = size;
        }
    }

    // 화면 크기로 pose 계산의 간격을 정하는 메시이거나, 그런 leader를 따르는 메시다.
    bool WantsRenderedScreenSize() const noexcept {
        return leader_.IsNull() ? enableUpdateRateOptimizations_ : isMeasuredForLeader_;
    }

    // SetDesiredLodFromRender(desired) 뒤의 UpdateLodStatus가 고를 LOD다. 렌더 장면이 그 LOD를 먼저
    // 올린다(30.9.4절). 바꾸지 않는다.
    int32 LodForDesired(int32 desired) const noexcept;

    // 렌더 장면이 마지막으로 알린 값으로 UpdateLodStatus가 고를 LOD다. 그 뒤에 바뀐 LOD bias는
    // 넣지 않는다. 바꾸지 않는다.
    int32 LodForToldDesired() const noexcept {
        return ChooseLod(desiredLodFromRender_, lodBiasFromRender_, NoLeaderLod);
    }

    // leader가 leaderLod로 바꾸면 이 follower가 고를 LOD다.
    int32 LodForLeader(int32 leaderLod) const noexcept {
        return ChooseLod(desiredLodFromRender_, lodBiasFromRender_, leaderLod);
    }

    // LOD를 스스로 고르지 않고 leader를 따르는 follower인지다.
    bool FollowsLeaderLod() const noexcept {
        return !leader_.IsNull() && !ignoreLeaderPoseComponentLod_;
    }

    // LodSync 자리(UE ILODSyncInterface — CM7g): 렌더 값 + 그때의 bias, 값이 없거나 사본이 없으면
    // −1.
    int32 DesiredSyncLod() const noexcept;

    int32 NumSyncLods() const noexcept {
        return NumLods();
    }

    // forcedLodModel = clamp(lod + 1, 0, LOD 수)다(UE SetForceRenderedLOD).
    void SetSyncLod(int32 lod) noexcept;

    int32 ForceRenderedSyncLod() const noexcept {
        return forcedLodModel_ - 1;
    }

    // 지금 그릴 수 있는 가장 좋은 LOD다(UE GetBestAvailableLOD — LOD streaming 전이라 렌더 몫이
    // 있으면 0, 없으면 −1).
    int32 BestAvailableSyncLod() const noexcept {
        return NumLods() > 0 ? 0 : -1;
    }

    // LodSync가 streaming을 요청한 LOD다(UE SetForceStreamedLOD·GetForceStreamedLOD — 값만 두고
    // LOD streaming 단계가 읽는다). clamp(lod + 1, 0, LOD 수)로 두며 −1이면 요청 없음이다.
    void SetSyncStreamedLod(int32 lod) noexcept;

    int32 SyncStreamedLod() const noexcept {
        return syncStreamedLodModel_ - 1;
    }

    // --- skinning·morph(38.7절) ---

    // RenderLod의 skinning 행렬을 frame 이력에 쓴다(렌더 몫이 없으면 아무것도 하지 않는다). 같은
    // frame·같은 배치의 두 번째 부름은 그 frame을 다시 연다(이어진 이전은 지난 프레임 값, 아니면
    // 이전 = 다시 쓴 현재). LOD가 바뀌면 지난 프레임의 행렬을 새 배치로 옮겨 이전으로 쓴다
    // (EngineRuntime 30.9.7절 ML5c). renderStatic이면 참조 pose다. 오류: 이력 할당 실패(이력
    // 그대로).
    Result<void> RefreshSkinning(uint64 frame) noexcept;

    // skinning 현재·이전 행렬이다(렌더 RS12가 읽는다 — 같은 길이, 메시 교체 뒤 첫 갱신 전·렌더 몫
    // 없음이면 빈다).
    const SkinningMatrixHistory& SkinningHistory() const noexcept {
        return skinningHistory_;
    }

    // Tick이 skinning을 다시 계산할 차례가 남았는지다.
    bool IsSkinningRefreshPending() const noexcept {
        return skinningRefreshes_ != 0;
    }

    // 마지막 skinning 갱신이 있었는지, 그 frame과 그 배치의 LOD다(렌더 장면이 새 skinning frame만
    // pose로 보낸다 — Renderer 38.5d절 RS12d2).
    bool HasSkinningFrame() const noexcept {
        return hasSkinningFrame_;
    }

    uint64 SkinningFrame() const noexcept {
        return skinningFrame_;
    }

    // frame 뒤의 skinning 갱신 가운데 움직임을 버린 것이 있는지다(DiscardPoseMotion). 렌더 장면이
    // 마지막으로 보낸 frame을 주고, 참이면 이전 pose를 지금 것으로 채우게 한다.
    bool DiscardsMotionAfter(uint64 frame) const noexcept {
        return hasMotionDiscard_ && motionDiscardFrame_ > frame;
    }

    int32 SkinningLod() const noexcept {
        return static_cast<int32>(skinningLayout_ & SkinningLayoutLodMask);
    }

    // RenderLod morph target 순서의 가중치다(채우는 쪽은 SkeletalMeshComponent — CM7e). LOD가
    // 바뀌면 같은 이름 target 값을 옮긴다.
    Span<const float> MorphWeights() const noexcept {
        return morphWeights_.View();
    }

    // morph 가중치 상한이다(CVar render.morph_target.max_blend_weight — 묶인 설정 문맥에서 읽는다).
    static float MaxMorphBlendWeight() noexcept;

    // PrePhysics Tick이다(UE TickComponent — LOD 갱신 뒤 대기 중인 skinning 갱신, ERD107).
    void OnTick(const TickContext& context) noexcept override;

    // --- 본 숨기기(38.6절 — UE HideBone·UnHideBone) ---

    // 메시 본 bone을 숨긴다(자손은 HiddenByParent). follower면 아무것도 하지 않고 성공한다(Warning
    // 한 번 — 숨김은 leader를 따른다, UE). 오류: 사본 없음, 메시 본 범위 밖(가상 본 포함 —
    // InvalidArgument).
    Result<void> HideBone(uint32 bone) noexcept;

    // 숨김을 푼다(숨은 부모 아래면 HiddenByParent로 남는다). follower·오류는 HideBone과 같다.
    Result<void> UnHideBone(uint32 bone) noexcept;

    // 본이 Visible이 아닌지다(범위 밖이면 거짓 — UE IsBoneHidden). follower면 본 표로 leader에게
    // 묻는다(표 밖이면 거짓).
    bool IsBoneHidden(uint32 bone) const noexcept;

    bool IsBoneHiddenByName(Name bone) const noexcept;

    // 메시 본 수 길이의 보이기 상태다(사본이 없으면 빈다 — skinning이 읽는다). follower면 leader
    // 상태를 본 표로 옮긴 값이다(표 밖 본은 부모를 따른다). 자기 숨김은 사본을 놓아도 남고, 다시
    // 넣을 때 메시 본 수가 같으면 그대로 쓴다(UE).
    Span<const BoneVisibility> BoneVisibilityStates() const noexcept {
        if (!loaded_) {
            return {};
        }

        return leader_.IsNull() ? boneVisibility_.View() : followerVisibility_.View();
    }

    // --- leader pose(38.8절 — UE SetLeaderPoseComponent) ---

    // leader의 pose를 따른다(null이면 끊는다). leader가 follower면 그 leader에 붙는다(가장 위
    // leader). 이 컴포넌트의 follower는 새 leader로 옮긴다. leader Tick이 이 Tick의 선행이 된다.
    // 같은 leader·forceUpdate 거짓이면 아무것도 하지 않는다. followerShouldTickPose는 follower도
    // 자기 pose Tick을 돌리는지다(CM7e가 읽는다). 오류: World 밖, leader가 이 World의 skinned
    // 메시가 아님·자기 자신·고리(InvalidArgument — 상태 그대로), leader 목록 할당 실패.
    //
    // 사용 예(몸 메시를 따르는 옷 메시):
    //   world.With<SkeletalMeshComponent>(cloth, [&](SkeletalMeshComponent& c) noexcept {
    //       return c.SetLeaderPoseComponent(body);
    //   });
    Result<void> SetLeaderPoseComponent(ObjectHandle leader, bool forceUpdate = false,
                                        bool followerShouldTickPose = false) noexcept;

    ObjectHandle LeaderPoseComponent() const noexcept {
        return leader_;
    }

    // 이 컴포넌트를 따르는 컴포넌트다(사라진 항목은 다음 변경 때 정리된다).
    Span<const ObjectHandle> FollowerPoseComponents() const noexcept {
        return followers_.View();
    }

    bool FollowerShouldTickPose() const noexcept {
        return followerShouldTickPose_;
    }

    // 본 → leader 본 번호 표다(본 수 길이, 없는 본은 −1 — UE LeaderBoneMap). follower가 아니면
    // 빈다.
    Span<const int32> LeaderBoneMap() const noexcept {
        return leaderBoneMap_.View();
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
        ChangeFieldNow(EditEffect::Rebuild, &SkinnedMeshComponent::AssignOverrideMinLod, enabled);
    }

    bool SyncsAttachParentLod() const noexcept {
        return syncAttachParentLod_;
    }

    void SetSyncAttachParentLod(bool sync) noexcept {
        ChangeFieldNow(EditEffect::Rebuild, &SkinnedMeshComponent::AssignSyncAttachParentLod, sync);
    }

    bool IgnoresLeaderPoseComponentLod() const noexcept {
        return ignoreLeaderPoseComponentLod_;
    }

    void SetIgnoreLeaderPoseComponentLod(bool ignore) noexcept {
        ChangeFieldNow(EditEffect::Rebuild,
                       &SkinnedMeshComponent::AssignIgnoreLeaderPoseComponentLod, ignore);
    }

    // --- 메시 동작 ---

    bool SkinWeightProfileOnRenderThread() const noexcept {
        return skinWeightProfileOnRenderThread_;
    }

    void SetSkinWeightProfileOnRenderThread(bool renderThread) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignSkinWeightProfileOnRenderThread, renderThread);
    }

    bool UsesBoundsFromLeaderPoseComponent() const noexcept {
        return useBoundsFromLeaderPoseComponent_;
    }

    void SetUseBoundsFromLeaderPoseComponent(bool use) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignUseBoundsFromLeaderPoseComponent, use);
    }

    bool IncludesComponentLocationIntoBounds() const noexcept {
        return includeComponentLocationIntoBounds_;
    }

    // bounds를 다시 계산하게 한다(위치 상자 합치기가 바뀐다).
    void SetIncludeComponentLocationIntoBounds(bool include) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignIncludeComponentLocationIntoBounds, include);
    }

    bool DisablesMorphTarget() const noexcept {
        return disableMorphTarget_;
    }

    void SetDisableMorphTarget(bool disable) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignDisableMorphTarget, disable);
    }

    bool HidesSkin() const noexcept {
        return hideSkin_;
    }

    void SetHideSkin(bool hide) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignHideSkin, hide);
    }

    bool PerBoneMotionBlur() const noexcept {
        return perBoneMotionBlur_;
    }

    void SetPerBoneMotionBlur(bool perBone) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignPerBoneMotionBlur, perBone);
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

    // 지금 그려질 수 있는지다. 거짓이면 VisibilityBasedPoseTick이 Tick에서 할 일을 정한다
    // (Docs/Design/AnimationComposition 8.4절). 전용 서버에서는 거짓이다. 다른 곳에서는 파생
    // 클래스가 SetPoseVisible로 정한 값이고, 기본은 참이다.
    bool IsPoseVisible() const noexcept {
        return isPoseVisible_ && !IsOnDedicatedServer();
    }

    // 이 값에 따라 보이지 않을 때 시간을 진행하고 pose를 계산한다.
    void SetVisibilityBasedPoseTick(rocks::VisibilityBasedPoseTick option) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignVisibilityBasedPoseTick, option);
    }

    bool ComponentUsesFixedSkeletonBounds() const noexcept {
        return componentUseFixedSkeletonBounds_;
    }

    void SetComponentUseFixedSkeletonBounds(bool fixed) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignComponentUseFixedSkeletonBounds, fixed);
    }

    bool ConsidersAllBodiesForBounds() const noexcept {
        return considerAllBodiesForBounds_;
    }

    void SetConsiderAllBodiesForBounds(bool consider) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignConsiderAllBodiesForBounds, consider);
    }

    bool UsesScreenRenderStateForUpdate() const noexcept {
        return useScreenRenderStateForUpdate_;
    }

    void SetUseScreenRenderStateForUpdate(bool use) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignUseScreenRenderStateForUpdate, use);
    }

    bool EnablesUpdateRateOptimizations() const noexcept {
        return enableUpdateRateOptimizations_;
    }

    void SetEnableUpdateRateOptimizations(bool enable) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignEnableUpdateRateOptimizations, enable);
    }

    bool DisplaysDebugUpdateRateOptimizations() const noexcept {
        return displayDebugUpdateRateOptimizations_;
    }

    void SetDisplayDebugUpdateRateOptimizations(bool display) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignDisplayDebugUpdateRateOptimizations, display);
    }

    bool RendersStatic() const noexcept {
        return renderStatic_;
    }

    // 바뀌면 skinning 갱신을 표시한다(참조 pose ↔ pose).
    void SetRenderStatic(bool renderStatic) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignRenderStatic, renderStatic);
    }

    // --- 그리기 ---

    int32 WorldPositionOffsetDisableDistance() const noexcept override {
        return worldPositionOffsetDisableDistance_;
    }

    // 0 = 끄지 않음(cm). 오류: 음수.
    Result<void> SetWorldPositionOffsetDisableDistance(int32 distance) noexcept;

    bool EvaluatesWorldPositionOffset() const noexcept override {
        return evaluateWorldPositionOffset_;
    }

    void SetEvaluateWorldPositionOffset(bool evaluate) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignEvaluateWorldPositionOffset, evaluate);
    }

    bool DisallowsNanite() const noexcept {
        return disallowNanite_;
    }

    void SetDisallowNanite(bool disallow) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignDisallowNanite, disallow);
    }

    bool ForcesDisableNanite() const noexcept {
        return forceDisableNanite_;
    }

    void SetForceDisableNanite(bool disable) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignForceDisableNanite, disable);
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
        ChangeField(&SkinnedMeshComponent::AssignForceWireframe, force);
    }

#if ROCKS_WITH_EDITOR_DATA
    // 본 디버그 표시다(UE WITH_EDITORONLY_DATA bDisplayBones).
    bool DisplaysBones() const noexcept {
        return displayBones_;
    }

    void SetDisplayBones(bool display) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignDisplayBones, display);
    }
#endif

    // --- 조명 ---

    bool CastsCapsuleDirectShadow() const noexcept {
        return castCapsuleDirectShadow_;
    }

    void SetCastCapsuleDirectShadow(bool cast) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignCastCapsuleDirectShadow, cast);
    }

    bool CastsCapsuleIndirectShadow() const noexcept {
        return castCapsuleIndirectShadow_;
    }

    void SetCastCapsuleIndirectShadow(bool cast) noexcept {
        ChangeField(&SkinnedMeshComponent::AssignCastCapsuleIndirectShadow, cast);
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
        ChangeField(&SkinnedMeshComponent::AssignSortTriangles, sort);
    }

    // 렌더 값 없음 표지다.
    static constexpr int32 NoRenderLod = -1;
    // leader LOD 없음 표지다(UE INDEX_NONE).
    static constexpr int32 NoLeaderLod = -1;
    // 가장 위 leader를 찾는 걸음 상한이다(follower는 늘 가장 위 leader에 붙어 보통 한 걸음이다).
    static constexpr uint32 MaxLeaderPoseChain = 8;
    // 바뀐 뒤 Tick이 skinning을 다시 계산하는 횟수다(바뀐 프레임 + 다음 프레임에 이전을 맞춘다).
    static constexpr uint8 SkinningRefreshesPerChange = 2;
    // skinning 배치 키(ERD109 — 공유 값 세대 << 8 | LOD)의 LOD 비트 수와 mask다.
    static constexpr uint32 SkinningLayoutLodBits = 8;
    static constexpr uint64 SkinningLayoutLodMask = (uint64{1} << SkinningLayoutLodBits) - 1;
    // 앞 LOD의 행렬이 없다(formerMatricesLod_).
    static constexpr int32 NoFormerLod = -1;

protected:
    AssetId MeshSlotMaterial(uint32 slot) const noexcept override;

    // Render 상태(Renderer 38.5d절 RS12d2 — 정적 메시 컴포넌트와 같다): 렌더 몫이 있는 skinned
    // 에셋이면 월드 렌더 장면에 프리미티브로 넣고(인스턴스 SkinnedMesh), 변환은 표지만 세운다.
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;

    // morph 가중치를 채우는 쪽(CM7e)이 쓴다. 길이는 MorphWeights와 같다.
    Span<float> MutableMorphWeights() noexcept {
        return morphWeights_.View();
    }

    // 생성자에서 visibilityBasedPoseTick의 클래스 기본값을 정한다(통지 없이).
    void InitializeVisibilityBasedPoseTick(rocks::VisibilityBasedPoseTick option) noexcept {
        visibilityBasedPoseTick_ = option;
    }

    // 화면에 보일 수 있는지를 정한다(IsPoseVisible). 다음 Tick부터 쓴다. 화면에 있는지를 아는
    // 파생 클래스가 부른다(Docs/Design/AnimationBudget 2.3절).
    void SetPoseVisible(bool visible) noexcept {
        isPoseVisible_ = visible;
    }

    // 자기와 따르는 메시가 앞 호출 뒤로 들은 화면 크기를 모은다. 다음 호출은 그 뒤에 들은 것만
    // 본다.
    struct RenderedView {
        // 자기나 따르는 메시가 그려진다.
        bool isDrawn = false;
        bool isMeasured = false;
        bool isSeen = false;
        float screenSize = 0.0f;
        // 그려지는 것 가운데 가장 세밀한 LOD다. 그려지는 것이 없으면 자기 LOD다.
        int32 lod = 0;
    };
    RenderedView TakeRenderedView() noexcept;
    // TakeRenderedView를 더 부르지 않는다. 따르는 메시의 화면 크기를 재지 않게 한다.
    void StopTakingRenderedViews() noexcept;

    // pose나 보이기 상태가 바뀐 뒤 부른다. skinning을 다시 계산하고(다음 Tick 두 번), 따르는
    // 컴포넌트가 pose를 다시 복사하게 한다.
    void MarkSkinningDirty() noexcept {
        skinningRefreshes_ = SkinningRefreshesPerChange;
        ++poseRevision_;
    }

    // OnPoseTick이 pose를 쓴 뒤 부르면 그 움직임을 모션 벡터에 넣지 않는다. 이번 Tick의 skinning은
    // 이전 행렬도 지금 것으로 채우고, 렌더러에도 움직임이 아니라고 알린다. 따르는 컴포넌트도 그렇게
    // 한다. 여러 프레임의 움직임을 한 프레임에 쓸 때 부른다.
    void DiscardPoseMotion() noexcept {
        skinningHistory_.InvalidatePrevious();
        discardedRevision_ = poseRevision_;
    }

    // 로드 사본이 있으면 메시 슬롯 수, 없으면 메시 슬롯 상한(30.2절 ERD62).
    usize SlotOverlayLimit() const noexcept override;

    // 사본의 확장 bounds × boundsScale이다. 사본이 없거나 includeComponentLocationIntoBounds면
    // 거짓(CalcBounds가 계산한다).
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;
    bool TryLocalBoundsFromAssets(ComponentAssetBoundsSource& source,
                                  ComponentBounds& local) const noexcept override;

    // skinnedAsset 참조가 다른 값으로 바뀐 뒤(SetSkinnedAsset — 옛 사본을 놓고 새 요청 뒤) 부른다.
    // 파생이 메시에 딸린 실행 상태를 비운다(SkeletalMeshComponent morph override·단일 노드 재시작 —
    // UE SetSkeletalMesh). 기본은 무동작.
    virtual void OnSkinnedAssetReferenceChanged() noexcept {
    }

    // 전용 서버의 World에 있는지다.
    bool IsOnDedicatedServer() const noexcept;

    // Tick에서 LOD를 고른 뒤·skinning 전에 부른다(follower가 아닐 때만 — follower는 leader pose).
    // 파생이 pose를 평가해 MutableComponentSpace에 쓴다(단일 클립 — 38.10절). 기본은 무동작.
    virtual void OnPoseTick(const TickContext& context) noexcept {
        (void)context;
    }

    // leader를 따르는 Tick의 끝에 부른다(OnPoseTick 대신). leader의 pose를 옮긴 뒤다. 파생이 따르기
    // 전에 남긴 이벤트를 낸다. 기본은 무동작.
    virtual void OnFollowerTick() noexcept {
    }

    // pose를 쓰는 쪽(OnPoseTick)이 쓴다. 길이는 메시 본 수다(사본이 없으면 빈 칸). 쓴 뒤
    // MarkSkinningDirty·InvalidateBounds를 부른다.
    Span<Transform3f> MutableComponentSpace() noexcept {
        return componentSpace_.View();
    }

    // 자기 보이기 상태(숨김 배열)를 다시 계산할 때마다 늘어나는 세대다(필요 본 캐시 키 — 38.10절
    // CM7e3).
    uint32 BoneVisibilityVersion() const noexcept {
        return boneVisibilityVersion_;
    }

    // leader pose를 걸거나 뗀 뒤 부른다(뗀 때는 자기 참조 pose로 돌아간 뒤). 파생이 자기 pose
    // 상태를 다시 잡는다(PoseableMeshComponent local — UE AllocateTransformData). 기본은 무동작.
    virtual void OnLeaderPoseChanged() noexcept {
    }

    // SetLeaderPoseComponent가 할 일을 다 마친 뒤 부른다. OnLeaderPoseChanged와 달리 게임 코드를
    // 불러도 된다. 처리기가 leader를 다시 바꾸거나 등록을 해제해도 그 상태가 남는다. 기본은 무동작.
    virtual void OnLeaderPoseSettled() noexcept {
    }

    // 참이면 Tick이 pose 평가 뒤 skinning을 하지 않고 대기로 둔다(UE PostAnimEvaluation이 물리
    // 섞기 때 FinalizeBoneTransform을 미루는 것 — PhysicsModule 9.5절 PH9d2). 미룬 쪽이
    // RefreshPendingSkinning으로 끝낸다. 기본은 거짓이다.
    virtual bool DefersSkinningRefresh() const noexcept {
        return false;
    }

    // 사본이 바뀌어 pose 상태를 참조 pose로 다시 잡기 직전에 부른다. 파생이 지난 pose에 묶은 값을
    // 버린다(SkeletalMeshComponent 섞기 전 애니메이션 pose — PhysicsModule 9.5절 PH9d2). 기본은
    // 무동작이다.
    virtual void OnPoseStateReset() noexcept {
    }

    // 대기 중인 skinning이 있으면 frame으로 한 번 다시 쓴다(Tick과 같은 차례 셈). 실패는
    // Warning이다.
    void RefreshPendingSkinning(uint64 frame) noexcept;

    // frame에 layout의 배치로 바뀌면 지난 frame에 그린 행렬을 formerMatrices_에 둔다. 이력을 열기
    // 전에 부른다.
    void KeepFormerMatrices(uint64 layout, uint64 frame) noexcept;

    // follower마다 이 컴포넌트의 지금 pose를 복사하고 bounds를 무효로 한 뒤 skinning을 frame으로
    // 다시 쓴다(UE RefreshFollowerComponents — 9.5절 PH9d2 end physics 마무리). 이 컴포넌트를 다시
    // 빌리지 않으므로 World 콜백 안에서 부를 수 있다. 사라진 follower는 건너뛴다.
    void RefreshFollowersFromLeader(uint64 frame) noexcept;

    // 로드 사본이 바뀐 뒤(넣기·지우기) 메시 교체 초기화 끝에 부른다. 파생이 메시에 묶은 값을 다시
    // 만든다(SkeletalMeshComponent 단일 클립 binding — 38.10절). 기본은 무동작.
    virtual void OnSkinnedMeshChanged() noexcept {
    }

    // OnSkinnedMeshChanged와 물리 상태 다시 만들기까지 끝난 뒤 부른다. 파생이 게임 처리기를 부르는
    // 일을 여기서 한다(처리기가 반쯤 바뀐 컴포넌트를 보지 않는다 — SkeletalMeshComponent 컴포지션
    // 통지). SetSkinnedAsset과 등록 해제가 사본을 지울 때는 부르지 않는다. 기본은 무동작.
    virtual void OnSkinnedMeshSettled() noexcept {
    }

    // 요청한 메시를 로드하거나 넣지 못한 뒤 부른다. 파생이 메시를 기다리던 일을 끝낸다
    // (SkeletalMeshComponent 컴포지션 재생 — Docs/Design/AnimationComposition 6.9절). 기본은
    // 무동작.
    virtual void OnSkinnedMeshLoadFailed() noexcept {
    }

    // physics asset override 참조·사본이 바뀌어 물리 상태를 다시 만들기 직전에 부른다(등록 전에도
    // — SetPhysicsAsset·ApplyLoadedPhysicsAsset). 메시 사본 교체는 OnSkinnedMeshChanged다. 파생이
    // physics asset에 묶은 요청을 맞춘다(SkeletalMeshComponent body override — PhysicsModule
    // 9.9.12절 PH9e13b). 기본은 무동작.
    virtual void OnPhysicsAssetChanged() noexcept {
    }

    // 이 컴포넌트가 leader의 pose에서 더 필요로 하는 본을 leader의 본 번호로 bones에 더한다(UE
    // GetAdditionalRequiredBonesForLeader). leader의 LOD에서 뺀 본도 이 목록에 있으면 leader가
    // 계산한다(Docs/Design/MeshAnimationAssets 6.8.6절). leader에 붙어 LOD와 본 표를 맞춘 뒤
    // 부른다. 겹치거나 순서가 없어도 된다. 기본은 더하지 않는다. 오류: 할당 실패(더하다 만
    // bones는 버린다).
    virtual Result<void> AppendRequiredBonesForLeader(Array<uint16>& bones) const noexcept {
        (void)bones;
        return Result<void>::Success();
    }

    // 이 컴포넌트를 따르는 모든 컴포넌트가 필요로 하는 본을 더한다. 오류: 할당 실패.
    Result<void> AppendFollowerRequiredBones(Array<uint16>& bones) const noexcept;

    // follower들이 그리는 LOD의 skinning 본을 이 컴포넌트의 본 번호로 더한다. 이 컴포넌트가
    // PredictedLod에서 평가하지 않아도 component 변환은 채워야 하는 본이다(Docs/Design/Polyte
    // 8.1.1절). 오류: 할당 실패.
    Result<void> AppendFollowerDrawnBones(Array<uint16>& bones) const noexcept;

    // AppendFollowerRequiredBones와 AppendFollowerDrawnBones의 결과가 달라질 수 있을 때마다
    // 늘어나는 번호다(follower가 붙거나 떨어지거나 메시나 LOD를 바꿀 때).
    uint32 FollowerRevision() const noexcept {
        return followerRevision_;
    }

    // GetPhysicsAsset과 같은 사본의 공유 포인터다(바뀜 대조와 수명 — 9.9.12절 PH9e13b).
    SharedPtr<const PhysicsAssetShared> PhysicsAssetSource() const noexcept;

    // 편집과 undo가 바꾼 메시·physics asset을 다시 요청하고 LOD를 다시 고른다(38.15절).
    void ApplyEditEffects(uint16 effects) noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

    // 등록 때 메시를 요청한다(33.3절 1). 기반 등록이 먼저다.
    Result<void> OnRegister() noexcept override;
    // 해제 때 메시 요청·lease를 놓고 사본을 지운다(33.3절 4).
    void OnUnregister() noexcept override;

private:
    // 필드 Apply다(38.15절). 다른 객체를 부르는 일은 편집 효과로 미룬다.
    void OnSkinnedAssetAssigned() noexcept;
    void OnPhysicsAssetOverrideAssigned() noexcept;
    void OnLodFieldAssigned() noexcept;
    void OnForcedLodAssigned() noexcept;
    void OnBoundsFieldAssigned() noexcept;
    // leader가 있으면 leader의 LOD로, 없으면 스스로 고른다.
    void UpdateLodAfterEdit() noexcept;
    void OnRenderStaticAssigned() noexcept;
    // 옛 메시 요청·사본을 놓고 지금 참조를 요청한다(33.3절 3 — 등록된 동안만).
    void RestartMeshLoad() noexcept;
    // physics asset override도 같다. 물리 상태는 다시 만들지 않는다.
    void RestartPhysicsAssetLoad() noexcept;
    // 메시 로드 통지 함수다(33.4절 — 에셋 범위에서 공유 사본, World 범위에서 넣기).
    static void OnMeshReady(const ComponentAssetReady& ready) noexcept;
    // skinnedAsset을 요청한다(null이면 요청 없음). 실패는 Warning이고 대기하지 않는다(33.4절).
    void RequestMeshLoad() noexcept;
    // 메시 요청을 놓는다(대기 해제·lease 놓기).
    void ReleaseMeshLoad() noexcept;
    // physics asset override 로드(SkinnedMeshPhysicsAsset.cpp — 메시 로드와 같은 규칙)다.
    static void OnPhysicsAssetReady(const ComponentAssetReady& ready) noexcept;
    void RequestPhysicsAssetLoad() noexcept;
    void ReleasePhysicsAssetLoad() noexcept;
    // 등록된 동안 물리 상태를 다시 만든다(실패는 Warning).
    void RecreatePhysicsForAsset() noexcept;
    // 사본이 바뀐 뒤 메시 교체 초기화를 한다(38.5절 — pose·숨김·bounds·렌더·소켓 자식·물리).
    // 오류: pose 상태 할당 실패(사본을 놓고 계속한다).
    Result<void> OnLoadedMeshChanged() noexcept;
    // 사본을 지우고 메시 교체 초기화를 한다. 사본이 없으면 거짓이고 무동작이다.
    bool DropLoadedSkinnedMesh() noexcept;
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
    // RenderLod의 morph target 순서로 다시 잡는다. 지금 가중치가 fromLod 순서면 같은 이름 값을
    // 옮기고 나머지는 0이다(fromLod < 0이면 모두 0). 할당 실패면 Warning 뒤 비운다.
    void RemapMorphWeights(int32 fromLod) noexcept;
    // 부착 부모가 skinned 메시면 그 예측 LOD, 아니면 −1이다.
    int32 AttachParentPredictedLod() const noexcept;
    // UE UpdateLODStatus_Internal이다: follower는 leader가 부를 때(requestedByLeader)만 고르고,
    // 고른 뒤 follower마다 그 값으로 다시 고르게 한다(결과를 OR).
    bool UpdateLodStatusInternal(int32 leaderLod, bool requestedByLeader) noexcept;
    // 우선순위(38.7절)로 고른 LOD다. 바꾸지 않는다.
    int32 ChooseLod(int32 desiredFromRender, int32 lodBias, int32 leaderLod) const noexcept;

    // leader pose 도우미(SkinnedMeshLeaderPose.cpp)다.
    // 가장 위 leader를 찾는다. 오류: 자기 자신·고리·skinned 메시가 아님(InvalidArgument).
    Result<ObjectHandle> FindTopLeader(ObjectHandle leader) const noexcept;
    // follower 목록에 더한다(있으면 그대로, 사라진 항목은 정리). 오류: 할당 실패.
    Result<void> AddFollower(ObjectHandle follower) noexcept;
    void RemoveFollower(ObjectHandle follower) noexcept;
    // leader_를 바꾼 뒤 Tick 간선·본 표·pose·LOD·skinning·bounds를 맞춘다.
    void ApplyLeaderChange() noexcept;
    // leader로 본 표를 다시 만들고 pose·LOD를 따른다.
    void SyncWithLeader(const SkinnedMeshComponent& leader) noexcept;
    // leader_를 빌려 SyncWithLeader를 부르고 leader의 followerRevision_을 올린다. leader가
    // 사라졌으면 끊고(Warning) 거짓이다.
    bool SyncWithLeaderHandle() noexcept;
    // leader 바뀜 뒤 물리 상태를 다시 만든다(실패는 Warning — UE RecreatePhysicsState).
    void RecreateLeaderPhysics() noexcept;
    // 본 표와 follower visibility 배열을 다시 만든다(같은 공유 값이면 항등, 아니면 이름).
    void RebuildLeaderBoneMap(const SkinnedMeshComponent& leader) noexcept;
    // leader의 pose가 앞의 복사 뒤로 바뀌었으면 CopyLeaderPose를 부르고 skinning을 다시 쓰게 한다.
    void FollowChangedPose(const SkinnedMeshComponent& leader) noexcept;
    // leader의 component 공간·숨김을 본 표로 옮긴다(표 밖 본은 참조 local × 부모 결과).
    void CopyLeaderPose(const SkinnedMeshComponent& leader) noexcept;
    // leader를 읽어 pose를 옮긴다. leader가 사라졌으면 끊는다(Warning).
    void RefreshFollowerPose() noexcept;
    // follower가 렌더러에 넘길 skinning을 만드는지다(UE ShouldUpdateTransform). pose는 이 값과
    // 상관없이 옮긴다.
    bool RefreshesFollowerSkinning() const noexcept;
    // leader 연결을 끊고 참조 pose·자기 숨김·자기 LOD로 돌아간다(vanished면 Warning).
    void DetachFromLeader(bool vanished) noexcept;
    // 해제 때 양쪽 연결을 모두 놓는다(follower는 참조 pose로).
    void ReleaseLeaderLinks() noexcept;
    // follower의 leader bounds 갈래(UE CalcMeshBound — 38.8절)면 out에 쓰고 참이다(boundsScale 전).
    // source는 메시 정보가 없는 쪽의 bounds를 물을 곳이다(null이면 묻지 않는다).
    bool TryLeaderBounds(const Transform& world, ComponentAssetBoundsSource* source,
                         ComponentBounds& out) const noexcept;
    // CalcBounds의 본문이다. source는 TryLeaderBounds와 같다.
    ComponentBounds CalcSkinnedBounds(const Transform& world,
                                      ComponentAssetBoundsSource* source) const noexcept;
    // 메시의 지역 bounds를 out에 쓰고 참이다. 메시 정보가 있으면 그 값, 없으면 source의 값이다.
    bool FindMeshBounds(ComponentAssetBoundsSource* source, ComponentBounds& out) const noexcept;
    // 메시 bounds 하나를 지역 bounds로 쓰는지다. leader를 따르거나 위치 상자를 합치면 CalcBounds가
    // 월드에서 계산한다.
    bool UsesLocalMeshBounds() const noexcept;
    // 크기에 boundsScale을 곱한 값이다.
    ComponentBounds ScaledMeshBounds(const ComponentBounds& mesh) const noexcept;
    // 메시를 골랐는데 메시 정보가 아직 없는지다.
    bool WaitsForMesh() const noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnSkinnedAssetAssigned", Name = "skinnedAsset", Edit,
                   Category = "Mesh")
    SoftObjectRef<SkinnedAsset> skinnedAsset_;
    ROCKS_SETTER(AssignSkinnedAsset, skinnedAsset_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "skinCacheUsage", Edit, Category = "Mesh",
                   Help = "GPU skin cache use per LOD. Missing entries mean Auto.")
    Array<rocks::SkinCacheUsage> skinCacheUsage_;
    ROCKS_SETTER(AssignSkinCacheUsage, skinCacheUsage_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnForcedLodAssigned", Name = "forcedLodModel", Edit,
                   Advanced, Category = "LOD", Min = 0,
                   Help = "LOD to draw plus one. Zero picks the LOD by screen size.")
    int32 forcedLodModel_ = 0;
    ROCKS_SETTER(AssignForcedLodModel, forcedLodModel_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnLodFieldAssigned", Name = "minLodModel", Edit,
                   Advanced, Category = "LOD", Min = 0, EnableIf = "overrideMinLod",
                   DisplayName = "Min LOD Model")
    int32 minLodModel_ = 0;
    ROCKS_SETTER(AssignMinLodModel, minLodModel_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnLodFieldAssigned", Name = "overrideMinLod", Edit,
                   Advanced, Category = "LOD", DisplayName = "Override Min LOD")
    bool overrideMinLod_ = false;
    ROCKS_SETTER(AssignOverrideMinLod, overrideMinLod_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "streamingDistanceMultiplier", Edit, Advanced, Category = "Skeletal Mesh",
                   Min = 0,
                   Help = "Scale of the texture streaming distance. Higher values stream more "
                          "detail.")
    float streamingDistanceMultiplier_ = 1.0f;
    ROCKS_SETTER(AssignStreamingDistanceMultiplier, streamingDistanceMultiplier_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "nanitePixelProgrammableDistance", Edit, Advanced,
                   DisplayName = "Polyte Pixel Programmable Distance", Category = "Rendering",
                   Min = 0, Units = "Centimeters")
    float nanitePixelProgrammableDistance_ = 0.0f;
    ROCKS_SETTER(AssignNanitePixelProgrammableDistance, nanitePixelProgrammableDistance_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
        Name = "worldPositionOffsetDisableDistance", Edit, Advanced, Category = "Rendering",
        Min = 0, Units = "Centimeters",
        Help = "Distance beyond which world position offset is off. Zero means no limit.")
    int32 worldPositionOffsetDisableDistance_ = 0;
    ROCKS_SETTER(AssignWorldPositionOffsetDisableDistance, worldPositionOffsetDisableDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "evaluateWorldPositionOffset", Edit, Advanced, Category = "Rendering")
    bool evaluateWorldPositionOffset_ = true;
    ROCKS_SETTER(AssignEvaluateWorldPositionOffset, evaluateWorldPositionOffset_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "disallowNanite", Edit, Advanced, Category = "Rendering",
                   DisplayName = "Disallow Polyte")
    bool disallowNanite_ = false;
    ROCKS_SETTER(AssignDisallowNanite, disallowNanite_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "forceDisableNanite", DisplayName = "Force Disable Polyte")
    bool forceDisableNanite_ = false;
    ROCKS_SETTER(AssignForceDisableNanite, forceDisableNanite_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "visibilityBasedPoseTick", Edit, Advanced, Category = "Optimization",
                   Help = "How the pose ticks and bones refresh when the mesh is not rendered.")
    rocks::VisibilityBasedPoseTick visibilityBasedPoseTick_ =
        rocks::VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones;
    ROCKS_SETTER(AssignVisibilityBasedPoseTick, visibilityBasedPoseTick_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "skinWeightProfileOnRenderThread", Edit, Advanced,
                   Category = "Skeletal Mesh")
    bool skinWeightProfileOnRenderThread_ = false;
    ROCKS_SETTER(AssignSkinWeightProfileOnRenderThread, skinWeightProfileOnRenderThread_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnBoundsFieldAssigned",
                   Name = "useBoundsFromLeaderPoseComponent", Edit, Advanced,
                   Category = "Skeletal Mesh")
    bool useBoundsFromLeaderPoseComponent_ = false;
    ROCKS_SETTER(AssignUseBoundsFromLeaderPoseComponent, useBoundsFromLeaderPoseComponent_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnBoundsFieldAssigned",
                   Name = "includeComponentLocationIntoBounds", Edit, Advanced,
                   Category = "Skeletal Mesh")
    bool includeComponentLocationIntoBounds_ = false;
    ROCKS_SETTER(AssignIncludeComponentLocationIntoBounds, includeComponentLocationIntoBounds_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "forceWireframe")
    bool forceWireframe_ = false;
    ROCKS_SETTER(AssignForceWireframe, forceWireframe_)
#if ROCKS_WITH_EDITOR_DATA
    ROCKS_PROPERTY(ReadOnly, EditorOnly, Name = "displayBones", Edit, Advanced,
                   Category = "Rendering")
    bool displayBones_ = false;
    ROCKS_SETTER(AssignDisplayBones, displayBones_)
#endif
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "disableMorphTarget", Edit, Advanced, Category = "Skeletal Mesh")
    bool disableMorphTarget_ = false;
    ROCKS_SETTER(AssignDisableMorphTarget, disableMorphTarget_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "hideSkin")
    bool hideSkin_ = false;
    ROCKS_SETTER(AssignHideSkin, hideSkin_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "perBoneMotionBlur", Edit, Advanced, Category = "Skeletal Mesh")
    bool perBoneMotionBlur_ = true;
    ROCKS_SETTER(AssignPerBoneMotionBlur, perBoneMotionBlur_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnBoundsFieldAssigned",
                   Name = "componentUseFixedSkeletonBounds", Edit, Advanced,
                   Category = "Optimization")
    bool componentUseFixedSkeletonBounds_ = false;
    ROCKS_SETTER(AssignComponentUseFixedSkeletonBounds, componentUseFixedSkeletonBounds_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnBoundsFieldAssigned",
                   Name = "considerAllBodiesForBounds", Edit, Advanced, Category = "Optimization")
    bool considerAllBodiesForBounds_ = false;
    ROCKS_SETTER(AssignConsiderAllBodiesForBounds, considerAllBodiesForBounds_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnLodFieldAssigned", Name = "syncAttachParentLod",
                   Edit, Advanced, Category = "Rendering", DisplayName = "Sync Attach Parent LOD")
    bool syncAttachParentLod_ = true;
    ROCKS_SETTER(AssignSyncAttachParentLod, syncAttachParentLod_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "castCapsuleDirectShadow", Edit, Advanced, Category = "Lighting",
                   EnableIf = "castShadow", DisplayName = "Capsule Direct Shadow")
    bool castCapsuleDirectShadow_ = false;
    ROCKS_SETTER(AssignCastCapsuleDirectShadow, castCapsuleDirectShadow_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "castCapsuleIndirectShadow", Edit, Advanced, Category = "Lighting",
                   EnableIf = "castShadow", DisplayName = "Capsule Indirect Shadow")
    bool castCapsuleIndirectShadow_ = false;
    ROCKS_SETTER(AssignCastCapsuleIndirectShadow, castCapsuleIndirectShadow_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "capsuleIndirectShadowMinVisibility", Edit, Advanced,
                   Category = "Lighting", Min = 0, Max = 1, EnableIf = "castCapsuleIndirectShadow",
                   DisplayName = "Capsule Indirect Shadow Min Visibility")
    float capsuleIndirectShadowMinVisibility_ = DefaultCapsuleIndirectShadowMinVisibility;
    ROCKS_SETTER(AssignCapsuleIndirectShadowMinVisibility, capsuleIndirectShadowMinVisibility_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "useScreenRenderStateForUpdate", Edit, Advanced,
                   Category = "Optimization")
    bool useScreenRenderStateForUpdate_ = false;
    ROCKS_SETTER(AssignUseScreenRenderStateForUpdate, useScreenRenderStateForUpdate_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "enableUpdateRateOptimizations", Edit, Advanced,
                   Category = "Optimization")
    bool enableUpdateRateOptimizations_ = false;
    ROCKS_SETTER(AssignEnableUpdateRateOptimizations, enableUpdateRateOptimizations_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "displayDebugUpdateRateOptimizations", Edit, Advanced,
                   Category = "Optimization")
    bool displayDebugUpdateRateOptimizations_ = false;
    ROCKS_SETTER(AssignDisplayDebugUpdateRateOptimizations, displayDebugUpdateRateOptimizations_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnRenderStaticAssigned", Name = "renderStatic", Edit,
                   Advanced, Category = "Optimization")
    bool renderStatic_ = false;
    ROCKS_SETTER(AssignRenderStatic, renderStatic_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnLodFieldAssigned",
                   Name = "ignoreLeaderPoseComponentLod", Edit, Advanced, Category = "LOD",
                   DisplayName = "Ignore Leader Pose Component LOD")
    bool ignoreLeaderPoseComponentLod_ = false;
    ROCKS_SETTER(AssignIgnoreLeaderPoseComponentLod, ignoreLeaderPoseComponentLod_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "sortTriangles", Edit, Advanced, Category = "Lighting")
    bool sortTriangles_ = false;
    ROCKS_SETTER(AssignSortTriangles, sortTriangles_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnPhysicsAssetOverrideAssigned",
                   Name = "physicsAssetOverride", Edit, Category = "Physics",
                   Help = "Physics asset used instead of the physics asset of the mesh.")
    SoftObjectRef<PhysicsAsset> physicsAssetOverride_;
    ROCKS_SETTER(AssignPhysicsAssetOverride, physicsAssetOverride_)

    // 로드 사본(공유 값 — 저장하지 않는다, ERD106).
    ROCKS_NATIVE() SharedPtr<const SkinnedMeshShared> loaded_;
    // physics asset override의 로드 사본(공유 값 — 저장하지 않는다)이다.
    ROCKS_NATIVE() SharedPtr<const PhysicsAssetShared> loadedPhysicsAsset_;
    // component 공간 본 변환(사본 본 수 — 38.6절)이다.
    ROCKS_NATIVE() Array<Transform3f> componentSpace_;
    // 메시 본 보이기 상태(사본 메시 본 수)다.
    ROCKS_NATIVE() Array<BoneVisibility> boneVisibility_;
    // 평가하는 LOD와 그리는 LOD, 렌더 장면이 알린 LOD와 그때의 LOD bias, Polyte로 그리는지다
    // (38.7절).
    ROCKS_NATIVE() int32 predictedLod_ = 0;
    ROCKS_NATIVE() int32 renderLod_ = 0;
    ROCKS_NATIVE() int32 desiredLodFromRender_ = NoRenderLod;
    ROCKS_NATIVE() int32 lodBiasFromRender_ = 0;
    ROCKS_NATIVE() bool drawsPolyteFromRender_ = false;
    // SetRenderedScreenSize의 값이다. isSeen_은 앞 Tick 뒤로 어느 시점에라도 들었는지다.
    ROCKS_NATIVE() float renderedScreenSize_ = 0.0f;
    ROCKS_NATIVE() bool isScreenSizeMeasured_ = false;
    ROCKS_NATIVE() bool isSeen_ = false;
    // leader가 이 메시의 화면 크기를 가져간다.
    ROCKS_NATIVE() bool isMeasuredForLeader_ = false;
    ROCKS_NATIVE() bool takesRenderedViews_ = false;
    // LodSync streaming 요청 LOD + 1(38.12절 — 0이면 요청 없음, UE ForceStreamedLodModel)이다.
    ROCKS_NATIVE() int32 syncStreamedLodModel_ = 0;
    // skinning 행렬 이력과 마지막 갱신 frame·배치다.
    ROCKS_NATIVE() SkinningMatrixHistory skinningHistory_;
    ROCKS_NATIVE() uint64 skinningFrame_ = 0;
    ROCKS_NATIVE() uint64 skinningLayout_ = 0;
    ROCKS_NATIVE() bool hasSkinningFrame_ = false;
    // LOD가 바뀐 frame(formerMatricesFrame_)의 앞 frame에 그린 행렬과 그 LOD다(없으면
    // NoFormerLod). 같은 frame에 다시 갱신하면 다시 쓴다.
    ROCKS_NATIVE() Array<SkinningMatrix> formerMatrices_;
    ROCKS_NATIVE() int32 formerMatricesLod_ = NoFormerLod;
    ROCKS_NATIVE() uint64 formerMatricesFrame_ = 0;
    // 메모리가 모자라 앞 행렬을 두지 못한 것을 알렸다.
    ROCKS_NATIVE() bool formerMatricesReported_ = false;
    ROCKS_NATIVE() uint8 skinningRefreshes_ = 0;
    // pose가 바뀔 때마다 느는 번호와, 마지막으로 복사한 leader pose의 번호다.
    ROCKS_NATIVE() uint64 poseRevision_ = 1;
    ROCKS_NATIVE() uint64 copiedPoseRevision_ = 0;
    // DiscardPoseMotion을 마지막으로 부른 pose와, skinning을 마지막으로 갱신한 pose의 번호다.
    ROCKS_NATIVE() uint64 discardedRevision_ = 0;
    ROCKS_NATIVE() uint64 skinnedRevision_ = 0;
    // 움직임을 버린 마지막 skinning frame이다.
    ROCKS_NATIVE() uint64 motionDiscardFrame_ = 0;
    ROCKS_NATIVE() bool hasMotionDiscard_ = false;
    // RenderLod morph 가중치다.
    ROCKS_NATIVE() Array<float> morphWeights_;
    // leader pose(38.8절): leader(가장 위), 이 컴포넌트를 따르는 것, 본 → leader 본 표, leader
    // 숨김을 옮긴 보이기 상태(메시 본 수), follower pose Tick 여부, follower 숨김 Warning 표지다.
    ROCKS_NATIVE() ObjectHandle leader_;
    ROCKS_NATIVE() Array<ObjectHandle> followers_;
    ROCKS_NATIVE() uint32 followerRevision_ = 0;
    ROCKS_NATIVE() Array<int32> leaderBoneMap_;
    ROCKS_NATIVE() Array<BoneVisibility> followerVisibility_;
    ROCKS_NATIVE() bool followerShouldTickPose_ = false;
    ROCKS_NATIVE() bool followerHideWarned_ = false;
    ROCKS_NATIVE() uint32 boneVisibilityVersion_ = 0;
    // 참조 필드를 쓴 뒤 다시 요청하지 않았는지다(38.15절).
    ROCKS_NATIVE() bool meshReloadWaits_ = false;
    ROCKS_NATIVE() bool physicsAssetReloadWaits_ = false;
    // SetPoseVisible의 값이다.
    ROCKS_NATIVE() bool isPoseVisible_ = true;
    // 편집이 bounds 필드를 써서 follower의 bounds도 버려야 하는지다(38.15절).
    ROCKS_NATIVE() bool followerBoundsWait_ = false;
};

} // namespace rocks
