#pragma once

#include <Base/Types.h>
#include <Collision/BodySettings.h>
#include <Collision/CollisionShape.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <World/Physics/BodyCreateDesc.h>
#include <World/Physics/BodyForce.h>
#include <World/Physics/BodyKinematics.h>
#include <World/Physics/BodyPointDistance.h>
#include <World/Physics/BodySettingsChange.h>
#include <World/Physics/BodyWeldDesc.h>
#include <Collision/ConstraintBreakSettings.h>
#include <Collision/ConstraintDrives.h>
#include <Collision/ConstraintLimits.h>
#include <World/Physics/ConstraintState.h>
#include <World/Physics/HeightfieldData.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/MtdResult.h>
#include <World/Physics/OverlapMode.h>
#include <World/Physics/OverlapResult.h>
#include <World/Physics/PhysicsBodyHandle.h>
#include <World/Physics/PhysicsConstraintDesc.h>
#include <World/Physics/PhysicsConstraintHandle.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/TeleportMode.h>
#include <World/Physics/TraceMode.h>
#include <World/Physics/TriangleMaterialMask.h>

namespace rocks {

// 물리 장면의 진단 수치다(PhysicsScene::Stats). 값은 호출 시점 스냅샷이다.
struct PhysicsSceneStats {
    // 장면에 있는 body 수와 그중 깨어 있는 body 수다.
    uint32 bodies = 0;
    uint32 activeBodies = 0;
    // 장면을 만든 뒤 진행한 step 수다.
    uint64 steps = 0;
    // 쓰는 충돌 응답 묶음 수다(같은 응답의 body가 공유 — 늘 있는 모두 Block 묶음 포함,
    // PhysicsModule 7.1.6절).
    uint32 responseSets = 0;
    // 장면이 나누는 hull·삼각형 메시 안쪽 형상 수다(쓰는 body가 있는 항목 — PhysicsModule
    // 7.1.30절).
    uint32 sharedShapes = 0;
};

// 물리 진행 전으로 미룬 kinematic 갱신 표시 하나다(PhysicsScene::MarkDeferredKinematicUpdate —
// UE FDeferredKinematicUpdateInfo, PhysicsModule 9.9.6절).
struct DeferredKinematicUpdate {
    // 표시한 컴포넌트다(반영 때 PrimitiveComponent::OnDeferredKinematicUpdate를 받는다).
    ObjectHandle component;
    // 합친 순간이동 종류다(None 뒤 TeleportPhysics는 올리고 ResetPhysics는 올리지 않는다).
    TeleportMode teleport = TeleportMode::None;
    // 합친 skinning 필요 여부다(OR).
    bool needsSkinning = false;
};

// World가 부르는 물리 장면 접점이다(Docs/Design/PhysicsModule 2.2절 — UE UWorld::GetPhysicsScene이
// 돌려주는 자리). World 모듈은 물리 엔진을 모르므로 이 추상 클래스만 알고, 구현은 Physics 모듈의
// Jolt 장면이다. 접점은 Physics 모듈의 PhysicsWorldSubsystem이 World 초기화 때 꽂고(World::
// SetPhysicsScene) 정리 때 뗀다. 장면이 없는 World(물리 없이 만든 시험·도구 World)에서
// World::GetPhysicsScene()은 nullptr이다.
//
// 함수는 구현하는 단계마다 더한다(PH1 Stats, PH2b body 수명·이동·운동 읽기, PH2d 운동 종류·필터·
// 형상 갱신, PH3b line trace — PhysicsModule 7.1.1·7.1.3·7.1.5·7.1.7절 PMD22). 질의는 World의
// WorldCollision.h 함수가 부른다. 공개 인자는 Rocks 단위(cm·kg·초)이고 결과는
// 값, 실패는 Result다.
//
// 사용 예:
//   if (PhysicsScene* scene = world.GetPhysicsScene()) {
//       PhysicsSceneStats stats = scene->Stats();
//   }
//
// 스레드: World의 게임 스레드에서만 부른다(PhysicsModule 3.2절).
class PhysicsScene {
public:
    virtual ~PhysicsScene() = default;

    // 장면의 body·step 수다.
    virtual PhysicsSceneStats Stats() const noexcept = 0;

    // body를 만들어 장면에 넣는다(2.3절 — PrimitiveComponent::CreateSystemState(Physics)가 부른다).
    // 오류: 형상 없음·잘못된 값(InvalidArgument), 장면 body 용량 초과(CapacityExceeded), 할당 실패.
    virtual Result<PhysicsBodyHandle> CreateBody(const BodyCreateDesc& desc) noexcept = 0;

    // body 여럿을 한 번에 만든다(PhysicsModule 13.2.2절 — UE FBodyInstance::InitStaticBodies, 많은
    // 인스턴스를 broadphase에 묶어 넣는다). 만든 직후의 handle 차례·세대·body 값·질의 결과 집합은
    // descs 차례로 CreateBody를 부른 것과 같다(그 뒤 step 결과의 bit 일치는 약속하지 않는다 —
    // broadphase 트리가 다르게 만들어진다). 같은 원인의 desc별 Warning은 묶음당 한 번이다.
    //
    // 사용 예:
    //   if (auto created = scene.CreateBodies(descs.View(), handles.View()); !created) { ... }
    //
    // 오류: out 크기가 descs와 다르면 InvalidArgument. desc 하나의 CreateBody 오류(값
    // InvalidArgument·용량 CapacityExceeded·할당 실패)면 그 오류다. 실패하면 장면은 호출 전과
    // 같고(칸·빈 칸 목록·세대 포함 — 다음 CreateBody의 handle도 같다) out은 그대로다. descs가 비면
    // 성공·무동작. descs와 그 desc가 가리키는 값은 호출 동안만 읽는다.
    virtual Result<void> CreateBodies(Span<const BodyCreateDesc> descs,
                                      Span<PhysicsBodyHandle> out) noexcept = 0;

    // 번호 body(BodyCreateDesc::bodyIndex ≥ 0 — 뼈 body·인스턴스 body)의 번호를 바꾼다(13.2.1절 —
    // UE ISM RemoveAt·RemoveAtSwap·Insert 뒤 InstanceBodyIndex 고치기). body는 다시 만들지 않는다
    // (접촉·잠듦·constraint 유지). 그 뒤의 hit item·myItem·overlap item이 새 번호다(이미 기록한
    // 접촉 hit는 기록 당시 번호다). 번호가 겹치는지는 보지 않는다(번호는 컴포넌트 몫이다).
    //
    // 사용 예(인스턴스 3을 지운 뒤 끝 인스턴스 9가 3으로 옮겨짐):
    //   if (auto set = scene.SetBodyIndex(instanceBodies[3], 3); !set) { ... }
    //
    // 오류: 없는 handle·옛 세대는 StaleHandle, 번호 body가 아니거나 index < 0이면 InvalidArgument.
    // 실패하면 바뀌지 않는다.
    virtual Result<void> SetBodyIndex(PhysicsBodyHandle body, int32 index) noexcept = 0;

    // body의 번호다(번호 body가 아니면 NoBodyIndex). overlap 결과의 body로 인스턴스 번호를 찾을 때
    // 쓴다(multiBodyOverlap이 꺼진 컴포넌트·overlapPerBody 질의는 item이 NoBodyIndex다).
    //
    // 오류: 없는 handle·옛 세대는 StaleHandle.
    virtual Result<int32> BodyIndex(PhysicsBodyHandle body) const noexcept = 0;

    // body를 장면에서 빼고 지운다. 없는 handle·옛 세대는 무시한다.
    virtual void DestroyBody(PhysicsBodyHandle body) noexcept = 0;

    // body를 월드 transform(cm)으로 옮긴다(3.3절). scale이 body의 지금 scale과 다르면 먼저 형상을
    // 새 scale로 다시 만든다(SetBodyGeometry와 같은 규칙 — 7.1.5절). 없는 handle·옛 세대·잘못된
    // transform은 무시한다.
    virtual void SetBodyTransform(PhysicsBodyHandle body, const Transform& worldTransform,
                                  TeleportMode mode) noexcept = 0;

    // 운동 종류를 Kinematic ↔ Dynamic으로 바꾼다(2.3.1절 simulatePhysics — 다시 만들지 않는다).
    // Kinematic이 되면 속도가 0이고(UE SetIsKinematic), Dynamic이 되면 wake일 때 깨운다(UE
    // startAwake). Static이 끼는 전환·같은 종류·없는 handle·옛 세대는 무시한다(Static ↔ Movable은
    // Mobility 변경이라 body를 다시 만든다).
    virtual void SetBodyMotion(PhysicsBodyHandle body, BodyMotion motion, bool wake) noexcept = 0;

    // 실효 충돌 값(object type·충돌 켬)으로 body 필터를 바꾼다(2.3.1절 — body·속도는 그대로).
    // NoCollision 경계를 넘는 변경은 body를 만들거나 지우는 쪽(컴포넌트)이 다룬다. 없는 handle·옛
    // 세대는 무시한다.
    virtual void SetBodyCollision(PhysicsBodyHandle body,
                                  const ResolvedCollision& collision) noexcept = 0;

    // 형상 값(scale 전 cm)을 바꾼다(2.3.1절 — body의 지금 scale로 형상을 다시 만들고 깨운다).
    // 질량은 body를 만들 때의 BodySettings::updateMassWhenScaleChanges가 참이면 새 형상으로 다시
    // 계산하고, 거짓이면 그대로 둔다(UE UpdateBodyScale). 오류: 없는 handle·옛 세대(StaleHandle),
    // 형상 없음·비유한 값(InvalidArgument — 이전 형상을 둔다), 할당 실패. geometry는 호출 동안만
    // 읽는다.
    virtual Result<void> SetBodyGeometry(PhysicsBodyHandle body,
                                         Span<const BodyShapeElement> geometry) noexcept = 0;

    // deformable 삼각형 메시 원소(BodyShapeElement::deformable)의 정점을 바꾼다(PhysicsModule
    // 9.9.1절 PH9e2b1 — UE UpdateTriMeshVertices, 스킨 메시 per-poly 충돌의 자세 갱신). body는 부분
    // 하나(weld 없음)이고 deformable 원소가 정확히 하나여야 한다. 다른 원소는 그대로다(DynamicMesh
    // 2.3절 — 절차 메시의 볼록 원소). vertices는 원소 공간(원소 center·rotation 전) cm이고 수가
    // 원소 정점 수와 같다. 삼각형 집합은 그대로이고 이 자세에서 퇴화한 삼각형만 형상에서 빠진다.
    // 깨우지 않고, 질량·질량 중심을 다시 계산하지 않고, Warning을 남기지 않는다. vertices는 호출
    // 동안만 읽는다.
    //
    // 사용 예(애니메이션 뒤):
    //   Skin(source, pose, skinned);   // 원천 정점을 지금 자세로
    //   if (auto replaced = scene.ReplaceDeformableVertices(body, skinned.View()); !replaced) {
    //       // 이전 형상이 남는다 — 호출자가 원인을 남긴다
    //   }
    //
    // 오류(이전 형상을 둔다): 없는 handle·옛 세대(StaleHandle), 조건 어김·정점 수 다름·비유한
    // 값·모든 삼각형 퇴화(InvalidArgument), 할당 실패.
    virtual Result<void> ReplaceDeformableVertices(PhysicsBodyHandle body,
                                                   Span<const Vec3d> vertices) noexcept = 0;

    // heightfield 원소의 표본·칸 재질을 통째로 바꾼다(PhysicsModule 12.4절 PH13c — 지형 편집 획의
    // 충돌 갱신, UE UpdateHeightfieldRegion 자리). part는 부분의 컴포넌트(null이면 루트 —
    // ComputePenetration과 같다), elementIndex는 그 부분 원소 배열의 번호다. data는 복사하지 않고
    // 나눠 쥐므로 넘긴 뒤 바꾸지 않는다. 표본 수·간격·구멍이 달라도 된다. body scale·다른 원소·
    // 재질 표·질량은 그대로이고, 위에서 잠든 body를 깨우지 않는다(깨우기는 부르는 쪽 몫).
    // 컴포넌트가 SetBodyGeometry를 다시 부르면 그 값이 이기므로 컴포넌트 원천도 같이 바꾼다.
    //
    // 사용 예(편집 획이 높이를 바꾼 뒤):
    //   auto next = SharedPtr<HeightfieldData>::TryMake(allocator, allocator);
    //   ...                            // 새 표본·칸 재질을 채운다
    //   if (auto replaced = scene.ReplaceHeightfield(body, {}, 0, Move(next.Value()));
    //       !replaced) {
    //       // 이전 형상이 남는다 — 호출자가 원인을 남긴다
    //   }
    //
    // 오류(이전 형상을 둔다): 없는 handle·옛 세대·없는 부분(StaleHandle), 범위 밖
    // 원소·heightfield가 아닌 원소·쿠킹 형상만 가진 원소·data 없음·잘못된 data(InvalidArgument —
    // data가 원인이면 Warning), 실행 중 heightfield를 만들지 않는 Release 구성(Unsupported —
    // handle 검사 뒤 늘), 할당 실패.
    virtual Result<void> ReplaceHeightfield(PhysicsBodyHandle body, ObjectHandle part,
                                            usize elementIndex,
                                            SharedPtr<HeightfieldData> data) noexcept = 0;

    // 부분(part — body의 컴포넌트 또는 weld 자식 컴포넌트, 7.1.22절)의 물리 재질 값을 바꾼다
    // (PhysicsModule 7.1.31절 PH7a1 — 형상을 다시 만들어 밀도·질량을 고치고 다음 접촉부터 결합에
    // 쓴다 — 밀도·질량 거듭제곱이 같으면 형상을 다시 만들지 않는다). 없는 handle·옛 세대·body에
    // 없는 부분은 무시한다. 값이 IsValidBodyMaterial이 아니거나 형상 다시 만들기가 실패하면
    // Warning을 남기고 옛 재질을 둔다.
    //
    // 사용 예:
    //   BodyMaterial ice;
    //   ice.friction = 0.05;
    //   ice.source = iceAsset;   // 재질 에셋의 결합 방식을 쓴다(null이면 장면 설정)
    //   scene.SetBodyMaterial(body, component, ice);
    virtual void SetBodyMaterial(PhysicsBodyHandle body, ObjectHandle part,
                                 const BodyMaterial& material) noexcept = 0;

    // 부분의 삼각형 슬롯별 재질 표를 바꾼다(PhysicsModule 7.1.32절 PH7b2 — 접촉 값만, 형상·질량은
    // 그대로 — UE UpdatePhysicalMaterials). 비우면 모든 삼각형이 부분 재질이다. 없는 handle·옛
    // 세대·body에 없는 부분은 무시한다. 값 하나라도 IsValidBodyMaterial이 아니면 Warning을 남기고
    // 옛 표를 둔다.
    virtual void SetBodyTriangleMaterials(PhysicsBodyHandle body, ObjectHandle part,
                                          Span<const BodyMaterial> materials) noexcept = 0;

    // 부분의 슬롯별 물리 재질 마스크 표를 바꾼다(PhysicsModule 14.8절 — 질의의 hit 재질만 바뀐다).
    // 비우면 마스크를 쓰지 않는다. 없는 handle·옛 세대·body에 없는 부분은 무시한다. 표를 만들지
    // 못하면(할당 실패) Warning을 남기고 옛 표를 둔다.
    virtual void
    SetBodyTriangleMasks(PhysicsBodyHandle body, ObjectHandle part,
                         Span<const SharedPtr<const TriangleMaterialMask>> masks) noexcept = 0;

    // 시뮬레이션 접촉 hit를 모을지 바꾼다(BodySettings::notifyRigidBodyCollision — 7.1.12절).
    // 다음 step부터 적용된다. 없는 handle·옛 세대는 무시한다.
    virtual void SetBodyNotifyContacts(PhysicsBodyHandle body, bool notify) noexcept = 0;

    // rotation으로 position에 놓은 shape가 body의 한 부분(part — null이면 루트 자신, 아니면 weld한
    // 자식 컴포넌트) 단순 역할 원소와 겹치면 참이고 out에 shape를 밀어낼 방향·거리를 쓴다(UE
    // FBodyInstance::OverlapTest의 MTD — 7.1.13절·11.2.4절). 닿기만 해도 겹침이다(거리 0). 반환
    // 값은 겹침이 있는지다(거짓이면 out은 그대로). 오류(out 그대로): 없는 handle·옛 세대·없는
    // 부분(StaleHandle — 부르는 쪽 장부가 어긋났다), Line·비유한 값·0 회전(InvalidArgument).
    virtual Result<bool> ComputePenetration(PhysicsBodyHandle body, ObjectHandle part,
                                            const CollisionShape& shape, const Vec3d& position,
                                            const Quatd& rotation,
                                            MtdResult& out) const noexcept = 0;

    // body 한 부분(part — ComputePenetration과 같다)의 원소만 대상으로 하는 line·shape trace다(UE
    // FBodyInstance::LineTrace·Sweep — 11.2.2·11.2.3절). shape가 Line이면 line trace다. 응답·채널·
    // 무시 목록·mobility는 보지 않고 params는 traceComplex(complex 역할 원소 — 아니면 단순 역할)·
    // returnPhysicalMaterial(line만)만 쓴다. out은 trace 시작·끝만 채운 빈 hit로 시작하고, 가장
    // 가까운 hit(막음 아님 — UE BuildOverlapAll)를 쓴다. line은 길이가 KindaSmallNumber 이하면
    // 거짓, shape 길이 0은 시작 겹침만 찾는다. 반환 값은 hit가 있는지다. 오류: 없는 handle·옛
    // 세대·없는 부분(StaleHandle), 비유한 값·0 rotation(InvalidArgument).
    virtual Result<bool> TraceAgainstBody(PhysicsBodyHandle body, ObjectHandle part,
                                          const Vec3d& start, const Vec3d& end,
                                          const Quatd& rotation, const CollisionShape& shape,
                                          const QueryParams& params,
                                          HitResult& out) const noexcept = 0;

    // 점에서 body 한 부분(part — ComputePenetration과 같다)의 볼록 원소까지 가장 가까운 거리다(UE
    // FBodyInstance::GetSquaredDistanceToBody — 11.2.4절). 원소 질의 역할은 보지 않는다. 점이 원소
    // 안이면 거리 0·점 그대로다. 반환 값은 잴 볼록 원소가 있었는지다(삼각형 메시만이면 거짓 —
    // out은 그대로). 오류(out 그대로): 없는 handle·옛 세대·없는 부분(StaleHandle), 비유한
    // 점(InvalidArgument).
    virtual Result<bool> DistanceToBody(PhysicsBodyHandle body, ObjectHandle part,
                                        const Vec3d& point,
                                        BodyPointDistance& out) const noexcept = 0;

    // placed body 한 부분(placedPart — ComputePenetration과 같다)의 볼록 원소를 그 부분
    // 컴포넌트가 (location, rotation)에 있다고 보고 놓아 target body 한 부분의 단순 역할 원소와
    // 겹치는지다(UE FBodyInstance::OverlapTestForBodies — 11.4.2절). placed의 지금 자세는 보지
    // 않는다. 삼각형 메시 원소는 놓지 않는다(UE IsConvex). 닿기만 해도 겹침이다. 같은 body·부분도
    // 잰다. 오류: 없는 handle·옛 세대·없는 부분(StaleHandle), 비유한 값·0 회전(InvalidArgument).
    virtual Result<bool> OverlapBodyWithBody(PhysicsBodyHandle placed, ObjectHandle placedPart,
                                             const Vec3d& location, const Quatd& rotation,
                                             PhysicsBodyHandle target,
                                             ObjectHandle targetPart) const noexcept = 0;

    // body의 현재 운동 상태다. 오류: 없는 handle·옛 세대(StaleHandle).
    virtual Result<BodyKinematics> ReadKinematics(PhysicsBodyHandle body) const noexcept = 0;

    // body에 힘·충격량·토크를 준다(PhysicsModule 2.6절·7.1.17절 — UE FBodyInstance::Add…). Dynamic
    // body에만 효력이 있고(Static·Kinematic은 무시) 효력이 있으면 깨운다. 충격량은 다음 step에
    // 속도에 더해지고(바로 읽으면 옛 속도 — UE), 힘·토크는 다음 step 동안(everyFixedStep이면 이번
    // 프레임의 모든 고정 스텝 동안) 작용한다. 없는 handle·옛 세대는 무시하고, 비유한 값(Jolt
    // float로 바꾼 뒤 포함)은 무시하고 Warning NonFiniteBodyInput이다. 사용 예는 BodyForce.h다.
    virtual void ApplyBodyForce(PhysicsBodyHandle body, const BodyForce& force) noexcept = 0;

    // Dynamic body의 선속도(cm/s)·각속도(rad/s, 월드 축)를 바꾼다(UE SetLinearVelocity·
    // SetAngularVelocityInRadians — 7.1.17절). addToCurrent면 지금 속도에 더한다. 최종 속도는
    // 허용 자유도로 거르고 상한으로 자른다. 잠든 body는 최종 속도가 거의 0이 아니면 깨운다.
    // Static·Kinematic(UE와 다르다 — 7.1.17절)·없는 handle·옛 세대는 무시하고, 비유한 값은 무시하고
    // Warning이다. 상한을 넘는 값은 바로 잘린다(UE는 다음 적분 때 자른다).
    //
    // 사용 예:
    //   scene.SetBodyLinearVelocity(body, Vec3d(0.0, 0.0, 300.0), false);   // 위로 3 m/s
    //   scene.SetBodyAngularVelocity(body, Vec3d(0.0, 0.0, 1.0), true);     // Z 둘레 1 rad/s 더함
    virtual void SetBodyLinearVelocity(PhysicsBodyHandle body, const Vec3d& velocity,
                                       bool addToCurrent) noexcept = 0;
    virtual void SetBodyAngularVelocity(PhysicsBodyHandle body, const Vec3d& velocityRadians,
                                        bool addToCurrent) noexcept = 0;

    // 실행 중 바뀐 body 값 묶음 change를 settings에서 다시 넣는다(PhysicsModule 7.1.18절 — UE
    // FBodyInstance의 값 setter). 값 검사는 부르는 쪽 몫이다(컴포넌트 setter가 거른다). Static
    // body는 운동 값이 없어 질량 입력만 칸에 둔다. 없는 handle·옛 세대는 무시한다.
    //
    // 사용 예:
    //   settings.enableGravity = false;
    //   scene.UpdateBodySettings(body, settings, BodySettingsChange::Gravity);
    virtual void UpdateBodySettings(PhysicsBodyHandle body, const BodySettings& settings,
                                    BodySettingsChange change) noexcept = 0;

    // Dynamic body를 깨우거나(awake) 재운다(PhysicsModule 7.1.19절 — UE WakeInstance·
    // PutInstanceToSleep). 깨움·잠듦 이벤트를 내지 않고, 깨우면 쌓인 이벤트도 지운다(UE
    // WakeUp_AssumesLocked의 ClearEvents). 재우면 속도가 0이고 대기 충격량·누적 힘을 버린다.
    // Static·Kinematic·없는 handle·옛 세대는 무시한다.
    //
    // 사용 예:
    //   scene.SetBodyAwake(body, false);   // 쌓인 상자를 재운다
    virtual void SetBodyAwake(PhysicsBodyHandle body, bool awake) noexcept = 0;

    // body의 물리를 끄거나 다시 켠다(PhysicsModule 9.9.5절 PH9e6a — UE FBodyInstance::
    // SetPhysicsDisabled, Chaos DisableParticle·EnableParticle). 끈 body는 칸·형상·값·속도를 두고
    // 시뮬레이션·충돌·질의·overlap에서 빠진다. 그 body가 끝점인 constraint는 풀리지 않고(칸·값은
    // 남는다), 대기 충격량·프레임 힘·Kinematic 목표는 버린다. 끈 동안 힘·충격량과 깨우기·재우기는
    // 무시하고, 속도·자세·값 setter는 값만 바꾸며(SetBodyTransform은 순간이동) 어떤 경로도 깨우지
    // 않는다. 끈 body에 만든 constraint는 꺼진 채다. 다시 켜면 Dynamic은 깨어나고, 끊기지 않았고
    // 상대 body도 켜진 constraint는 다시 풀린다. 끄기·켜기는 끈 body의 깨움·잠듦 이벤트를 내지
    // 않는다. 끌 때 그 body에 닿을 수 있는 body와 constraint 상대는 깨운다(UE island 깨움 — 그
    // body들의 이벤트는 난다). 끈 Dynamic은 ReadKinematics에서 깨어 있다고 읽힌다(UE
    // IsInstanceAwake). 같은 값이면 무동작이고, Static을 끄는 것도 무동작이다(UE는 rigid body만
    // 끈다 — 충돌·질의에 남는다). body를 다시 만들면 켜진 상태다.
    //
    // 사용 예(래그돌 팔을 잠시 뺀다):
    //   (void)scene.SetBodyPhysicsDisabled(arm, true);
    //   ...
    //   (void)scene.SetBodyPhysicsDisabled(arm, false);   // 그 자리에서 다시 시뮬레이션
    //
    // 오류: 없는 handle·옛 세대(StaleHandle).
    virtual Result<void> SetBodyPhysicsDisabled(PhysicsBodyHandle body, bool disabled) noexcept = 0;

    // SetBodyPhysicsDisabled로 끈 body인지다. 오류: 없는 handle·옛 세대(StaleHandle).
    virtual Result<bool> IsBodyPhysicsDisabled(PhysicsBodyHandle body) const noexcept = 0;

    // 물리 설정의 기본 각속도 상한(도/s)이다(PhysicsSettings::maxAngularVelocity — body가
    // overrideMaxAngularVelocity가 아니면 쓰는 값).
    virtual double DefaultMaxAngularVelocityDegrees() const noexcept = 0;

    // 프로젝트 물리 설정의 중력 Z(cm/s² — PhysicsSettings::defaultGravityZ, 장면을 만들 때
    // 정해짐)다. 적용 중인 값(GravityZ)과 따로다. World가 WorldSettings override가 없을 때의
    // 중력으로 읽는다(Docs/Design/WorldSettings 3.4.3절, UE UPhysicsSettings::DefaultGravityZ).
    virtual double DefaultGravityZ() const noexcept = 0;

    // 시뮬레이션 body가 받는 중력 Z(cm/s²)를 바꾼다(유한한 값 — World가 고쳐 넘긴다). 다음
    // step부터 쓰고 잠든 body는 깨우지 않는다(UE Chaos solver 중력과 같다). World가 유효
    // WorldSettings 중력이 바뀔 때와 접점을 꽂을 때 부른다(WorldSettings 3.4.3절). 예:
    //   scene.SetGravityZ(-490.0);   // 다음 step부터 절반 중력
    virtual void SetGravityZ(double gravityZ) noexcept = 0;

    // 적용 중인 장면 중력 Z(cm/s², 보통 음수)다: 마지막 SetGravityZ, 처음에는 DefaultGravityZ다.
    // 이동 컴포넌트는 World::GravityZ를 읽는다(같은 값 — Docs/Design/EngineRuntime 34.2절).
    virtual double GravityZ() const noexcept = 0;

    // 최대 물리 delta(초)다(PhysicsSettings::maxPhysicsDeltaTime — UE UPhysicsSettings::
    // MaxPhysicsDeltaTime, 기본 1/30). 천 문맥이 delta를 자르고 hitch teleport를 판정할 때
    // 읽는다(Docs/Design/ClothSimulation 13.3.2절).
    virtual float MaxPhysicsDeltaTime() const noexcept = 0;

    // start → end line trace다(4.4·4.5절, 7.1.7절). 끝점은 유한하고 길이가 0이 아니어야
    // 한다(World가 거른다). filter.kind는 Channel·ObjectTypes다(Profile은 World가 풀어 넘긴다).
    // mode가 Test면 결과를 쓰지 않고, First면 가장 가까운 막는 hit를 first에, All이면 all
    // 끝에 4.5절 순서로 덧붙인다. 반환 값은 막는 hit가 있는지다(ObjectTypes All은 hit가 하나라도
    // 있는지). 오류: Profile 필터·mode에 맞는 결과 포인터 없음(InvalidArgument), all 할당 실패.
    virtual Result<bool> TraceLine(const Vec3d& start, const Vec3d& end, const QueryFilter& filter,
                                   const QueryParams& params, TraceMode mode, HitResult* first,
                                   Array<HitResult>* all) const noexcept = 0;

    // hit가 맞은 삼각형의 UV다(PhysicsModule 14.11절 — FindCollisionUv의 구현). 오류는
    // FindCollisionUv와 같다.
    virtual Result<Vec2> FindHitUv(const HitResult& hit, uint32 uvChannel) const noexcept = 0;

    // rotation으로 놓은 shape를 start → end로 쓸고 가는 trace다(4.4·4.5절, 7.1.8절 — 시작 겹침 규칙
    // 포함). 값은 유한하고 shape는 Line이 아니며 거의 0이 아니어야 한다(World가 line trace로
    // 바꾼다). rotation은 정규화해 쓴다. 길이 0이면 시작 겹침만 찾는다. 결과 포인터·반환 값은
    // TraceLine과 같다(All의 반환 값은 보고된 막는 hit가 있는지). 오류: TraceLine의 오류, 0·비유한
    // rotation(InvalidArgument), Cylinder(CY2 전 — Unsupported).
    virtual Result<bool> TraceShape(const Vec3d& start, const Vec3d& end, const Quatd& rotation,
                                    const CollisionShape& shape, const QueryFilter& filter,
                                    const QueryParams& params, TraceMode mode, HitResult* first,
                                    Array<HitResult>* all) const noexcept = 0;

    // rotation으로 position에 놓은 shape의 overlap이다(4.4절, 7.1.9절). 값은 유한하고 shape는
    // Line이 아니어야 한다. mode가 All이면 all 끝에 겹친 컴포넌트를 body handle 순으로
    // 덧붙인다(같은 컴포넌트는 하나). 반환 값은 Blocking이면 막는 겹침, Any면 겹침 하나라도,
    // All이면 막는 겹침이 있는지다. 오류: Profile 필터·All에 all 없음·0 rotation(InvalidArgument),
    // Cylinder(Unsupported), 할당 실패.
    virtual Result<bool> OverlapShape(const Vec3d& position, const Quatd& rotation,
                                      const CollisionShape& shape, const QueryFilter& filter,
                                      const QueryParams& params, OverlapMode mode,
                                      Array<OverlapResult>* all) const noexcept = 0;

    // body의 형상(scale이 구워진 그대로)으로 하는 shape trace All이다(UE ComponentSweepMulti —
    // 7.1.9절). 그 body를 가진 컴포넌트의 소유 Actor를 뺀다. 반환 값은 막는 hit가 있는지다. 오류:
    // 없는 handle·옛 세대(StaleHandle), TraceShape의 오류.
    virtual Result<bool> TraceBody(PhysicsBodyHandle body, const Vec3d& start, const Vec3d& end,
                                   const Quatd& rotation, const QueryFilter& filter,
                                   const QueryParams& params,
                                   Array<HitResult>& all) const noexcept = 0;

    // body의 한 부분(part — null이면 루트 자신, 아니면 weld한 자식 컴포넌트) 원소로 하는 overlap
    // All이다(UE ComponentOverlapMulti·IsShapeBoundToBody — 7.1.22절). position·rotation은 그 부분
    // 컴포넌트의 자세다. 그 부분 컴포넌트만 뺀다. 반환 값은 막는 겹침이 있는지다. 오류: 없는
    // handle·옛 세대·없는 부분(StaleHandle), OverlapShape의 오류.
    virtual Result<bool> OverlapBody(PhysicsBodyHandle body, ObjectHandle part,
                                     const Vec3d& position, const Quatd& rotation,
                                     const QueryFilter& filter, const QueryParams& params,
                                     Array<OverlapResult>& all) const noexcept = 0;

    // 자식 원소를 루트 body에 합친다(UE FBodyInstance::Weld — 7.1.22절). 형상을 다시 만들고 루트
    // 질량 값으로 질량을 다시 계산한다(깨우지 않는다). 같은 컴포넌트가 이미 부분이면
    // relative·형상을 바꾼다(UE SetWeldedBodyTransform). 질의·접촉 hit는 그 원소에서
    // child.component를 낸다. 오류: 없는 handle·옛 세대(StaleHandle), 원소 없음·비유한 값·원소 수
    // 합 > BodyGeometryMaxElements·부분 수 > BodyWeldMaxParts·null 컴포넌트·루트
    // 자신(InvalidArgument), 할당 실패. 실패하면 이전 형상·부분을 둔다.
    virtual Result<void> WeldBody(PhysicsBodyHandle root, const BodyWeldDesc& child) noexcept = 0;

    // weld한 자식 부분을 빼고 형상을 다시 만든다(UE FBodyInstance::UnWeld). 없는 부분·handle은
    // 무시한다. 형상을 다시 만들지 못하면(할당 실패) 부분을 두고 Warning이다.
    virtual void UnweldBody(PhysicsBodyHandle root, ObjectHandle child) noexcept = 0;

    // 두 body(한쪽은 월드 가능) 사이 constraint를 만든다(UE FConstraintInstance::InitConstraint —
    // PhysicsModule 8장). 둘 다 잠든 Dynamic body면 그대로 두고 아니면 둘 다 깨운다(UE 생성 깨움).
    // 오류: 없는 handle·옛 세대(StaleHandle), 둘 다 null·같은 body·둘 다 Static(또는 Static과
    // 월드)·비유한 frame·음수 한계·stiffness·damping·끊김 문턱·범위 밖
    // restitution(InvalidArgument), 할당 실패.
    //
    // 아래 setter(한계·frame·충돌 끔·drive·끊김)는 끊긴 constraint에 WrongContext를 돌려주고
    // 아무것도 바꾸지 않는다(UE는 조용히 무시한다 — 8.2절). 읽기·지우기는 된다.
    virtual Result<PhysicsConstraintHandle>
    CreateConstraint(const PhysicsConstraintDesc& desc) noexcept = 0;

    // constraint를 지운다(UE TermConstraint — 충돌 끔 쌍도 뗀다). 없는 handle은 무시한다.
    virtual void DestroyConstraint(PhysicsConstraintHandle constraint) noexcept = 0;

    // 한계를 바꾼다(UE SetLinear*Limit·SetAngular*Limit·SetSoft*LimitParams — 묶음 값). 쓰던 body가
    // 지워진 constraint(8.3절)도 값을 저장하고 성공한다. 오류: StaleHandle, 잘못된
    // 값(InvalidArgument).
    virtual Result<void> SetConstraintLimits(PhysicsConstraintHandle constraint,
                                             const ConstraintLimits& limits) noexcept = 0;

    // constraint frame을 바꾼다(UE SetRefFrame — desc와 같은 공간, 자식 null로 바꿔 만든
    // constraint는 바뀐 순서 그대로 child가 있는 body 쪽이다). 오류: StaleHandle, 비유한
    // 값(InvalidArgument).
    virtual Result<void> SetConstraintFrames(PhysicsConstraintHandle constraint,
                                             const Transform& childFrame,
                                             const Transform& parentFrame) noexcept = 0;

    // 두 body 사이 충돌 끔을 바꾼다(UE SetDisableCollision). 오류: StaleHandle, 할당 실패.
    virtual Result<void> SetConstraintDisableCollision(PhysicsConstraintHandle constraint,
                                                       bool disable) noexcept = 0;

    // constraint 상태를 읽는다(UE GetCurrentTwist·Swing1·Swing2·IsBroken·GetConstraintForce —
    // ConstraintState). 오류: StaleHandle.
    virtual Result<ConstraintState>
    ReadConstraint(PhysicsConstraintHandle constraint) const noexcept = 0;

    // drive·목표를 바꾼다(UE SetLinearPositionTarget·SetAngularDriveParams 등 drive setter 전부 —
    // 묶음 값, PhysicsModule 8.4절). setter는 body를 깨우지 않는다(UE — 잠든 body에 바로 걸려면
    // SetBodyAwake). 쓰던 body가 지워진 constraint도 값을 저장하고 성공한다. 오류: StaleHandle,
    // 음수·비유한 값(InvalidArgument).
    virtual Result<void> SetConstraintDrives(PhysicsConstraintHandle constraint,
                                             const ConstraintDrives& drives) noexcept = 0;

    // 끊김 문턱을 바꾼다(UE SetLinearBreakable·SetAngularBreakable — 묶음 값, 8.4절). 다음 고정
    // 스텝부터 본다. body를 깨우지 않는다. 오류: StaleHandle, 끊긴 constraint(WrongContext), 음수·
    // 비유한 문턱(InvalidArgument).
    virtual Result<void> SetConstraintBreak(PhysicsConstraintHandle constraint,
                                            const ConstraintBreakSettings& breaking) noexcept = 0;

    // constraint 끝점으로 쓸 숨은 Kinematic body를 만든다(UE PhysicsHandle의 kinematic actor —
    // 8.4절). 충돌·질의·결과 반영에 나오지 않는다. SetBodyTransform(…, TeleportMode::None)이
    // kinematic 목표로 옮기고(움직이면 묶인 잠든 body가 깨어난다) DestroyBody로 지운다. 오류:
    // scale이 1이 아니거나 잘못된 transform(InvalidArgument), 장면 body 용량 초과, 할당 실패.
    //
    // 사용 예(잡기 — UE body 1 = kinematic anchor, body 2 = 잡은 body):
    //   auto anchor = scene.CreateAnchorBody(grabTransform);
    //   desc.child = anchor.Value();
    //   desc.parent = grabbed;
    //   (매 tick) scene.SetBodyTransform(anchor.Value(), target, TeleportMode::None);
    virtual Result<PhysicsBodyHandle>
    CreateAnchorBody(const Transform& worldTransform) noexcept = 0;

    // 두 body 사이 충돌을 끈다·켠다(UE AddDisabledCollisionsFor·RemoveDisabledCollisionsFor —
    // PhysicsModule 9.4절, 래그돌의 physics asset 충돌 끔 쌍). constraint의 충돌 끔(8.4절)과 따로
    // 세므로 같은 쌍을 두 번 끄거나 끄지 않은 쌍을 켜는 것은 무동작이고 constraint 몫은 줄지
    // 않는다. DestroyBody가 그 body의 쌍을 모두 뺀다. Disable 오류: 없는 handle(StaleHandle), 같은
    // body(InvalidArgument), 할당 실패. Enable은 없는 handle·쌍을 무시한다.
    //
    // 사용 예(physics asset 쌍):
    //   scene.DisableBodyPairCollision(bodies[pair.first], bodies[pair.second]);
    virtual Result<void> DisableBodyPairCollision(PhysicsBodyHandle first,
                                                  PhysicsBodyHandle second) noexcept = 0;
    virtual void EnableBodyPairCollision(PhysicsBodyHandle first,
                                         PhysicsBodyHandle second) noexcept = 0;

    // 컴포넌트를 end physics 콜백에 등록·해제한다(UE TG_EndPhysics 컴포넌트 tick — PhysicsModule
    // 9.4절 PMD31). 등록한 컴포넌트는 PhysicsResults 맨 끝(끊김 → 결과 반영 → 깨움·잠듦 → hit 뒤)에
    // PrimitiveComponent::OnEndPhysics를 등록 순서대로 받는다. 이미 등록한 컴포넌트를 다시 등록하면
    // 자리를 지킨다. 콜백 안의 등록·해제는 다음 프레임부터다. 사라진 컴포넌트는 건너뛰고 목록에서
    // 지운다. 물리 상태를 지울 때 해제한다. 오류: null handle(InvalidArgument), 할당 실패.
    virtual Result<void> SetEndPhysicsCallback(ObjectHandle component, bool enabled) noexcept = 0;

    // World가 Physics 단계 고정 스텝 루프(사용자 Fixed hook·PhysicsSimulate)에 들어가고 나올 때
    // 부른다(PhysicsModule 3.3절 PMD34). 루프 안에서 준 Kinematic 목표는 그 스텝에 닿고, 루프
    // 밖(PrePhysics Tick 등)에서 준 목표는 프레임의 남은 고정 스텝에 나뉜다.
    virtual void SetFixedStepLoop(bool inside) noexcept = 0;

    // kinematic 갱신을 물리 진행 전으로 미뤄 표시한다(UE MarkForPreSimKinematicUpdate —
    // PhysicsModule 9.9.6절). 처음이면 표시 순서 끝에 넣고, 이미 있으면 합친다: teleport는
    // None일 때 새 값이 TeleportPhysics면 올리고(ResetPhysics는 올리지 않는다), needsSkinning은
    // OR다. World가 Physics 단계에 들어갈 때와 고정 스텝마다 PhysicsSimulate 앞에서
    // TakeDeferredKinematicUpdates로 꺼내 컴포넌트에 반영시킨다. 오류: null handle
    // (InvalidArgument), 할당 실패.
    //
    // 사용 예(skeletal 애니메이션 갱신):
    //   if (scene.MarkDeferredKinematicUpdate(Handle(), teleport, needsSkinning)) { return; }
    virtual Result<void> MarkDeferredKinematicUpdate(ObjectHandle component, TeleportMode teleport,
                                                     bool needsSkinning) noexcept = 0;

    // 컴포넌트의 표시를 지운다(UE ClearPreSimKinematicUpdate). 없으면 무동작이다. 물리 상태를
    // 지울 때 부른다.
    virtual void ClearDeferredKinematicUpdate(ObjectHandle component) noexcept = 0;

    // 컴포넌트에 반영 전 표시가 있는지다.
    virtual bool HasDeferredKinematicUpdate(ObjectHandle component) const noexcept = 0;

    // 표시를 표시 순서대로 꺼내고 목록을 비운다. 꺼낸 span은 다음 Take까지 그대로다(반영 중
    // 새 표시는 다음 꺼내기 몫이다).
    virtual Span<const DeferredKinematicUpdate> TakeDeferredKinematicUpdates() noexcept = 0;

protected:
    PhysicsScene() noexcept = default;
    PhysicsScene(const PhysicsScene&) = delete;
    PhysicsScene& operator=(const PhysicsScene&) = delete;
};

} // namespace rocks
