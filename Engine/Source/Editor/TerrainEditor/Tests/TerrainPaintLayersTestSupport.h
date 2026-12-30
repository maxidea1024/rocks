#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <AssetDatabase/AssetIndex.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <Material/Material.generated.h>
#include <ObjectSerialization/StructRecord.h>
#include <Terrain/Layers/TerrainLayerInfo.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerWeightProperties.generated.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/World/TerrainLayerInfoTags.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <TestSupport/Test.h>

#include "../Private/Layers/TerrainPaintLayerEditing.h"
#include "TerrainHoleMaterialTestSupport.h"

namespace rocks::test::terrain_editor::paint_layers_support {

using namespace hole_material_support;
using namespace sculpt_mode_support;

// layer info를 만들고 찾는 에셋 세션이 있는 편집 모드다. 지형의 칠 layer는 풀과 바위, layer info가
// 없는 "Bare"다.
struct LayersScene : SculptModeScene {
    explicit LayersScene(AssetEnv& env) noexcept : SculptModeScene(env), tokens(env.allocator) {
        tools.withPaintLayers = true;
        tools.withBareLayer = true;
        tools.setup.level.extraTypes = &RegisterHoleTypes;
        services.assets = &Session();
    }

    bool StartLayers(AssetEnv& env) noexcept {
        return Start(env) &&
               RegisterTerrainLayerInfoTags(tools.setup.level.base.hooks, tokens).IsOk() &&
               tools.setup.MakeLayerInfo(ServiceGrassPath, OpsGrass,
                                         TerrainLayerBlendMethod::FinalWeightBlending) &&
               tools.setup.MakeLayerInfo(ServiceRockPath, OpsRock,
                                         TerrainLayerBlendMethod::PremultipliedAlphaBlending) &&
               Mode()->SetToolMode(TerrainToolMode::Paint) && Settle();
    }

    editor::EditorAssetSession& Session() noexcept {
        return tools.setup.level.base.session;
    }

    TerrainPaintLayerEditing& Layers() noexcept {
        return Mode()->PaintLayers();
    }

    Name Layer(StringView name) noexcept {
        auto found = tools.setup.GetWorld().Objects().Names()->TryIntern(name);
        CHECK(found);
        return found ? found.Value() : Name{};
    }

    const TerrainInfo& Info() noexcept {
        return *tools.target->Info();
    }

    // name layer의 layer info다. 목록에 없으면 실패로 적는다.
    AssetId InfoOf(StringView name) noexcept {
        const TerrainInfoLayer* layer = Info().FindLayer(Layer(name));
        CHECK(layer != nullptr);
        return layer != nullptr ? layer->layerInfo : AssetId{};
    }

    bool HasLayer(StringView name) noexcept {
        return Info().FindLayer(Layer(name)) != nullptr;
    }

    // 색인에 있는 id의 경로다.
    StringView PathOf(const AssetId& id) noexcept {
        auto entry = Session().Service().Index().FindById(id);
        return entry ? entry.Value()->path.View() : StringView();
    }

    // 편집 모드가 고른 edit layer의 weight다.
    int32 Weight(const AssetId& layerInfo) noexcept {
        uint8 weight = 0;
        TerrainDiscardChangeSink discard;
        auto edit = TerrainWorldEdit::Open(tools.setup.GetWorld(), tools.guid,
                                           {SculptTestVertex, SculptTestVertex}, discard);
        CHECK(edit);
        if (edit) {
            CHECK(edit.Value().Data().ReadWeights(Mode()->EditLayer(), layerInfo,
                                                  {SculptTestVertex, SculptTestVertex},
                                                  Span<uint8>(&weight, 1)));
        }

        return weight;
    }

    // 닫힌 layer info를 열어 change로 읽거나 바꾼다. 열린 채 남는다.
    template <class Change>
    bool WithInfo(const AssetId& id, Change&& change) noexcept {
        EditorPackageSet& set = tools.setup.Packages();
        if (!set.Open(id)) {
            return false;
        }

        auto asset = tools.setup.Representative(id);
        return asset && asset_test::WithBorrow<TerrainLayerInfo>(
                            set.Registry(), asset.Value(), [&](TerrainLayerInfo& value) noexcept {
                                change(value);
                                return true;
                            });
    }

    bool HasNotice(ui::NoticeKind kind) noexcept {
        const Optional<TerrainEditNotice>& notice = Layers().Notice();
        return notice && notice->kind == kind && !notice->message.IsEmpty();
    }

    // 열린 머티리얼 id에 연결하지 않은 칠 layer 노드를 더한다.
    bool AddLayerNode(const AssetId& id, uint64 node, StringView name) noexcept {
        EditorPackageSet& set = tools.setup.Packages();
        ObjectRegistry& registry = set.Registry();
        auto type = registry.Names()->TryIntern(TerrainLayerWeightNodeType);
        auto lease = registry.Types().AcquireValueType(
            GeneratedType<TerrainLayerWeightProperties>::Id(), TypeKind::Struct);
        auto asset = tools.setup.Representative(id);
        if (!type || !lease || !asset) {
            return false;
        }

        TerrainLayerWeightProperties properties;
        properties.parameterName = Layer(name);
        auto saved = SaveStructRecord(registry.ObjectAllocator(), registry, set.Access(),
                                      lease.Value(), &properties);
        nodegraph::GraphNode added(registry.ObjectAllocator());
        added.id = Guid{HoleNodeId.high, HoleNodeId.low + node};
        added.type = type.Value();
        added.typeSchemaVersion = 1;
        return saved && added.properties.bytes.TryAppend(saved.Value().View()) &&
               asset_test::WithBorrow<Material>(
                   registry, asset.Value(), [&](Material& material) noexcept {
                       return material.graph.graphs[0].nodes.TryPushBack(Move(added)).IsOk();
                   });
    }

    Array<AssetTypeHookRegistration> tokens;
};

} // namespace rocks::test::terrain_editor::paint_layers_support

#endif // ROCKS_WITH_EDITOR_DATA
