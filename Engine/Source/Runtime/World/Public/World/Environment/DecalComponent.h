#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <World/SceneComponent.h>

namespace rocks {

// 표면에 투영하는 decal이다(UE UDecalComponent — Docs/Design/EngineRuntime 27.4절). 지역 X축이 투영
// 방향인 상자(반 크기 DecalSize) 안의 표면에 DeferredDecal 영역 머티리얼을 그린다. 텍스처의
// 오른쪽(U)은 지역 +Z, 아래쪽(V)은 지역 +Y다(UE와 같다).
//   (void)decal.SetMaterial(marking);                   // DeferredDecal 영역
//   (void)decal.SetDecalSize(Vec3d(20.0, 100.0, 100.0)); // 깊이 40 cm, 2 m × 2 m
//
// 렌더 상태는 광원과 같은 RenderLightScene에 들어간다. 값이 바뀌면 Render 상태를 다시 만들고(UE
// MarkRenderStateDirty), 변환만 바뀌면 값을 다시 보낸다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Decal", Category = "Rendering")
class ROCKS_WORLD_API DecalComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // UE 생성자 기본값이다(DecalComponent.cpp:233–241).
    static constexpr float DefaultFadeScreenSize = 0.01f;
    static constexpr double DefaultSizeX = 128.0;
    static constexpr double DefaultSizeYZ = 256.0;
#if ROCKS_WITH_EDITOR_DATA
    // 뷰포트 방향 화살표 색이다(UE DecalActor.cpp:60).
    static constexpr Color EditorArrowDefaultColor = Color(80, 80, 200, 255);
#endif

    explicit DecalComponent(Allocator& allocator) noexcept;

#if ROCKS_WITH_EDITOR_DATA
    // 뷰포트 아이콘과 방향 화살표다(Docs/Design/RocksStrata 45.3절).
    AssetId EditorSprite() const noexcept override;
    Optional<Color> EditorArrowColor() const noexcept override;
#endif

    int32 SortOrder() const noexcept {
        return sortOrder_;
    }

    void SetSortOrder(int32 order) noexcept;

    float FadeScreenSize() const noexcept {
        return fadeScreenSize_;
    }

    // 오류: 비유한(아래 시간·크기 setter도 같다 — UE에 범위 제한이 없다).
    Result<void> SetFadeScreenSize(float size) noexcept;

    float FadeStartDelay() const noexcept {
        return fadeStartDelay_;
    }

    float FadeDuration() const noexcept {
        return fadeDuration_;
    }

    float FadeInStartDelay() const noexcept {
        return fadeInStartDelay_;
    }

    float FadeInDuration() const noexcept {
        return fadeInDuration_;
    }

    bool DestroysOwnerAfterFade() const noexcept {
        return destroyOwnerAfterFade_;
    }

    // 사라지기 시작할 때·걸리는 시간(초)을 정하고 수명을 그 합으로 둔다(UE SetFadeOut — :318). 합이
    // 넘쳐도 InvalidArgument다(바뀌지 않는다). 사라지는 시간만 지금부터 다시 센다: 나타나기는
    // 처음부터 다시 하지 않는다(UE UpdateDecalFadeOutTime).
    Result<void> SetFadeOut(float startDelay, float duration,
                            bool destroyOwnerAfterFade = true) noexcept;

    // 나타나기 시작할 때·걸리는 시간(초)이다(UE SetFadeIn — :339). 나타나는 시간만 지금부터 다시
    // 센다.
    Result<void> SetFadeIn(float startDelay, float duration) noexcept;

    // DeferredDecal 영역 머티리얼이다(UE DecalMaterial — 비면 그리지 않는다).
    const SoftObjectRef<Object>& Material() const noexcept {
        return material_;
    }

    // 오류: 잘못된 참조(SoftObjectRef::Validate).
    Result<void> SetMaterial(const SoftObjectRef<Object>& material) noexcept;

    // 사라지기·나타나기를 세는 시작 시각(World 게임 시간, 초)이다: Render 상태를 만든 때(UE
    // InitializationWorldTimeSeconds — 다른 값이 바뀌어 다시 만들면 둘 다 처음부터다)이거나, 그
    // 뒤에 SetFadeOut·SetFadeIn을 부른 때다.
    double FadeOutSpawnTime() const noexcept {
        return fadeOutSpawnTime_;
    }

    double FadeInSpawnTime() const noexcept {
        return fadeInSpawnTime_;
    }

    // 반 크기(cm, 지역 공간 — component scale 제외)다.
    const Vec3d& DecalSize() const noexcept {
        return decalSize_;
    }

    Result<void> SetDecalSize(const Vec3d& size) noexcept;

    const LinearColor& DecalColor() const noexcept {
        return decalColor_;
    }

    // 오류: 비유한 성분.
    Result<void> SetDecalColor(const LinearColor& color) noexcept;

    // 수명(초)을 정한다(UE SetLifeSpan — :270): 0보다 크면 그 시간 뒤 컴포넌트를 파괴하고,
    // destroyOwnerAfterFade이고 fade 시간이 있으면 소유 Actor도 파괴한다. 0 이하는 취소다. 오류:
    // 비유한.
    Result<void> SetLifeSpan(float seconds) noexcept;

    // 남은 수명(초, 없으면 0)이다.
    double RemainingLifeSpan() const noexcept {
        return remainingLife_;
    }

protected:
    // UE BeginPlay(:507): SetLifeSpan(fadeStartDelay + fadeDuration).
    void OnStart() noexcept override;
    // 남은 수명을 센다(World 타이머 대신 — 27.4절 ERD52).
    void OnTick(const TickContext& context) noexcept override;
    // 지역 (0, decalSize, |decalSize|)다(UE CalcBounds — :472).
    bool TryLocalBounds(ComponentBounds& local) const noexcept override;
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
    void OnTransformUpdated() noexcept override;

private:
    // fade 한쪽의 시작 시각을 지금으로 두고 값만 다시 보낸다(Render 상태가 없으면 만들 때 정한다).
    void RestartFade(double& spawnTime) noexcept;
    void RestartFadeOut() noexcept;
    void RestartFadeIn() noexcept;
    void OnDecalSizeAssigned() noexcept;

    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "sortOrder",
                   Edit, Category = "Decal",
                   Help = "Draw order among overlapping decals. Higher values draw on top.")
    int32 sortOrder_ = 0;
    ROCKS_SETTER(AssignSortOrder, sortOrder_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent",
                   Name = "fadeScreenSize", Edit, Category = "Decal",
                   Help = "Screen size below which the decal fades out. Zero never fades.")
    float fadeScreenSize_ = DefaultFadeScreenSize;
    ROCKS_SETTER(AssignFadeScreenSize, fadeScreenSize_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "RestartFadeOut", Name = "fadeStartDelay", Edit,
                   Category = "Decal", Units = "Seconds",
                   Help = "Time before the decal starts fading out.")
    float fadeStartDelay_ = 0.0f;
    ROCKS_SETTER(AssignFadeStartDelay, fadeStartDelay_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "RestartFadeOut", Name = "fadeDuration", Edit,
                   Category = "Decal", Units = "Seconds",
                   Help = "Time the decal takes to fade out. Zero never fades out.")
    float fadeDuration_ = 0.0f;
    ROCKS_SETTER(AssignFadeDuration, fadeDuration_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "RestartFadeIn", Name = "fadeInStartDelay", Edit,
                   Category = "Decal", Units = "Seconds",
                   Help = "Time before the decal starts fading in.")
    float fadeInStartDelay_ = 0.0f;
    ROCKS_SETTER(AssignFadeInStartDelay, fadeInStartDelay_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "RestartFadeIn", Name = "fadeInDuration", Edit,
                   Category = "Decal", Units = "Seconds", Help = "Time the decal takes to fade in.")
    float fadeInDuration_ = 0.0f;
    ROCKS_SETTER(AssignFadeInDuration, fadeInDuration_)
    ROCKS_PROPERTY(ReadOnly, Notify, Name = "destroyOwnerAfterFade", Edit, Category = "Decal",
                   Help = "Destroy the owning actor when the fade out finishes.")
    bool destroyOwnerAfterFade_ = true;
    ROCKS_SETTER(AssignDestroyOwnerAfterFade, destroyOwnerAfterFade_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "OnDecalSizeAssigned", Name = "decalSize", Edit,
                   Category = "Decal", Units = "Centimeters",
                   Help = "Half extent of the decal box.")
    Vec3d decalSize_ = Vec3d(DefaultSizeX, DefaultSizeYZ, DefaultSizeYZ);
    ROCKS_SETTER(AssignDecalSize, decalSize_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "decalColor",
                   Edit, Category = "Decal", Help = "Color multiplied with the decal material.")
    LinearColor decalColor_ = LinearColor::White();
    ROCKS_SETTER(AssignDecalColor, decalColor_)
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "material",
                   Edit, Category = "Decal",
                   Help = "Deferred decal material projected onto surfaces inside the box.")
    SoftObjectRef<Object> material_;
    ROCKS_SETTER(AssignMaterial, material_)
    ROCKS_NATIVE() double remainingLife_ = 0.0;
    ROCKS_NATIVE() double fadeOutSpawnTime_ = 0.0;
    ROCKS_NATIVE() double fadeInSpawnTime_ = 0.0;
    // 렌더 장면 항목(RenderLightScene — generation 0이면 없음)이다.
    ROCKS_NATIVE() uint32 renderDecalIndex_ = 0;
    ROCKS_NATIVE() uint32 renderDecalGeneration_ = 0;
};

} // namespace rocks
