#include <PlumeCook/PlumeMaterialVertexInput.h>

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Material/Material.h>
#include <MaterialCook/MaterialUsageDerivation.h>
#include <ShaderCore/ShaderType.h>

// 머티리얼 정점 입력 판정이다(Docs/Design/Plume/10-Renderers/10.19-Pu6dMaterialContract.ko.md
// 10.19.3절 PU6d1).
namespace rocks {

Result<bool> PlumeMaterialHasVertexInput(NamePool& names, const Material& material,
                                         const AssetIndex* index, AssetId asset,
                                         StringView vertexInput) noexcept {
    SystemAllocator allocator;
    Array<shader::VertexInputTypeId> inputs(allocator);
    if (auto collected = CollectMaterialVertexInputs(names, material, index, asset, inputs);
        !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    const shader::VertexInputTypeId wanted = shader::ShaderTypeNameHash(vertexInput);
    for (const shader::VertexInputTypeId input : inputs) {
        if (input == wanted) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

} // namespace rocks
