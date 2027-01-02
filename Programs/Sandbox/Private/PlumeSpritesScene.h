#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

namespace sandbox {

// plume-sprites 장면의 효과 시스템 하나다(Docs/Design/Plume/10-Renderers/
// 10.20-Pu6eSandboxScene.ko.md 10.20.3절 표). id는 다시 저장해도 바뀌지 않는다. 소스 쇼케이스
// (EditorSource — 조립·배치)와 레벨 검사(Private — 쿠킹 Sandbox도 씀)가 같은 표를 본다.
struct PlumeSpritesSystem {
    rocks::AssetId id;
    rocks::StringView path;
    // 레벨에서 자동 활성하는지다(PS_SpriteMany는 거짓 — 레벨 검사가 켠다).
    bool autoActivate = true;
    // 이 시스템의 Sprite 렌더러 수다(준비 gate가 기다리는 묶음 수 — 10.20.4절).
    rocks::uint32 spriteRenderers = 1;
};

// 시스템 id의 위 64 bit다(아래는 1부터 차례).
inline constexpr rocks::uint64 PlumeSpritesIdHigh = 0x504c554d45535052ull;

// 장면의 시스템 넷이다(레벨에 두는 차례 — 효과 Y 자리 PlumeSpritesEffectY와 같은 차례).
inline constexpr PlumeSpritesSystem PlumeSpritesSystems[] = {
    {rocks::AssetId{rocks::Guid{PlumeSpritesIdHigh, 1}}, "/Game/Plume/PS_SpriteBasic", true, 1},
    {rocks::AssetId{rocks::Guid{PlumeSpritesIdHigh, 2}}, "/Game/Plume/PS_SpriteDepthSort", true, 1},
    {rocks::AssetId{rocks::Guid{PlumeSpritesIdHigh, 3}}, "/Game/Plume/PS_SpriteOrderHint", true, 2},
    {rocks::AssetId{rocks::Guid{PlumeSpritesIdHigh, 4}}, "/Game/Plume/PS_SpriteMany", false, 1},
};
inline constexpr rocks::usize PlumeSpritesSystemCount =
    sizeof(PlumeSpritesSystems) / sizeof(PlumeSpritesSystems[0]);

// 시스템 표의 차례다.
inline constexpr rocks::usize PlumeSpritesBasic = 0;
inline constexpr rocks::usize PlumeSpritesDepthSort = 1;
inline constexpr rocks::usize PlumeSpritesOrderHint = 2;
inline constexpr rocks::usize PlumeSpritesMany = 3;

// ---- 배치(UE 좌표 — X 앞, Y 오른쪽, Z 위, cm) ----

// 효과는 X 0, Z 100에서 Y 방향으로 나란히 둔다(시스템 표 차례).
inline constexpr double PlumeSpritesEffectX = 0.0;
inline constexpr double PlumeSpritesEffectZ = 100.0;
inline constexpr double PlumeSpritesEffectY[PlumeSpritesSystemCount] = {-450.0, -150.0, 150.0,
                                                                        450.0};

// 카메라 A(PlayerStart와 같은 자리)는 −X에서 +X를, 카메라 B는 +X에서 −X를 본다. 둘 다 수평
// 시야각 90도다.
inline constexpr double PlumeSpritesCameraDistance = 700.0;
inline constexpr double PlumeSpritesCameraZ = 150.0;
inline constexpr double PlumeSpritesCameraFov = 90.0;
inline constexpr rocks::StringView PlumeSpritesViewTag = "PlumeView";
inline constexpr rocks::StringView PlumeSpritesCameraATag = "PlumeCameraA";
inline constexpr rocks::StringView PlumeSpritesCameraBTag = "PlumeCameraB";

// 벽은 두 카메라 뒤 ±X 900에 선 얇은 상자 둘이다(SM_Cube 한 변 100 cm × 배율, M_UnlitConstant).
// 어느 카메라에서도 판정 영역의 배경이 같은 unlit 단색이다.
inline constexpr double PlumeSpritesWallX = 900.0;
inline constexpr double PlumeSpritesWallZ = 150.0;
inline constexpr double PlumeSpritesWallScaleX = 0.1;
inline constexpr double PlumeSpritesWallScaleY = 40.0;
inline constexpr double PlumeSpritesWallScaleZ = 24.0;

// 카메라 이동 단계: 카메라 A가 이 프레임 수 동안 +Y로 이 거리만큼 옮겨 간다.
inline constexpr double PlumeSpritesMoveDistance = 200.0;
inline constexpr rocks::uint32 PlumeSpritesMoveFrames = 60;

} // namespace sandbox
