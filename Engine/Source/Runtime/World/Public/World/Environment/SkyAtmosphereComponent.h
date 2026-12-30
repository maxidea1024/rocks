#pragma once

#include <Base/Compiler.h>
#include <Core/Math/Vector3.h>
#include <Meta/Annotations.h>
#include <World/Environment/SkyAtmosphereSettings.h>
#include <World/SceneComponent.h>

namespace rocks {

// 하늘·공기 원근을 만드는 대기다(UE USkyAtmosphereComponent — Docs/Design/EngineRuntime 27.2절).
// Render 상태는 광원과 같은 RenderLightScene에 들어가고(Renderer 28.5절 — 렌더 장면은 가장 최근에
// 추가된 대기를 쓴다), 값·위치가 바뀌면 다시 보낸다.
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Sky Atmosphere", Category = "Rendering")
class ROCKS_WORLD_API SkyAtmosphereComponent : public SceneComponent {
    ROCKS_GENERATED_BODY()

public:
    // km ↔ cm다(UE SkyAtmosphereCommonData.cpp:15 — CmToSkyUnit 1e-5).
    static constexpr double KilometersPerCentimeter = 1.0e-5;

    explicit SkyAtmosphereComponent(Allocator& allocator) noexcept : SceneComponent(allocator) {
    }

#if ROCKS_WITH_EDITOR_DATA
    // 뷰포트 아이콘이다(Docs/Design/RocksStrata 45.3절).
    AssetId EditorSprite() const noexcept override;
#endif

    const SkyAtmosphereSettings& Settings() const noexcept {
        return settings_;
    }

    // 오류: 범위 밖(IsValidSkyAtmosphereSettings 거짓 — InvalidArgument), 게임 World 초기화 뒤
    // Static (UE AreDynamicDataChangesAllowed — StaticComponentDataChanged). 실패하면 바뀌지
    // 않는다.
    Result<void> SetSettings(const SkyAtmosphereSettings& settings) noexcept;

    // 행성 중심(km)이다(UE SkyAtmosphereCommonData.cpp:166 — 27.2절).
    Vec3d PlanetCenterKm() const noexcept;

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
                   Edit, Category = "Planet", FlattenStruct)
    SkyAtmosphereSettings settings_;
    ROCKS_SETTER(AssignSettings, settings_)
    // 렌더 장면 항목(RenderLightScene — generation 0이면 없음)이다.
    ROCKS_NATIVE() uint32 renderAtmosphereIndex_ = 0;
    ROCKS_NATIVE() uint32 renderAtmosphereGeneration_ = 0;
};

} // namespace rocks
