#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <RenderData/RenderSplineMeshDesc.h>
#include <WorldIntegration/Components/SplineMeshAxis.h>
#include <WorldIntegration/Components/SplineMeshCurve.h>
#include <WorldIntegration/Components/SplineMeshParams.h>
#include <WorldIntegration/Components/SplineMeshUpdate.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks {

class CookedLevelDataReader;
struct SplineMeshCookedCollision;

// 정적 메시 하나를 곡선 한 구간을 따라 휘어 놓는 컴포넌트다(UE USplineMeshComponent —
// Docs/Design/EngineRuntime 46장). 양 끝의 위치·접선·배율·roll·offset이 모양을 정한다. 긴 길은
// 구간마다 하나씩 놓는다. 충돌, bounds, 내비게이션과 천 환경이 모두 휜 모양을 쓴다.
//
// 규약:
// - setter는 잘못된 값(비유한, 절댓값이 10³⁰을 넘는 값 등)이면 InvalidArgument이고 바꾸지 않는다.
// 같은 값이면 아무것도 하지
//   않는다.
// - 마지막 인자가 Later면 값만 바뀌고 UpdateMesh()가 한 번에 반영한다. 그 사이에 다른 이유로 다시
//   만든 상태에는 새 값이 일부 들 수 있으므로 같은 틱 안에 부른다. 여러 값을 바꿀 때는 SetSpline
//   하나가 더 간단하다.
// - 기본 mobility는 Static이고 기본 충돌은 NoCollision이다. 도로처럼 밟는 메시는 충돌 profile을
//   고른다.
// - 게임이 시작된 뒤 Static 컴포넌트는 메시를 바꿀 수 없다(StaticMeshComponent와 같다). 실행 중에
//   만들어 메시를 정하려면 Movable로 바꾼다. 곡선 값은 mobility와 관계없이 바꿀 수 있다.
//
// 사용 예:
//   auto made = world.AddComponent<SplineMeshComponent>(actor);
//   (void)world.With<SplineMeshComponent>(made.Value(), [&](SplineMeshComponent& road) noexcept {
//       road.SetMobility(ComponentMobility::Movable);
//       SplineMeshParams params;
//       params.endPos = Vec3d(1000.0, 300.0, 0.0);
//       params.startTangent = params.endTangent = Vec3d(1000.0, 0.0, 0.0);
//       (void)road.SetSpline(params);
//       return road.SetStaticMesh(roadMesh);
//   });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Spline Mesh", Category = "Rendering")
class ROCKS_WORLDINTEGRATION_API SplineMeshComponent : public StaticMeshComponent {
    ROCKS_GENERATED_BODY()

public:
    // 클래스 기본 충돌 profile이다(UE 생성자 NoCollision_ProfileName).
    static constexpr const char* SplineMeshCollisionProfileName = "NoCollision";

    explicit SplineMeshComponent(Allocator& allocator) noexcept;

    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView(SplineMeshCollisionProfileName);
    }

    // --- 곡선 ---

    const SplineMeshParams& GetSpline() const noexcept {
        return splineParams_;
    }

    // 양 끝 값을 모두 바꾼다. 오류: 비유한 값, 1보다 작은
    // polyteClusterBoundsScale(InvalidArgument).
    Result<void> SetSpline(const SplineMeshParams& params,
                           SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;

    // 아래는 값 하나씩 바꾸는 같은 함수다(UE setter와 같은 이름). 위치·접선은 컴포넌트 local cm,
    // roll은 radian이다. 오류는 SetSpline과 같다.
    Result<void> SetStartPosition(const Vec3d& position,
                                  SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;
    Result<void> SetStartTangent(const Vec3d& tangent,
                                 SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;
    Result<void> SetEndPosition(const Vec3d& position,
                                SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;
    Result<void> SetEndTangent(const Vec3d& tangent,
                               SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;
    Result<void> SetStartAndEnd(const Vec3d& startPosition, const Vec3d& startTangent,
                                const Vec3d& endPosition, const Vec3d& endTangent,
                                SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;
    Result<void> SetStartScale(const Vec2d& scale,
                               SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;
    Result<void> SetEndScale(const Vec2d& scale,
                             SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;
    Result<void> SetStartRoll(double radians,
                              SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;
    Result<void> SetEndRoll(double radians,
                            SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;
    Result<void> SetStartOffset(const Vec2d& offset,
                                SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;
    Result<void> SetEndOffset(const Vec2d& offset,
                              SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;

    const Vec3d& SplineUpDir() const noexcept {
        return splineUpDir_;
    }

    // 단면의 위쪽을 정하는 local 방향이다. 단위 벡터로 만들어 둔다. 곡선의 진행 방향과 나란하면
    // 단면이 한 점으로 줄므로, 수직으로 서는 구간은 다른 방향을 준다. 오류: 비유한 값, 길이
    // 0(InvalidArgument).
    Result<void> SetSplineUpDir(const Vec3d& upDir,
                                SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;

    SplineMeshAxis ForwardAxis() const noexcept {
        return forwardAxis_;
    }

    void SetForwardAxis(SplineMeshAxis axis,
                        SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;

    float SplineBoundaryMin() const noexcept {
        return splineBoundaryMin_;
    }

    float SplineBoundaryMax() const noexcept {
        return splineBoundaryMax_;
    }

    // 곡선의 시작과 끝에 놓을 메시 진행 축 값이다(cm). 둘이 같으면 메시 bounds의 양 끝을 쓴다. 메시
    // 끝의 장식이 이웃 구간과 겹치게 할 때 안쪽 값을 준다. 오류: 비유한 값(InvalidArgument).
    Result<void> SetSplineBoundaries(float minimum, float maximum,
                                     SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;

    bool SmoothsRollAndScale() const noexcept {
        return smoothInterpRollScale_;
    }

    // roll·배율·offset을 직선 대신 smoothstep으로 잇는다. 이웃 구간과 만나는 자리가 꺾이지 않는다.
    void SetSmoothInterpRollScale(bool smooth,
                                  SplineMeshUpdate update = SplineMeshUpdate::Now) noexcept;

    float VirtualTextureMainPassMaxDrawDistance() const noexcept {
        return virtualTextureMainPassMaxDrawDistance_;
    }

    // 가상 텍스처에 그리는 메시를 화면에 직접 그리는 최대 거리(cm)다(UE
    // VirtualTextureMainPassMaxDrawDistance). 그보다 멀면 가상 텍스처의 그림만 남는다. 0이면 따로
    // 제한하지 않는다. VirtualTextures()의 가상 텍스처가 장면에 하나도 없으면 뜻이 없다. 오류:
    // 음수·비유한.
    Result<void> SetVirtualTextureMainPassMaxDrawDistance(float distance) noexcept;

    bool NeverNeedsCookedCollisionData() const noexcept {
        return neverNeedsCookedCollisionData_;
    }

    // 쿠킹이 휜 충돌 형상을 굽지 않게 한다(46.6절). 게임이 이 메시에 부딪히지 않으면 켠다.
    void SetNeverNeedsCookedCollisionData(bool never) noexcept {
        ChangeField(&SplineMeshComponent::AssignNeverNeedsCookedCollisionData, never);
    }

    // 레벨 쿠킹이 구운 충돌(SplineMeshCookedCollision)을 받는다. 레벨 로드가 등록 전에 부른다. 지금
    // 곡선과 메시가 구운 때와 같은 동안 그 형상으로 부딪힌다(46.6절). 오류: 손상된 byte
    // CorruptData, 이 빌드보다 새 판 Unsupported, 할당 실패. 실패하면 받은 충돌이 없는 상태다.
    Result<void> ReadCookedLevelData(CookedLevelDataReader& in) noexcept;

    // Later로 바꾼 값을 반영한다. 남은 변경이 없으면 아무것도 하지 않는다.
    void UpdateMesh() noexcept;

    // 지금 값의 변형 계산이다. 메시가 아직 읽히지 않았으면 메시 상자가 0이라 모든 점이 시작 단면에
    // 놓인다.
    SplineMeshCurve Curve() const noexcept;

    // 렌더러에 보내는 지금 곡선이다. Polyte 데이터가 있는 메시는 culling이 쓰는 값도
    // 담는다(Docs/Design/Renderer 56.10.1절).
    render::RenderSplineMeshDesc RenderDesc() const noexcept;

    // 메시 상자를 받아 만든 변형 계산이다. 등록하지 않은 컴포넌트의 저장 값도 등록할 때와 같은
    // 규칙으로 고쳐 쓴다(컴포넌트는 바꾸지 않는다). 메시를 따로 읽는 쿠커와 도구가 쓴다. 상자는
    // StaticMeshLoadInfo의 bounds와 sourceBounds다.
    SplineMeshCurve CurveFor(const ComponentBounds& meshBounds,
                             const ComponentBounds& sourceBounds) const noexcept;

    const ClothEnvironmentGeometry* ClothEnvironment() const noexcept override;

protected:
    // 소켓은 진행 축 값의 단면에 실려 메시와 함께 휜다(UE GetSocketTransform).
    Transform PlaceSocket(const Transform& socket) const noexcept override;

    // 휜 메시의 상자 × boundsScale이다(46.5절). 아직 읽지 않은 메시는 mesh를 맞춤 상자로도
    // 쓴다(에셋을 묻는 길은 bounds 확장을 따로 알려 주지 않는다).
    bool TryLocalMeshBounds(const ComponentBounds& mesh,
                            ComponentBounds& local) const noexcept override;

    // 휜 충돌 형상이다. 처음 물을 때 만들어 곡선이나 메시가 바뀔 때까지 쥔다(충돌도 내비게이션도
    // 없는 메시는 만들지 않는다).
    Result<StaticMeshCollisionShapes> CollisionShapes() const noexcept override;

    void OnMeshInfoChanged() noexcept override;

    Result<void> OnRegister() noexcept override;

private:
    // 저장 데이터처럼 값을 곧바로 넣는 시험용이다.
    friend struct SplineMeshTestAccess;

    // 실행 중 setter가 곡선 필드 하나를 쓴다. Apply는 바뀐 것만 표시하고, 다시 만들기는 setter의 끝
    // (NoteChange)이 한 번 한다.
    template <typename Param, typename Value>
    void ChangeSplineField(Result<void> (SplineMeshComponent::*assign)(Param) noexcept,
                           const Value& value) noexcept {
        const bool outer = isSettingSpline_;
        isSettingSpline_ = true;
        ChangeField(assign, value);
        isSettingSpline_ = outer;
    }

    // 값을 바꾼 setter의 끝이다.
    void NoteChange(SplineMeshUpdate update) noexcept;
    // 곡선 필드의 Apply다. 인스펙터·prefab override·undo의 직접 쓰기는 여기서 고치고 다시
    // 만든다(46.4절).
    void OnSplineAssigned() noexcept;
    // 잘못된 저장·경로 값을 기본값으로 바꾸고 up 방향을 단위 벡터로 만든다. 바꾼 필드마다
    // Warning이다.
    void RepairFields() noexcept;
    // 휜 형상이 낡았으면 다시 만든다. 오류: 할당 실패(형상을 비운다 — 다음 물음이 다시 만든다).
    Result<void> EnsureShapes() const noexcept;
    void ClearShapes() const noexcept;
    // 쿠킹한 충돌이 지금 곡선과 메시의 것이면 그 형상을 쓰고 참이다. 아니면 거짓이고 아무것도
    // 바꾸지 않는다. 오류: 할당 실패.
    Result<bool> UseCookedShapes(const SplineMeshCurve& curve) const noexcept;
    // 메시의 형상을 실행 중에 휜다(만들지 못하는 구성은 빼고 알린다). 오류: 할당 실패.
    Result<void> BendShapes(const SplineMeshCurve& curve) const noexcept;
    // 휜 소스 삼각형의 모서리 UV를 만든다.
    Result<void> BendSourceUvs(const SplineMeshCurve& curve,
                               const StaticMeshLoadInfo& mesh) const noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Name = "splineParams", Edit, Category = "Spline Mesh",
                   Apply = "OnSplineAssigned", FlattenStruct)
    SplineMeshParams splineParams_;
    ROCKS_SETTER(AssignSplineParams, splineParams_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "splineUpDir", Edit, Advanced, Category = "Spline Mesh",
                   Apply = "OnSplineAssigned",
                   Help =
                       "Direction that tells which way is up for the cross section. Must not run "
                       "along the spline.")
    Vec3d splineUpDir_ = Vec3d(0.0, 0.0, 1.0);
    ROCKS_SETTER(AssignSplineUpDir, splineUpDir_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "splineBoundaryMin", Edit, Advanced,
                   Category = "Spline Mesh", Units = "Centimeters", Apply = "OnSplineAssigned",
                   Help =
                       "Position along the forward axis of the mesh that is placed at the start "
                       "of the spline. When both boundaries are equal, the mesh bounds are used.")
    float splineBoundaryMin_ = 0.0f;
    ROCKS_SETTER(AssignSplineBoundaryMin, splineBoundaryMin_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "splineBoundaryMax", Edit, Advanced,
                   Category = "Spline Mesh", Units = "Centimeters", Apply = "OnSplineAssigned",
                   Help =
                       "Position along the forward axis of the mesh that is placed at the end of "
                       "the spline. When both boundaries are equal, the mesh bounds are used.")
    float splineBoundaryMax_ = 0.0f;
    ROCKS_SETTER(AssignSplineBoundaryMax, splineBoundaryMax_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "forwardAxis", Edit, Category = "Spline Mesh",
                   Apply = "OnSplineAssigned", Help = "Axis of the mesh that follows the spline.")
    SplineMeshAxis forwardAxis_ = SplineMeshAxis::X;
    ROCKS_SETTER(AssignForwardAxis, forwardAxis_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Name = "smoothInterpRollScale", Edit, Advanced, Category = "Spline Mesh",
        Apply = "OnSplineAssigned", DisplayName = "Smooth Roll And Scale",
        Help = "Ease roll, scale and offset in and out instead of blending them linearly.")
    bool smoothInterpRollScale_ = false;
    ROCKS_SETTER(AssignSmoothInterpRollScale, smoothInterpRollScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "virtualTextureMainPassMaxDrawDistance", Edit, Advanced,
                   Category = "Virtual Texture", Units = "Centimeters", Min = 0,
                   DisplayName = "Max Draw Distance In Main Pass",
                   Help = "Farther than this, the mesh is only seen through the virtual textures "
                          "it draws into. 0 means no limit.")
    float virtualTextureMainPassMaxDrawDistance_ = 0.0f;
    ROCKS_SETTER(AssignVirtualTextureMainPassMaxDrawDistance,
                 virtualTextureMainPassMaxDrawDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "neverNeedsCookedCollisionData", Edit, Advanced,
                   Category = "Collision",
                   Help = "Do not cook collision for the bent mesh. Turn on when nothing collides "
                          "with it.")
    bool neverNeedsCookedCollisionData_ = false;
    ROCKS_SETTER(AssignNeverNeedsCookedCollisionData, neverNeedsCookedCollisionData_)

    // Later로 바꾼 값이 남았는지다.
    ROCKS_NATIVE() bool isUpdatePending_ = false;
    // 실행 중 setter가 곡선 필드를 쓰는 동안이다(ChangeSplineField).
    ROCKS_NATIVE() bool isSettingSpline_ = false;
    // 휜 형상 캐시다(저장하지 않는다). const 질의가 처음 물을 때 채운다.
    ROCKS_NATIVE() mutable bool hasShapes_ = false;
    ROCKS_NATIVE() mutable bool hasReportedMissingShapes_ = false;
    ROCKS_NATIVE() mutable Array<BodyShapeElement> bentElements_;
    ROCKS_NATIVE() mutable SharedPtr<TriangleMeshData> bentTriangles_;
    ROCKS_NATIVE() mutable SharedPtr<CookedShape> bentCookedTriangles_;
    ROCKS_NATIVE() mutable SharedPtr<const TriangleUvData> bentTriangleUvs_;
    ROCKS_NATIVE() mutable SharedPtr<ClothEnvironmentGeometry> bentCloth_;
    // 레벨 쿠킹이 구운 충돌이다. 곡선을 바꿔도 쥐고 있다가 값이 다시 맞으면 쓴다.
    ROCKS_NATIVE() SharedPtr<SplineMeshCookedCollision> cookedCollision_;
};

} // namespace rocks
