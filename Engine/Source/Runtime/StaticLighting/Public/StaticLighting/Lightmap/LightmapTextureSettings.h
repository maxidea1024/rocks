#pragma once

#include <Base/Compiler.h>
#include <Core/Text/StringView.h>
#include <StaticLighting/Lightmap/LightmapTextureKind.h>
#include <Texture/Texture.h>

namespace rocks {

// 종류의 패키지 이름 마디다("HqCoefficients"·"LqCoefficients"·"SkyOcclusion"·"StaticShadow" —
// 텍스처 패키지 `<레벨>_LightingData_<종류><n>`, Docs/Design/Ignis 14.6.4절). 알 수 없는 값이면
// 빈 문자열이다.
ROCKS_STATICLIGHTING_API StringView LightmapTextureKindName(LightmapTextureKind kind) noexcept;

#if ROCKS_WITH_EDITOR_DATA
// 라이트맵 atlas 텍스처의 설정을 둔다(14.6.4절 텍스처 설정 규칙 — UE
// FLightMapPendingTexture::CreateUObjects·Encode*Texture, LightMap.cpp:1425–1895). 게시(IG7)와
// 시험이 같은 함수를 쓴다.
//
// - 모든 종류: sRGB 끔, mip 생성 LeaveExistingMips(mip은 Ignis가 만든다 — 10.4절), 압축 기본
//   설정 Default.
// - LOD 그룹: StaticShadow는 Shadowmap, 나머지는 Lightmap.
// - 압축: LqCoefficients는 alpha 없음(UE CompressionNoAlpha — LQ alpha는 늘 255), StaticShadow는
//   늘 압축 없음, 나머지는 compress가 거짓일 때만 압축 없음(UE !GCompressLightmaps).
//
// 플랫폼별 형식(데스크톱 BC3·BC1, 모바일 ASTC·ETC2)은 텍스처 파이프라인이 고른다. 원본·필터·
// 주소 등 다른 설정은 바꾸지 않는다. 실패하지 않는다.
// 예: ConfigureLightmapTexture(texture, LightmapTextureKind::LqCoefficients, true);
ROCKS_STATICLIGHTING_API void ConfigureLightmapTexture(Texture2D& texture, LightmapTextureKind kind,
                                                       bool compress) noexcept;
#endif

} // namespace rocks
