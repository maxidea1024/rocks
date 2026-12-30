#pragma once

#include "SkyCarrierTunnel.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>
#include <World/PostProcess/PostProcessSettings.h>

namespace rocks {

class AssetManager;

} // namespace rocks

namespace sandbox {

// 터널의 부품과 등을 보이고 숨기며, 카메라가 터널에 드나드는 동안 빛을 맞추는
// 액터다(Docs/Design/SkyCarrierDemo.ko.md "터널").
//
// - 투어 중에는 터널 장면에서만 보인다. 자유 이동 중에는 늘 보인다.
// - 보이는 동안 자동 노출의 범위를 넓힌다. 자유 이동 중에는 터널에 가까울 때만 넓힌다.
// - 하늘빛은 벽에 가려지지 않으므로 카메라가 안에 있는 동안 줄인다. 해의 간접광은 끈다.
// - 간접광이 벽의 가림을 스스로 계산하면(Radia) 안쪽 재질을 가림 없는 것으로 바꾼다.
//
// 스레드: World의 게임 스레드 전용이다.
class SkyCarrierTunnel final : public rocks::Actor {
    ROCKS_NATIVE_TYPE(SkyCarrierTunnel, rocks::Actor, 0x3fd81a6be4075c92ull, 0x86b2e97d410ca35full)

public:
    explicit SkyCarrierTunnel(rocks::Allocator& allocator) noexcept;

    // origin은 항모의 자리(월드 cm), tour는 SkyCarrierTourCamera, effects는 화면 전체의
    // PostProcessComponent, skyLight는 SkyLightComponent, sun은 DirectionalLightComponent다.
    // FinishSpawning 전에 부른다.
    void Setup(const rocks::Vec3d& origin, rocks::ObjectHandle tour, rocks::ObjectHandle effects,
               rocks::ObjectHandle skyLight, rocks::ObjectHandle sun) noexcept {
        origin_ = origin;
        tour_ = tour;
        effects_ = effects;
        skyLight_ = skyLight;
        sun_ = sun;
    }

    // 보이고 숨길 부품이나 등의 root를 더한다. null은 무시한다. 오류: 목록 할당 실패 OutOfMemory.
    rocks::Result<void> AddPart(rocks::ObjectHandle root) noexcept;

    // 안쪽 재질 한 쌍을 더한다: closed는 하늘빛을 막는 것, open은 막지 않는 것이다. 하나라도
    // null이면 무시한다. 오류: 목록 할당 실패 OutOfMemory.
    rocks::Result<void> AddLook(rocks::AssetId closed, rocks::AssetId open) noexcept;

    // 안쪽 재질을 막지 않는 것(open) 또는 막는 것으로 바꾼다. 메시가 올라온 부품부터 다음 틱에
    // 바뀐다. 이미 그 상태면 무동작이다.
    void SetOpen(bool open) noexcept;

    void OnStart() noexcept override;
    void OnTick(const rocks::TickContext& context) noexcept override;

private:
    struct Look {
        rocks::AssetId closed;
        rocks::AssetId open;
    };

    void Show(bool shown) noexcept;
    // 아직 바꾸지 않은 부품의 재질을 바꾼다. 메시가 올라오지 않은 부품에서 멈추고 다음 틱에 잇는다.
    void ApplyLooks() noexcept;
    // 노출 범위를 넓힌 정도(0–1)와 하늘빛의 세기 배율을 넣는다. 거의 같은 값이면 무동작이다.
    void SetLight(double wide, double sky) noexcept;
    // 해의 간접광을 켜고 끈다. 이미 그 상태면 무동작이다.
    void SetSunIndirect(bool lit) noexcept;
    // 실패는 한 번만 Error 로그로 남긴다.
    void Check(const rocks::Result<void>& changed) noexcept;

    rocks::Vec3d origin_;
    rocks::ObjectHandle tour_;
    rocks::ObjectHandle effects_;
    rocks::ObjectHandle skyLight_;
    rocks::ObjectHandle sun_;
    rocks::Array<rocks::ObjectHandle> parts_;
    rocks::Array<Look> looks_;
    // 재질이 open_과 맞는 앞쪽 부품의 수다.
    rocks::usize dressed_ = 0;
    // 시작할 때의 화면 설정과 하늘빛의 세기다.
    rocks::PostProcessSettings settings_;
    float skyIntensity_ = 1.0f;
    float sunIndirect_ = 1.0f;
    double wide_ = 0.0;
    double sky_ = 1.0;
    bool shown_ = true;
    bool sunLit_ = true;
    bool open_ = false;
    bool failed_ = false;
};

// 터널 전체와 그 액터를 둔다. 인자는 SkyCarrierTunnel::Setup과 같다. 메시가 없으면 Error 로그를
// 남기고 그 자리를 비운다. 오류: 액터 생성 실패.
rocks::Result<void> SpawnSkyCarrierTunnel(rocks::World& world, const rocks::AssetManager& manager,
                                          const rocks::Vec3d& origin, rocks::ObjectHandle tour,
                                          rocks::ObjectHandle effects, rocks::ObjectHandle skyLight,
                                          rocks::ObjectHandle sun) noexcept;

// world에 있는 터널의 안쪽 재질을 바꾼다(SkyCarrierTunnel::SetOpen). 터널이 없으면 무동작이다.
void SetSkyCarrierTunnelOpen(rocks::World& world, bool open) noexcept;

} // namespace sandbox
