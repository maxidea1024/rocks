#pragma once

#include "BakeMaterialEvaluatorOptions.h"
#include "BakeSupplyView.h"

#include <Core/Containers/Span.h>
#include <MaterialCompiler/MaterialIrValue.h>

namespace rocks::bake_texture {

struct BakeTexture;

} // namespace rocks::bake_texture

namespace rocks::material {

class IrModule;
struct MaterialTraitsDesc;

} // namespace rocks::material

// sky 재질 하나의 평가에 드는 읽기 전용 자료다(Docs/Design/Ignis 14.14.6절). 스레드마다 만드는
// BakeSkyEmission이 나눠 쓴다.
namespace rocks::bake_material {

class BakeContextTable;
struct BakeMaterialValues;

struct BakeSkyProgram {
    const material::IrModule* module = nullptr;
    // Sky 용도로 채운 규칙이다.
    const BakeContextTable* table = nullptr;
    // 상수 블록까지 평가한 값이다.
    const BakeMaterialValues* values = nullptr;
    // 번역 텍스처 slot(IrModule::Textures 순)마다의 자료다.
    Span<const bake_texture::BakeTexture* const> textures;
    // gridSide는 cube 한 변이다.
    BakeSupplyView view;

    // LinkBakeSkyProgram이 채운다. 발광 결과가 없으면 emissive가 NoIrValue이고 값은 0이다.
    material::IrValueId emissive = material::NoIrValue;
    BakeMaterialEvaluatorOptions options;
    bool isTwoSided = false;
};

// 하늘로 다룰 수 있는 재질인지다: isSky이고, Unlit뿐이고, Opaque나 Masked다(14.14.1절). module은 그
// 재질의 번역이다. 아니면 보통 표면이다.
bool IsBakeSkyMaterial(const material::MaterialTraitsDesc& traits,
                       const material::IrModule& module) noexcept;

// program.module에서 뿌리를 찾고 traits(그 번역의 유효 traits)의 값을 옮긴다.
ROCKS_IGNIS_API void LinkBakeSkyProgram(BakeSkyProgram& program,
                                        const material::MaterialTraitsDesc& traits) noexcept;

} // namespace rocks::bake_material
