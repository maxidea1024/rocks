#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class World;

} // namespace rocks

namespace sandbox {

// 공중 항모 데모의 하늘이다: 대기, 해, 하늘빛, 볼륨 구름, 화면 효과. 구름 층과 해의 그림자는 장면에
// 따라 두 벌이고(SkyCarrierSky.cpp), 나머지는 같다. 골짜기 레벨을 만드는 쇼케이스도 같은 하늘을
// 쓴다. 스레드: World의 게임 스레드 전용이다.
enum class SkyCarrierSkyKind : rocks::uint8 {
    // 항모 아래에 구름 바다가 깔린다(M_CarrierClouds).
    Ship,
    // 골짜기 위에 틈 많은 뭉게구름이 뜬다(M_ValleyClouds — Docs/Design/SkyCarrierGlide.ko.md
    // "하늘과 안개").
    Valley
};

// 하늘이 쓰는 에셋이다.
struct SkyCarrierSkyAssets {
    // 구름 머티리얼이다. null이면 그 하늘에는 구름을 바꾸지 않는다.
    rocks::AssetId shipClouds;
    rocks::AssetId valleyClouds;
    // 렌즈 플레어 상의 모양(T_LensBokeh)이다. null이면 엔진의 둥근 모양이다.
    rocks::AssetId lensBokeh;
};

// 하늘을 이루는 컴포넌트다. 구름 머티리얼이 둘 다 null이면 clouds는 null이다.
struct SkyCarrierSkyParts {
    rocks::ObjectHandle sun;
    rocks::ObjectHandle skyLight;
    rocks::ObjectHandle effects;
    rocks::ObjectHandle clouds;
    SkyCarrierSkyAssets assets;
};

// 하늘을 둔다. 오류: 액터 생성 실패, 설정 실패.
rocks::Result<void> SpawnSkyCarrierSky(rocks::World& world, SkyCarrierSkyKind kind,
                                       const SkyCarrierSkyAssets& assets,
                                       SkyCarrierSkyParts& parts) noexcept;

// 놓인 하늘을 kind로 바꾼다. 화면을 자르는 프레임에 부른다(구름의 모양이 통째로 바뀐다). 오류:
// 컴포넌트를 찾지 못하면 그 오류.
rocks::Result<void> SetSkyCarrierSky(rocks::World& world, const SkyCarrierSkyParts& parts,
                                     SkyCarrierSkyKind kind) noexcept;

} // namespace sandbox
