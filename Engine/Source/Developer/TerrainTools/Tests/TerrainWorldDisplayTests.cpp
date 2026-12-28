// World 지형 편집 표시 시험이다(Docs/Design/Terrain 7.8.6절 TN6a3): 보기 모드마다의 머티리얼,
// 덧그리는 순서, 붓이 걸친 component, 나누어 쓰기와 놓기, 다시 만드는 때, 실패.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/IntVector.h>
#include <Core/Move.h>
#include <Object/FieldCodecHooks.h>
#include <Object/ObjectSlotHold.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/PlatformMath.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Render/TerrainWeightmaps.h>
#include <Terrain/World/TerrainSelection.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Brush/TerrainBrushImage.h>
#include <TerrainTools/Display/TerrainDisplayMaterials.h>
#include <TerrainTools/Display/TerrainWorldDisplay.h>
#include <TestSupport/Test.h>

#include "../../../Runtime/Terrain/Tests/TerrainRenderSendTestSupport.h"

namespace rocks::test::terrain_world_display_tests_file {

using namespace rocks::test::terrain_render_send;

namespace {

constexpr uint64 ShowGuidHigh = 0x646973706c61796cull;
constexpr Guid ShowGuid{SendGuidHigh, 1};
constexpr Guid ShowOtherGuid{SendGuidHigh, 2};
constexpr Guid ShowEditLayer{ShowGuidHigh, 100};
constexpr usize ShowTiles = 9;
constexpr int32 ShowTilesPerSide = 3;
constexpr usize ShowCenter = 4;
constexpr usize ShowMaxLayers = 17;
constexpr LinearColor ShowRed(1.0f, 0.0f, 0.0f, 1.0f);

AssetId ShowLayer(usize index) noexcept {
    return AssetId{Guid{ShowGuidHigh, 1 + index}};
}

// 층 번호로 색을 답하는 소스다.
class ShowColors final : public TerrainLayerColorSource {
public:
    Result<LinearColor> Find(const AssetId& layerInfo) noexcept override {
        ++asked;
        if (fail) {
            return Result<LinearColor>::Failure(ErrorCode::NotFound);
        }

        return Result<LinearColor>::Success(ColorOf(layerInfo.value.low - 1));
    }

    static LinearColor ColorOf(uint64 index) noexcept {
        return LinearColor(static_cast<float>(index + 1) / 32.0f, 0.5f, 0.25f, 1.0f);
    }

    usize asked = 0;
    bool fail = false;
};

// 3 × 3 component 지형 하나다. first는 첫 component의 칸 키다(음수 자리도 본다).
struct ShowScene {
    explicit ShowScene(IntVec2 first = IntVec2(-1, -1), bool connect = true) noexcept
        : firstKey(first), components(TerrainAllocator()) {
        SendMust(rig.Ready());
        rig.materials.expectedMissing = RuntimeMaterialMissing::Report;
        if (connect) {
            rig.scene.Connect();
        }

        IntVec2 bases[ShowTiles];
        for (usize index = 0; index < ShowTiles; ++index) {
            bases[index] = Base(index);
        }

        terrain = rig.Spawn(SendTerrain{}, bases, components);
        heightmap = SendHeightmap(static_cast<int32>(ShowTiles));
        Draw();
        SendMust(display.TryMake(rig.GetWorld(), colors));
    }

    // Optional에는 옮길 수 없는 객체라 자리를 직접 만든다.
    struct Display {
        Result<void> TryMake(World& world, TerrainLayerColorSource& source) noexcept {
            auto made = UniquePtr<TerrainWorldDisplay>::TryMake(TerrainAllocator(), world, source);
            if (!made) {
                return Result<void>::Failure(made.Error());
            }

            value = Move(made.Value());
            return Result<void>::Success();
        }

        UniquePtr<TerrainWorldDisplay> value;
    };

    IntVec2 Key(usize index) const noexcept {
        const int32 at = static_cast<int32>(index);
        return IntVec2(firstKey.x + at % ShowTilesPerSide, firstKey.y + at / ShowTilesPerSide);
    }

    IntVec2 Base(usize index) const noexcept {
        const IntVec2 key = Key(index);
        return IntVec2(key.x * SendQuads, key.y * SendQuads);
    }

    void Draw() noexcept {
        TerrainRenderDataAssignment slots[ShowTiles];
        for (usize index = 0; index < ShowTiles; ++index) {
            slots[index].component = components[index];
            slots[index].slot = SendSlot(heightmap, static_cast<int32>(index));
            slots[index].weightmaps = weightmaps[index];
        }

        SendMust(rig.GetWorld().With<TerrainProxy>(terrain, [&](TerrainProxy& proxy) noexcept {
            return proxy.SetRenderData(Span<TerrainRenderDataAssignment>(slots));
        }));
        SendMust(rig.GetWorld().Tick(SendStep));
    }

    // component에 layer 0부터 count개를 배치한다(텍스처 하나에 넷). 이름은 L0, L1, ….
    void Paint(usize index, usize count) noexcept {
        Array<TerrainWeightmapAllocation> allocations(TerrainAllocator());
        Array<SharedPtr<TerrainRenderTexture>> textures(TerrainAllocator());
        for (usize layer = 0; layer < count; ++layer) {
            if (layer % 4 == 0) {
                SendMust(textures.TryPushBack(SendHeightmap(1)));
            }

            TerrainWeightmapAllocation allocation(TerrainAllocator());
            allocation.layerInfo.asset = ShowLayer(layer);
            allocation.layerName = LayerName(layer);
            allocation.textureIndex = static_cast<int32>(layer / 4);
            allocation.channel = static_cast<int32>(layer % 4);
            SendMust(allocations.TryPushBack(Move(allocation)));
        }

        auto made = TerrainWeightmaps::Create(allocations.View(), Move(textures));
        SendMust(made);
        weightmaps[index] = Move(made.Value());
        SendMust(rig.On(components[index], [&](TerrainComponent& component) noexcept {
            return component.SetWeightmaps(weightmaps[index]);
        }));
    }

    Name LayerName(usize layer) noexcept {
        const char text[] = {'L', static_cast<char>('A' + layer), '\0'};
        return rig.fixture.Intern(text);
    }

    TerrainWorldDisplay& Show() noexcept {
        return *display.value;
    }

    // 렌더 장면이 연결을 붙이며 모든 component를 다시 표시한다(RenderSceneSubsystem).
    void Connect() noexcept {
        rig.scene.Connect();
        for (const ObjectHandle component : components) {
            SendMust(rig.On(component, [](TerrainComponent& value) noexcept {
                return value.MarkSystemStateDirty(SystemStateKind::Render);
            }));
        }

        SendMust(rig.GetWorld().Tick(SendStep));
    }

    TerrainSelection& Selection() noexcept {
        return *rig.fixture.Subsystem()->FindSelection(ShowGuid);
    }

    // 고른 정점 하나에 mask 값을 쓴다.
    void SelectVertex(IntVec2 vertex, float value) noexcept {
        const float values[] = {value};
        SendMust(Selection().WriteRegion(vertex, vertex, values));
    }

    const SendFakeScene::Item& Item(usize index) noexcept {
        const SendFakeScene::Item* item = rig.scene.Find(Base(index));
        if (item == nullptr) {
            platform::Fatal("The terrain display test component is not drawn");
        }

        return *item;
    }

    // Update를 부르고 그동안의 장면 호출만 남긴다.
    void Update() noexcept {
        rig.scene.callCount = 0;
        Show().Update();
    }

    usize Sent() const noexcept {
        return rig.scene.Count(SendCall::SetEditorDisplay);
    }

    // ref가 material 에셋이거나 그 에셋의 런타임 머티리얼인지다.
    bool Is(const SceneMaterialRef& ref, TerrainDisplayMaterial material) const noexcept {
        const AssetId asset = TerrainDisplayMaterials::Info(material).asset;
        return ref.IsRuntime() ? rig.materials.RuntimeMaterialParent(ref.runtime) == asset
                               : ref.asset == asset;
    }

    const LinearColor* Vector(const SceneMaterialRef& ref, const char* name) noexcept {
        const SendFakeMaterials::Material* material = rig.materials.Find(ref.runtime);
        for (usize index = 0; material != nullptr && index < material->vectorCount; ++index) {
            if (material->vectors[index].parameter == rig.fixture.Intern(name)) {
                return &material->vectors[index].value;
            }
        }

        return nullptr;
    }

    float Scalar(const SceneMaterialRef& ref, const char* name) noexcept {
        const SendFakeMaterials::Material* material = rig.materials.Find(ref.runtime);
        for (usize index = 0; material != nullptr && index < material->scalarCount; ++index) {
            if (material->scalars[index].parameter == rig.fixture.Intern(name)) {
                return material->scalars[index].value;
            }
        }

        CHECK(false);
        return -1.0f;
    }

    SlotHandle Texture(const SceneMaterialRef& ref, const char* name) noexcept {
        const SendFakeMaterials::Material* material = rig.materials.Find(ref.runtime);
        for (usize index = 0; material != nullptr && index < material->textureCount; ++index) {
            if (material->textures[index].parameter == rig.fixture.Intern(name)) {
                return material->textures[index].texture;
            }
        }

        return SlotHandle{};
    }

    // 렌더 쪽 표시 텍스처의 mip 0에서 component 정점 하나의 값이다(channel은 B·G·R·A의 자리).
    uint8 Texel(SlotHandle handle, IntVec2 vertex, usize byte) noexcept {
        for (usize index = 0; index < rig.scene.textureCount; ++index) {
            const SendFakeScene::Texture& texture = rig.scene.textures[index];
            if (texture.handle == handle) {
                return texture.pixels[static_cast<usize>(vertex.y * SendTexels + vertex.x) *
                                          TerrainRenderTexture::BytesPerTexel +
                                      byte];
            }
        }

        CHECK(false);
        return 0;
    }

    IntVec2 firstKey;
    SendRig rig;
    ShowColors colors;
    ObjectHandle terrain{};
    Array<ObjectHandle> components;
    SharedPtr<TerrainRenderTexture> heightmap;
    SharedPtr<const TerrainWeightmaps> weightmaps[ShowTiles];
    Display display;
};

// B·G·R·A에서 영역(R)과 기여(G)의 자리다.
constexpr usize ShowGreenByte = 1;
constexpr usize ShowRedByte = 2;

TerrainBrushDisplay ShowBrush(float x, float y, float radius) noexcept {
    TerrainBrushDisplay brush;
    brush.center = Vec2(x, y);
    brush.radius = radius;
    return brush;
}

SharedPtr<const TerrainBrushImage> ShowImage(IntVec2 size, Span<const uint8> values) noexcept {
    Array<uint8> copy(TerrainAllocator());
    SendMust(copy.TryAppend(values));
    auto made = TerrainBrushImage::Create(size, Move(copy));
    SendMust(made);
    return Move(made.Value());
}

// 편집 소스에 edit layer 하나를 붙인다. 높이는 모두 변화 없음이다.
void ShowEdit(ShowScene& scene, usize index) noexcept {
    SendMust(scene.rig.On(scene.components[index],
                          [](TerrainComponent& component) noexcept -> Result<void> {
                              auto data = TerrainComponentEditData::TryCreate(SendQuads);
                              if (!data) {
                                  return Result<void>::Failure(data.Error());
                              }

                              if (auto added = data.Value().TryAddLayer(ShowEditLayer); !added) {
                                  return Result<void>::Failure(added.Error());
                              }

                              return component.SetEditData(Move(data.Value()));
                          }));
}

// 스냅샷의 외부 참조는 모두 import로 쓴다(에디터의 삭제 undo와 같다 — RocksStrata 17.5절).
struct ShowImportAll final : FieldCodecHooks {
    Result<ExternalAdmission>
    AdmitExternalReference(const ExternalReferenceInfo&) noexcept override {
        return Result<ExternalAdmission>::Success(ExternalAdmission::Import);
    }
};

// 지형을 지웠다가 같은 handle로 되살린다(Update는 부르지 않는다).
void ShowDeleteAndUndo(ShowScene& scene) noexcept {
    World& world = scene.rig.GetWorld();
    Array<ObjectHandle> nodes(TerrainAllocator());
    SendMust(world.CollectSubtree(scene.terrain, nodes));
    ShowImportAll hooks;
    ObjectGraphSaveOptions options;
    options.externals = GraphExternalPolicy::Admit;
    options.weakExternals = GraphWeakExternalPolicy::Import;
    options.writeNodeTable = true;
    options.unsaveable = UnsaveablePolicy::Keep;
    options.hooks = &hooks;
    auto saved = SaveObjectGraphSet(TerrainAllocator(), world.Objects(), world.Access(),
                                    nodes.View(), options);
    SendMust(saved);
    Array<ObjectHandle> imports(TerrainAllocator());
    for (const GraphExternal& external : saved.Value().Externals()) {
        SendMust(imports.TryPushBack(external.target));
    }

    ObjectSlotHold hold;
    SendMust(world.DestroyActor(scene.terrain, hold));
    SendMust(world.Settle());
    SendMust(world.Objects().Collect(world.Access()));
    // 0번은 WorldSettings다.
    auto restored =
        world.RestoreActor(world.PersistentLevel(), saved.Value().Bytes(), imports.View(), hold, 1);
    SendMust(restored);
    CHECK(restored.Value() == scene.terrain);
    hold.Release();
}

void ShowSetHeight(ShowScene& scene, usize index, usize vertex, uint16 height) noexcept {
    SendMust(scene.rig.On(scene.components[index], [&](TerrainComponent& component) noexcept {
        component.EditData()->FindLayer(ShowEditLayer)->heights[vertex] = height;
    }));
    SendMust(scene.rig.fixture.Subsystem()->RequestMerge(ShowGuid, scene.components[index],
                                                         TerrainMergeKind::Heightmap));
}

} // namespace

TEST(TerrainWorldDisplay_ViewModes) {
    ShowScene scene;
    scene.Paint(1, 1);
    scene.Paint(2, 9);
    scene.Paint(3, 10);
    scene.Paint(4, ShowMaxLayers);

    // 보일 것이 없으면 장면을 부르지 않는다.
    scene.Update();
    CHECK(scene.rig.scene.callCount == 0);

    // layer 수의 색이다. 9개부터 같고, 같은 색은 한 머티리얼이다.
    scene.Show().SetViewMode(TerrainViewMode::LayerDensity);
    scene.Update();
    CHECK(scene.Sent() == ShowTiles);
    const usize counts[] = {0, 1, 9, 10, ShowMaxLayers};
    for (usize index = 0; index < 5; ++index) {
        const SendFakeScene::Item& item = scene.Item(index);
        REQUIRE(item.baseCount == 1 && item.overlayCount == 0);
        REQUIRE(scene.Is(item.baseMaterials[0], TerrainDisplayMaterial::FlatColor));
        const LinearColor* color = scene.Vector(item.baseMaterials[0], "Color");
        REQUIRE(color != nullptr);
        CHECK(*color == TerrainDisplayMaterials::DensityColor(counts[index]));
    }

    CHECK(scene.Item(2).baseMaterials[0] == scene.Item(3).baseMaterials[0]);
    CHECK(scene.rig.materials.LiveCount() == 3);
    CHECK(TerrainDisplayMaterials::DensityColor(9) == LinearColor(1.0f, 0.9f, 0.9f, 1.0f));

    // 줄무늬다. 칸 (−1, −1)의 이웃은 방향이 바뀌고, 시작 정점은 그 방향의 첫 정점이다.
    scene.Show().SetViewMode(TerrainViewMode::LayerUsage);
    scene.Update();
    const SceneMaterialRef empty = scene.Item(0).baseMaterials[0];
    REQUIRE(scene.Is(empty, TerrainDisplayMaterial::LayerUsage));
    CHECK(scene.Scalar(empty, "StripeCount") == 1.0f);
    CHECK(*scene.Vector(empty, "Color0") == LinearColor(0.0f, 0.0f, 0.0f, 0.0f));
    CHECK(scene.Scalar(empty, "Vertical") == 0.0f);
    CHECK(scene.Scalar(empty, "Origin") == static_cast<float>(-SendQuads));
    CHECK(scene.Scalar(empty, "StripeQuads") == static_cast<float>(SendQuads) / 16.0f);
    const SceneMaterialRef one = scene.Item(1).baseMaterials[0];
    CHECK(scene.Scalar(one, "Vertical") == 1.0f);
    CHECK(scene.Scalar(one, "Origin") == static_cast<float>(-SendQuads));
    CHECK(*scene.Vector(one, "Color0") == ShowColors::ColorOf(0));
    const SceneMaterialRef many = scene.Item(4).baseMaterials[0];
    CHECK(scene.Scalar(many, "StripeCount") ==
          static_cast<float>(TerrainDisplayMaterials::MaxUsageColors));
    CHECK(*scene.Vector(many, "Color15") == ShowColors::ColorOf(15));
    CHECK(scene.rig.logs.ToolWarnings() == 1);
    // 색은 layer마다 한 번만 묻는다.
    CHECK(scene.colors.asked == TerrainDisplayMaterials::MaxUsageColors);

    // LOD마다 색 하나다. LOD를 고정한 component는 밝다.
    scene.Show().SetViewMode(TerrainViewMode::Lod);
    scene.Update();
    REQUIRE(scene.Item(0).baseCount == TerrainDisplayMaterials::LodColorCount);
    for (usize lod = 0; lod < TerrainDisplayMaterials::LodColorCount; ++lod) {
        CHECK(*scene.Vector(scene.Item(0).baseMaterials[lod], "Color") ==
              TerrainDisplayMaterials::LodColor(lod, false));
    }

    CHECK(scene.rig.materials.LiveCount() == TerrainDisplayMaterials::LodColorCount);
    CHECK(TerrainDisplayMaterials::LodColor(1, true) == ShowRed);
    SendMust(scene.rig.On(scene.components[0],
                          [](TerrainComponent& component) noexcept { component.forcedLod = 2; }));
    scene.Update();
    CHECK(scene.Sent() == 1);
    CHECK(*scene.Vector(scene.Item(0).baseMaterials[1], "Color") == ShowRed);

    scene.Show().SetViewMode(TerrainViewMode::WireframeOnTop);
    scene.Update();
    REQUIRE(scene.Item(0).baseCount == 0 && scene.Item(0).overlayCount == 1);
    CHECK(scene.Item(0).overlays[0].wireframe);
    CHECK(scene.Is(scene.Item(0).overlays[0].material, TerrainDisplayMaterial::Wireframe));

    scene.Show().SetViewMode(TerrainViewMode::Normal);
    scene.Update();
    CHECK(scene.Sent() == ShowTiles);
    CHECK(scene.Item(0).baseCount == 0 && scene.Item(0).overlayCount == 0);
    CHECK(scene.rig.materials.LiveCount() == 0);
    CHECK(scene.rig.logs.ToolErrors() == 0 && scene.rig.logs.Errors() == 0);
}

TEST(TerrainWorldDisplay_LayerDebug) {
    ShowScene scene;
    scene.Paint(0, 6);
    TerrainWorldDisplay& display = scene.Show();
    display.SetViewMode(TerrainViewMode::LayerDebug);
    display.SetToolsActive(true);
    REQUIRE(display.SetLayerDebugChannels(ShowGuid, scene.LayerName(1),
                                          TerrainWorldDisplay::RedChannel));
    // 두 layer가 파랑을 고르면 배치의 뒤쪽이 이긴다.
    REQUIRE(display.SetLayerDebugChannels(ShowGuid, scene.LayerName(5),
                                          TerrainWorldDisplay::BlueChannel));
    REQUIRE(display.SetLayerDebugChannels(ShowGuid, scene.LayerName(2),
                                          TerrainWorldDisplay::BlueChannel));
    REQUIRE(display.SetLayerDebugChannels(ShowOtherGuid, scene.LayerName(0),
                                          TerrainWorldDisplay::GreenChannel));
    scene.Update();
    const SceneMaterialRef shown = scene.Item(0).baseMaterials[0];
    REQUIRE(scene.Is(shown, TerrainDisplayMaterial::LayerDebug));
    CHECK(*scene.Vector(shown, "RedMask") == LinearColor(0.0f, 1.0f, 0.0f, 0.0f));
    CHECK(*scene.Vector(shown, "GreenMask") == LinearColor(0.0f, 0.0f, 0.0f, 0.0f));
    CHECK(*scene.Vector(shown, "BlueMask") == LinearColor(0.0f, 1.0f, 0.0f, 0.0f));
    CHECK(scene.Texture(shown, "RedTexture") == scene.weightmaps[0]->textures[0]->RenderTexture());
    CHECK(scene.Texture(shown, "GreenTexture") == SlotHandle{});
    CHECK(scene.Texture(shown, "BlueTexture") == scene.weightmaps[0]->textures[1]->RenderTexture());
    // 칠하지 않은 component들은 값이 같은 머티리얼 하나를 나눈다.
    CHECK(scene.rig.materials.LiveCount() == 2);

    // component를 숨겨도 표시가 쥔 텍스처는 남고, 다시 보이면 그대로 그린다.
    const SlotHandle held = scene.weightmaps[0]->textures[0]->RenderTexture();
    SendMust(scene.rig.On(scene.components[0], [](TerrainComponent& component) noexcept {
        component.SetVisibility(false);
    }));
    REQUIRE(scene.rig.Tick());
    CHECK(!scene.rig.IsSent(scene.components[0]));
    CHECK(scene.rig.scene.HasTexture(held));
    SendMust(scene.rig.On(scene.components[0], [](TerrainComponent& component) noexcept {
        component.SetVisibility(true);
    }));
    REQUIRE(scene.rig.Tick());
    CHECK(scene.weightmaps[0]->textures[0]->RenderTexture() == held);
    scene.Update();
    CHECK(scene.Sent() == 0);
    CHECK(scene.Item(0).baseMaterials[0] == shown);

    // 병합이 배치를 바꾸면 다음 Update가 새 텍스처를 보이고 옛 텍스처를 놓는다.
    const SharedPtr<const TerrainWeightmaps> previous = scene.weightmaps[0];
    scene.Paint(0, 2);
    scene.Update();
    CHECK(scene.Sent() == 1);
    CHECK(scene.Texture(scene.Item(0).baseMaterials[0], "RedTexture") ==
          scene.weightmaps[0]->textures[0]->RenderTexture());
    CHECK(previous->textures[0]->UserCount() == 0);

    // 잘못된 입력은 아무것도 바꾸지 않는다.
    CHECK(display.SetLayerDebugChannels(Guid{}, scene.LayerName(0), 1).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(display.SetLayerDebugChannels(ShowGuid, Name{}, 1).Error() == ErrorCode::InvalidArgument);
    CHECK(display.SetLayerDebugChannels(ShowGuid, scene.LayerName(0), 8).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(display.SetLayerDebugChannels(ShowGuid, scene.LayerName(1), 0));
    scene.Update();
    CHECK(scene.rig.materials.LiveCount() == 1);
    CHECK(scene.weightmaps[0]->textures[0]->UserCount() == 1);
}

TEST(TerrainWorldDisplay_Order) {
    ShowScene scene;
    ShowEdit(scene, 0);
    ShowSetHeight(scene, 0, 0, 0);
    TerrainWorldDisplay& display = scene.Show();
    display.SetViewMode(TerrainViewMode::LayerContribution);
    display.SetContribution(ShowGuid, {.editLayer = ShowEditLayer});
    display.SetToolsActive(true);
    display.SetToolDisplay({.showRegion = true, .showComponents = true});
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(-4.0f, -4.0f, 1.0f)));
    const ObjectHandle selected[] = {scene.components[0]};
    REQUIRE(scene.Selection().SetComponents(selected));
    scene.SelectVertex(IntVec2(-5, -5), 0.5f);
    scene.Update();

    const SendFakeScene::Item& item = scene.Item(0);
    REQUIRE(item.overlayCount == 4);
    CHECK(scene.Is(item.overlays[0].material, TerrainDisplayMaterial::Contribution));
    CHECK(scene.Is(item.overlays[1].material, TerrainDisplayMaterial::SelectedRegion));
    CHECK(scene.Is(item.overlays[2].material, TerrainDisplayMaterial::SelectedComponent));
    CHECK(scene.Is(item.overlays[3].material, TerrainDisplayMaterial::Brush));
    // 기여와 영역은 한 텍스처의 두 채널이다.
    const SlotHandle data = scene.Texture(item.overlays[0].material, "DataTexture");
    CHECK(scene.Texture(item.overlays[1].material, "DataTexture") == data);
    CHECK(scene.Texel(data, IntVec2(2, 2), ShowRedByte) == 128);
    CHECK(scene.Texel(data, IntVec2(0, 0), ShowGreenByte) == 255);

    // mask로 쓰면 영역 표시가 빠지고 mask가 component 선택 뒤에 온다. 영역이 없는 component는
    // 에셋 기본값으로 어둡다.
    display.SetToolDisplay({.showRegion = true, .showComponents = true, .useMask = true});
    scene.Update();
    REQUIRE(scene.Item(0).overlayCount == 4);
    CHECK(scene.Is(scene.Item(0).overlays[1].material, TerrainDisplayMaterial::SelectedComponent));
    CHECK(scene.Is(scene.Item(0).overlays[2].material, TerrainDisplayMaterial::Mask));
    CHECK(scene.Scalar(scene.Item(0).overlays[2].material, "Inverted") == 0.0f);
    REQUIRE(scene.Item(8).overlayCount == 2);
    CHECK(!scene.Item(8).overlays[0].material.IsRuntime());
    CHECK(scene.Is(scene.Item(8).overlays[1].material, TerrainDisplayMaterial::Mask));
    CHECK(!scene.Item(8).overlays[1].material.IsRuntime());

    // 뒤집으면 영역이 없는 component는 모두 칠할 수 있어 어둡지 않다.
    display.SetToolDisplay({.showRegion = true, .useMask = true, .invertMask = true});
    scene.Update();
    REQUIRE(scene.Item(0).overlayCount == 3);
    CHECK(scene.Scalar(scene.Item(0).overlays[1].material, "Inverted") == 1.0f);
    CHECK(scene.Item(8).overlayCount == 1);
}

TEST(TerrainWorldDisplay_Brush) {
    // 칸 (0, 0)–(2, 2)이고 정점 0–21이다.
    ShowScene scene(IntVec2(0, 0));
    TerrainWorldDisplay& display = scene.Show();
    display.SetToolsActive(true);
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(10.5f, 10.5f, 2.0f)));
    scene.Update();
    CHECK(scene.Sent() == 1);
    REQUIRE(scene.Item(ShowCenter).overlayCount == 1);
    const SceneMaterialRef brush = scene.Item(ShowCenter).overlays[0].material;
    CHECK(*scene.Vector(brush, "Center") == LinearColor(10.5f, 10.5f, 0.0f, 0.0f));
    CHECK(scene.Scalar(brush, "Radius") == 2.0f && scene.Scalar(brush, "Falloff") == 0.5f);
    CHECK(scene.Scalar(brush, "Shape") == 1.0f && scene.Scalar(brush, "CanPaint") == 1.0f);

    // 멈춰 있으면 아무것도 부르지 않고, 안에서 움직이면 값만 바뀐다.
    scene.Update();
    CHECK(scene.rig.scene.callCount == 0);
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(11.0f, 10.5f, 2.0f)));
    scene.Update();
    CHECK(scene.rig.scene.callCount == 0);
    CHECK(scene.Vector(brush, "Center")->r == 11.0f);

    // 붓의 끝이 경계 정점 7에 닿으면 그 정점을 함께 그리는 앞 component도 든다.
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(9.0f, 10.5f, 2.0f)));
    scene.Update();
    CHECK(scene.Sent() == 1);
    CHECK(scene.Item(3).overlayCount == 1 && scene.Item(4).overlayCount == 1);

    // 떠난 component는 비고 새 component에 보인다.
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(17.5f, 17.5f, 2.0f)));
    scene.Update();
    CHECK(scene.Sent() == 3);
    CHECK(scene.Item(3).overlayCount == 0 && scene.Item(4).overlayCount == 0);
    CHECK(scene.Item(8).overlayCount == 1 && scene.Item(8).overlays[0].material == brush);

    // 지형 밖, 다른 지형, 아주 큰 붓이다.
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(-1000.0f, 0.0f, 2.0f)));
    scene.Update();
    CHECK(scene.Item(8).overlayCount == 0);
    REQUIRE(display.SetBrush(ShowOtherGuid, ShowBrush(10.0f, 10.0f, 2.0f)));
    scene.Update();
    CHECK(scene.Sent() == 0);
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(0.0f, 0.0f, 1.0e30f)));
    scene.Update();
    CHECK(scene.Sent() == ShowTiles);

    // component 붓은 색만 다른 선택 표시다.
    const ObjectHandle pointed[] = {scene.components[0], scene.components[1]};
    REQUIRE(display.SetComponentBrush(ShowGuid, pointed, true));
    scene.Update();
    CHECK(scene.Item(4).overlayCount == 0 && scene.Item(1).overlayCount == 1);
    const SceneMaterialRef component = scene.Item(0).overlays[0].material;
    REQUIRE(scene.Is(component, TerrainDisplayMaterial::SelectedComponent));
    CHECK(*scene.Vector(component, "Color") == TerrainDisplayMaterials::ComponentBrushColor(true));
    CHECK(scene.rig.materials.LiveCount() == 1);
    const ObjectHandle moved[] = {scene.components[1], scene.components[2]};
    REQUIRE(display.SetComponentBrush(ShowGuid, moved, true));
    scene.Update();
    CHECK(scene.Sent() == 2);
    CHECK(scene.Item(0).overlayCount == 0 && scene.Item(2).overlayCount == 1);

    // 같은 자리에서 칠할 수 없게 되면 색이 바뀐다.
    REQUIRE(display.SetComponentBrush(ShowGuid, moved, false));
    scene.Update();
    CHECK(scene.Sent() == 2);
    CHECK(*scene.Vector(scene.Item(2).overlays[0].material, "Color") ==
          TerrainDisplayMaterials::ComponentBrushColor(false));
    CHECK(scene.rig.materials.LiveCount() == 1);
    REQUIRE(display.SetComponentBrush(ShowGuid, moved, false));
    scene.Update();
    CHECK(scene.rig.scene.callCount == 0);
    display.ClearBrush();
    scene.Update();
    CHECK(scene.Item(1).overlayCount == 0 && scene.rig.materials.LiveCount() == 0);

    // 잘못된 값은 거부하고 앞 붓을 둔다.
    CHECK(display.SetBrush(Guid{}, ShowBrush(0.0f, 0.0f, 1.0f)).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(display.SetBrush(ShowGuid, ShowBrush(0.0f, 0.0f, 0.0f)).Error() ==
          ErrorCode::InvalidArgument);
    TerrainBrushDisplay steep = ShowBrush(0.0f, 0.0f, 1.0f);
    steep.falloff = 1.5f;
    CHECK(display.SetBrush(ShowGuid, steep).Error() == ErrorCode::InvalidArgument);
    const ObjectHandle null[] = {ObjectHandle{}};
    CHECK(display.SetComponentBrush(ShowGuid, null, true).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.rig.logs.ToolErrors() == 0);
}

TEST(TerrainWorldDisplay_BrushKind) {
    // 같은 component에서 붓의 종류가 바뀐다. 사이에 지우든 바로 바꾸든 한 프레임이면 같다.
    ShowScene scene(IntVec2(0, 0));
    TerrainWorldDisplay& display = scene.Show();
    display.SetToolsActive(true);
    const ObjectHandle pointed[] = {scene.components[ShowCenter]};
    for (const bool clears : {false, true}) {
        REQUIRE(display.SetBrush(ShowGuid, ShowBrush(10.5f, 10.5f, 2.0f)));
        scene.Update();
        REQUIRE(scene.Item(ShowCenter).overlayCount == 1);
        CHECK(scene.Is(scene.Item(ShowCenter).overlays[0].material, TerrainDisplayMaterial::Brush));
        CHECK(scene.rig.materials.LiveCount() == 1);
        if (clears) {
            display.ClearBrush();
        }

        REQUIRE(display.SetComponentBrush(ShowGuid, pointed, true));
        scene.Update();
        REQUIRE(scene.Item(ShowCenter).overlayCount == 1);
        CHECK(scene.Is(scene.Item(ShowCenter).overlays[0].material,
                       TerrainDisplayMaterial::SelectedComponent));
        CHECK(scene.Sent() == 1);
        CHECK(scene.rig.materials.LiveCount() == 1);
        if (clears) {
            display.ClearBrush();
        }
    }
}

// 그림이 있는 붓은 텍스처를 한 번만 올리고, 그림이 바뀌거나 붓이 사라지면 놓는다.
TEST(TerrainWorldDisplay_ImageBrush) {
    ShowScene scene(IntVec2(0, 0));
    TerrainWorldDisplay& display = scene.Show();
    display.SetToolsActive(true);
    const uint8 first[] = {0, 100, 200, 40, 80, 120, 160, 255};
    const IntVec2 size(4, 2);
    TerrainBrushDisplay brush = ShowBrush(10.5f, 10.5f, 2.0f);
    brush.image = ShowImage(size, first);
    // 가운데가 texel (2, 1)이고 정점 하나가 X로 (0.5, 0.25)texel이다.
    brush.placement.size = size;
    brush.placement.center = Vec2d(10.5, 10.5);
    brush.placement.texel = Vec2d(2.0, 1.0);
    brush.placement.axisX = Vec2d(0.5, 0.25);
    brush.placement.axisY = Vec2d(-0.25, 0.5);
    REQUIRE(display.SetBrush(ShowGuid, brush));
    scene.Update();
    REQUIRE(scene.Item(ShowCenter).overlayCount == 1);
    const SceneMaterialRef shown = scene.Item(ShowCenter).overlays[0].material;
    CHECK(scene.Is(shown, TerrainDisplayMaterial::ImageBrush));
    CHECK(scene.Scalar(shown, "Radius") == 2.0f);
    CHECK(*scene.Vector(shown, "ImageCenter") == LinearColor(0.625f, 0.75f, 0.0f, 0.0f));
    CHECK(*scene.Vector(shown, "ImageAxes") == LinearColor(0.125f, 0.125f, -0.0625f, 0.25f));
    CHECK(*scene.Vector(shown, "ImageClip") == LinearColor(0.125f, 0.25f, 0.875f, 0.75f));
    const SlotHandle texture = scene.Texture(shown, "BrushImage");
    REQUIRE(scene.rig.scene.HasTexture(texture));
    CHECK(scene.rig.scene.Count(SendCall::AddTexture) == 1);
    const usize baseline = scene.rig.scene.textureCount;

    // 안에서 움직이면 값만 바뀐다.
    brush.center = Vec2(11.0f, 10.5f);
    REQUIRE(display.SetBrush(ShowGuid, brush));
    scene.Update();
    CHECK(scene.rig.scene.callCount == 0);
    CHECK(scene.Vector(shown, "ImageCenter")->r == 0.6875f);
    CHECK(scene.Texture(shown, "BrushImage") == texture);

    // 되풀이하는 그림은 자르지 않고, 가운데의 UV는 감은 texel이다.
    brush.placement.repeats = true;
    brush.placement.texel = Vec2d(-2.25, 7.0);
    REQUIRE(display.SetBrush(ShowGuid, brush));
    scene.Update();
    CHECK(scene.Vector(shown, "ImageClip")->r < -1.0e6f);
    CHECK(scene.Vector(shown, "ImageClip")->a > 1.0e6f);
    CHECK(*scene.Vector(shown, "ImageCenter") == LinearColor(0.625f, 0.8125f, 0.0f, 0.0f));

    // 다른 그림이면 새 텍스처이고 앞 것은 놓는다.
    const uint8 second[] = {1, 2, 3, 4, 5, 6, 7, 8};
    brush.image = ShowImage(size, second);
    REQUIRE(display.SetBrush(ShowGuid, brush));
    scene.Update();
    CHECK(scene.rig.scene.Count(SendCall::AddTexture) == 1);
    CHECK(!scene.rig.scene.HasTexture(texture));
    CHECK(scene.rig.scene.HasTexture(scene.Texture(shown, "BrushImage")));
    CHECK(scene.Sent() == 0);

    // 그림 없는 붓으로 바뀌면 머티리얼도 바뀐다.
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(10.5f, 10.5f, 2.0f)));
    scene.Update();
    CHECK(scene.Sent() == 1);
    CHECK(scene.Is(scene.Item(ShowCenter).overlays[0].material, TerrainDisplayMaterial::Brush));
    CHECK(scene.rig.materials.LiveCount() == 1);
    CHECK(scene.rig.scene.textureCount == baseline - 1);
    REQUIRE(display.SetBrush(ShowGuid, brush));
    scene.Update();
    CHECK(scene.rig.scene.Count(SendCall::AddTexture) == 1);
    CHECK(scene.rig.materials.LiveCount() == 1);
    display.ClearBrush();
    scene.Update();
    CHECK(scene.rig.materials.LiveCount() == 0);
    CHECK(scene.rig.scene.textureCount == baseline - 1);

    // 그림과 크기가 다르거나 유한하지 않은 자리는 거부한다.
    brush.placement.size = IntVec2(4, 4);
    CHECK(display.SetBrush(ShowGuid, brush).Error() == ErrorCode::InvalidArgument);
    brush.placement.size = size;
    brush.placement.axisY.x = platform::PlatformMath::Infinity<double>();
    CHECK(display.SetBrush(ShowGuid, brush).Error() == ErrorCode::InvalidArgument);
    CHECK(scene.rig.logs.ToolErrors() == 0 && scene.rig.scene.unknownHandles == 0);
}

// 화면에 올리는 그림은 1024 안으로 줄고, mip은 짧은 변이 1이 될 때까지다.
TEST(TerrainWorldDisplay_ImageBrushMips) {
    ShowScene scene(IntVec2(0, 0));
    TerrainWorldDisplay& display = scene.Show();
    display.SetToolsActive(true);
    const IntVec2 size(2048, 8);
    Array<uint8> values(TerrainAllocator());
    REQUIRE(values.TryResize(static_cast<usize>(size.x) * static_cast<usize>(size.y)));
    // 첫 2 × 2만 값이 있다.
    values[0] = 200;
    values[1] = 100;
    values[2048] = 60;
    values[2049] = 40;
    TerrainBrushDisplay brush = ShowBrush(10.5f, 10.5f, 2.0f);
    brush.image = ShowImage(size, values.View());
    brush.placement.size = size;
    REQUIRE(display.SetBrush(ShowGuid, brush));
    scene.Update();
    REQUIRE(scene.Item(ShowCenter).overlayCount == 1);
    const SlotHandle handle =
        scene.Texture(scene.Item(ShowCenter).overlays[0].material, "BrushImage");
    const SendFakeScene::Texture* found = nullptr;
    for (usize index = 0; index < scene.rig.scene.textureCount; ++index) {
        const SendFakeScene::Texture& texture = scene.rig.scene.textures[index];
        found = texture.handle == handle ? &texture : found;
    }

    REQUIRE(found != nullptr);
    CHECK(found->size == IntVec2(1024, 4) && found->mipCount == 3);
    // 네 texel의 평균이 색의 세 채널에 있다.
    CHECK(found->pixels[0] == 100 && found->pixels[1] == 100 && found->pixels[2] == 100);
    CHECK(found->pixels[3] == 255);
    CHECK(found->pixels[4] == 0);
    // 다음 mip의 첫 texel이다.
    constexpr usize FirstMipBytes = 1024 * 4 * TerrainRenderTexture::BytesPerTexel;
    CHECK(found->pixels[FirstMipBytes] == 25);
}

TEST(TerrainWorldDisplay_ToolsInactive) {
    ShowScene scene;
    TerrainWorldDisplay& display = scene.Show();
    display.SetViewMode(TerrainViewMode::LayerDebug);
    display.SetToolDisplay({.showRegion = true, .showComponents = true});
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(0.0f, 0.0f, 2.0f)));
    const ObjectHandle selected[] = {scene.components[0]};
    REQUIRE(scene.Selection().SetComponents(selected));
    scene.SelectVertex(IntVec2(0, 0), 1.0f);
    scene.Update();
    CHECK(scene.rig.scene.callCount == 0);
    CHECK(display.ViewMode() == TerrainViewMode::LayerDebug);

    display.SetToolsActive(true);
    scene.Update();
    CHECK(scene.Item(0).baseCount == 1 && scene.Item(0).overlayCount == 3);
    display.SetToolsActive(false);
    scene.Update();
    CHECK(scene.Item(0).baseCount == 0 && scene.Item(0).overlayCount == 0);
    CHECK(scene.rig.materials.LiveCount() == 0);

    // 다른 보기 모드는 편집 모드 밖에서도 보인다. 도구 표시만 빠진다.
    display.SetViewMode(TerrainViewMode::WireframeOnTop);
    scene.Update();
    CHECK(scene.Item(0).overlayCount == 1);
    display.SetToolsActive(true);
    scene.Update();
    CHECK(scene.Item(0).overlayCount == 4);
}

TEST(TerrainWorldDisplay_Selection) {
    ShowScene scene(IntVec2(0, 0));
    TerrainWorldDisplay& display = scene.Show();
    display.SetToolsActive(true);
    display.SetToolDisplay({.showRegion = true, .showComponents = true});
    scene.Update();
    CHECK(scene.Sent() == 0);

    // 경계 정점 (7, 7)은 네 component가 함께 그린다.
    scene.SelectVertex(IntVec2(7, 7), 1.0f);
    scene.Update();
    CHECK(scene.Sent() == 4);
    CHECK(scene.Item(0).overlayCount == 1 && scene.Item(4).overlayCount == 1);
    CHECK(scene.Item(8).overlayCount == 0);
    const SlotHandle first = scene.Texture(scene.Item(0).overlays[0].material, "DataTexture");
    const SlotHandle last = scene.Texture(scene.Item(4).overlays[0].material, "DataTexture");
    CHECK(scene.Texel(first, IntVec2(7, 7), ShowRedByte) == 255);
    CHECK(scene.Texel(last, IntVec2(0, 0), ShowRedByte) == 255);

    // 값만 바뀌면 텍스처의 바뀐 곳만 올리고 표시는 다시 보내지 않는다.
    scene.SelectVertex(IntVec2(8, 8), 1.0f);
    scene.Update();
    CHECK(scene.Sent() == 0);
    CHECK(scene.rig.scene.Count(SendCall::AddTexture) == 0);
    CHECK(scene.rig.scene.Count(SendCall::UpdateRegion) > 0);
    CHECK(scene.Texel(last, IntVec2(1, 1), ShowRedByte) == 255);

    // component를 고르면 그 component만 바뀐다.
    const ObjectHandle selected[] = {scene.components[8]};
    REQUIRE(scene.Selection().AddComponents(selected));
    scene.Update();
    CHECK(scene.Sent() == 1 && scene.Item(8).overlayCount == 1);

    // 영역을 지우면 텍스처도 놓는다.
    scene.Selection().ClearRegion();
    scene.Update();
    CHECK(scene.Sent() == 4);
    CHECK(scene.rig.scene.Count(SendCall::RemoveTexture) == 4);
    CHECK(scene.Item(0).overlayCount == 0);
    CHECK(scene.rig.materials.LiveCount() == 0);
}

TEST(TerrainWorldDisplay_Contribution) {
    ShowScene scene(IntVec2(0, 0));
    ShowEdit(scene, 0);
    ShowEdit(scene, 1);
    // |차이| 32767은 거의 끝값, 1은 0.074이다: 255 · (1 / 32767.5)^0.25 = 18.95 → 18.
    ShowSetHeight(scene, 0, 0, 1);
    ShowSetHeight(scene, 0, 1, 32769);
    ShowSetHeight(scene, 0, 2, 65535);
    TerrainWorldDisplay& display = scene.Show();
    display.SetViewMode(TerrainViewMode::LayerContribution);
    display.SetToolsActive(true);
    display.SetContribution(ShowGuid, {.editLayer = ShowEditLayer});
    scene.Update();
    REQUIRE(scene.Item(0).overlayCount == 1);
    const SceneMaterialRef shown = scene.Item(0).overlays[0].material;
    REQUIRE(shown.IsRuntime());
    const SlotHandle data = scene.Texture(shown, "DataTexture");
    CHECK(scene.Texel(data, IntVec2(0, 0), ShowGreenByte) == 254);
    CHECK(scene.Texel(data, IntVec2(1, 0), ShowGreenByte) == 18);
    CHECK(scene.Texel(data, IntVec2(2, 0), ShowGreenByte) == 254);
    CHECK(scene.Texel(data, IntVec2(3, 0), ShowGreenByte) == 0);
    // 기여가 없거나 편집 소스가 없는 component는 텍스처 없이 어둡다.
    CHECK(!scene.Item(1).overlays[0].material.IsRuntime());
    CHECK(!scene.Item(8).overlays[0].material.IsRuntime());
    CHECK(scene.rig.materials.LiveCount() == 1);

    // 편집한 component만 다시 만든다.
    scene.Update();
    CHECK(scene.rig.scene.callCount == 0);
    ShowSetHeight(scene, 0, 3, 0);
    scene.Update();
    CHECK(scene.Sent() == 0 && scene.rig.scene.Count(SendCall::UpdateRegion) > 0);
    CHECK(scene.Texel(data, IntVec2(3, 0), ShowGreenByte) == 255);
    ShowSetHeight(scene, 1, 9, 0);
    scene.Update();
    CHECK(scene.Sent() == 1 && scene.Item(1).overlays[0].material.IsRuntime());

    // 칠 layer의 weight다.
    SendMust(scene.rig.On(scene.components[1], [](TerrainComponent& component) noexcept {
        auto added = component.EditData()
                         ->FindLayer(ShowEditLayer)
                         ->TryAddWeights(ShowLayer(3), component.EditData()->VertexCount());
        SendMust(added);
        added.Value()->weights[5] = 77;
    }));
    display.SetContribution(ShowGuid, {.editLayer = ShowEditLayer, .layerInfo = ShowLayer(3)});
    scene.Update();
    CHECK(!scene.Item(0).overlays[0].material.IsRuntime());
    REQUIRE(scene.Item(1).overlays[0].material.IsRuntime());
    CHECK(scene.Texel(scene.Texture(scene.Item(1).overlays[0].material, "DataTexture"),
                      IntVec2(5, 0), ShowGreenByte) == 77);

    // 없는 edit layer와 다른 지형은 기여가 없다.
    display.SetContribution(ShowGuid, {.editLayer = ShowOtherGuid});
    scene.Update();
    CHECK(scene.rig.materials.LiveCount() == 0);
    display.SetContribution(ShowOtherGuid, {.editLayer = ShowEditLayer});
    scene.Update();
    CHECK(scene.rig.materials.LiveCount() == 0 && scene.Item(0).overlayCount == 1);
}

TEST(TerrainWorldDisplay_Sharing) {
    ShowScene scene;
    TerrainWorldDisplay& display = scene.Show();
    display.SetViewMode(TerrainViewMode::LayerDensity);
    display.SetToolsActive(true);
    display.SetToolDisplay({.showRegion = true});
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(0.0f, 0.0f, 100.0f)));
    scene.SelectVertex(IntVec2(0, 0), 1.0f);
    scene.Update();
    // 색 하나, 붓 하나, 영역 텍스처를 쓰는 component 넷이다.
    CHECK(scene.rig.materials.LiveCount() == 6);

    // 새 표시를 보낸 뒤에 옛 머티리얼을 놓는다.
    display.SetViewMode(TerrainViewMode::Lod);
    scene.Update();
    usize firstSend = scene.rig.scene.callCount;
    usize firstRelease = scene.rig.scene.callCount;
    for (usize index = scene.rig.scene.callCount; index > 0; --index) {
        const SendCall call = scene.rig.scene.calls[index - 1];
        firstSend = call == SendCall::SetEditorDisplay ? index - 1 : firstSend;
        firstRelease = call == SendCall::ReleaseMaterial ? index - 1 : firstRelease;
    }

    CHECK(firstSend < firstRelease && firstRelease < scene.rig.scene.callCount);

    display.Clear();
    CHECK(scene.rig.materials.LiveCount() == 0);
    CHECK(scene.Item(0).baseCount == 0 && scene.Item(0).overlayCount == 0);
    scene.Update();
    CHECK(scene.Item(0).baseCount == TerrainDisplayMaterials::LodColorCount);

    // 파괴하면 모두 걷는다.
    scene.Selection().ClearRegion();
    scene.display.value.Reset();
    CHECK(scene.rig.materials.LiveCount() == 0);
    CHECK(scene.Item(0).baseCount == 0);
    CHECK(scene.rig.scene.unknownHandles == 0);
}

TEST(TerrainWorldDisplay_Reconnect) {
    // 연결보다 먼저 켠다. 기다리는 것이라 로그가 없다.
    ShowScene scene(IntVec2(0, 0), false);
    scene.Paint(0, 1);
    TerrainWorldDisplay& display = scene.Show();
    display.SetViewMode(TerrainViewMode::LayerDebug);
    display.SetToolsActive(true);
    display.SetToolDisplay({.showRegion = true});
    REQUIRE(display.SetLayerDebugChannels(ShowGuid, scene.LayerName(0),
                                          TerrainWorldDisplay::RedChannel));
    scene.SelectVertex(IntVec2(1, 1), 1.0f);
    scene.Update();
    CHECK(scene.rig.scene.callCount == 0 && scene.rig.materials.createdCount == 0);
    CHECK(scene.rig.logs.ToolErrors() == 0);

    scene.Connect();
    scene.Update();
    REQUIRE(scene.Item(0).overlayCount == 1);
    const SceneMaterialRef region = scene.Item(0).overlays[0].material;

    // 연결이 떨어진 동안에는 그대로 두고, 새 연결에서 텍스처와 머티리얼을 다시 만든다.
    scene.rig.scene.Disconnect();
    scene.Update();
    CHECK(scene.rig.scene.callCount == 0);
    scene.Connect();
    scene.Update();
    const SendFakeScene::Item& item = scene.Item(0);
    REQUIRE(item.baseCount == 1 && item.overlayCount == 1);
    CHECK(!(item.overlays[0].material == region));
    CHECK(scene.rig.scene.HasTexture(scene.Texture(item.overlays[0].material, "DataTexture")));
    CHECK(scene.rig.scene.HasTexture(scene.Texture(item.baseMaterials[0], "RedTexture")));
    CHECK(scene.Texel(scene.Texture(item.overlays[0].material, "DataTexture"), IntVec2(1, 1),
                      ShowRedByte) == 255);
    display.Clear();
    CHECK(scene.rig.materials.LiveCount() == 0 && scene.rig.scene.unknownHandles == 0);
}

TEST(TerrainWorldDisplay_Components) {
    ShowScene scene(IntVec2(0, 0));
    TerrainWorldDisplay& display = scene.Show();
    display.SetViewMode(TerrainViewMode::LayerDensity);
    display.SetToolsActive(true);
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(10.5f, 10.5f, 2.0f)));
    scene.Update();
    REQUIRE(scene.rig.materials.LiveCount() == 2);

    // 빠진 component의 몫을 놓고 나머지는 그대로 둔다.
    World& world = scene.rig.GetWorld();
    REQUIRE(world.DestroyComponent(scene.components[ShowCenter]));
    REQUIRE(scene.rig.Tick());
    scene.Update();
    CHECK(scene.Sent() == 0);
    CHECK(scene.Item(0).baseCount == 1);

    // 같은 자리에 새 component가 오면 붓까지 보인다.
    auto added = world.AddComponentDeferred<TerrainComponent>(scene.terrain);
    REQUIRE(added);
    const IntVec2 base = scene.Base(ShowCenter);
    REQUIRE(world.With<TerrainComponent>(added.Value(), [&](TerrainComponent& value) noexcept {
        value.sectionBase = base;
        value.componentSizeQuads = SendQuads;
        value.subsectionSizeQuads = SendQuads;
        value.numSubsections = 1;
        return value.SetRelativeTransform(Transform(
            Quatd::Identity(), TerrainComponent::ExpectedRelativeLocation(base, {}), Vec3d::One()));
    }));
    REQUIRE(world.FinishAddingComponent(added.Value()));
    REQUIRE(scene.rig.Tick());
    scene.components[ShowCenter] = added.Value();
    scene.Draw();
    scene.Update();
    REQUIRE(scene.Item(ShowCenter).baseCount == 1 && scene.Item(ShowCenter).overlayCount == 1);

    // 지우고 되돌리면 색인은 새것인데 handle은 같다. 옛 색인의 몫을 걷다가 새 표시를 지우지 않는다.
    ShowDeleteAndUndo(scene);
    scene.Update();
    CHECK(scene.rig.materials.LiveCount() == 2);
    for (const ObjectHandle component : scene.components) {
        auto shown = scene.rig.On(component, [](TerrainComponent& value) noexcept {
            return value.EditorDisplay().baseMaterials.Size();
        });
        REQUIRE(shown);
        CHECK(shown.Value() == 1);
    }

    // 지형이 사라지면 모두 놓고, 같은 GUID로 다시 만든 지형에 다시 보인다.
    REQUIRE(world.DestroyActor(scene.terrain));
    REQUIRE(scene.rig.Tick());
    scene.Update();
    CHECK(scene.rig.materials.LiveCount() == 1);
    scene.components.Clear();
    const IntVec2 bases[] = {scene.Base(0)};
    scene.terrain = scene.rig.Spawn(SendTerrain{}, bases, scene.components);
    TerrainRenderDataAssignment slots[1];
    slots[0].component = scene.components[0];
    slots[0].slot = SendSlot(scene.heightmap, 0);
    REQUIRE(world.With<TerrainProxy>(scene.terrain, [&](TerrainProxy& proxy) noexcept {
        return proxy.SetRenderData(Span<TerrainRenderDataAssignment>(slots));
    }));
    REQUIRE(scene.rig.Tick());
    scene.Update();
    CHECK(scene.Item(0).baseCount == 1);
    CHECK(scene.rig.logs.ToolErrors() == 0 && scene.rig.logs.Errors() == 0);
}

TEST(TerrainWorldDisplay_Failures) {
    ShowScene scene(IntVec2(0, 0));
    TerrainWorldDisplay& display = scene.Show();
    display.SetToolsActive(true);
    display.SetViewMode(TerrainViewMode::LayerDensity);
    scene.Update();
    const SceneMaterialRef before = scene.Item(0).baseMaterials[0];
    REQUIRE(scene.rig.materials.LiveCount() == 1);

    // 만들기와 값 정하기의 실패는 앞 표시를 두고 만든 것을 놓는다. Error는 입력마다 한 번이다.
    bool* const failures[] = {&scene.rig.materials.failCreate, &scene.rig.materials.failSetVector,
                              &scene.rig.scene.failEditorDisplay};
    uint32 errors = 0;
    for (bool* const failure : failures) {
        *failure = true;
        display.SetViewMode(TerrainViewMode::Lod);
        scene.Update();
        CHECK(scene.Item(0).baseCount == 1 && scene.Item(0).baseMaterials[0] == before);
        CHECK(scene.rig.materials.LiveCount() == 1);
        CHECK(scene.rig.logs.ToolErrors() == ++errors);
        // 같은 입력으로 프레임마다 다시 하지 않는다.
        scene.Update();
        CHECK(scene.rig.scene.callCount == 0);
        *failure = false;
        display.SetViewMode(TerrainViewMode::LayerDensity);
        scene.Update();
        CHECK(scene.Sent() == 0);
    }

    // 텍스처 올리기와 텍스처 값의 실패다. 입력이 바뀌면 다시 해서 성공한다.
    display.SetViewMode(TerrainViewMode::Normal);
    display.SetToolDisplay({.showRegion = true});
    scene.SelectVertex(IntVec2(2, 2), 1.0f);
    scene.rig.scene.failAddTexture = true;
    scene.Update();
    CHECK(scene.Item(0).overlayCount == 0 && scene.Item(0).baseMaterials[0] == before);
    CHECK(scene.rig.logs.ToolErrors() == ++errors);
    scene.rig.scene.failAddTexture = false;
    scene.rig.materials.failSetTexture = true;
    display.SetToolDisplay({.showRegion = true, .showComponents = true});
    scene.Update();
    // 실패한 component 0만 앞 표시(LayerDensity)를 쥐고 있다.
    CHECK(scene.Item(0).overlayCount == 0 && scene.Item(0).baseMaterials[0] == before);
    CHECK(scene.rig.materials.LiveCount() == 1);
    CHECK(scene.rig.logs.ToolErrors() == ++errors);
    scene.rig.materials.failSetTexture = false;
    scene.SelectVertex(IntVec2(3, 3), 1.0f);
    scene.Update();
    CHECK(scene.Item(0).overlayCount == 1 && scene.Item(0).baseCount == 0);

    // 모르는 layer 색은 자홍이고 Warning은 한 번이다.
    scene.colors.fail = true;
    scene.Paint(0, 2);
    display.SetViewMode(TerrainViewMode::LayerUsage);
    scene.Update();
    CHECK(*scene.Vector(scene.Item(0).baseMaterials[0], "Color1") ==
          LinearColor(1.0f, 0.0f, 1.0f, 1.0f));
    CHECK(scene.rig.logs.ToolWarnings() == 1);
    scene.colors.fail = false;
    display.LayerColorsChanged();
    scene.Update();
    CHECK(*scene.Vector(scene.Item(0).baseMaterials[0], "Color1") == ShowColors::ColorOf(1));
    CHECK(scene.rig.logs.ToolErrors() == errors);
}

TEST(TerrainWorldDisplay_BrushFailures) {
    ShowScene scene(IntVec2(0, 0));
    TerrainWorldDisplay& display = scene.Show();
    display.SetToolsActive(true);

    // 붓 머티리얼을 만들지 못하면 붓이 없다. 멈춰 있으면 다시 하지 않고, 움직이며 거듭 실패해도
    // 알림은 한 번이다.
    scene.rig.materials.failCreate = true;
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(10.5f, 10.5f, 2.0f)));
    scene.Update();
    CHECK(scene.Item(ShowCenter).overlayCount == 0);
    CHECK(scene.rig.logs.ToolErrors() == 1);
    scene.Update();
    CHECK(scene.rig.scene.callCount == 0);
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(11.0f, 10.5f, 2.0f)));
    scene.Update();
    CHECK(scene.rig.scene.Count(SendCall::CreateMaterial) == 1);
    CHECK(scene.rig.logs.ToolErrors() == 1);

    // 붓이 그대로여도 다른 입력이 바뀌면 다시 한다.
    scene.rig.materials.failCreate = false;
    display.SetToolDisplay({.showComponents = true});
    scene.Update();
    CHECK(scene.Item(ShowCenter).overlayCount == 1);
    display.ClearBrush();
    scene.Update();
    REQUIRE(scene.rig.materials.LiveCount() == 0);

    // 붓을 보이지 못한 component를 다른 까닭으로 다시 보냈다. 붓이 떠나면 그 component도 비운다.
    display.SetViewMode(TerrainViewMode::LayerDensity);
    scene.Update();
    scene.rig.scene.failEditorDisplay = true;
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(10.5f, 10.5f, 2.0f)));
    scene.Update();
    CHECK(scene.Item(ShowCenter).overlayCount == 0);
    CHECK(scene.rig.logs.ToolErrors() == 2);
    scene.rig.scene.failEditorDisplay = false;
    scene.Paint(ShowCenter, 1);
    scene.Update();
    CHECK(scene.Item(ShowCenter).overlayCount == 1);
    REQUIRE(display.SetBrush(ShowGuid, ShowBrush(17.5f, 17.5f, 2.0f)));
    scene.Update();
    CHECK(scene.Item(ShowCenter).overlayCount == 0 && scene.Item(8).overlayCount == 1);
    display.Clear();
    CHECK(scene.rig.materials.LiveCount() == 0);
}

} // namespace rocks::test::terrain_world_display_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
