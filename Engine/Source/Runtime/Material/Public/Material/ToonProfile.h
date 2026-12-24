#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <CurveAssets/ColorCurveSource.h>
#include <CurveAssets/FloatCurveSource.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <Texture/Texture.h>

// toon profile 에셋이다(Docs/Design/ToonShading 3절, UE UToonProfile —
// EN/Classes/Engine/ToonProfile.h). Surface Toon 노드와 머티리얼 인스턴스가 Hard로 참조하고,
// 렌더러가 profile 표 행과 atlas slice를 만든다. 쿠킹 데이터는 필드 그대로다.
namespace rocks {

// 밝기를 색으로 바꾸는 ramp 넷(커브 — 가로 0–1), 패턴 texture 셋, 세기 값을 담는다.
//
// ramp가 비어 있으면(키도 에셋도 없음) UE 기본 ramp를 쓴다(ToonProfileDefaults.h). 에디터의 새
// 에셋은 TrySetDefaultRamps로 그 키를 채워 보여 준다.
//
// 사용 예(코드에서 profile 만들기):
//   REQUIRE(profile.TrySetDefaultRamps());
//   profile.shadowExtinction = 4.0f;
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS()
class ROCKS_MATERIAL_API ToonProfile final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit ToonProfile(Allocator& allocator) noexcept
        : diffuseRamp(allocator), specularRamp(allocator), hatchingDistributionRamp(allocator),
          specularIndirectRamp(allocator) {
    }

    // 네 ramp의 인라인 키를 UE 기본값으로 바꾼다. 커브 에셋 참조는 그대로 둔다. 오류: 할당
    // 실패(그때 ramp 내용은 정해지지 않는다).
    Result<void> TrySetDefaultRamps() noexcept;

    // 확산 ramp다. N·L을 0–1로 옮긴 값에서 확산색에 곱할 색을 고른다(UE DiffuseRamp).
    ROCKS_PROPERTY(Edit, Category = "Diffuse") ColorCurveSource diffuseRamp;
    // 확산 ramp를 읽는 자리를 흔드는 texture다. R 0–1이 −1–1 offset이다(UE
    // DiffuseRampOffsetTexture).
    ROCKS_PROPERTY(Edit, Category = "Diffuse") ObjectRef<Texture> diffuseRampOffsetTexture;
    ROCKS_PROPERTY(Edit, Category = "Diffuse", Min = 0, SliderMax = 1)
    float diffuseRampOffsetStrength = 0.0f;
    // 패턴 UV에 곱하는 배율이다.
    ROCKS_PROPERTY(Edit, Category = "Diffuse", Min = 1, SliderMax = 100, SliderExponent = 2)
    float diffuseRampOffsetSize = 1.0f;

    // 하이라이트 ramp다. 가장 밝은 곳이 1인 세기에서 반사색에 곱할 색을 고른다(UE SpecularRamp).
    ROCKS_PROPERTY(Edit, Category = "Specular") ColorCurveSource specularRamp;
    ROCKS_PROPERTY(Edit, Category = "Specular") ObjectRef<Texture> specularRampOffsetTexture;
    ROCKS_PROPERTY(Edit, Category = "Specular", Min = 0, SliderMax = 1)
    float specularRampOffsetStrength = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Specular", Min = 1, SliderMax = 100, SliderExponent = 2)
    float specularRampOffsetSize = 1.0f;

    // 그림자 안으로 빛이 줄어드는 정도(1/m)다. 1이면 1 m 뒤에 36%가 남는다(UE
    // ShadowExtinctionCoefficient).
    ROCKS_PROPERTY(Edit, Category = "Shadow", Min = 0, Max = 100, SliderMax = 10,
                   SliderExponent = 2)
    float shadowExtinction = 10.0f;
    // 그림자 투과율을 빗금 단계로 옮기는 ramp다. 결과 1은 흰색, 0.75는 R, 0.5는 G, 0.25는 B, 0은
    // A다(UE ShadowHatchingPatternDistributionRamp).
    ROCKS_PROPERTY(Edit, Category = "Shadow") FloatCurveSource hatchingDistributionRamp;
    // 네 채널이 진하기가 다른 빗금이다(R이 가장 옅다 — UE ShadowHatchingPatternTexture).
    ROCKS_PROPERTY(Edit, Category = "Shadow") ObjectRef<Texture> hatchingTexture;
    ROCKS_PROPERTY(Edit, Category = "Shadow", Min = 1, SliderMax = 100, SliderExponent = 2)
    float hatchingSize = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Shadow", Min = 0, SliderMax = 1)
    float hatchingStrength = 1.0f;

    // 간접광 세기다(UE DiffuseIndirectScale·SpecularIndirectScale).
    ROCKS_PROPERTY(Edit, Category = "Indirect Lighting", Min = 0, SliderMax = 1)
    float diffuseIndirectScale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Indirect Lighting", Min = 0, SliderMax = 1)
    float specularIndirectScale = 1.0f;
    // 반사 밝기를 계단으로 나누는 ramp와 반복 횟수다. 반복이 0이면 쓰지 않는다. CVar
    // render.toon.reflection_quantization이 1이어야 한다(UE SpecularIndirectRamp·Repetition).
    ROCKS_PROPERTY(Edit, Category = "Indirect Lighting") FloatCurveSource specularIndirectRamp;
    ROCKS_PROPERTY(Edit, Category = "Indirect Lighting", Min = 0, SliderMax = 1)
    float specularIndirectRampRepetition = 0.0f;

    // 참이면 그림자를 N·L에 곱한 뒤 확산 ramp를 읽는다(UE bDiffuseRampIncludeShadow).
    ROCKS_PROPERTY(Edit, Category = "Experimental", DisplayName = "Diffuse Ramp Includes Shadow")
    bool diffuseRampIncludesShadow = false;
};

} // namespace rocks
