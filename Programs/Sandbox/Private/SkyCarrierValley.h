#pragma once

#include "SkyCarrierSky.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

class AssetManager;

} // namespace rocks

namespace sandbox {

// 활공 장면의 골짜기를 보이고 숨기며 하늘을 갈아 끼우는 액터다(Docs/Design/SkyCarrierGlide.ko.md
// "장소"). 골짜기는 LevelInstanceActor가 읽는 레벨이다.
//
// - 투어 중에는 활공 장면에서만 보인다. 자유 이동 중에는 늘 보인다.
// - 한 번에 보이면 그 프레임이 길어진다. 강습기가 구름 속에 있는 활공 앞뒤의 몇 초에 나눠서
//   보이고 숨긴다. 투어를 활공 가운데에서 시작하면 기다릴 틈이 없으므로 한 번에 보인다.
// - 하늘은 활공의 첫 컷과 끝에서 바꾼다(화면을 자르는 프레임이다). 자유 이동 중에는 카메라가 구름
//   아랫면보다 낮으면 골짜기의 하늘이다.
//
// 스레드: World의 게임 스레드 전용이다.
class SkyCarrierValley final : public rocks::Actor {
    ROCKS_NATIVE_TYPE(SkyCarrierValley, rocks::Actor, 0x71c4e09d5ab3f826ull, 0xa90e5d27c61b48f3ull)

public:
    explicit SkyCarrierValley(rocks::Allocator& allocator) noexcept;

    // tour는 SkyCarrierTourCamera, instance는 골짜기의 LevelInstanceActor, sky는 항모 하늘로 놓인
    // 하늘이다. FinishSpawning 전에 부른다.
    void Setup(rocks::ObjectHandle tour, rocks::ObjectHandle instance,
               const SkyCarrierSkyParts& sky) noexcept {
        tour_ = tour;
        instance_ = instance;
        sky_ = sky;
    }

    void OnTick(const rocks::TickContext& context) noexcept override;

private:
    // 읽은 레벨의 액터를 모은다. 아직 읽는 중이면 거짓이다.
    bool Collect() noexcept;
    // 하늘을 바꾼다. 이미 그 하늘이면 무동작이다.
    void SetSky(SkyCarrierSkyKind kind) noexcept;
    // 앞의 count개를 더 맞춘다.
    void Advance(rocks::usize count) noexcept;
    // 실패는 한 번만 Error 로그로 남긴다.
    void Report(const char* action, rocks::ErrorCode error) noexcept;

    rocks::ObjectHandle tour_;
    rocks::ObjectHandle instance_;
    SkyCarrierSkyParts sky_;
    SkyCarrierSkyKind skyKind_ = SkyCarrierSkyKind::Ship;
    // 모은 레벨과 그 액터다.
    rocks::ObjectHandle level_;
    rocks::Array<rocks::ObjectHandle> parts_;
    // 보임이 shown_과 맞는 앞쪽 액터의 수다.
    rocks::usize done_ = 0;
    bool shown_ = true;
    bool failed_ = false;
};

// 골짜기 레벨과 그 액터를 둔다. 인자는 SkyCarrierValley::Setup과 같다. 쿠킹에 레벨이 없으면 Error
// 로그를 남기고 비워 둔다. 오류: 액터 생성 실패.
rocks::Result<void> SpawnSkyCarrierValley(rocks::World& world, const rocks::AssetManager& manager,
                                          rocks::ObjectHandle tour,
                                          const SkyCarrierSkyParts& sky) noexcept;

} // namespace sandbox
