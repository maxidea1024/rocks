#pragma once

#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <World/Environment/ReflectionSourceType.h>
#include <World/SceneComponent.h>

namespace rocks {

// 반사 캡처의 기반이다(UE UReflectionCaptureComponent — Docs/Design/EngineRuntime 27.6절). 생성자
// Mobility는 Static이다(UE "실행 중 바꾸면 안 된다"). 렌더 연결(Docs/Design/Renderer 30.3절 RS7b):
// 보이면 렌더 장면에 항목 하나를 넣고(RenderLightScene — 광원·안개와 같은 접점), 렌더러가 장면에
// 들어오거나 찍은 그림이 달라지는 값이 바뀔 때, RefreshCapture를 부를 때 다시 찍는다(53.9절).
// 파생: Sphere·Box·PlaneReflectionCaptureComponent. Plane은 데이터만 받고 그리지 않는다(UE도
// 셰이더 식이 없다 — 53.9절 FUD17).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(Abstract)
class ROCKS_WORLD_API ReflectionCaptureComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // UE 생성자 기본값이다(ReflectionCaptureComponent.cpp:768–780).
    static constexpr float DefaultRuntimeSkylightScale = 0.1f;

    explicit ReflectionCaptureComponent(Allocator& allocator) noexcept
        : SceneComponent(allocator), cubemap_(allocator) {
        SetMobility(ComponentMobility::Static);
    }

    ReflectionSourceType SourceType() const noexcept {
        return sourceType_;
    }

    // 오류: 범위 밖 enum.
    Result<void> SetSourceType(ReflectionSourceType type) noexcept;

    // 지정 cubemap 참조다(UE Cubemap — sourceType이 SpecifiedCubemap일 때 쓴다, 없으면 null). 대상
    // 클래스(TextureCube)는 렌더 연결이 해석 때 검사한다. 하위 객체 경로는 쓰지 않는다.
    const SoftObjectRef<Object>& Cubemap() const noexcept {
        return cubemap_;
    }

    // 지정 cubemap을 바꾼다(같은 값이면 아무것도 하지 않는다 — 렌더 상태를 다시 만든다, 텍스처가
    // 준비된 뒤 capture가 간다, Docs/Design/Renderer 30.3절 RS7b5a). 오류: 잘못된 soft 참조 값,
    // 할당 실패(값 유지).
    //
    // 사용 예:
    //   SoftObjectRef<Object> cube(allocator);
    //   (void)cube.TryAssign(roomCubeAsset, {});
    //   (void)capture.SetSourceType(ReflectionSourceType::SpecifiedCubemap);
    //   (void)capture.SetCubemap(cube);
    Result<void> SetCubemap(const SoftObjectRef<Object>& cubemap) noexcept;

    float SourceCubemapAngle() const noexcept {
        return sourceCubemapAngle_;
    }

    // 오류: 비유한(UE는 UIMin·UIMax [0, 360]뿐이라 범위로 막지 않는다).
    Result<void> SetSourceCubemapAngle(float degrees) noexcept;

    float Brightness() const noexcept {
        return brightness_;
    }

    // 오류: 비유한(아래 거리도 같다 — UE에 UIMin뿐이다).
    Result<void> SetBrightness(float brightness) noexcept;

    // 캡처 위치 offset(cm, 월드 공간)이다.
    const Vec3d& CaptureOffset() const noexcept {
        return captureOffset_;
    }

    // 오류: 비유한 성분.
    Result<void> SetCaptureOffset(const Vec3d& offset) noexcept;

    // 실행 중 캡처에서 하늘광에 곱하는 배율이다(UE RuntimeSkylightScale).
    const LinearColor& RuntimeSkylightScale() const noexcept {
        return runtimeSkylightScale_;
    }

    // 오류: 비유한 성분.
    Result<void> SetRuntimeSkylightScale(const LinearColor& scale) noexcept;

    bool UsesRuntimeCapture() const noexcept {
        return runtimeCapture_;
    }

    void SetRuntimeCapture(bool runtime) noexcept;

    float MaxViewDistance() const noexcept {
        return maxViewDistance_;
    }

    Result<void> SetMaxViewDistance(float distance) noexcept;

    // 실행 중 캡처의 먼 평면을 maxViewDistance로 둘지다(UE bFiniteFarPlane).
    bool HasFiniteFarPlane() const noexcept {
        return finiteFarPlane_;
    }

    void SetFiniteFarPlane(bool finite) noexcept;

    // 값이 그대로여도 다시 찍게 한다(UE RefreshCapture — Renderer 53.9절). 문이 열리거나 조명이
    // 바뀐 뒤처럼 주변이 달라졌을 때 부른다. immediate는 프레임 예산을 기다리지 않고 다음 프레임에
    // 찍는다. smoothBlend는 render.reflection_capture.smooth_blend_time 동안 옛 반사에서 새 반사로
    // 바꾼다. 렌더 장면에 없는 capture(숨김·월드 없음)는 무동작이다 — 들어올 때 새로 찍는다.
    //
    // 사용 예:
    //   door.Open();
    //   hallCapture.RefreshCapture(false, true);
    void RefreshCapture(bool immediate = false, bool smoothBlend = false) noexcept;

    // 영향 경계 구 반지름(cm)이다(UE GetInfluenceBoundingRadius — 파생마다 다르다).
    virtual double InfluenceBoundingRadius() const noexcept = 0;

    // 렌더 장면에 항목이 있는가다(시험·진단).
    bool HasRenderCapture() const noexcept {
        return renderCaptureGeneration_ != 0;
    }

protected:
    // 고른 동안 그리는 안쪽 모양의 색이다(UE ReflectionCaptureComponent.cpp:310).
    static constexpr Color InnerShapeColor = Color(100, 90, 40, 255);

    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
    void OnTransformUpdated() noexcept override;
    // 셰이딩·찍기 값이 바뀌었음을 알린다(항목 id는 그대로다 — 다시 만들면 반사가 잠깐 사라진다).
    void MarkCaptureValuesDirty() noexcept;

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCaptureValuesDirty", Name = "sourceType", Edit,
                   Category = "Reflection Capture", DisplayName = "Reflection Source Type",
                   Help = "Where the capture gets its reflection.")
    ReflectionSourceType sourceType_ = ReflectionSourceType::CapturedScene;
    ROCKS_SETTER(AssignSourceType, sourceType_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCaptureValuesDirty", Name = "cubemap", Edit,
                   Category = "Reflection Capture",
                   EnableIf = "sourceType == ReflectionSourceType::SpecifiedCubemap",
                   Help = "Cube texture used when the source type is a specified cubemap.")
    SoftObjectRef<Object> cubemap_;
    ROCKS_SETTER(AssignCubemap, cubemap_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCaptureValuesDirty", Name = "sourceCubemapAngle",
                   Edit, Category = "Reflection Capture", SliderMin = 0, SliderMax = 360,
                   Units = "Degrees",
                   EnableIf = "sourceType == ReflectionSourceType::SpecifiedCubemap",
                   Help = "Rotation of the source cubemap around the up axis.")
    float sourceCubemapAngle_ = 0.0f;
    ROCKS_SETTER(AssignSourceCubemapAngle, sourceCubemapAngle_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCaptureValuesDirty", Name = "brightness", Edit,
                   Category = "Reflection Capture", SliderMin = 0.5, SliderMax = 4,
                   Help = "Brightness of the captured reflection.")
    float brightness_ = 1.0f;
    ROCKS_SETTER(AssignBrightness, brightness_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCaptureValuesDirty", Name = "captureOffset", Edit,
                   Advanced, Category = "Reflection Capture", Units = "Centimeters",
                   Help = "Offset of the capture point from the component.")
    Vec3d captureOffset_;
    ROCKS_SETTER(AssignCaptureOffset, captureOffset_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCaptureValuesDirty",
                   Name = "runtimeSkylightScale", Edit, Category = "Reflection Capture",
                   Help = "Scale applied to the sky light in runtime captures.")
    LinearColor runtimeSkylightScale_ =
        LinearColor(DefaultRuntimeSkylightScale, DefaultRuntimeSkylightScale,
                    DefaultRuntimeSkylightScale, 1.0f);
    ROCKS_SETTER(AssignRuntimeSkylightScale, runtimeSkylightScale_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCaptureValuesDirty", Name = "runtimeCapture",
                   Edit, Category = "Runtime Capture",
                   Help = "Capture the reflection at runtime instead of loading a baked one.")
    bool runtimeCapture_ = false;
    ROCKS_SETTER(AssignRuntimeCapture, runtimeCapture_)
    ROCKS_PROPERTY(
        ReadOnly, Notify, Apply = "MarkCaptureValuesDirty", Name = "maxViewDistance", Edit,
        Category = "Runtime Capture", ShowIf = "runtimeCapture", SliderMin = 0, SliderMax = 100000,
        Units = "Centimeters",
        Help = "Distance beyond which runtime captures skip geometry. Zero means no limit.")
    float maxViewDistance_ = 0.0f;
    ROCKS_SETTER(AssignMaxViewDistance, maxViewDistance_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkCaptureValuesDirty", Name = "finiteFarPlane",
                   Edit, Category = "Runtime Capture",
                   ShowIf = "runtimeCapture && maxViewDistance > 0",
                   Help = "Use the max view distance as the far plane of runtime captures.")
    bool finiteFarPlane_ = false;
    ROCKS_SETTER(AssignFiniteFarPlane, finiteFarPlane_)
    // 렌더 장면 항목 handle이다(RenderLightScene::AddLight — generation 0이면 없음).
    ROCKS_NATIVE() uint32 renderCaptureIndex_ = 0;
    ROCKS_NATIVE() uint32 renderCaptureGeneration_ = 0;
};

} // namespace rocks
