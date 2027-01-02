#pragma once

#include <Core/Text/StringView.h>
#include <Object/AssetId.h>

// 뷰포트 액터 아이콘 텍스처의 고정 AssetId다(Docs/Design/RocksStrata 45.2절 STD283). 에셋은
// `/Engine/Editor/Sprites/S_<이름>`이고 원본은 `Engine/SourceArt/Editor/Sprites/S_<이름>.png`(같은
// 이름 SVG를 128×128로 래스터화한 것)다. 에디터만 쓰므로 `Engine/Config/EngineContent.json5`의
// 필수 항목에는 넣지 않는다(게임 쿠킹에 들지 않는다). 시험 EditorSprites_EngineAssets가 이
// 테이블과 저장소 에셋을 대조한다. 패키지 형식 판을 올리면 같은 id로 다시 임포트한다
// (`asset-import /Engine/Editor/Sprites/S_<이름> <원본> --asset-id=<이 id>`).
//
// 사용 예(컴포넌트가 자기 아이콘을 정한다):
//   AssetId PointLightComponent::EditorSprite() const noexcept {
//       return editor_sprites::PointLight;
//   }
namespace rocks::editor_sprites {

// 빈 Actor
inline constexpr AssetId Actor{Guid{0xac146c2617d84fa4ull, 0xa3d04c12b88182edull}};
// Point Light
inline constexpr AssetId PointLight{Guid{0xc10a920029c24c93ull, 0x85562c3a0f1b14ecull}};
// Spot Light
inline constexpr AssetId SpotLight{Guid{0x701902b5c68a42deull, 0xb24ac81a6927453cull}};
// Directional Light
inline constexpr AssetId DirectionalLight{Guid{0xcf0344a45ed94a78ull, 0x9038133d8ac48ce4ull}};
// Rect Light
inline constexpr AssetId RectLight{Guid{0x1098530a27bc4808ull, 0xbcfde32f6d8c0522ull}};
// 그림자 채널을 받지 못한 Stationary 광원(RocksStrata 45.9절 — 종류마다의 그림 대신 보인다)
inline constexpr AssetId LightNoShadowChannel{Guid{0x7c004063b26a41b2ull, 0xb1fe0f00deef5f02ull}};
// Sky Light
inline constexpr AssetId SkyLight{Guid{0x7579764449ca4783ull, 0x837077fa0fc82ab5ull}};
// Height Fog·Local Fog Volume
inline constexpr AssetId HeightFog{Guid{0xef9be676bb4a4b1aull, 0x82c1361e0e886fe0ull}};
// Sky Atmosphere
inline constexpr AssetId SkyAtmosphere{Guid{0x86f7840b6f264440ull, 0xadd6eb10754c883bull}};
// Volumetric Cloud
inline constexpr AssetId VolumetricCloud{Guid{0x44a6530f71e748caull, 0xbb5e66804bc05963ull}};
// 데칼
inline constexpr AssetId DecalActor{Guid{0x636749fb48f44625ull, 0x9f8eb83134066c45ull}};
// 구 반사 캡처
inline constexpr AssetId SphereReflectionCapture{
    Guid{0x12d173a735f04c8dull, 0x906b833af8a88cedull}};
// 상자 반사 캡처
inline constexpr AssetId BoxReflectionCapture{Guid{0x54d1017734fd46b2ull, 0x96aada6001e54e25ull}};
// 평면 반사 캡처
inline constexpr AssetId PlaneReflectionCapture{Guid{0x993cbd1c422a44f7ull, 0x81bd27cc6860b628ull}};
// Player Start
inline constexpr AssetId PlayerStart{Guid{0xe5c2f77719c14b5dull, 0x9dae83090ade8150ull}};
// 상자 트리거
inline constexpr AssetId TriggerBox{Guid{0x064a8a5bb1164320ull, 0xb7d6db24f1cc6df1ull}};
// 구 트리거
inline constexpr AssetId TriggerSphere{Guid{0x8321b976f8e547b2ull, 0x8d90d3dd4c2d5130ull}};
// 캡슐 트리거
inline constexpr AssetId TriggerCapsule{Guid{0x64f1072f22ce4b76ull, 0x836e2fd7e2b668d9ull}};
// 지형 spline의 점(지형 8.12.5절 — Actor 아이콘이 아니라 Splines 도구의 표시다)
inline constexpr AssetId TerrainSplinePoint{Guid{0xc95a1d5f94c7429bull, 0xac5710a9eccb1d07ull}};
// 소리(EngineAudio의 AudioComponent)
inline constexpr AssetId AudioComponent{Guid{0x9f2b6d0e4c8147a5ull, 0xb3e17a95d2c0684full}};
// 진동(Gameplay의 HapticComponent)
inline constexpr AssetId HapticComponent{Guid{0xf34bdf3537264437ull, 0x987c2a41888c0bf1ull}};
// 월드 글자(WorldText의 TextRenderActor)
inline constexpr AssetId TextRenderActor{Guid{0x999696e97fcf4809ull, 0x943836e3bd4c6573ull}};

// 아이콘 하나의 에셋 이름과 id다.
struct NamedSprite {
    // `/Engine/Editor/Sprites/` 아래의 에셋 이름이다.
    StringView name;
    AssetId id;
};

// 모든 아이콘이다(에셋 대조 시험용).
inline constexpr NamedSprite All[] = {
    {"S_Actor", Actor},
    {"S_PointLight", PointLight},
    {"S_SpotLight", SpotLight},
    {"S_DirectionalLight", DirectionalLight},
    {"S_RectLight", RectLight},
    {"S_LightNoShadowChannel", LightNoShadowChannel},
    {"S_SkyLight", SkyLight},
    {"S_HeightFog", HeightFog},
    {"S_SkyAtmosphere", SkyAtmosphere},
    {"S_VolumetricCloud", VolumetricCloud},
    {"S_DecalActor", DecalActor},
    {"S_SphereReflectionCapture", SphereReflectionCapture},
    {"S_BoxReflectionCapture", BoxReflectionCapture},
    {"S_PlaneReflectionCapture", PlaneReflectionCapture},
    {"S_PlayerStart", PlayerStart},
    {"S_TriggerBox", TriggerBox},
    {"S_TriggerSphere", TriggerSphere},
    {"S_TriggerCapsule", TriggerCapsule},
    {"S_TerrainSplinePoint", TerrainSplinePoint},
    {"S_AudioComponent", AudioComponent},
    {"S_HapticComponent", HapticComponent},
    {"S_TextRenderActor", TextRenderActor},
};

} // namespace rocks::editor_sprites
