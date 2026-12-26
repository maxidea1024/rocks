#pragma once

#include "MaterialCookProcessorTestSupport.h"

#include <Base/Compiler.h>

// 머티리얼 인스턴스 쿠킹 시험의 장면이다(MaterialCookProcessorTests.cpp에서 옮겼다, 내용 변경
// 없음).
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
// 인스턴스 쿠킹 장면이다(12.9절 MS6b2): 머티리얼의 첫 간선(Gloss → PixelDepthOffset)을 static
// 스위치(기본 false — 참이면 상수 2, 거짓이면 Gloss)로 바꾸고, 인스턴스 패키지를 따로 만든다.
struct VariantScene {
    static constexpr usize Count = 8;

    VariantScene() noexcept
        : table(scene.env.allocator),
          materials(scene.env.allocator, Span<const shader::ShaderFormatFacts>(scene.formats),
                    nullptr),
          instances(materials) {
        materials.SetBundleTable(&table);
        ready = scene.ready && SwitchGraph() && MakeInstances();
    }

    bool SwitchGraph() noexcept {
        ObjectRegistry& registry = *scene.env.source;
        return asset_test::WithBorrow<Material>(
            registry, scene.material, [&](Material& value) noexcept {
                material::StaticSwitchParameterProperties flag;
                flag.parameterName = registry.Names()->TryIntern("UseConstant").Value();
                flag.parameterId = StaticFlagId;
                material::ConstantProperties two;
                two.r = 2.0f;
                auto result = registry.Names()->TryIntern("Result");
                if (!result ||
                    !scene.AddNode(value.graph, SwitchNodeId, "Material.StaticSwitchParameter",
                                   &flag) ||
                    !scene.AddNode(value.graph, TwoNodeId, "Material.Constant", &two) ||
                    !scene.Connect(value.graph, TwoNodeId, "Result", SwitchNodeId, "A") ||
                    !scene.Connect(value.graph, ParameterNodeId, "Result", SwitchNodeId, "B")) {
                    return false;
                }

                nodegraph::GraphEdge& edge = value.graph.graphs[0].edges[0];
                edge.fromNode = SwitchNodeId;
                edge.fromPin = result.Value();
                return true;
            });
    }

    bool MakeInstances() noexcept {
        ObjectRegistry& registry = *scene.env.source;
        for (usize index = 0; index < Count; ++index) {
            const AssetId id = asset_test::FixedId(FirstIdValue + index);
            auto made = NewPackage(registry, registry.OwnerAccess(), id, PackageKind::Editor);
            if (!made) {
                return false;
            }

            packages[index] = Move(made.Value());
            handles[index] = asset_test::Make<MaterialInstance>(
                registry, GeneratedType<MaterialInstance>::Id(), packages[index].Handle(), "");
            if (handles[index].IsNull() || !scene.opener.Add(id, packages[index].Handle())) {
                return false;
            }
        }

        return true;
    }

    // index 인스턴스의 부모를 걸고 flag(0·1, 음수면 없음) static 값과 edit을 적용한다.
    template <typename Edit>
    bool Setup(usize index, ObjectHandle parent, int32 flag, Edit&& edit) noexcept {
        ObjectRegistry& registry = *scene.env.source;
        return asset_test::WithBorrow<MaterialInstance>(
            registry, handles[index], [&](MaterialInstance& value) noexcept {
                if (flag >= 0) {
                    material::StaticSwitchOverride item(registry.ObjectAllocator());
                    item.key.ownerAssetId = asset_test::FixedId(MaterialIdValue);
                    item.key.parameterId = StaticFlagId;
                    item.value = flag != 0;
                    if (!value.staticSwitchOverrides.TryPushBack(Move(item))) {
                        return false;
                    }
                }

                if (!edit(registry, value)) {
                    return false;
                }

                return parent.IsNull() || registry
                                              .SetReference(registry.OwnerAccess(), handles[index],
                                                            value.parent, parent)
                                              .IsOk();
            });
    }

    Result<void> Cook(usize index, CookOut& out) noexcept {
        CookContext context = scene.Context(packages[index].Handle(), FirstIdValue + index, out);
        return instances.Cook(context);
    }

    const MaterialShaderBundleRecord* Record(uint64 id) const noexcept {
        return table.Find(asset_test::FixedId(id), ContentHasher::Hash(Span<const uint8>()));
    }

    static constexpr uint64 FirstIdValue = 0x9d0;
    static constexpr Guid StaticFlagId{0x67, 9};
    ProcessorScene scene;
    MaterialShaderBundleTable table;
    MaterialCookProcessor materials;
    MaterialInstanceCookProcessor instances;
    RootRef<Package> packages[Count];
    ObjectHandle handles[Count];
    bool ready = false;
};

inline constexpr auto NoEdit = [](ObjectRegistry&, MaterialInstance&) noexcept { return true; };
#endif

} // namespace rocks::material_cook_test
