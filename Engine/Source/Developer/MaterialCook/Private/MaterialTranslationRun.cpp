#include "MaterialTranslationRun.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Move.h>
#include <MaterialCompiler/MaterialConstants.h>
#include <MaterialCompiler/MaterialShaderTraitsBuilder.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialCompiler/MaterialTargetField.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialCook/MaterialTranslationNugget.h>
#include <MaterialSchema/MaterialShaderTraits.h>

// 번역 값 만들기의 공통 부분이다. 규칙은 헤더 주석을 따른다.
namespace rocks::detail {

Result<void> RunMaterialTranslation(Allocator& allocator,
                                    const material::MaterialTranslationInput& input,
                                    MaterialTranslationRun& out) noexcept {
    if (auto translated = material::TranslateMaterial(allocator, input, out.translation);
        !translated || !out.translation.succeeded) {
        return translated;
    }

    if (auto written =
            material::WriteMaterialSource(allocator, out.translation.module, input.traits,
                                          input.asset, input.document.mainGraph, out.source);
        !written || !out.source.succeeded) {
        return written;
    }

    material::MaterialConstants constants(allocator);
    if (auto made = material::BuildMaterialConstants(out.translation.module, constants); !made) {
        return made;
    }

    const bool readsQuality = (out.translation.consultedTarget &
                               material::ToMask(material::MaterialTargetField::Quality)) != 0;
    const material::MaterialQualityLevel quality =
        readsQuality ? input.target.quality : material::MaterialQualityLevel::None;
    material::MaterialShaderTraits traits(allocator);
    if (auto made =
            material::MakeMaterialShaderTraits(out.translation, input.traits, quality, traits);
        !made) {
        return made;
    }

    return MakeMaterialTranslationValue(input.names, out.translation, out.source, constants,
                                        Move(traits), input.asset, out.value);
}

} // namespace rocks::detail

#endif // ROCKS_WITH_EDITOR_DATA
