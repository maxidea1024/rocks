#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Core/Math/VolumeShape.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <World/Primitives/PrimitiveTypes.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/Primitives/RenderVisualizerSlot.h>

namespace rocks {

// 단순 기하 충돌 모양의 기반이다(UE UShapeComponent — Docs/Design/EngineRuntime 24.3.6절). 기본으로
// 게임에서 숨고(hiddenInGame) 동적 그림자를 드리우지 않으며 profile은 "OverlapAllDynamic"이다.
// 디버그 표시는 Render 상태에서 시각화 접점(RenderVisualizerScene — Renderer 39.5e절 RS13d2c)에
// 들어가 렌더 장면이 UE와 같은 선(색 shapeColor, 두께 lineThickness)으로 그린다. bounds는 끝까지
// 동작한다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_WORLD_API ShapeComponent : public PrimitiveComponent {
    ROCKS_GENERATED_BODY()

public:
    // 기본 모양 색이다(UE ShapeComponent.cpp:55 — Box·Capsule 기본이기도 하다).
    static constexpr Color DefaultShapeColor = Color(223, 149, 157, 255);
    // 클래스 기본 충돌 profile(UE ShapeComponent.cpp:48)이다.
    static constexpr const char* ShapeCollisionProfileName = "OverlapAllDynamic";

    explicit ShapeComponent(Allocator& allocator) noexcept : PrimitiveComponent(allocator) {
        castDynamicShadow_ = false;
        canEverAffectNavigation_ = true;
        InitializeHiddenInGame(true);
    }

    // 동적 장애물이면 충돌과 관계없이 관여다(UE UShapeComponent::IsNavigationRelevant —
    // ShapeComponent.cpp:183–189, canEverAffectNavigation이 먼저다).
    bool IsNavigationRelevant() const noexcept override {
        return (dynamicObstacle_ && CanEverAffectNavigation()) ||
               PrimitiveComponent::IsNavigationRelevant();
    }

    StringView DefaultCollisionProfileName() const noexcept override {
        return StringView(ShapeCollisionProfileName);
    }

    // 지역 bounds를 월드 Transform 행렬로 옮긴다(UE CalcBounds(LocalToWorld) — Bounds()는 월드
    // 행렬을 바로 쓴다).
    ComponentBounds CalcBounds(const Transform& world) const noexcept final;

    // 렌더 장면 시각화 종류다(Box·Sphere·Capsule — 파생이 정한다).
    virtual RenderVisualizerKind VisualizerKind() const noexcept = 0;

    // 편집기·디버그 표시 색이다.
    Color ShapeColor() const noexcept {
        return shapeColor_;
    }

    void SetShapeColor(Color color) noexcept {
        ChangeField(&ShapeComponent::AssignShapeColor, color);
    }

    float LineThickness() const noexcept {
        return lineThickness_;
    }

    // 오류: 음수·비유한.
    Result<void> SetLineThickness(float thickness) noexcept;

    // 내비게이션 동적 장애물인지다(UE bDynamicObstacle). 참이면 형상 대신 area modifier를 낸다
    // (Docs/Design/Navigation 4.8절 NV3c — 원소마다 상자·원기둥·Convex).
    bool IsDynamicObstacle() const noexcept {
        return dynamicObstacle_;
    }

    bool IsNavigationObstacle() const noexcept override {
        return dynamicObstacle_;
    }

    // 렌더와 무관하다. 바뀌면 navigation system에 DataChanged를 알린다(Navigation 2.5절).
    void SetDynamicObstacle(bool obstacle) noexcept {
        if (dynamicObstacle_ != obstacle) {
            ChangeFieldNow(EditEffect::Navigation, &ShapeComponent::AssignDynamicObstacle,
                           obstacle);
            NotifyNavigationDataChanged();
        }
    }

    // 동적 장애물이 칠할 area 이름이다(navigation area 표 — 비면 기본 장애물 area "Obstacle". UE
    // bUseSystemDefaultObstacleAreaClass·AreaClassOverride를 하나로). 모르는 이름이면 수집이
    // Warning 뒤 이 컴포넌트의 modifier를 뺀다.
    Name DynamicObstacleArea() const noexcept {
        return dynamicObstacleArea_;
    }

    void SetDynamicObstacleArea(Name area) noexcept {
        if (!(dynamicObstacleArea_ == area)) {
            ChangeFieldNow(EditEffect::Navigation, &ShapeComponent::AssignDynamicObstacleArea,
                           area);
            NotifyNavigationDataChanged();
        }
    }

    // 월드에 놓인 영역 형상이다(Docs/Design/EngineRuntime 28.3절): 중심 WorldLocation, 회전
    // WorldQuaternion, 크기는 scale을 적용한 값의 절댓값(24.3.6절 규칙). 오류: 월드 변환이
    // 비유한(InvalidArgument).
    virtual Result<VolumeShape> TryWorldVolumeShape() const noexcept = 0;

    // 점에서 형상 표면까지의 거리(cm)다. 안이면 0이다(UE GetSquaredDistanceToCollision의 물리 없는
    // 대응). 오류: 비유한 점·잘못된 월드 변환(InvalidArgument).
    //
    // 사용 예:
    //   auto distance = box.TryDistanceToShape(listenerLocation);
    //   if (distance && distance.Value() == 0.0) { ... }   // 영역 안
    Result<double> TryDistanceToShape(const Vec3d& point) const noexcept;

protected:
    // 크기 필드 setter의 Apply다. bounds는 바로 버린다. 나머지 효과는 편집이면 미루고(World::
    // FlushDeferredEditEffects가 OnGeometryEdited를 부른다), 실행 중 API면 ChangeShapeSize가 바로
    // 한다(Docs/Design/WorldEditing.ko.md 3.1절 3항).
    void OnShapeSizeAssigned() noexcept;

    // 실행 중 API가 크기를 바꾸고 효과를 바로 한다. assign은 생성 setter를 부르고 그 결과를
    // 돌려준다. written은 새 값이 필드에 들어갔는지다: setter는 대입한 뒤 통지에서 실패할 수
    // 있으므로(Busy) 그때도 효과를 하고 그 오류를 돌려준다. 값을 검사하고 같은 값을 거르는 일은
    // 부르는 쪽이 한다.
    template <class Assign, class Written>
    Result<void> ChangeShapeSize(Assign&& assign, Written&& written) noexcept {
        const bool held = HoldEditEffect(EditEffect::Geometry);
        Result<void> assigned = assign();
        if (!assigned && !written()) {
            if (!held) {
                ReleaseEditEffect(EditEffect::Geometry);
            }

            return assigned;
        }

        ReleaseEditEffect(EditEffect::Geometry);
        ApplyShapeSize();
        return assigned;
    }

    // 편집한 크기를 적용한다: Render 상태를 고치고, body를 새로 만들고(24.3.10절), 자식에게 알린다.
    void OnGeometryEdited() noexcept final;

    // 지역 bounds다(파생이 채운다 — Shape는 boundsScale을 곱하지 않는다, UE와 같다).
    bool TryLocalBounds(ComponentBounds& local) const noexcept override = 0;

    // Render 상태는 시각화 접점 항목이다(Renderer 39.5e절 RS13d2c). 다른 상태는
    // PrimitiveComponent다.
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;

    void RefreshShape() noexcept;
    // 실행 중에 바꾼 크기를 적용한다. body는 다시 만들지 않고 형상만 바꾼다(UE SetBoxExtent 등의
    // UpdateBounds·UpdateBodySetup·MarkRenderStateDirty). 자식에게 알린다.
    void ApplyShapeSize() noexcept;
#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "shapeColor",
                   Edit, Advanced, Category = "Shape", Help = "Color used to draw the shape.")
    Color shapeColor_ = DefaultShapeColor;
    ROCKS_SETTER(AssignShapeColor, shapeColor_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "lineThickness", Edit, Category = "Shape", Min = 0,
                   Help = "Line thickness used to draw the shape.")
    float lineThickness_ = 0.0f;
    ROCKS_SETTER(AssignLineThickness, lineThickness_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnNavigationFieldAssigned", Name = "dynamicObstacle",
                   Edit, Category = "Navigation",
                   Help = "Treat the shape as a dynamic obstacle for navigation.")
    bool dynamicObstacle_ = false;
    ROCKS_SETTER(AssignDynamicObstacle, dynamicObstacle_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnNavigationFieldAssigned",
                   Name = "dynamicObstacleArea", Edit, Category = "Navigation",
                   Help = "Navigation area painted by the dynamic obstacle; empty uses Obstacle.")
    Name dynamicObstacleArea_;
    ROCKS_SETTER(AssignDynamicObstacleArea, dynamicObstacleArea_)

private:
    ROCKS_NATIVE() RenderVisualizerSlot visualizer_;
};

} // namespace rocks
