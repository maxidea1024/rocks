#pragma once

#include "MaterialBundleCompileTestSupport.h"
#include "MaterialCookProcessorTestSupport.h"
#include "MaterialVariantSceneTestSupport.h"

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <MaterialCompiler/MaterialNodeModule.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialSchema/StaticLayerWeightOverride.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>

#include <stdio.h>

// 칠 layer weight가 있는 instance의 쿠킹 시험 장면과 실제 형식 컴파일 도구다(Docs/Design/Terrain
// 14.6.2절). 칠 layer weight 시험과 지형 노드 시험(TerrainMaterial)이 함께 쓴다.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
struct SceneWeight {
    StringView layer;
    uint32 weightmap = 0;
};

// 노드 묶음 하나를 등록하고 빈 weightmap과 instance들이 있는 장면이다. 그래프는 파생 장면이 바꾼다.
struct WeightedMaterialScene {
    static constexpr usize EmptyWeightmapSlot = 2;

    // hasEmptyWeightmap이 거짓이면 엔진의 빈 weightmap이 없는 장면이다.
    explicit WeightedMaterialScene(material::MaterialNodeModuleDesc nodes,
                                   bool hasEmptyWeightmap = true) noexcept {
        auto registered = material::RegisterMaterialNodes(Move(nodes));
        if (!registered || !variants.ready) {
            return;
        }

        registration = Move(registered.Value());
        if (hasEmptyWeightmap) {
            emptyWeightmap = variants.scene.MakeAsset<Texture2D>(material::EmptyWeightmapTextureId,
                                                                 EmptyWeightmapSlot);
            if (emptyWeightmap.IsNull() || !SetLinear(true)) {
                return;
            }
        }

        ready = true;
    }

    ObjectRegistry& Registry() noexcept {
        return *variants.scene.env.source;
    }

    bool SetLinear(bool linear) noexcept {
        return asset_test::WithBorrow<Texture2D>(Registry(), emptyWeightmap,
                                                 [&](Texture2D& value) noexcept {
                                                     value.srgb = linear ? 0 : 1;
                                                     return true;
                                                 });
    }

    // index 인스턴스의 목록을 바꾼다(부모와 다른 값은 그대로다).
    bool SetWeights(usize index, Span<const SceneWeight> weights) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            Registry(), variants.handles[index], [&](MaterialInstance& value) noexcept {
                value.staticLayerWeights.Clear();
                for (const SceneWeight& weight : weights) {
                    material::StaticLayerWeightOverride item;
                    if (!weight.layer.IsEmpty()) {
                        auto name = Registry().Names()->TryIntern(weight.layer);
                        if (!name) {
                            return false;
                        }

                        item.layerName = name.Value();
                    }

                    item.weightmapIndex = weight.weightmap;
                    if (!value.staticLayerWeights.TryPushBack(item)) {
                        return false;
                    }
                }

                return true;
            });
    }

    // 참조를 동기화하고 바뀌었는가를 돌려준다(1·0, 오류는 -1).
    int32 Sync(usize index) noexcept {
        auto nodes = material::MaterialNodeLibrary::Get().Current();
        if (!nodes) {
            return -1;
        }

        const MaterialCookGatherContext gather{&Registry(), Registry().OwnerAccess(),
                                               &variants.scene.opener, nodes.Value().Get()};
        bool changed = false;
        if (!SyncMaterialInstanceReferences(gather, variants.handles[index], changed)) {
            return -1;
        }

        return changed ? 1 : 0;
    }

    // layerTextures가 빈 weightmap 하나인가(1), 비었는가(0), 그 밖(-1)이다.
    int32 LayerTextures(usize index) noexcept {
        int32 result = -1;
        (void)asset_test::WithBorrow<MaterialInstance>(
            Registry(), variants.handles[index], [&](MaterialInstance& value) noexcept {
                if (value.layerTextures.IsEmpty()) {
                    result = 0;
                } else if (value.layerTextures.Size() == 1 &&
                           value.layerTextures[0] == emptyWeightmap) {
                    result = 1;
                }

                return true;
            });
        return result;
    }

    VariantScene variants;
    material::MaterialNodeRegistration registration;
    ObjectHandle emptyWeightmap{};
    bool ready = false;
};

// 장면의 첫 instance를 실제 형식으로 쿠킹하고 컴파일하는 도구다. 부르는 쪽이 available을 보고
// 없으면 시험을 건너뛴다.
struct WeightedMaterialCompiler {
    explicit WeightedMaterialCompiler(const char* folder) noexcept {
        available = manager_test::WorkerExecutable(worker) && work.Make(folder) &&
                    manager_test::ToolsReady(worker, work);
    }

    // weights를 건 첫 instance를 컴파일한다. run은 작업 폴더 이름을 나눈다. 준비가 실패하면
    // InvalidArgument다.
    Result<void> Compile(WeightedMaterialScene& scene, StringView format, StringView backend,
                         Span<const SceneWeight> weights, uint32 run,
                         shader::ShaderLibraryCookReport& report) noexcept {
        const auto failed = []() noexcept {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        };
        shader::ShaderFormatSnapshot snapshot(manager_test::TestAllocator());
        VariantScene& variants = scene.variants;
        ProcessorScene& base = variants.scene;
        if (!scene.ready ||
            !shader::LoadShaderFormatSnapshot(shader::ShaderFormatDirectory, format, snapshot) ||
            !base.UseFormat(shader::MakeShaderFormatFacts(snapshot.definition), backend) ||
            !variants.Setup(0, base.material, -1, NoEdit)) {
            return failed();
        }

        // 형식을 바꾼 뒤의 사실로 쿠킹한다(장면의 처리기는 만들 때의 형식을 쥔다).
        MaterialShaderBundleTable table(base.env.allocator);
        MaterialCookProcessor materials(
            base.env.allocator, Span<const shader::ShaderFormatFacts>(base.formats), nullptr);
        materials.SetBundleTable(&table);
        MaterialInstanceCookProcessor instances(materials);
        CookOut out(base.env.allocator);
        if (!scene.SetWeights(0, weights) || scene.Sync(0) < 0) {
            return failed();
        }

        CookContext context =
            base.Context(variants.packages[0].Handle(), VariantScene::FirstIdValue, out);
        if (!instances.Cook(context)) {
            return failed();
        }

        char workRoot[manager_test::ManagerPathBytes];
        if (snprintf(workRoot, sizeof(workRoot), "%s/Work%.*s%u", work.Path(),
                     static_cast<int>(backend.ByteCount()), backend.Data(), run) <= 0) {
            return failed();
        }

        return CompileMaterialBundles(base, table, asset_test::FixedId(VariantScene::FirstIdValue),
                                      GeneratedType<MaterialInstance>::Id(), snapshot,
                                      StringView(worker), StringView(workRoot), report);
    }

    char worker[manager_test::ManagerPathBytes] = {};
    shader_source_test::Fixture work;
    bool available = false;
};

// 실제 형식 하나와 그것을 쓰는 backend다.
struct CompiledFormat {
    StringView format;
    StringView backend;
};
inline constexpr CompiledFormat CompiledFormats[] = {{"D3D12_SM6", "D3D12"},
                                                     {"VULKAN_SM5", "Vulkan"},
                                                     {"D3D11_SM5", "D3D11"},
                                                     {"GLES31_PC", "OpenGL"}};

inline void PrintCompileFailures(const shader::ShaderLibraryCookReport& report) noexcept {
    for (const shader::ShaderLibraryCookJobFailure& failure : report.failures) {
        fprintf(stderr, "%s %s: %.*s\n", failure.formatId, failure.typeName,
                static_cast<int>(failure.diagnostics.ByteCount()), failure.diagnostics.Data());
    }
}
#endif

} // namespace rocks::material_cook_test
