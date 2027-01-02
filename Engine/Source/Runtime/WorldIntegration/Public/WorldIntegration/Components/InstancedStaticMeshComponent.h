#pragma once

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/FrameArena.h>
#include <Core/Memory/SharedPtr.h>
#include <Meta/Annotations.h>
#include <Object/EditChange.h>
#include <RenderData/RenderInstanceGroupUpdate.h>
#include <RenderData/RenderInstancePayload.h>
#include <World/Physics/PhysicsBodyHandle.h>
#include <WorldIntegration/Components/BakedInstanceOrigin.h>
#include <WorldIntegration/Components/InstanceIdTable.h>
#include <WorldIntegration/Components/InstanceIndexListener.h>
#include <WorldIntegration/Components/InstanceIndexListenerHandle.h>
#include <WorldIntegration/Components/InstanceIndexUpdate.h>
#include <WorldIntegration/Components/InstancedRenderChanges.h>
#include <WorldIntegration/Components/InstancedStaticMeshInstanceData.h>
#include <WorldIntegration/Components/PrimitiveInstanceId.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

// 인스턴스 body 만들기 값과 장면이다(구현 파일만 include한다).
struct BodyCreateDesc;
class PhysicsScene;
class InstancedStaticMeshInstances;

// 같은 정적 메시를 여러 변환으로 그리는 컴포넌트다(UE UInstancedStaticMeshComponent —
// Docs/Design/EngineRuntime 43장). 인스턴스는 컴포넌트 local 변환 목록이고 번호는 배열 번호다.
// 인스턴스마다 custom float을 numCustomDataFloats개 둔다.
//
// 범위: 데이터·API·bounds·알림·인스턴스 겹침 질의(CM6a1), 안정 id(CM6a2), 인스턴스마다
// body(CM6a3 — 43.10절, PhysicsModule 13.3절), 그리기(CM6a4 — 43.12절, 렌더러 55장)다. 인스턴스가
// 0개면 장면에 넣지 않는다.
// 컴포넌트 자기 body는 없다: 컴포넌트 단위 body 값 setter는 값만 담고(다음에 만드는 인스턴스
// body가 쓴다), 힘·속도 같은 물리 동작은 무동작이다(UE 값 틀 BodyInstance와 같다).
//
// 규약:
// - 번호는 지우기로 바뀐다. 오래 쥘 때는 안정 id(GetInstanceId)를 쓴다(43.11절).
// - 번호는 0부터다. 범위 밖·잘못된 인자는 InvalidArgument이고 바뀌지 않는다(ERD151).
// - 할당 실패는 OutOfMemory이고 바뀌지 않는다(배열 용량과 통지 버퍼를 먼저 확보한다).
// - worldSpace 인자가 참이면 월드 변환으로 받고 컴포넌트 기준으로 바꿔 저장한다(UE
//   GetRelativeTransform — shear는 버린다).
// - 변경마다 인스턴스 번호 알림(InstanceIndexListener)을 단계별로 보낸다(43.5절). 알림 안에서
//   인스턴스를 바꾸면 Fatal이다.
// - 인스턴스 필드를 경로·편집으로 바꾸면(setter) 불변식을 맞추고 Reset을 보낸다. 저장 데이터는 등록
//   때 맞춘다.
//
// 사용 예:
//   auto trees = world.AddComponent<InstancedStaticMeshComponent>(actor);
//   world.With<InstancedStaticMeshComponent>(trees.Value(),
//                                            [&](InstancedStaticMeshComponent& ism) noexcept {
//       auto first = ism.AddInstance(Transform(Quatd::Identity(), Vec3d(0.0, 300.0, 0.0),
//                                              Vec3d::One()));            // 3 m 옆
//       return first ? ism.SetNumCustomDataFloats(1) : Result<void>::Failure(first.Error());
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Instanced Static Mesh", Category = "Rendering")
class ROCKS_WORLDINTEGRATION_API InstancedStaticMeshComponent : public StaticMeshComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit InstancedStaticMeshComponent(Allocator& allocator) noexcept;

    // Destroyed를 보내고 구독을 비운다(UE BeginDestroy — :5553).
    void OnDestroy(EndPlayReason reason) noexcept override;

    // --- 인스턴스 ---

    int32 GetInstanceCount() const noexcept {
        return static_cast<int32>(perInstanceSmData_.Size());
    }

    bool IsValidInstance(int32 index) const noexcept {
        return index >= 0 && static_cast<usize>(index) < perInstanceSmData_.Size();
    }

    const Array<InstancedStaticMeshInstanceData>& PerInstanceSmData() const noexcept {
        return perInstanceSmData_;
    }

    // 인스턴스 scale의 절댓값 가운데 가장 큰 축이다(컴포넌트 scale은 들지 않는다). 인스턴스가
    // 없으면 0이다. 인스턴스가 바뀐 뒤 처음 부를 때만 모두 훑는다. 텍스처 스트리밍이 쓴다
    // (Docs/Design/TextureStreaming 5.7.4절).
    float LargestInstanceScale() const noexcept;

    // 인스턴스의 수나 변환이 바뀔 때마다 커지는 수다. 저장하지 않으며 0이 아니다.
    uint64 InstancesRevision() const noexcept {
        return instancesRevision_;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 인스턴스의 수와 컴포넌트 공간 변환의 해시다(PlacementHasher, 배열 순서). 구운 조명이 지금
    // 인스턴스와 맞는지 견주는 데 쓴다(Docs/Design/Ignis 14.8.12절). 바뀐 뒤 처음 부를 때만 모두
    // 훑으므로, 끌고 있는 동안에는 InstancesRevision이 멎기를 기다렸다 부른다.
    ContentHash InstancesHash() const noexcept;
#endif

    // 이 인스턴스들을 구운 조명에서 찾을 자리다. 다른 컴포넌트가 저장한 인스턴스를 그리는 쪽이
    // 인스턴스를 넣거나 바꾼 뒤마다 쓴다. 쓰면 그때의 인스턴스를 구운 것과 같다고 보고
    // HasUnbakedInstances가 거짓이 된다.
    void SetBakedOrigin(const BakedInstanceOrigin& origin) noexcept;

    const BakedInstanceOrigin& BakedOrigin() const noexcept {
        return bakedOrigin_;
    }

    // 게임이 실행 중에 인스턴스를 더하거나 옮겼는지다. 그런 것은 구운 그림자에 없으므로 컴포넌트
    // 전체를 굽지 않은 것으로 그린다. 없앤 것은 세지 않는다. 편집 World에서는 늘 거짓이다.
    bool HasUnbakedInstances() const noexcept {
        return hasUnbakedInstances_;
    }

    // 구운 조명의 답이 달라질 수 있을 때마다(인스턴스의 수·변환, BakedOrigin) 커지는 수다. 0이
    // 아니다.
    uint64 BakedPlacementRevision() const noexcept {
        return instancesRevision_ + bakedOriginRevision_;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 구운 항목의 지문과 견줄 해시다: BakedOrigin이 있으면 그 placedHash, 게임이 인스턴스를 없앤
    // 뒤면 없애기 전의 것, 아니면 InstancesHash다.
    ContentHash BakedPlacementHash() const noexcept;
#endif

    // 끝에 하나 더하고 번호를 돌려준다(UE AddInstance — ISM.cpp:3627). custom data는 0으로 붙인다.
    // 통지 Added 하나. 오류: 무효 변환(비유한·정규화 안 된 회전), 알림 중, 할당 실패.
    Result<int32> AddInstance(const Transform& transform, bool worldSpace = false) noexcept;

    // 순서대로 더한다(UE AddInstances — :3697). 용량을 먼저 다 확보하고, 통지는 인스턴스마다
    // Added 하나씩이다. indices가 있으면 새 번호를 뒤에 붙인다(용량도 먼저 확보한다). 하나라도
    // 무효 변환이면 아무것도 더하지 않는다.
    Result<void> AddInstances(Span<const Transform> transforms, bool worldSpace = false,
                              Array<int32>* indices = nullptr) noexcept;

    // 인스턴스 count개를 담을 용량을 확보한다(UE PreAllocateInstancesMemory — custom data·통지
    // 버퍼 포함). 오류: 음수, 할당 실패.
    Result<void> ReserveInstances(int32 count) noexcept;

    // 하나 지운다(UE RemoveInstance — :4006). supportRemoveAtSwap이면 끝 인스턴스를 그 자리로
    // 옮기고, 아니면 뒤를 당긴다. 통지 Removed 뒤 Relocated(옮긴 인스턴스마다).
    Result<void> RemoveInstance(int32 index) noexcept;

    // 여럿 지운다(UE RemoveInstances — :4172). 큰 번호부터 하나씩 지우고 지우기마다 통지한다.
    // 오류: 빈 목록, 범위 밖·중복이 하나라도 있음(아무것도 지우지 않는다 — ERD157).
    Result<void> RemoveInstances(Span<const int32> indices) noexcept;

    // 모두 지운다(UE ClearInstances — :4800). 빈 상태에서도 Cleared(−1)을 보낸다.
    Result<void> ClearInstances() noexcept;

    // 인스턴스 전체를 바꾼다(UE AcceptPrebuiltTree에 대응 — 43.12절). instances의 배열을 옮겨
    // 담는다(그 뒤로 이 컴포넌트의 배열은 instances의 allocator를 쓴다 —
    // InstancedStaticMeshInstances 참고). 게임 스레드의 일이 인스턴스 수에 비례하지 않으려면
    // 충돌이 꺼져 있고, 워커가 EffectiveRandomSeed와 지금 메시의 bounds로 Prepare를 불렀어야 한다.
    // 앞의 id는 모두 무효다. 통지는 Reset 하나다. 오류: 파생 상태의 할당 실패(바뀌지 않고
    // instances도 그대로다).
    //
    // 사용 예는 InstancedStaticMeshInstances를 본다.
    Result<void> SetInstances(InstancedStaticMeshInstances&& instances) noexcept;

    // index 번 인스턴스 변환이다(UE GetInstanceTransform — :4209).
    Result<Transform> GetInstanceTransform(int32 index, bool worldSpace = false) const noexcept;

    // index 번 인스턴스 변환을 바꾼다(UE UpdateInstanceTransform — :4317). 통지 TransformChanged.
    Result<void> UpdateInstanceTransform(int32 index, const Transform& transform,
                                         bool worldSpace = false,
                                         TeleportMode teleport = TeleportMode::None) noexcept;

    // [start, start + n)의 변환을 바꾼다(UE BatchUpdateInstancesTransforms — :4469). 범위가 모두
    // 안이어야 한다. 통지는 TransformChanged 항목 n개 한 묶음이다.
    Result<void>
    BatchUpdateInstancesTransforms(int32 start, Span<const Transform> transforms,
                                   bool worldSpace = false,
                                   TeleportMode teleport = TeleportMode::None) noexcept;

    // [start, start + count)를 같은 변환으로 바꾼다(UE BatchUpdateInstancesTransform).
    Result<void> BatchUpdateInstancesTransform(int32 start, int32 count, const Transform& transform,
                                               bool worldSpace = false,
                                               TeleportMode teleport = TeleportMode::None) noexcept;

    // 참이면 지우기가 끝 인스턴스를 빈 자리로 옮긴다(UE bSupportRemoveAtSwap — 저장하지 않는다).
    bool SupportsRemoveAtSwap() const noexcept {
        return supportRemoveAtSwap_;
    }

    // 알림 안에서 부르면 Fatal이다(진행 중인 여럿 지우기의 통지 칸·뜻이 바뀐다 — ERD153).
    void SetSupportRemoveAtSwap(bool support) noexcept;

    // --- 안정 id(43.11절) ---

    // index 번 인스턴스의 id다(UE IndexToId). 인스턴스를 지우거나 전체를 다시 만들 때까지(비우기,
    // 필드 setter) 유효하다. 오류: 범위 밖 InvalidArgument.
    Result<PrimitiveInstanceId> GetInstanceId(int32 index) const noexcept;

    // id의 지금 번호다(UE IdToIndex). 오류: 빈 id와 무효가 된 id StaleHandle.
    Result<int32> FindInstance(PrimitiveInstanceId id) const noexcept;

    // 번호 API와 같은 동작을 id로 한다(UE RemoveInstancesById·UpdateInstanceTransformById·
    // SetCustomDataById·SetCustomDataValueById). 오류: 무효인 id StaleHandle, 나머지는 번호 API와
    // 같다. RemoveInstancesById는 하나라도 무효이거나 겹치면 아무것도 지우지 않는다.
    Result<void> RemoveInstancesById(Span<const PrimitiveInstanceId> ids) noexcept;
    Result<void> UpdateInstanceTransformById(PrimitiveInstanceId id, const Transform& transform,
                                             bool worldSpace = false,
                                             TeleportMode teleport = TeleportMode::None) noexcept;
    Result<void> SetCustomDataById(PrimitiveInstanceId id, Span<const float> values) noexcept;
    Result<void> SetCustomDataValueById(PrimitiveInstanceId id, int32 dataIndex,
                                        float value) noexcept;

    // --- custom data ---

    int32 NumCustomDataFloats() const noexcept {
        return numCustomDataFloats_;
    }

    // 인스턴스 순서대로 이어 붙인 custom data다(길이 = 인스턴스 수 × NumCustomDataFloats).
    const Array<float>& PerInstanceSmCustomData() const noexcept {
        return perInstanceSmCustomData_;
    }

    // 인스턴스마다 준 random이다(InstancedStaticMeshInstances::SetRandoms, 43.12절). 비었으면
    // seed와 번호로 정해진다. 저장하지 않고 복사하지 않는다.
    Span<const float> PerInstanceRandoms() const noexcept {
        return perInstanceRandoms_.View();
    }

    // 인스턴스마다의 custom float 수를 정한다(UE SetNumCustomDataFloats — :3987). 같은 값이면
    // 데이터를 그대로 둔다. 바뀌면 인스턴스 수 × count개의 0으로 다시 만든다(옛 값은 버린다).
    // 오류: 음수(ERD158), 할당 실패.
    Result<void> SetNumCustomDataFloats(int32 count) noexcept;

    // 값 하나를 쓴다(UE SetCustomDataValue — :3902). 오류: 번호 범위 밖, 비유한 값(ERD159).
    Result<void> SetCustomDataValue(int32 instance, int32 dataIndex, float value) noexcept;

    // 앞 min(n, NumCustomDataFloats)개를 쓴다(UE SetCustomData — :3922). custom float이 없으면 쓸
    // 것이 없어 통지 없이 성공이다. 오류: 빈 입력, 번호 범위
    // 밖, 비유한 값.
    Result<void> SetCustomData(int32 instance, Span<const float> values) noexcept;

    // [first, last](양 끝 포함) 인스턴스의 값을 한 번에 쓴다(UE SetCustomData(start, end, floats) —
    // :3947). 길이 = (last − first + 1) × NumCustomDataFloats여야 한다.
    Result<void> SetCustomDataRange(int32 firstInstance, int32 lastInstance,
                                    Span<const float> values) noexcept;

    Result<float> CustomDataValue(int32 instance, int32 dataIndex) const noexcept;
    Result<Span<const float>> CustomData(int32 instance) const noexcept;

    // --- 그리기 설정 ---

    int32 InstancingRandomSeed() const noexcept {
        return instancingRandomSeed_;
    }

    // PerInstanceRandom의 seed를 정한다. 0이면 컴포넌트마다 정해진 값을 쓴다(EffectiveRandomSeed).
    void SetInstancingRandomSeed(int32 seed) noexcept;

    // 그리기가 쓰는 seed다. 필드가 0이 아니면 그 값이고, 0이면 소유 Actor의 영속 id와 컴포넌트
    // 이름에서 구한다(UE InitializeInstancingRandomSeed — ERD234). 필드는 바꾸지 않는다. 저장한
    // 레벨은 다시 열어도 같다. 게임 중에 만든 Actor는 영속 id가 실행마다 달라 값도 다르다: 같은
    // 값이 필요하면 seed를 정한다.
    int32 EffectiveRandomSeed() const noexcept;

    float InstanceLodDistanceScale() const noexcept {
        return instanceLodDistanceScale_;
    }

    // LOD 거리 배율이다(UE SetLODDistanceScale — :5562). 오류: 비유한.
    Result<void> SetLodDistanceScale(float scale) noexcept;

    int32 InstanceMinDrawDistance() const noexcept {
        return instanceMinDrawDistance_;
    }

    void SetInstanceMinDrawDistance(int32 distance) noexcept;

    int32 InstanceStartCullDistance() const noexcept {
        return instanceStartCullDistance_;
    }

    int32 InstanceEndCullDistance() const noexcept {
        return instanceEndCullDistance_;
    }

    // fade 시작·끝 거리를 정한다(UE SetCullDistances — :4869, cm, 0 = 끄기, 검증 없음).
    void SetCullDistances(int32 start, int32 end) noexcept;

    bool UsesGpuLodSelection() const noexcept {
        return useGpuLodSelection_;
    }

    void SetUseGpuLodSelection(bool use) noexcept {
        ChangeField(&InstancedStaticMeshComponent::AssignUseGpuLodSelection, use);
    }

    bool DisablesCollision() const noexcept {
        return disableCollision_;
    }

    // 참이면 물리 상태를 만들지 않는다(UE bDisableCollision — ISM.cpp:4733). 값이 바뀌고 등록돼
    // 있으면 물리 상태를 다시 만든다(UE PostEditChange → RecreatePhysicsState — ERD165).
    //
    // 사용 예:
    //   if (auto set = ism.SetDisableCollision(true); !set) { ... }   // 인스턴스 body가 없어진다
    //
    // 오류: 다시 만들기 오류(값은 바뀐 채다 — ERD25).
    Result<void> SetDisableCollision(bool disable) noexcept;

    // 인스턴스 body다(UE GetBodyInstance(…, Index) — PhysicsModule 13.3절 6). 범위 밖·빈
    // 자리(scale이 거의 0·형상 없음)·물리 상태 없음은 null handle이다. body는 시뮬레이션하지
    // 않는다(Movable이면 Kinematic, 아니면 Static).
    PhysicsBodyHandle GetInstanceBodyHandle(int32 instance) const noexcept;

    // --- navigation(Docs/Design/Navigation 13.2절) ---

    // 인스턴스가 하나라도 있고 disableCollision이 거짓이어야 기반 규칙을 본다. 형상 내보내기 값이
    // Always면 disableCollision을 보지 않는다.
    bool IsNavigationRelevant() const noexcept override;

    // 메시 충돌 형상을 인스턴스마다 놓는다.
    bool HasNavigationInstances() const noexcept override {
        return true;
    }

    // 인스턴스 월드 transform을 번호 차례로 out 끝에 더한다. 월드 scale이 거의 0인 빈 자리는 뺀다
    // (인스턴스 body와 같은 규칙). 오류: 할당 실패.
    Result<void> AppendNavigationInstances(Array<Transform>& out) const noexcept override;

    // --- 렌더러에 보낼 변경(43.12절 — RenderSceneSubsystem만 부른다) ---

    // 변경 모으기를 시작한다. 첫 Build가 모든 인스턴스를 싣는다.
    void StartRenderChanges() noexcept;
    // 그만두고 모은 변경의 메모리를 놓는다. 아직 보내지 않은 미리 만든 배열(SetInstances)은 다음
    // Start가 쓰게 남는다.
    void StopRenderChanges() noexcept;
    // 모은 변경을 out에 싣는다(out.id는 부른 쪽이 채운다). 보낼 것이 없으면 거짓이다. 오류: 할당
    // 실패(모은 것은 그대로다).
    Result<bool> BuildRenderChanges(FrameArena& arena,
                                    render::RenderInstanceGroupUpdate& out) noexcept;
    // 실은 것을 렌더러가 받아들였는지 알린다. 받아들이지 않았으면 다음 Build가 다시 싣는다.
    void CommitRenderChanges(bool accepted) noexcept;
    // 값에 들어가는 LOD 설정이 바뀌었다. 다음 Build가 값을 싣는다.
    void NoteLodSettingsChanged() noexcept;

    // --- 겹침 질의(43.6절) ---

    // 메시 확장 bounds 구가 구와 겹치는 인스턴스 번호를 오름차순으로 out에 넣는다(UE
    // GetInstancesOverlappingSphere — :4683, 허용 오차 1e-4). 메시 로드 정보가 없으면 out을 비우고
    // 성공이다. 오류: 음수·비유한 반지름, 비유한 중심, 할당 실패.
    Result<void> GetInstancesOverlappingSphere(const Vec3d& center, double radius,
                                               Array<int32>& out,
                                               bool sphereInWorldSpace = true) const noexcept;

    // 메시 확장 bounds 상자가 상자와 겹치는(경계 포함) 인스턴스 번호다(UE
    // GetInstancesOverlappingBox — :4709). 오류: 뒤집힌 상자(min > max), 비유한 값, 할당 실패.
    Result<void> GetInstancesOverlappingBox(const Box<double>& box, Array<int32>& out,
                                            bool boxInWorldSpace = true) const noexcept;

    // --- 알림(43.5절) ---

    // 구독을 붙인다. listener는 해지하거나 컴포넌트가 사라질 때까지 살아 있어야 한다. 알림 중에
    // 붙이면 다음 알림부터 받는다. 오류: 할당 실패.
    Result<InstanceIndexListenerHandle>
    AddInstanceIndexListener(InstanceIndexListener& listener) noexcept;

    // 구독을 뗀다(알림 중이면 같은 알림의 남은 차례에서도 부르지 않는다). 오류: 없는 handle
    // (InvalidArgument).
    Result<void> RemoveInstanceIndexListener(InstanceIndexListenerHandle handle) noexcept;

protected:
    // 인스턴스마다 bounds를 합친다(UE CalcBounds·CalcBoundsImpl — :3057·:3133). 인스턴스가 없으면
    // 그 위치의 점이다.
    ComponentBounds CalcMeshBounds(const Transform& world,
                                   const ComponentBounds& mesh) const noexcept override;

    // 지역 bounds 하나로 옮기지 않는다(인스턴스마다 합친다 — CalcBounds).
    bool TryLocalMeshBounds(const ComponentBounds&, ComponentBounds&) const noexcept override {
        return false;
    }

    // 렌더 상태는 인스턴스가 있을 때만 만든다(43.12절). 물리 상태는 PhysicsModule 13.3절 1
    // 조건이다(형상이 비어도, 인스턴스가 0개여도 만든다).
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    // 물리 상태는 인스턴스 body들이다(기반 자기 body·자동 weld 없음 — 13.3절 2).
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
    // 컴포넌트 질의는 인스턴스 body마다다(null 칸은 건너뛴다 — 13.3절 6).
    bool QueryBodies(Span<const PhysicsBodyHandle>& out) const noexcept override;
    // 인스턴스 body와 마지막으로 맞춘 컴포넌트 월드 위치·회전이다(만들기·재구성·컴포넌트 이동 —
    // PhysicsModule 11.3.3절).
    void BodyReferencePose(Vec3d& location, Quatd& rotation) const noexcept override;
    // 충돌·재질 값을 모든 인스턴스 body에 넣는다(13.3절 7, ERD166).
    void PushBodyCollision() noexcept override;
    void PushTriangleMaterials() noexcept override;
    void OnBodyMaterialRefreshed() noexcept override;
    void OnBodyContactMaterialRefreshed() noexcept override;
    // weld하지 않는다(컴포넌트마다 처음 한 번 Warning — 43.10절).
    bool AllowsWeldToParent() noexcept override;
    // 컴포넌트 월드 변환이 바뀌면 AllTransformsChanged를 보낸다(teleport는 이동 방식, 인스턴스가
    // 없으면 보내지 않는다). 알림 안에서 컴포넌트를 옮겨도 된다(인스턴스 변경이 아니다).
    void OnTransformUpdated() noexcept override;
    // LOD를 정하는 필드는 렌더러가 고르는 방법(LodSelection)도 바꾼다.
    void MarkRenderPrimitiveLodDirty() noexcept override;
    // 저장 데이터를 맞춘다(43.2절 — 등록 때). 기반 등록이 먼저다.
    Result<void> OnRegister() noexcept override;

    // 내부 hook(구독자보다 먼저 같은 단계 안에서 부른다 — 43.5절). 물리(CM6a3)·렌더(CM6a4) 상태가
    // 번호·변환 변경을 받는다.
    virtual void OnInstancesChanged(Span<const InstanceIndexUpdate>) noexcept {
    }

    // custom data 값이 바뀌었다(렌더 상태만 쓴다 — UE CustomDataChanged).
    virtual void OnInstanceCustomDataChanged(int32, int32) noexcept {
    }

    // custom data 개수가 바뀌었다(UE NumCustomDataChanged).
    virtual void OnInstanceCustomDataLayoutChanged() noexcept {
    }

    // API 밖 필드 변경 뒤 전체를 다시 만든다(43.2절). 같은 맞추기의 구독자 Reset보다 먼저다.
    virtual void OnInstancesRebuilt() noexcept {
    }

    // 인스턴스 수를 늘리는 API가 데이터를 바꾸기 전에 늘어난 수로 부른다(43.5절 — 파생 상태가
    // 용량을 잡아 OnInstancesChanged 안에서 실패하지 않게). 실패하면 그 오류로 아무것도 바꾸지
    // 않는다.
    virtual Result<void> ReserveInstanceStates(int32) noexcept {
        return Result<void>::Success();
    }

private:
    struct ListenerEntry {
        InstanceIndexListener* listener = nullptr;
        uint32 id = 0;
    };

    // 필드 setter의 맞추기다(43.2절 — 생성 setter의 Apply).
    void OnInstanceDataAssigned() noexcept;
    void OnNumCustomDataFloatsAssigned() noexcept;
    void OnCustomDataAssigned() noexcept;
    // custom data 길이를 불변식에 맞추고(warn이면 어긋날 때 Warning) 잘못된 변환을 항등으로 둔 뒤
    // bounds·내부 hook(layoutChanged면 custom data 개수 hook 먼저)·Reset을 보낸다. 할당 실패면
    // Error 뒤 인스턴스·custom data를 비운다.
    void ReconcileInstanceFields(bool warnOnMismatch, bool layoutChanged) noexcept;
    // 편집기 원소 편집이면(BeforeEdit가 둔 번호) custom data 묶음을 그 번호에 넣거나 지운다(43.2절
    // — ERD162). 맞췄으면 참이다. 둔 번호는 지운다.
    bool ApplyElementEdit() noexcept;
    // 저장 데이터에 API 검증을 통과하지 못하는 변환이 있는지다(ERD163).
    bool HasInvalidInstanceTransform() const noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 편집 hook이다(ChangeNotification CN-D17·CN-D31 — 43.2절): 인스턴스 배열 원소 편집의 번호를
    // Apply에 넘기고, 인스턴스·custom data 개수 편집은 custom data를 동반 필드로 알린다(undo가 함께
    // 되돌린다). 실패하지 않는다(동반 필드 할당 실패는 그 오류).
    Result<void> BeforeEdit(const EditChange& change) noexcept;
    void AfterEdit(const EditChange& change) noexcept;
    Result<void> CollectEditCompanions(EditCompanions& out) const noexcept;
#endif

    // 필드 직접 변경의 Apply다(값만 다시 보낸다 — 렌더 상태를 다시 만들지 않는다).
    void OnRandomSeedAssigned() noexcept;
    void OnGroupValuesAssigned() noexcept;
    // 렌더러가 LOD를 고르는 방법이다(Renderer 55.6절).
    render::RenderInstanceLodSelection LodSelection() const noexcept;
    // 인스턴스 전체를 바꾼 뒤의 통지다: 변경 모으기, custom data 개수 hook(layoutChanged),
    // body, OnInstancesRebuilt, Reset 순서다. prepared는 워커가 만든 렌더 배열이다(없으면 빈
    // 포인터).
    void NotifyRebuilt(bool layoutChanged,
                       const SharedPtr<const render::RenderInstancePayload>& prepared,
                       int32 preparedSeed) noexcept;
    // 번호 알림 묶음을 렌더러에 보낼 변경으로 적는다(내부 virtual hook보다 먼저).
    void SyncRenderChanges(Span<const InstanceIndexUpdate> updates) noexcept;
    // 이 알림으로 인스턴스가 0개가 되었거나 0개에서 늘었으면 렌더 상태를 없애거나 만든다.
    void SyncRenderState(Span<const InstanceIndexUpdate> updates) noexcept;
    // 인스턴스를 total개로 늘리기 전에 변경을 적을 자리를 잡는다.
    Result<void> ReserveRenderChanges(usize total) noexcept;
    // 준 random이 있을 때만 일한다: total개를 담을 자리를 잡고, 더한 index번 인스턴스의 값을 seed와
    // 번호로 구해 붙인다.
    Result<void> ReserveRandoms(usize total) noexcept;
    void AddRandom(usize index) noexcept;
    // [first, first + count)의 custom data가 바뀐 것을 적는다.
    void NoteCustomData(int32 first, int32 count) noexcept;

    // 알림 중 변경을 막는다(Fatal — ERD153).
    void CheckNotNotifying() const noexcept;
    // 저장 데이터가 setter를 거치지 않고 들어와 인스턴스 수가 다르면 id 테이블을 새로 만들고, 렌더
    // 변경에도 모두 다시 만든 것으로 적는다.
    InstanceIdTable& MatchedIds() const noexcept;

    // 모든 변경 API의 공통 검사·확보다: 알림 중 Fatal, 통지 버퍼 updates개 확보.
    Result<void> ReserveUpdates(usize updates) noexcept;
    // 지금 통지 버퍼의 항목을 내부 hook과 구독자에게 보내고 비운다.
    void Dispatch() noexcept;
    // updates를 내부 hook과 구독자에게 보낸다(중첩 가능 — 목록 정리는 가장 바깥이 끝난 뒤).
    void Deliver(Span<const InstanceIndexUpdate> updates) noexcept;
    // 항목 하나를 버퍼에 붙인다(용량은 미리 확보했다).
    void Push(InstanceIndexUpdateType type, int32 index, int32 oldIndex = -1,
              TeleportMode teleport = TeleportMode::None,
              PrimitiveInstanceId instanceId = {}) noexcept;

    // --- navigation 알림(InstancedStaticMeshNavigation.cpp, Docs/Design/Navigation 13.3절) ---

    // 바뀐 자리를 count개까지 적을 준비를 한다. 데이터를 고치기 전에 부른다. 오류: 할당 실패.
    Result<void> ReserveNavigationChanges(usize count) noexcept;
    // 인스턴스의 지금 월드 transform을 적는다. 옮기기는 고치기 앞뒤에 한 번씩 부른다.
    void NoteNavigationChange(int32 index) noexcept;
    // 적은 것을 navigation system에 보내고 비운다.
    void SendNavigationChanges() noexcept;

    // 월드 ↔ 컴포넌트 변환이다(UE GetComponentTransform — 회전·위치·scale 성분, shear 없음).
    Transform3d ComponentToWorld() const noexcept;
    Transform ToLocal(const Transform& transform, bool worldSpace) const noexcept;
    // 지우기 하나(통지 버퍼를 채우고 보낸다 — 용량은 확보했다).
    void RemoveOne(int32 index) noexcept;
    // 지우기 하나에 필요한 통지 칸 수다.
    usize RemoveUpdateCount(int32 index) const noexcept;
    // custom data 범위 검사다.
    bool IsValidCustomDataIndex(int32 instance, int32 dataIndex) const noexcept;
    // 인스턴스 변경 뒤의 공통 처리(bounds 무효화).
    void OnInstanceGeometryChanged() noexcept;
    // 게임이 실행되는 World인가다(편집 World와 실행하지 않는 World가 아니다).
    bool IsInPlayWorld() const noexcept;
    // 인스턴스를 더하거나 옮기는 함수가 부른다.
    void NoteInstancesPlaced() noexcept;
    // 인스턴스를 없애기 직전에 부른다.
    void NoteInstancesRemoving() noexcept;

    // --- 인스턴스 body(43.10절 — InstancedStaticMeshPhysics.cpp) ---

    // disableCollision 경로 쓰기의 Apply다(물리 상태 다시 만들기 — 실패는 기반 Warning).
    void OnDisableCollisionAssigned() noexcept;
    // disableCollision이 바뀐 뒤 겹침·navigation을 맞춘다(기반 UpdateBodyCollision과 같다).
    void OnDisableCollisionChanged() noexcept;
    // 물리 상태가 있으면 body 칸 배열을 count개로 확보한다(늘리는 API가 데이터를 바꾸기 전에).
    Result<void> ReserveInstanceBodies(int32 count) noexcept;
    // 공유 값(형상·삼각형 재질·재질)을 만들고 모든 인스턴스 body를 만든다. 실패하면 body가 없다.
    Result<void> CreateInstanceBodies() noexcept;
    // 모든 인스턴스 body를 지우고 공유 값을 비운다.
    void DestroyInstanceBodies() noexcept;
    // 번호 알림 묶음을 body에 반영한다(내부 virtual hook보다 먼저 — ERD164).
    void SyncInstanceBodies(Span<const InstanceIndexUpdate> updates) noexcept;
    // 필드 직접 변경 뒤 body를 다시 만든다(실패는 Warning 뒤 모든 칸 빈 자리 — 13.3절 4).
    void RebuildInstanceBodies() noexcept;
    // 인스턴스 index의 월드 transform이다(UE FTransform(local) * GetComponentTransform()).
    Transform InstanceWorldTransform(int32 index) const noexcept;
    // 칸 index를 지금 인스턴스 변환에 맞춘다(빈 자리면 body를 지우고, body가 있으면 옮기고, 없으면
    // 만든다 — UE UpdateTransform).
    void UpdateInstanceBody(PhysicsScene& scene, int32 index, TeleportMode teleport) noexcept;
    // 인스턴스 index의 body를 만든다(빈 자리면 null handle). 실패는 Warning 뒤 null handle이다.
    PhysicsBodyHandle CreateInstanceBody(PhysicsScene& scene, int32 index) noexcept;
    // body 만들기 값이다(bodyIndex·transform만 칸마다 다르다).
    BodyCreateDesc InstanceBodyDesc(const ResolvedCollision& collision,
                                    bool startAwake) const noexcept;
    // 시작 잠듦 값이다(기반 CreateOwnBody와 같다).
    bool InstanceBodiesStartAwake() const noexcept;
    // 컴포넌트 질의 기준 자세를 지금 컴포넌트 자세로 둔다(13.3절 6 — body와 맞춘 때).
    void RecordBodyReferencePose() noexcept;

    ROCKS_PROPERTY(ReadOnly, Name = "perInstanceSmData", Edit, Category = "Instances", Packed,
                   MaxElements = 16777216, Apply = "OnInstanceDataAssigned",
                   DisplayName = "Instances", Help = "Instances of the mesh, in component space.")
    Array<InstancedStaticMeshInstanceData> perInstanceSmData_;
    ROCKS_SETTER(AssignPerInstanceSmData, perInstanceSmData_)
    ROCKS_PROPERTY(ReadOnly, Name = "numCustomDataFloats", Edit, Category = "Instances", Min = 0,
                   Apply = "OnNumCustomDataFloatsAssigned",
                   Help = "Number of custom float values per instance.")
    int32 numCustomDataFloats_ = 0;
    ROCKS_SETTER(AssignNumCustomDataFloats, numCustomDataFloats_)
    ROCKS_PROPERTY(ReadOnly, Name = "perInstanceSmCustomData", Edit, Category = "Instances",
                   MaxElements = 16777216, Apply = "OnCustomDataAssigned",
                   DisplayName = "Custom Data",
                   Help = "Custom values of all instances, one block per instance.")
    Array<float> perInstanceSmCustomData_;
    ROCKS_SETTER(AssignPerInstanceSmCustomData, perInstanceSmCustomData_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "instancingRandomSeed", Edit, Category = "Instances",
                   Apply = "OnRandomSeedAssigned",
                   Help = "Seed of the per instance random value. 0 derives a fixed seed from the "
                          "actor and the component.")
    int32 instancingRandomSeed_ = 0;
    ROCKS_SETTER(AssignInstancingRandomSeed, instancingRandomSeed_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnGroupValuesAssigned",
                   Name = "instanceLodDistanceScale", Edit, Advanced, Category = "LOD",
                   DisplayName = "Instance LOD Distance Scale",
                   Help = "Scale of the distance used to pick the LOD of instances.")
    float instanceLodDistanceScale_ = 1.0f;
    ROCKS_SETTER(AssignInstanceLodDistanceScale, instanceLodDistanceScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "instanceMinDrawDistance", Edit, Category = "Culling",
                   Units = "Centimeters", Apply = "OnGroupValuesAssigned",
                   Help = "Distance below which instances are not drawn. Zero means off.")
    int32 instanceMinDrawDistance_ = 0;
    ROCKS_SETTER(AssignInstanceMinDrawDistance, instanceMinDrawDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "instanceStartCullDistance", Edit, Category = "Culling",
                   Units = "Centimeters", Apply = "OnGroupValuesAssigned",
                   Help = "Distance where instances start to fade out. Zero means off.")
    int32 instanceStartCullDistance_ = 0;
    ROCKS_SETTER(AssignInstanceStartCullDistance, instanceStartCullDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "instanceEndCullDistance", Edit, Category = "Culling",
                   Units = "Centimeters", Apply = "OnGroupValuesAssigned",
                   Help = "Distance where instances are fully faded out. Zero means off.")
    int32 instanceEndCullDistance_ = 0;
    ROCKS_SETTER(AssignInstanceEndCullDistance, instanceEndCullDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnGroupValuesAssigned", Name = "useGpuLodSelection",
                   Edit, Advanced, Category = "LOD", DisplayName = "Use GPU LOD Selection")
    bool useGpuLodSelection_ = true;
    ROCKS_SETTER(AssignUseGpuLodSelection, useGpuLodSelection_)
    ROCKS_PROPERTY(ReadOnly, Name = "disableCollision", Edit, Category = "Collision",
                   Apply = "OnDisableCollisionAssigned",
                   Help = "Do not create collision for the instances.")
    bool disableCollision_ = false;
    ROCKS_SETTER(AssignDisableCollision, disableCollision_)

    ROCKS_NATIVE() bool supportRemoveAtSwap_ = false;
    // 인스턴스마다 준 random이다. 비었거나 길이가 인스턴스 수와 같다.
    ROCKS_NATIVE() Array<float> perInstanceRandoms_;
    // 편집기 원소 편집의 종류와 번호다(BeforeEdit가 두고 Apply가 쓴다 — 저장하지 않는다. native
    // 멤버는 조건부 블록에 둘 수 없어 모든 빌드에 있다).
    ROCKS_NATIVE() EditChangeKind pendingElementKind_ = EditChangeKind::General;
    ROCKS_NATIVE() uint32 pendingElementIndex_ = NoEditElement;
    // 통지 버퍼와 구독 목록(43.5절).
    ROCKS_NATIVE() Array<InstanceIndexUpdate> updates_;
    // navigation에 알릴 바뀐 인스턴스의 앞·뒤 월드 transform이다(변경 API 하나 동안).
    ROCKS_NATIVE() Array<Transform> navigationChanges_;
    ROCKS_NATIVE() bool notesNavigationChanges_ = false;
    // 번호와 안정 id의 테이블이다(43.11절). 저장 데이터를 읽은 뒤 처음 쓸 때 수를 맞춘다.
    ROCKS_NATIVE() mutable InstanceIdTable ids_;
    // 렌더러에 아직 보내지 않은 변경이다(43.12절). mutable인 까닭은 ids_와 같다(MatchedIds).
    ROCKS_NATIVE() mutable InstancedRenderChanges renderChanges_;
    // SetInstances에 온, 워커가 미리 합친 컴포넌트 공간 bounds와 그때의 메시 bounds다. 인스턴스가
    // 바뀌면 버린다.
    ROCKS_NATIVE() bool hasPreparedBounds_ = false;
    ROCKS_NATIVE() ComponentBounds preparedMeshBounds_;
    ROCKS_NATIVE() ComponentBounds preparedLocalBounds_;
    // LargestInstanceScale의 결과다. 음수면 다시 구한다.
    ROCKS_NATIVE() mutable float largestInstanceScale_ = -1.0f;
    ROCKS_NATIVE() uint64 instancesRevision_ = 1;
    // InstancesHash의 결과와 그때의 판이다.
    ROCKS_NATIVE() mutable uint64 instancesHashRevision_ = 0;
    ROCKS_NATIVE() mutable ContentHash instancesHash_;
    ROCKS_NATIVE() BakedInstanceOrigin bakedOrigin_;
    ROCKS_NATIVE() uint64 bakedOriginRevision_ = 0;
    ROCKS_NATIVE() bool hasUnbakedInstances_ = false;
    // 게임이 처음 없애기 직전의 InstancesHash다. 에디터 데이터가 있는 빌드만 쓴다(native 멤버는
    // 조건부 블록에 둘 수 없어 모든 빌드에 있다).
    ROCKS_NATIVE() bool keepsPlayedHash_ = false;
    ROCKS_NATIVE() ContentHash playedHash_;
    ROCKS_NATIVE() Array<ListenerEntry> listeners_;
    ROCKS_NATIVE() uint32 nextListenerId_ = 1;
    // 알림 깊이다(0이 아니면 인스턴스 변경은 Fatal).
    ROCKS_NATIVE() uint32 notifyDepth_ = 0;
    // 알림 중 해지가 있었다(알림이 끝난 뒤 목록을 정리한다).
    ROCKS_NATIVE() bool listenersRemoved_ = false;
    // 인스턴스 body 칸이다(물리 상태가 있으면 길이 = 인스턴스 수, 빈 자리는 null — 43.10절).
    ROCKS_NATIVE() Array<PhysicsBodyHandle> instanceBodies_;
    // 상태가 있는 동안의 공유 형상·삼각형 재질 테이블과 장면에 넣은 body 재질이다.
    ROCKS_NATIVE() BodyGeometry instanceGeometry_;
    ROCKS_NATIVE() Array<BodyMaterial> instanceTriangleMaterials_;
    ROCKS_NATIVE() Array<SharedPtr<const TriangleMaterialMask>> instanceTriangleMasks_;
    ROCKS_NATIVE() BodyMaterial instanceSceneMaterial_;
    // body와 마지막으로 맞춘 컴포넌트 월드 위치·회전이다(BodyReferencePose).
    ROCKS_NATIVE() Vec3d bodyReferenceLocation_ = Vec3d::Zero();
    ROCKS_NATIVE() Quatd bodyReferenceRotation_ = Quatd::Identity();
    // 재구성이 칸조차 못 잡았다(다음 상태 만들기까지 body를 맞추지 않는다 — 43.10절).
    ROCKS_NATIVE() bool instanceBodiesLost_ = false;
    ROCKS_NATIVE() bool weldRejectReported_ = false;
};

} // namespace rocks
