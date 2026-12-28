#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <NodeGraph/GraphDocument.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainComponent.h>
#include <TerrainMaterial/TerrainMaterialModule.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>
#include <TestSupport/Test.h>

#include "TerrainSculptModeTestSupport.h"

// 구멍을 보일 수 있는 머티리얼과 없는 머티리얼을 가진 장면이다(Docs/Design/Terrain 8.9.6절).
// Visibility 도구와 그 패널의 시험이 함께 쓴다.
namespace rocks::test::terrain_editor::hole_material_support {

using namespace service_support;

// 구멍 노드가 있는 머티리얼과 없는 머티리얼이다.
inline constexpr StringView HoleMaskedPath = "/Game/Materials/HoleMasked";
inline constexpr StringView HoleSolidPath = "/Game/Materials/HoleSolid";
inline constexpr AssetId HoleMaskedId{Guid{0x686f6c656d61736bull, 1}};
inline constexpr AssetId HoleSolidId{Guid{0x686f6c656d61736bull, 2}};
// 어디에도 없는 머티리얼이다.
inline constexpr AssetId HoleMissingId{Guid{0x686f6c656d61736bull, 3}};
inline constexpr Guid HoleGraphId{0x686f6c656d61736bull, 10};
inline constexpr Guid HoleNodeId{0x686f6c656d61736bull, 11};

inline bool RegisterHoleTypes(ModuleRegistration& modules) noexcept {
    return ServiceRegisterTerrainTypes(modules) && RegisterTerrainMaterialTypes(modules).IsOk();
}

// 열린 머티리얼 id에 연결하지 않은 구멍 노드를 더한다.
inline bool AddHoleNode(ServiceTerrainScene& setup, const AssetId& id) noexcept {
    EditorPackageSet& set = setup.Packages();
    ObjectRegistry& registry = set.Registry();
    auto asset = setup.Representative(id);
    auto type = registry.Names()->TryIntern(TerrainVisibilityMaskNodeType);
    if (!asset || !type) {
        return false;
    }

    nodegraph::GraphNode node(registry.ObjectAllocator());
    node.id = HoleNodeId;
    node.type = type.Value();
    node.typeSchemaVersion = 1;
    auto writable = registry.ResolveForWrite<Material>(set.Access(), asset.Value());
    auto material =
        writable ? writable.Value().Get() : Result<Material*>::Failure(writable.Error());
    return material && material.Value()->graph.graphs.Size() == 1 &&
           material.Value()->graph.graphs[0].nodes.TryPushBack(Move(node));
}

// path에 빈 그래프의 머티리얼 패키지를 만든다(열린 채 남는다).
inline bool MakeHoleMaterial(ServiceTerrainScene& setup, StringView path, const AssetId& id,
                             bool hasMask) noexcept {
    EditorPackageSet& set = setup.Packages();
    {
        auto parsed = ParseLogicalPath(setup.level.allocator, path);
        auto scope = setup.level.base.session.BeginWrite();
        if (!parsed || !scope || !set.Create(parsed.Value(), GeneratedType<Material>::Id(), id)) {
            return false;
        }
    }

    {
        ObjectRegistry& registry = set.Registry();
        auto asset = setup.Representative(id);
        if (!asset) {
            return false;
        }

        nodegraph::Graph graph(registry.ObjectAllocator());
        graph.id = HoleGraphId;
        auto writable = registry.ResolveForWrite<Material>(set.Access(), asset.Value());
        auto material =
            writable ? writable.Value().Get() : Result<Material*>::Failure(writable.Error());
        if (!material || !material.Value()->graph.graphs.TryPushBack(Move(graph))) {
            return false;
        }

        material.Value()->graph.mainGraph = HoleGraphId;
    }

    return !hasMask || AddHoleNode(setup, id);
}

// 지형 owner의 머티리얼을 기록 없이 바꾼다.
inline bool SetGroundMaterial(ServiceTerrainScene& setup, ObjectHandle owner,
                              const AssetId& material) noexcept {
    return setup.GetWorld()
        .With<TerrainProxy>(
            owner, [&](TerrainProxy& proxy) noexcept { proxy.terrainMaterial.asset = material; })
        .IsOk();
}

} // namespace rocks::test::terrain_editor::hole_material_support

#endif // ROCKS_WITH_EDITOR_DATA
