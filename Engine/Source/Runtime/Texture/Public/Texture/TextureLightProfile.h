#pragma once

#include <Base/Compiler.h>
#include <Texture/Texture.h>

// IES light profile 텍스처다(Docs/Design/Renderer 32.14.6절 RS9e3, UE 5.8 UTextureLightProfile).
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
namespace rocks {

// .ies 파일을 구운 2D 텍스처다. texel (x, y)는 수평각 360 × y/256, 수직각 180 × x/256의 상대
// 광도(최대 candela = 1)이고 원본은 R16F 256 × 256이다(임포터 `texture_light_profile`). 광원
// 컴포넌트의 iesTexture가 이 에셋을 가리키면 렌더러가 IES atlas에 복사해 직접광에 곱한다.
//
// 기본값은 UE 생성자 값이다(NeverStream, Brightness −1, TextureMultiplier 0 — 임포트가 1로 둔다).
// 임포터가 주는 설정은 UE 팩토리 값과 같다: clamp X·Y, sRGB 끔, mip 없음, LOD 그룹 IESLightProfile.
// 압축은 UE TC_HDR(RGBA16F — 네 채널 같음) 대신 HalfFloat(R16F)이다(같은 값, 크기 ¼).
//
// 사용 예(광원 밝기 — UE ULightComponent::ComputeLightBrightness):
//   float brightness = useIesBrightness ? profile->brightness * iesBrightnessScale : intensity;
//   brightness *= profile->textureMultiplier;
ROCKS_CLASS()
class ROCKS_TEXTURE_API TextureLightProfile final : public Texture2D {
    ROCKS_GENERATED_BODY()

public:
    explicit TextureLightProfile(Allocator& allocator) noexcept;

    // 광원 밝기(candela — 임포트가 최대 candela로 둔다, 0 이하면 마스크로만 쓰는 profile)다(UE
    // Brightness).
    ROCKS_PROPERTY(Edit, Category = "TextureLightProfile") float brightness = -1.0f;
    // texture 값에서 구 적분 1로 가는 배율이다(UE TextureMultiplier — 보기만, 임포트가 1로 둔다).
    ROCKS_PROPERTY(DisplayOnly, Category = "TextureLightProfile") float textureMultiplier = 0.0f;
};

} // namespace rocks
