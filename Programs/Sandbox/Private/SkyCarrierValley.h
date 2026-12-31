#pragma once

#include "SkyCarrierGlideLook.h"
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
// - 한 번에 보이면 그 프레임이 길어진다. 항모의 구름 바다가 골짜기를 가리고 있는 활공 앞뒤의 몇
//   초에 나눠서 보이고 숨긴다. 투어를 활공 가운데에서 시작하면 기다릴 틈이 없으므로 한 번에 보인다.
// - 하늘은 활공의 첫 컷과 끝에서 바꾼다(화면을 자르는 프레임이다). 자유 이동 중에는 카메라가 구름
//   아랫면보다 낮으면 골짜기의 하늘이다.
// - 컷마다 빛과 색을 바꾼다(SkyCarrierGlideLook.h). 항모의 하늘로 돌아가면 색 보정을 끈다.
// - 레벨의 안개는 하늘과 함께 켜고 끈다. 반사 캡처는 장면에 들어올 때 한 번 찍으므로 골짜기가 다
//   보이고 하늘이 바뀐 뒤 잠깐 기다렸다가 들인다. 바꾼 구름의 셰이더가 준비되고 하늘빛을 새로 찍을
//   때까지다. 바로 들이면 구름 없는 하늘이 물에 비친다.
// - 있는 동안 지형의 풀 설정을 이 장면의 속도에 맞춘다.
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

    void OnStart() noexcept override;
    void OnTick(const rocks::TickContext& context) noexcept override;
    void OnDestroy(rocks::EndPlayReason reason) noexcept override;

private:
    // 읽은 레벨의 액터를 모은다. 아직 읽는 중이면 모은 것이 비어 있다.
    void Collect() noexcept;
    // 하늘을 바꾼다. 이미 그 하늘이면 무동작이다.
    void SetSky(SkyCarrierSkyKind kind) noexcept;
    // 하늘과 함께 켜는 액터를 맞춘다. 반사 캡처는 늦게 켜고 바로 끈다. seconds는 이번 프레임의
    // 길이다.
    void ShowAir(bool shown, double seconds) noexcept;
    // 컷의 빛과 색이다. 이미 그것이면 무동작이다.
    void SetLook(rocks::uint32 look) noexcept;
    void Show(rocks::ObjectHandle actor, bool shown) noexcept;
    // 앞의 count개를 더 맞춘다.
    void Advance(rocks::usize count) noexcept;
    // 실패는 한 번만 Error 로그로 남긴다.
    void Report(const char* action, rocks::ErrorCode error) noexcept;

    rocks::ObjectHandle tour_;
    rocks::ObjectHandle instance_;
    SkyCarrierSkyParts sky_;
    SkyCarrierSkyKind skyKind_ = SkyCarrierSkyKind::Ship;
    rocks::uint32 look_ = SkyCarrierGlideNoLook;
    // 모은 레벨과 그 액터다.
    rocks::ObjectHandle level_;
    rocks::Array<rocks::ObjectHandle> parts_;
    // 하늘과 함께 켜는 액터다.
    rocks::Array<rocks::ObjectHandle> fogs_;
    rocks::Array<rocks::ObjectHandle> captures_;
    // 안개의 HeightFogComponent다.
    rocks::Array<rocks::ObjectHandle> airs_;
    // 골짜기의 하늘이 된 뒤 흐른 시간(초)이다.
    double airSeconds_ = 0.0;
    // 보임이 shown_과 맞는 앞쪽 액터의 수다.
    rocks::usize done_ = 0;
    bool shown_ = true;
    bool fogsShown_ = true;
    bool capturesShown_ = true;
    bool failed_ = false;
};

// 골짜기 레벨과 그 액터를 둔다. 인자는 SkyCarrierValley::Setup과 같다. 쿠킹에 레벨이 없으면 Error
// 로그를 남기고 비워 둔다. 오류: 액터 생성 실패.
rocks::Result<void> SpawnSkyCarrierValley(rocks::World& world, const rocks::AssetManager& manager,
                                          rocks::ObjectHandle tour,
                                          const SkyCarrierSkyParts& sky) noexcept;

} // namespace sandbox
