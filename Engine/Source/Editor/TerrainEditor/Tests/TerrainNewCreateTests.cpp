// 새 지형 만들기 시험이다(Docs/Design/Terrain 7.9.6절 — 에디터 데이터 빌드): 설정대로 만든 지형과
// undo, label, 칠 layer, 가져온 높이, 읽은 뒤에 바뀐 파일, 만들 수 없는 때.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Text/NamePool.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <ObjectSerialization/StructRecord.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TerrainMaterial/Nodes/TerrainLayerWeightProperties.generated.h>
#include <TerrainMaterial/TerrainMaterialModule.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>
#include <TestSupport/Test.h>
#include <World/SceneComponent.generated.h>

#include "../Private/Mode/TerrainEditText.h"
#include "TerrainEditModeTestSupport.h"
#include "TerrainImportTestFolder.h"

namespace rocks::test::terrain_editor::new_create_tests_file {

using namespace edit_mode_support;

namespace {

// 만들기 시험의 작은 지형이다(7 quad, 2 × 1 component).
constexpr TerrainSizing CreateSizing{
    .subsectionSizeQuads = 7, .numSubsections = 1, .componentCountX = 2, .componentCountY = 1};
constexpr uint16 CreateFlatHeight = 32768;
constexpr Guid CreateGraphId{0x637265617465ull, 1};
// TerrainToolSettings::material의 id다(TerrainEditor.rocksids.json).
constexpr Guid CreateMaterialField{0x9f2a4eab07d64318ull, 0xbdd688a3bc6f3349ull};
constexpr uint64 CreateNodeSpace = 0x6e6f646573ull;

bool RegisterCreateTypes(ModuleRegistration& modules) noexcept {
    return ServiceRegisterTerrainTypes(modules) && RegisterTerrainMaterialTypes(modules).IsOk();
}

struct CreateScene : ModeScene {
    explicit CreateScene(AssetEnv& env) noexcept : ModeScene(env) {
        tools.setup.level.extraTypes = &RegisterCreateTypes;
    }

    // 지형 없는 레벨에서 New 도구를 켜고 작은 크기로 바꾼다.
    bool StartNew(AssetEnv& env) noexcept {
        return Start(env, false) && Mode()->Tool() == TerrainToolKind::New && Settle() &&
               Mode()->Settings().SetSizing(CreateSizing, "Test").IsOk();
    }

    World& TheWorld() noexcept {
        return tools.setup.GetWorld();
    }

    TransactionHistory& Level() noexcept {
        return tools.setup.History();
    }

    usize TerrainCount() noexcept {
        return tools.setup.Subsystem().InfoCount();
    }

    // 고른 Actor 하나가 지형이면 그 label이다.
    String SelectedLabel() noexcept {
        String label(TerrainAllocator());
        const auto selected = tools.setup.level.levels->Document()->Selection().Elements();
        CHECK(selected.Size() == 1);
        if (selected.Size() == 1) {
            CHECK(TheWorld().With<Terrain>(selected[0], [&](Terrain& owner) noexcept {
                CHECK(label.TryAssign(owner.Label()));
            }));
        }

        return label;
    }

    // New 도구의 알림이 kind와 expected인지다.
    bool ShowsNotice(ui::NoticeKind kind, const Text& expected) noexcept {
        const Optional<TerrainEditNotice> notice = Mode()->NewNotice();
        if (!notice) {
            return false;
        }

        SourceTextContextProvider source;
        auto shown = ResolveText(notice->message, source.Acquire());
        auto wanted = ResolveText(expected, source.Acquire());
        return shown && wanted && notice->kind == kind &&
               shown.Value().value.View() == wanted.Value().value.View();
    }

    // 지형의 모든 정점이 height인지다.
    bool IsFlat(const Guid& guid, uint16 height) noexcept {
        Array<PartsValues> values(TerrainAllocator());
        if (!PartsRead(TheWorld(), guid, values) || values.IsEmpty()) {
            return false;
        }

        for (const PartsValues& component : values) {
            if (component.heights.Size() != PartsVerts * PartsVerts) {
                return false;
            }

            for (const uint16 found : component.heights) {
                if (found != height) {
                    return false;
                }
            }
        }

        return true;
    }

    // LayerWeight 노드마다 layers의 이름을 쓰는 머티리얼 패키지다.
    bool MakeMaterial(AssetEnv& env, Span<const StringView> layers) noexcept {
        EditorPackageSet& set = tools.setup.Packages();
        auto path = ParseLogicalPath(env.allocator, ServiceGroundPath);
        auto scope = tools.setup.level.base.session.BeginWrite();
        if (!path || !scope ||
            !set.Create(path.Value(), GeneratedType<Material>::Id(), ServiceGroundId)) {
            return false;
        }

        ObjectRegistry& registry = set.Registry();
        auto asset = tools.setup.Representative(ServiceGroundId);
        auto type = env.types.AcquireValueType(GeneratedType<TerrainLayerWeightProperties>::Id(),
                                               TypeKind::Struct);
        if (!asset || !type) {
            return false;
        }

        nodegraph::Graph graph(registry.ObjectAllocator());
        graph.id = CreateGraphId;
        for (usize index = 0; index < layers.Size(); ++index) {
            TerrainLayerWeightProperties properties;
            nodegraph::GraphNode node(registry.ObjectAllocator());
            auto name = registry.Names()->TryIntern(layers[index]);
            auto nodeType = registry.Names()->TryIntern(TerrainLayerWeightNodeType);
            if (!name || !nodeType) {
                return false;
            }

            properties.parameterName = name.Value();
            auto saved =
                SaveStructRecord(env.allocator, registry, set.Access(), type.Value(), &properties);
            node.id = Guid{CreateNodeSpace, index + 1};
            node.type = nodeType.Value();
            node.typeSchemaVersion = 1;
            if (!saved || !node.properties.bytes.TryAppend(saved.Value().View()) ||
                !graph.nodes.TryPushBack(Move(node))) {
                return false;
            }
        }

        auto writable = registry.ResolveForWrite<Material>(set.Access(), asset.Value());
        auto material =
            writable ? writable.Value().Get() : Result<Material*>::Failure(writable.Error());
        if (!material) {
            return false;
        }

        material.Value()->graph.mainGraph = CreateGraphId;
        return material.Value()->graph.graphs.TryPushBack(Move(graph)).IsOk();
    }

    // 화면의 머티리얼 칸과 같은 명령으로 설정한다.
    bool SetMaterial(const AssetId& material) noexcept {
        TerrainToolDocument& settings = Mode()->Settings();
        const PathStep step{CreateMaterialField};
        const ObjectHandle target = settings.Settings();
        FieldValue value(TerrainAllocator());
        value.kind = ValueKind::SoftObjectReference;
        value.guid = material.value;
        editor::CommandHeader header;
        header.requestId = ++requests;
        header.document = settings.Document().Id();
        return settings.Commands()
            .SetProperty(header, Span<const ObjectHandle>(&target, 1),
                         PropertyPath{Span<const PathStep>(&step, 1)}, value)
            .IsSuccess();
    }

    uint64 requests = 1000;
};

} // namespace

// 만들면 레벨의 undo 하나이고, 만든 지형을 고른 Sculpt 도구가 된다(Manage 탭은 Select를 기억한다).
// undo는 New로, redo는 Select로 돌린다.
TEST(TerrainNewCreate_FollowsSettings) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CreateScene scene(env);
    REQUIRE(scene.StartNew(env));
    TerrainEditMode& mode = *scene.Mode();
    TerrainNewPlacement placement{.componentCount = IntVec2(2, 1),
                                  .location = Vec3d(1000.0, -500.0, 250.0),
                                  .rotation = 90.0,
                                  .scale = Vec3d(200.0, 200.0, 50.0)};
    REQUIRE(mode.Settings().SetPlacement(placement));
    REQUIRE(mode.CanCreateNewTerrain());
    mode.CreateNewTerrain();
    REQUIRE(scene.TerrainCount() == 1);
    CHECK(mode.Tool() == TerrainToolKind::Sculpt && !mode.NewNotice());
    REQUIRE(mode.SetToolMode(TerrainToolMode::Manage));
    CHECK(mode.Tool() == TerrainToolKind::Select);
    REQUIRE(mode.SetToolMode(TerrainToolMode::Sculpt));
    CHECK(!mode.CanCreateNewTerrain());
    const Guid guid = mode.TerrainGuid();
    CHECK(PartsInfo(scene.TheWorld(), guid)->ComponentCount() == 2);
    CHECK(scene.IsFlat(guid, CreateFlatHeight));
    CHECK(!scene.tools.setup.Subsystem().HasMergeRequests(guid));
    CHECK(scene.SelectedLabel().View() == "Terrain");
    CHECK(scene.Level().UndoCount() == 1);
    CHECK(scene.Level().NextUndoTitle() == StringView("Creating New Terrain"));

    // 지형 가운데가 설정한 자리다. 축은 yaw 90도로 돌았다.
    const auto selected = scene.tools.setup.level.levels->Document()->Selection().Elements();
    REQUIRE(selected.Size() == 1);
    auto root = scene.TheWorld().With<Terrain>(
        selected[0], [](Terrain& owner) noexcept { return owner.RootComponent(); });
    REQUIRE(root);
    auto transform = scene.TheWorld().With<SceneComponent>(
        root.Value(), [](SceneComponent& value) noexcept { return value.RelativeTransform(); });
    REQUIRE(transform);
    const Vec3d middle = transform.Value().TransformPoint(Vec3d(7.0, 3.5, 0.0));
    CHECK((middle - placement.location).Length() < 1.0e-6);
    const Vec3d along = transform.Value().TransformVector(Vec3d(1.0, 0.0, 1.0));
    CHECK((along - Vec3d(0.0, 200.0, 50.0)).Length() < 1.0e-6);

    REQUIRE(scene.Level().Undo());
    REQUIRE(scene.Settle());
    CHECK(scene.TerrainCount() == 0 && mode.Tool() == TerrainToolKind::New);
    REQUIRE(scene.Level().Redo());
    REQUIRE(scene.Settle());
    CHECK(scene.TerrainCount() == 1 && mode.Tool() == TerrainToolKind::Select);
    CHECK(mode.TerrainGuid() == guid);
    CHECK(scene.tools.setup.EditorErrors() == 0 && scene.tools.setup.EditorWarnings() == 0);
}

// 두 번째 지형은 다른 이름이고, redo한 지형도 그 이름이다.
TEST(TerrainNewCreate_LabelsAreUnique) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CreateScene scene(env);
    REQUIRE(scene.StartNew(env));
    TerrainEditMode& mode = *scene.Mode();
    mode.CreateNewTerrain();
    CHECK(scene.SelectedLabel().View() == "Terrain");
    REQUIRE(scene.Settle());
    REQUIRE(mode.SetTool(TerrainToolKind::New));
    mode.CreateNewTerrain();
    REQUIRE(scene.TerrainCount() == 2);
    CHECK(scene.SelectedLabel().View() == "Terrain2");
    const Guid second = mode.TerrainGuid();
    REQUIRE(scene.Settle());

    REQUIRE(scene.Level().Undo());
    REQUIRE(scene.Settle());
    REQUIRE(scene.Level().Redo());
    REQUIRE(scene.Settle());
    const TerrainInfo* info = PartsInfo(scene.TheWorld(), second);
    REQUIRE(info != nullptr);
    auto isNamed = scene.TheWorld().With<Terrain>(
        info->Owner(), [](Terrain& owner) noexcept { return owner.Label() == "Terrain2"; });
    CHECK(isNamed && isNamed.Value());
}

// 칠 layer는 머티리얼의 이름이고 layer info는 비어 있다. 읽지 못하는 머티리얼은 알리고 만든다.
TEST(TerrainNewCreate_TakesMaterialLayers) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CreateScene scene(env);
    REQUIRE(scene.StartNew(env));
    TerrainEditMode& mode = *scene.Mode();
    const StringView layers[] = {"Grass", "Rock"};
    REQUIRE(scene.MakeMaterial(env, layers));
    REQUIRE(scene.SetMaterial(ServiceGroundId));
    mode.CreateNewTerrain();
    REQUIRE(scene.TerrainCount() == 1);
    const TerrainInfo* info = PartsInfo(scene.TheWorld(), mode.TerrainGuid());
    REQUIRE(info != nullptr);
    CHECK(scene.TheWorld().With<Terrain>(info->Owner(), [&](Terrain& owner) noexcept {
        CHECK(owner.terrainMaterial.asset == ServiceGroundId);
        CHECK(owner.targetLayers.Count() == 2);
        for (const StringView layer : layers) {
            auto name = scene.TheWorld().Objects().Names()->TryIntern(layer);
            const auto* found = name ? owner.targetLayers.Find(name.Value()) : nullptr;
            CHECK(found != nullptr && found->layerInfo.asset.IsNull());
        }
    }));
    CHECK(scene.tools.setup.EditorWarnings() == 0);

    REQUIRE(scene.Settle());
    REQUIRE(mode.SetTool(TerrainToolKind::New));
    REQUIRE(scene.SetMaterial(ServiceIceId));
    mode.CreateNewTerrain();
    CHECK(scene.TerrainCount() == 2 && !mode.NewNotice());
    CHECK(scene.tools.setup.EditorWarnings() == 1 && scene.tools.setup.EditorErrors() == 0);
}

// 가져온 높이가 들어간다. 읽은 뒤에 내용만 바뀐 파일은 다시 읽어 만든다.
TEST(TerrainNewCreate_ImportsHeights) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CreateScene scene(env);
    REQUIRE(scene.StartNew(env));
    TerrainEditMode& mode = *scene.Mode();
    import_support::ImportTestFolder folder;
    constexpr int32 Side = 8;
    constexpr uint16 First = 40000;
    constexpr uint16 Second = 41000;
    REQUIRE(folder.created && folder.WriteHeights("Peak.r16", Side, First));
    mode.SetImporting(true);
    // 파일을 고르기 전과 읽는 동안은 만들 수 없다.
    CHECK(!mode.CanCreateNewTerrain());
    mode.ChooseImportFile(folder.Path("Peak.r16"), false);
    CHECK(!mode.CanCreateNewTerrain());
    scene.FinishImport();
    REQUIRE(mode.CanCreateNewTerrain());
    mode.CreateNewTerrain();
    REQUIRE(scene.TerrainCount() == 1);
    CHECK(scene.IsFlat(mode.TerrainGuid(), First));
    CHECK(scene.Level().NextUndoTitle() == StringView("Creating and Importing New Terrain"));
    REQUIRE(scene.Settle());

    // 고친 시각이 같을 수 있어 크기 정보 파일을 더해 바뀐 것을 확실히 한다.
    REQUIRE(mode.SetTool(TerrainToolKind::New));
    CHECK(mode.IsImporting() && mode.CanCreateNewTerrain());
    REQUIRE(folder.WriteHeights("Peak.r16", Side, Second));
    REQUIRE(folder.WriteText("Peak.json", R"({"width": 8, "height": 8, "bpp": 16})"));
    const usize settingsUndo = mode.Settings().History().UndoCount();
    mode.CreateNewTerrain();
    CHECK(scene.TerrainCount() == 1 && mode.IsReadingImport());
    CHECK(!mode.CanCreateNewTerrain());
    scene.FinishImport();
    REQUIRE(scene.TerrainCount() == 2);
    CHECK(scene.IsFlat(mode.TerrainGuid(), Second));
    CHECK(mode.Settings().History().UndoCount() == settingsUndo);
    CHECK(scene.tools.setup.EditorErrors() == 0 && scene.tools.setup.EditorWarnings() == 0);
}

// 크기가 바뀌었거나 사라진 파일로는 만들지 않는다.
TEST(TerrainNewCreate_StopsOnResizedFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CreateScene scene(env);
    REQUIRE(scene.StartNew(env));
    TerrainEditMode& mode = *scene.Mode();
    import_support::ImportTestFolder folder;
    REQUIRE(folder.created && folder.WriteHeights("Peak.r16", 8, 40000));
    mode.SetImporting(true);
    mode.ChooseImportFile(folder.Path("Peak.r16"), false);
    scene.FinishImport();
    REQUIRE(mode.CanCreateNewTerrain());

    constexpr int32 Larger = 15;
    REQUIRE(folder.WriteHeights("Peak.r16", Larger, 42000));
    mode.CreateNewTerrain();
    scene.FinishImport();
    CHECK(scene.TerrainCount() == 0 && scene.Level().UndoCount() == 0);
    CHECK(scene.ShowsNotice(ui::NoticeKind::Warning, TerrainNewSizeChangedText()));
    {
        auto borrow = mode.Settings().Read();
        REQUIRE(borrow);
        auto settings = borrow.Value().Get();
        REQUIRE(settings);
        CHECK(settings.Value()->Sizing().VertexCountX() == Larger);
    }

    // 확인하고 다시 누르면 만든다.
    REQUIRE(mode.CanCreateNewTerrain());
    mode.CreateNewTerrain();
    CHECK(scene.TerrainCount() == 1 && !mode.NewNotice());
    REQUIRE(scene.Settle());

    // 사라진 파일은 읽기 오류가 남는다.
    REQUIRE(mode.SetTool(TerrainToolKind::New));
    folder.Delete("Peak.r16");
    mode.CreateNewTerrain();
    scene.FinishImport();
    CHECK(scene.TerrainCount() == 1);
    REQUIRE(mode.ImportReading() != nullptr);
    CHECK(mode.ImportReading()->report.IsError());
    CHECK(!mode.CanCreateNewTerrain() && !mode.NewNotice());
}

// 다시 읽는 동안 도구를 바꾸면 만들지 않는다.
TEST(TerrainNewCreate_ToolChangeStopsRereading) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CreateScene scene(env);
    REQUIRE(scene.Start(env));
    TerrainEditMode& mode = *scene.Mode();
    REQUIRE(mode.SetTool(TerrainToolKind::New));
    import_support::ImportTestFolder folder;
    REQUIRE(folder.created && folder.WriteHeights("Peak.r16", 8, 40000));
    mode.SetImporting(true);
    mode.ChooseImportFile(folder.Path("Peak.r16"), false);
    scene.FinishImport();
    REQUIRE(folder.WriteText("Peak.json", R"({"width": 8, "height": 8, "bpp": 16})"));
    mode.CreateNewTerrain();
    REQUIRE(mode.IsReadingImport());
    REQUIRE(mode.SetTool(TerrainToolKind::Select));
    scene.FinishImport();
    CHECK(scene.TerrainCount() == 1 && scene.Level().UndoCount() == 0);
}

// Transaction을 연 뒤에 만들기가 실패하면 Actor도 undo도 남기지 않는다.
TEST(TerrainNewCreate_FailureLeavesNothing) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CreateScene scene(env);
    REQUIRE(scene.StartNew(env));
    TerrainEditMode& mode = *scene.Mode();
    // 유한한 scale이지만 반 크기를 곱하면 넘쳐 지형의 자리를 정할 수 없다.
    constexpr double OverflowingScale = 1.0e308;
    REQUIRE(mode.Settings().SetScaleAxis(0, OverflowingScale));
    mode.CreateNewTerrain();
    CHECK(scene.TerrainCount() == 0 && scene.Level().UndoCount() == 0);
    CHECK(!scene.Level().IsOpen());
    CHECK(scene.ShowsNotice(ui::NoticeKind::Error, TerrainNewFailedText()));
    CHECK(mode.Tool() == TerrainToolKind::New);

    // 값을 고치면 바로 만들 수 있다.
    REQUIRE(mode.Settings().SetScaleAxis(0, TerrainToolSettings::DefaultScale));
    mode.CreateNewTerrain();
    CHECK(scene.TerrainCount() == 1 && scene.Level().UndoCount() == 1);
}

TEST(TerrainNewCreate_RefusesWhileBusy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CreateScene scene(env);
    REQUIRE(scene.StartNew(env));
    TerrainEditMode& mode = *scene.Mode();
    {
        editor::TransactionScope drag(mode.Settings().History(), "Drag");
        CHECK(!mode.CanCreateNewTerrain());
        mode.CreateNewTerrain();
        CHECK(scene.TerrainCount() == 0);
    }

    scene.block = EditorModeBlock::Tryout;
    CHECK(!mode.CanCreateNewTerrain());
    mode.CreateNewTerrain();
    CHECK(scene.TerrainCount() == 0);
    scene.block = EditorModeBlock::None;

    // 레벨에 다른 편집이 열려 있으면 실패를 알리고 아무것도 남기지 않는다.
    {
        editor::TransactionScope other(scene.Level(), "Other");
        REQUIRE(other.IsOpen());
        mode.CreateNewTerrain();
        CHECK(scene.TerrainCount() == 0);
        CHECK(scene.ShowsNotice(ui::NoticeKind::Error, TerrainNewFailedText()));
        CHECK(mode.Tool() == TerrainToolKind::New);
    }

    mode.SetImporting(true);
    CHECK(!mode.NewNotice());
    mode.SetImporting(false);
    mode.CreateNewTerrain();
    CHECK(scene.TerrainCount() == 1 && !mode.NewNotice());
}

} // namespace rocks::test::terrain_editor::new_create_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
