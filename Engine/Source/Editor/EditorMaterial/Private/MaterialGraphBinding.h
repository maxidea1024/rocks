#pragma once

#include <EditorBackend/GraphEditing/GraphBinding.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>

namespace rocks::editor {

// 머티리얼의 그래프와 배치 필드를 잇는 결합이다. 같은 머티리얼을 여는 쪽은 모두 이것을 쓴다:
// GraphEditing은 이미 있는 세션과 결합이 다르면 열지 않는다.
//
// 사용 예:
//   auto session = graphs.Open(document, material, MakeMaterialGraphBinding(registry));
inline GraphBinding MakeMaterialGraphBinding(nodegraph::NodeTypeRegistry& registry) noexcept {
    return MakeGraphBinding<Material, &Material::graph, &Material::layout>(registry, "graph",
                                                                           "layout");
}

// 머티리얼 함수의 그래프와 배치 필드를 잇는 결합이다.
inline GraphBinding
MakeMaterialFunctionGraphBinding(nodegraph::NodeTypeRegistry& registry) noexcept {
    return MakeGraphBinding<MaterialFunction, &MaterialFunction::graph, &MaterialFunction::layout>(
        registry, "graph", "layout");
}

} // namespace rocks::editor
