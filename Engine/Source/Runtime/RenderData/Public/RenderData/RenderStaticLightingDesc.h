#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector4.h>
#include <RenderData/RenderIds.h>

// 구운 정적 조명의 장면 데이터다(Docs/Design/Renderer 30.6.3절 RS7e1, Docs/Design/Ignis 11장). 게임
// lane이 Level의 굽기 결과(LevelLightingData)를 atlas와 인스턴스 값으로 옮긴다. atlas는 메시처럼
// 렌더러 전역 테이블이다.
//
// 사용 예(게임 lane):
//   render::RenderLightmapAtlasAdd add;
//   add.id = atlasId;
//   add.desc.coefficients = coefficientTexture;
//   changes.lightmapAtlasAdds = Span<const render::RenderLightmapAtlasAdd>(&add, 1);
//   instance.staticLighting.atlas = atlasId;
namespace rocks::render {

// 라이트맵 양자화 되돌리기 쌍의 원소 수다(색·방향 — LightmapCoefficientPairSize와 같다).
inline constexpr uint32 RenderLightmapCoefficientCount = 2;
// 정적 그림자 mask 채널 표지의 모든 bit다(채널 0–3).
inline constexpr uint32 RenderStaticShadowChannelMask = 0xF;

// 라이트맵 atlas 한 장 묶음이다. 텍스처는 렌더 lane 텍스처 참조이고 모두 올라간 뒤에
// 보낸다(30.6.11절 — 구운 결과는 그 Level의 atlas가 모두 준비된 뒤에 쓴다).
struct RenderLightmapAtlasDesc {
    // 계수 텍스처다(가로 X, 세로 2Y — 위 절반이 색, 아래 절반이 방향). 반드시 있다.
    RenderTextureRef coefficients;
    // 하늘 가림이다(없으면 가림 없음 (0.5, 0.5, 1, 1)로 읽는다).
    RenderTextureRef skyOcclusion;
    // 정적 그림자 거리다(없으면 1로 읽는다).
    RenderTextureRef staticShadow;
    // 고품질 계수인가다. 셰이더 형식의 품질과 같아야 한다(TargetProfile highQualityLightmaps).
    bool highQuality = true;
};

struct RenderLightmapAtlasAdd {
    RenderLightmapAtlasId id;
    RenderLightmapAtlasDesc desc;
};

// 인스턴스 하나의 구운 조명 값이다. 바꾸려면 인스턴스를 다시 추가한다(UE 프록시 재생성과 같다).
struct RenderStaticLightingDesc {
    // null이면 라이트맵이 없다(나머지 값을 읽지 않는다).
    RenderLightmapAtlasId atlas;
    // 메시의 라이트맵 UV 채널이다.
    uint32 texCoordIndex = 0;
    // atlas 안 자리다(xy 배율, zw 시작). 라이트맵과 그림자 mask가 같이 쓴다(Ignis 9.3절).
    Vec4 coordinateScaleBias = Vec4(1.0f, 1.0f, 0.0f, 0.0f);
    // atlas 품질에 맞는 쌍의 양자화 되돌리기다(NormalizeLightmapScaleAdd를 거친 값).
    Vec4 scaleVectors[RenderLightmapCoefficientCount];
    Vec4 addVectors[RenderLightmapCoefficientCount];
    // 정적 그림자 채널 bit 0–3이다(0이면 그림자 mask가 없다).
    uint32 shadowChannelMask = 0;
    // 채널마다 1 ÷ 반그림자 폭이다.
    Vec4 invUniformPenumbraSize;
};

} // namespace rocks::render
