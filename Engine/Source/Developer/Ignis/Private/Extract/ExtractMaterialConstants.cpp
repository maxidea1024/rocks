#include "../Material/BakeMaterialConstantBlock.h"
#include "ExtractState.h"

// 조합의 상수 블록이다(Docs/Design/Ignis 14.9.3절). 표면 단계와 하늘의 구름이 함께 쓴다.
namespace rocks::bake_extract {

Result<void> EvaluateMaterialConstants(ExtractState& state, MaterialRecord& record) noexcept {
    bake_material::BakeMaterialValues& values = *record.values;
    bake_material::BakeMaterialConstantInputs inputs;
    inputs.program = &values.program;
    inputs.parameters = values.parameters.View();
    inputs.textures = values.slotExtents.View();
    inputs.sizedTextures = state.translations[record.translation]->scan.sizedTextures.View();
    return bake_material::EvaluateBakeMaterialConstants(state.allocator, inputs, values.constants);
}

} // namespace rocks::bake_extract
