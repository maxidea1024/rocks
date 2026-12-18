#pragma once

#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Texture/Texture.h>

namespace rocks {

// 라이트맵 atlas 한 장 묶음의 텍스처들이다(Docs/Design/Ignis 9.1·9.3·9.4·14.6.3절 — UE
// FLightMapPendingTexture의 텍스처들). 텍스처마다 별도 Texture2D 패키지
// `<레벨>_LightingData_<종류><n>`이고(결정 IGD24) LevelLightingData가 Hard로 참조한다. 없는 종류는
// null이다(LQ를 뺀 쿠킹, Stationary sky light 없음, 정적 그림자 없음). AO material mask는 IG11이
// 더한다.
//
// - hqCoefficients·lqCoefficients: 너비 X × 높이 2Y BGRA8, 위 절반 계수 0(색), 아래 절반 계수
//   1(방향 — LQ는 2·3).
// - skyOcclusion: BGRA8, rgb = bent normal × 0.5 + 0.5, a = √가림.
// - staticShadow: 채널 하나면 G8, 여럿이면 BGRA8 signed distance(압축 없음).
//
// LevelLightingData::atlases(StructRefArray)의 원소다. 참조 쓰기는 ObjectRegistry
// SetElementReference로 한다.
ROCKS_STRUCT()
struct LightmapAtlas {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lightmap",
                   Help = "High quality directional lightmap coefficients (BGRA8, color on top, "
                          "direction below).")
    ObjectRef<Texture2D> hqCoefficients;

    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lightmap",
                   Help = "Low quality directional lightmap coefficients (BGRA8, color on top, "
                          "direction below).")
    ObjectRef<Texture2D> lqCoefficients;

    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lightmap",
                   Help = "Stationary sky light bent normal and occlusion (BGRA8).")
    ObjectRef<Texture2D> skyOcclusion;

    ROCKS_PROPERTY(ReadOnly, DisplayOnly, Category = "Lightmap",
                   Help = "Stationary light signed distance field shadows (G8 or BGRA8).")
    ObjectRef<Texture2D> staticShadow;
};

} // namespace rocks
