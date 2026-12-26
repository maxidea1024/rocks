#pragma once

#include <Base/Compiler.h>
#include <Meta/Annotations.h>
#include <World/Environment/HeightFogSettings.h>
#include <World/SceneComponent.h>

namespace rocks {

// 높이에 따라 짙어지는 안개다(UE UExponentialHeightFogComponent — 이름은 ComponentCatalog CD6,
// Docs/Design/EngineRuntime 27.3절). 안개 높이는 컴포넌트 월드 Z다. Render 상태는 광원과 같은
// RenderLightScene에 들어가고(Renderer 28.2절 — 렌더 장면은 첫 안개를 쓴다), 값·위치가 바뀌면 다시
// 보낸다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Height Fog", Category = "Rendering")
class ROCKS_WORLD_API HeightFogComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // 안개가 보이는 최소 밀도 합·불투명도(UE UE_DELTA 1e-5 — UnrealMathUtility.h:186)와 밀도의 표시
    // 배율(1000 — UE "artist scale")이다. UE처럼 float로 비교한다.
    static constexpr float VisibilityEpsilon = 1.0e-5f;
    static constexpr float DensityArtistScale = 1000.0f;

    explicit HeightFogComponent(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 뷰포트 아이콘이다(Docs/Design/RocksStrata 45.3절).
    AssetId EditorSprite() const noexcept override;
#endif

    const HeightFogSettings& Settings() const noexcept {
        return settings_;
    }

    // 오류: 범위 밖(InvalidArgument — 바뀌지 않는다). UE 안개 setter처럼 Mobility는 보지 않는다.
    Result<void> SetSettings(const HeightFogSettings& settings) noexcept;

    // (밀도 + 둘째 밀도) × 1000 > 1e-5이고 최대 불투명도 > 1e-5다(UE AddFogIfNeeded — :126).
    bool IsFogVisible() const noexcept;

    // 첫 겹·둘째 겹 높이(cm, 월드 Z — UE :135, SceneCore.cpp:398)다.
    double FogHeight() const noexcept;
    double SecondFogHeight() const noexcept;

protected:
    bool WantsSystemState(SystemStateKind kind) const noexcept override;
    Result<void> CreateSystemState(SystemStateKind kind) noexcept override;
    void DestroySystemState(SystemStateKind kind) noexcept override;
    void OnTransformUpdated() noexcept override;

#if ROCKS_WITH_EDITOR_DATA
    Result<void> SettleEditedField(Guid field) noexcept override;
#endif

private:
    ROCKS_PROPERTY(ReadOnly, Notify, Apply = "MarkRenderStateDirtyIfPresent", Name = "settings",
                   Edit, Category = "Exponential Height Fog Component", FlattenStruct)
    HeightFogSettings settings_;
    ROCKS_SETTER(AssignSettings, settings_)
    // 렌더 장면 항목(RenderLightScene — generation 0이면 없음)이다.
    ROCKS_NATIVE() uint32 renderFogIndex_ = 0;
    ROCKS_NATIVE() uint32 renderFogGeneration_ = 0;
};

} // namespace rocks
