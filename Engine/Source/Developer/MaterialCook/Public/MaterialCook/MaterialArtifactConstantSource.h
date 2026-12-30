#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <MaterialCompiler/MaterialConstantMember.h>
#include <MaterialCompiler/MaterialIrTexture.h>
#include <MaterialCompiler/MaterialIrValue.h>

// artifact 상수 부분의 입력이다(Docs/Design/MaterialSystem 12.8절 MS3d2 —
// MakeMaterialArtifactConstants). 모두 빌린다. 쿠킹은 번역 값(MaterialTranslationValue)에서, 조명
// 굽기는 IR 모듈과 BuildMaterialConstants 결과에서 채운다.
namespace rocks {

struct MaterialArtifactConstantSource {
    // 상수 식 프로그램 명령이다(MaterialConstants::steps).
    Span<const material::IrValue> steps{};
    // 상수 블록 멤버와 float4 수다(MaterialConstants::members·floatVectors).
    Span<const material::MaterialConstantMember> members{};
    uint32 floatVectors = 0;
    // 번역 텍스처 slot이다(IrModule::Textures 순).
    Span<const material::IrTexture> textures{};
};

} // namespace rocks
