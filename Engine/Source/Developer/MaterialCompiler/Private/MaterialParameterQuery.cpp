#include <MaterialCompiler/MaterialParameterQuery.h>
#include <MaterialCompiler/MaterialTranslation.h>

#include "Translation/Translator.h"

// 머티리얼의 파라미터 모으기다(Docs/Design/MaterialEditor 15.4절).
namespace rocks::material {

namespace {

Result<void> CollectListedParameters(Allocator& allocator, const MaterialTranslationInput& input,
                                     Array<MaterialListedParameter>& out) noexcept {
    // 닿는 노드는 번역과 같이 펼친 그래프에서 정한다. 펼친 노드의 id는 호출 노드와 원래 id로
    // 정해지므로, 끈 호출과 숨긴 레이어까지 모두 펼친 아래 그래프에서도 같다.
    detail::ReachedNodes reached(allocator);
    {
        MaterialTranslation translation(allocator);
        detail::Translator translator(allocator, input, translation);
        if (auto walked = translator.CollectReachedNodes(reached); !walked) {
            return walked;
        }
    }

    MaterialTranslation translation(allocator);
    detail::Translator translator(allocator, input, translation);
    return translator.ListParameters(reached, out);
}

} // namespace

Result<void> ListMaterialParameters(Allocator& allocator, const MaterialTranslationInput& input,
                                    Array<MaterialListedParameter>& out) noexcept {
    out.Clear();
    auto collected = CollectListedParameters(allocator, input, out);
    if (!collected) {
        out.Clear();
    }

    return collected;
}

} // namespace rocks::material
