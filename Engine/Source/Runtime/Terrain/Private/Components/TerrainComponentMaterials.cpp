// 지형 component의 조합 머티리얼 instance(Docs/Design/Terrain 14.7.2절).
#include "TerrainComponentMaterials.h"

#include "../TerrainLog.h"

#include <AssetRuntime/AssetManager.h>
#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/DerivedAssetRecipes.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Math/Color.h>
#include <Core/Move.h>
#include <Core/Text/Name.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>
#include <Terrain/TerrainAllocator.h>
#include <World/Materials/RenderMaterialScene.h>
#include <World/Terrain/RenderTerrainScene.h>
#include <World/World.h>

namespace rocks::terrain {

namespace {

// UE 지형 머티리얼의 heightmap 텍스처 파라미터 이름이다(LandscapeEdit.cpp:746).
constexpr StringView HeightmapParameterName = "Heightmap";

struct MaterialVectorValue {
    Name parameter;
    LinearColor value;
};

struct MaterialTextureValue {
    Name parameter;
    SlotHandle texture{};
};

// 한 component의 모든 instance가 함께 쓰는 값이다.
struct MaterialSharedValues {
    Array<MaterialVectorValue> vectors{TerrainAllocator()};
    Array<MaterialTextureValue> textures{TerrainAllocator()};
};

Result<void> AddTextureValue(NamePool& names, StringView parameter, SlotHandle texture,
                             MaterialSharedValues& out) noexcept {
    auto name = names.TryIntern(parameter);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    return out.textures.TryPushBack(MaterialTextureValue{name.Value(), texture});
}

Result<void> AddVectorValue(NamePool& names, StringView parameter, const LinearColor& value,
                            MaterialSharedValues& out) noexcept {
    auto name = names.TryIntern(parameter);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    return out.vectors.TryPushBack(MaterialVectorValue{name.Value(), value});
}

Result<void> CollectSharedValues(NamePool& names, const TerrainMaterialInputs& values,
                                 MaterialSharedValues& out) noexcept {
    if (auto added = AddTextureValue(names, HeightmapParameterName, values.heightmap, out);
        !added) {
        return added;
    }

    if (values.weightmapUvScaleBias.HasValue()) {
        const Vec4& layout = *values.weightmapUvScaleBias;
        if (auto added = AddVectorValue(names, material::WeightmapUvScaleBiasParameterName,
                                        LinearColor(layout.x, layout.y, layout.z, layout.w), out);
            !added) {
            return added;
        }
    }

    if (values.weightmaps == nullptr) {
        return Result<void>::Success();
    }

    String parameter(TerrainAllocator());
    for (usize index = 0; index < values.weightmaps->textures.Size(); ++index) {
        if (auto made = material::MakeWeightmapParameterName(static_cast<uint32>(index), parameter);
            !made) {
            return made;
        }

        if (auto added = AddTextureValue(names, parameter.View(),
                                         values.weightmaps->textures[index]->RenderTexture(), out);
            !added) {
            return added;
        }
    }

    for (const TerrainWeightmapAllocation& allocation : values.weightmaps->allocations) {
        // 이름이 없는 배치는 조합에도 없다(TerrainCombinations::Build).
        if (allocation.layerName.IsNone()) {
            continue;
        }

        auto layer = names.Acquire(allocation.layerName);
        if (!layer) {
            return Result<void>::Failure(layer.Error());
        }

        if (auto made = material::MakeLayerMaskParameterName(layer.Value().View(), parameter);
            !made) {
            return made;
        }

        const auto channel = [&allocation](int32 index) noexcept {
            return allocation.channel == index ? 1.0f : 0.0f;
        };
        const LinearColor mask(channel(0), channel(1), channel(2), channel(3));
        if (auto added = AddVectorValue(names, parameter.View(), mask, out); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 원본의 조합을 instance의 부모로 얻는다. 저장하지 않은 조합을 만드는 창구가 없으면(쿠킹 게임, 에셋
// 관리자 없는 World) id만 셈한다.
Result<AssetId> AcquireCombination(World& world, const DerivedAssetRecipeView& recipe,
                                   DerivedAssetUse& use) noexcept {
    const auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    DerivedAssetRecipes* recipes = manager != nullptr ? manager->DerivedRecipes() : nullptr;
    if (recipes == nullptr) {
        return DerivedAssetId(recipe);
    }

    auto acquired = recipes->Acquire(recipe);
    if (!acquired) {
        return Result<AssetId>::Failure(acquired.Error());
    }

    use = Move(acquired.Value());
    return Result<AssetId>::Success(use.Id());
}

Result<void> ApplySharedValues(RenderMaterialScene& scene, RuntimeMaterialId material,
                               const MaterialSharedValues& values) noexcept {
    // 원본이 쓰지 않는 layer와 텍스처는 조합에 그 파라미터가 없다.
    for (const MaterialVectorValue& vector : values.vectors) {
        if (auto set = scene.SetVector(material, vector.parameter, vector.value,
                                       RuntimeMaterialMissing::Ignore);
            !set) {
            return set;
        }
    }

    for (const MaterialTextureValue& texture : values.textures) {
        if (auto set = scene.SetInsertedTexture(material, texture.parameter, texture.texture,
                                                RuntimeMaterialMissing::Ignore);
            !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

// target의 원본은 정해져 있다. 조합을 얻지 못하면 missing에 까닭을 적고 성공이다. 오류면 target이
// 든 것을 부르는 쪽이 놓는다.
Result<void> FillMaterialInstance(World& world, RenderMaterialScene& scene,
                                  const DerivedAssetRecipeView& recipe,
                                  const MaterialSharedValues& shared,
                                  Span<const TerrainMaterialParameterValue> parameters,
                                  TerrainMaterialInstance& target, ErrorCode& missing) noexcept {
    missing = ErrorCode::None;
    auto parent = AcquireCombination(world, recipe, target.use);
    if (!parent) {
        if (parent.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(parent.Error());
        }

        missing = parent.Error();
        return Result<void>::Success();
    }

    auto created = scene.CreateRuntimeMaterial(parent.Value());
    if (!created) {
        return Result<void>::Failure(created.Error());
    }

    target.material = created.Value();
    if (auto applied = ApplySharedValues(scene, target.material, shared); !applied) {
        return applied;
    }

    for (const TerrainMaterialParameterValue& parameter : parameters) {
        if (auto set = SetMaterialParameter(scene, target.material, parameter); !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

Result<void> FillMaterialInstances(World& world, const TerrainMaterialValues& values,
                                   Array<TerrainMaterialInstance>& out) noexcept {
    if (auto reserved = out.TryReserve(values.count); !reserved) {
        return reserved;
    }

    RenderMaterialScene* scene = world.GetRenderMaterialScene();
    MaterialSharedValues shared;
    bool collected = false;
    for (usize index = 0; index < values.count; ++index) {
        TerrainMaterialInstance instance;
        instance.source = values.combinations.sources.materials[index];
        (void)out.TryPushBack(Move(instance));
        if (!values.combinations.HasRecipe(index)) {
            continue;
        }

        if (scene == nullptr) {
            return Result<void>::Failure(ErrorCode::NotReady);
        }

        if (!collected) {
            if (auto read = CollectSharedValues(*world.Objects().Names(), values.inputs, shared);
                !read) {
                return read;
            }

            collected = true;
        }

        TerrainMaterialInstance& target = out[index];
        ErrorCode missing = ErrorCode::None;
        if (auto filled = FillMaterialInstance(world, *scene, values.combinations.Recipe(index),
                                               shared, values.inputs.parameters, target, missing);
            !filled) {
            return filled;
        }

        // 이 자리만 엔진 기본 머티리얼로 그린다.
        if (missing != ErrorCode::None && values.reportMissing) {
            Log::Error(LogTerrain,
                       "Terrain component at section ({X}, {Y}) uses the engine default "
                       "material: the paint layer combination of material {Material} could "
                       "not be made: {Error}",
                       values.sectionBase.x, values.sectionBase.y, target.source,
                       ErrorCodeName(missing));
        }
    }

    return Result<void>::Success();
}

} // namespace

bool HasSameSources(const TerrainCombinations& combinations, usize count,
                    Span<const TerrainMaterialInstance> instances) noexcept {
    if (instances.Size() != count) {
        return false;
    }

    for (usize index = 0; index < count; ++index) {
        if (instances[index].source != combinations.sources.materials[index]) {
            return false;
        }
    }

    return true;
}

Result<void> CreateMaterialInstances(World& world, const TerrainMaterialValues& values,
                                     Array<TerrainMaterialInstance>& out) noexcept {
    auto filled = FillMaterialInstances(world, values, out);
    if (!filled) {
        ReleaseMaterialInstances(world, out);
    }

    return filled;
}

Result<void> CreateMaterialInstance(World& world, const DerivedAssetRecipeView& recipe,
                                    const TerrainMaterialInputs& inputs,
                                    TerrainMaterialInstance& out, ErrorCode& missing) noexcept {
    missing = ErrorCode::None;
    RenderMaterialScene* scene = world.GetRenderMaterialScene();
    if (scene == nullptr) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    MaterialSharedValues shared;
    if (auto read = CollectSharedValues(*world.Objects().Names(), inputs, shared); !read) {
        return read;
    }

    TerrainMaterialInstance instance;
    instance.source = recipe.source;
    auto filled =
        FillMaterialInstance(world, *scene, recipe, shared, inputs.parameters, instance, missing);
    if (!filled) {
        ReleaseMaterialInstance(world, instance);
        return filled;
    }

    out = Move(instance);
    return Result<void>::Success();
}

Result<void> SetMaterialParameter(RenderMaterialScene& scene, RuntimeMaterialId material,
                                  const TerrainMaterialParameterValue& value) noexcept {
    switch (value.kind) {
    case RuntimeMaterialValueKind::Scalar:
        return scene.SetScalar(material, value.parameter, value.scalar,
                               RuntimeMaterialMissing::Ignore);
    case RuntimeMaterialValueKind::Vector:
        return scene.SetVector(material, value.parameter, value.vector,
                               RuntimeMaterialMissing::Ignore);
    case RuntimeMaterialValueKind::Texture:
        return scene.SetTexture(material, value.parameter, value.texture,
                                RuntimeMaterialMissing::Ignore);
    case RuntimeMaterialValueKind::DoubleVector:
    case RuntimeMaterialValueKind::Bool:
    case RuntimeMaterialValueKind::VirtualTexture:
        break;
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

void ReleaseMaterialInstances(World& world, Array<TerrainMaterialInstance>& instances) noexcept {
    for (TerrainMaterialInstance& instance : instances) {
        ReleaseMaterialInstance(world, instance);
    }

    instances.Clear();
}

void ReleaseMaterialInstance(World& world, TerrainMaterialInstance& instance) noexcept {
    RenderMaterialScene* scene = world.GetRenderMaterialScene();
    if (scene != nullptr && !instance.material.IsNull()) {
        scene->ReleaseRuntimeMaterial(instance.material);
    }

    instance = TerrainMaterialInstance{};
}

Result<void> AcquireWeightmaps(RenderTerrainScene& scene, uint64 connectionSerial,
                               const TerrainWeightmaps& weightmaps) noexcept {
    for (usize index = 0; index < weightmaps.textures.Size(); ++index) {
        if (auto acquired = weightmaps.textures[index]->Acquire(scene); !acquired) {
            while (index-- > 0) {
                weightmaps.textures[index]->Release(&scene, connectionSerial);
            }

            return acquired;
        }
    }

    return Result<void>::Success();
}

void ReleaseWeightmaps(RenderTerrainScene* scene, uint64 connectionSerial,
                       const TerrainWeightmaps& weightmaps) noexcept {
    for (const SharedPtr<TerrainRenderTexture>& texture : weightmaps.textures) {
        texture->Release(scene, connectionSerial);
    }
}

} // namespace rocks::terrain
