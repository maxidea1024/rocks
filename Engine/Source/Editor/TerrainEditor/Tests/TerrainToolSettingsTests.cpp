// 지형 편집 모드의 도구 설정 시험이다(Docs/Design/Terrain 7.9.4절 TN6b2 — 에디터 데이터 빌드):
// 설정 문서(처음 값·두 번 시작·붓 크기 자르기와 undo·redo·같은 값은 기록 없음·새 지형 자리의 상한과
// 거부·끌기 하나가 undo 하나·취소·Sculpt 값의 자르기와 거부), 사용자 층 저장(왕복·쓰지 않은 값·범위
// 밖 붓·프로젝트 기본 머티리얼·붓 그림과 텍스처·없는 경로 Warning·사용자 폴더 없음·문맥 없음),
// 기본 붓 텍스처의 id, Ctrl 규칙, 가져올 자리와 내보낼 파일(8.9.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../EditorBackend/Tests/EditorAssetSessionTestSupport.h"
#include "../Private/Tools/TerrainRegionToolState.h"
#include "../Private/Tools/TerrainToolPreferences.h"
#include "TerrainEditorServiceTestSupport.h"
#include "TerrainEditorTestSupport.h"

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/UserConfig.h>
#include <Core/Containers/Array.h>
#include <Core/FileRead.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialModule.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <Platform/File.h>
#include <Platform/PlatformMath.h>
#include <Terrain/TerrainModule.h>
#include <Terrain/TerrainSettings.generated.h>
#include <TerrainEditor/TerrainEditor.module.generated.h>
#include <TerrainEditor/Tools/TerrainEditorUserSettings.generated.h>
#include <TerrainEditor/Tools/TerrainNewLayerChange.h>
#include <TerrainEditor/Tools/TerrainNewLayerValues.h>
#include <TerrainEditor/Tools/TerrainNewPlacement.h>
#include <TerrainEditor/Tools/TerrainToolDocument.h>
#include <TerrainEditor/Tools/TerrainToolSettings.generated.h>
#include <TerrainEditor/Tools/TerrainToolSettings.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <World/World.h>

namespace rocks::test::terrain_editor::tool_settings_tests_file {

using asset_test::AssetEnv;
using editor::TransactionScope;
using editor_session_test::SessionScene;

namespace {

// 시험 프로젝트 이름이다(사용자 층 폴더 `<User>/<이름>/Config`).
constexpr StringView ToolTestProjectName = "Game";
// 시험 파일 읽기 상한이다.
constexpr uint64 ToolTestFileBytes = uint64{1} << 20;
// 설정 문맥 Registry의 식별자다.
constexpr ContextId ToolTestContext{0x544f4f4c54455354, 1};
constexpr StringView ToolTestGroundPath = "/Game/Materials/Ground";
constexpr AssetId ToolTestGroundId{Guid{0x746f6f6c67726f75ull, 1}};
constexpr StringView ToolTestCliffPath = "/Game/Materials/Cliff";
constexpr AssetId ToolTestCliffId{Guid{0x746f6f6c636c6966ull, 1}};
constexpr StringView ToolTestStampPath = "/Game/Brushes/Stamp";
constexpr AssetId ToolTestStampId{Guid{0x746f6f6c7374616dull, 1}};
// 저장소의 기본 붓 텍스처다(Engine 폴더 아래).
constexpr StringView ToolTestDefaultBrush = "Content/Editor/Terrain/T_TerrainBrush.rasset";

bool RegisterToolTestTypes(ModuleRegistration& modules) noexcept {
    return RegisterWorldTypes(modules).IsOk() && RegisterPhysicsAssetsTypes(modules).IsOk() &&
           RegisterMaterialTypes(modules).IsOk() && RegisterTerrainTypes(modules).IsOk() &&
           generated::TerrainEditor::RegisterModuleTypes(modules).IsOk();
}

RegistryOptions ToolTestRegistryOptions(NamePool& names) noexcept {
    RegistryOptions options;
    options.names = &names;
    return options;
}

// 지금 자리 값이다(문서의 Borrow를 쥐지 않고 비교하려고 옮겨 적는다).
TerrainNewPlacement PlacementOf(const TerrainToolDocument& document) noexcept {
    TerrainNewPlacement placement;
    auto borrow = document.Read();
    CHECK(borrow);
    if (borrow) {
        if (auto settings = borrow.Value().Get()) {
            const TerrainToolSettings& value = *settings.Value();
            placement = TerrainNewPlacement{.componentCount = value.componentCount,
                                            .location = value.location,
                                            .rotation = value.rotation,
                                            .scale = value.scale};
        }
    }

    return placement;
}

int32 BrushOf(const TerrainToolDocument& document) noexcept {
    auto borrow = document.Read();
    CHECK(borrow);
    if (borrow) {
        if (auto settings = borrow.Value().Get()) {
            return settings.Value()->brushComponentSize;
        }
    }

    return 0;
}

// 머티리얼 둘이 든 에셋 세션과 설정 문맥이다. 소멸: 설정 문맥 → Registry → 세션 → 로그 체계 →
// 로그 수.
struct ToolPreferencesScene {
    explicit ToolPreferencesScene(AssetEnv& env, bool withUser = true) noexcept
        : assets(env, "tool-settings-project", "tool-settings-engine"),
          objects(env.allocator, env.types, ToolTestContext, ToolTestRegistryOptions(env.names)),
          user(env.allocator) {
        ready = logs.logs.AddSink(counter).IsOk() && RegisterToolTestTypes(env.modules) &&
                assets.Prepare(env, nullptr) && assets.Open(env) &&
                MakeMaterial(ToolTestGroundPath, ToolTestGroundId) &&
                MakeMaterial(ToolTestCliffPath, ToolTestCliffId) &&
                user.TryAppendFormat("{}/User", assets.project.Root()).IsOk() &&
                MakeConfig(env.allocator, withUser);
    }

    ~ToolPreferencesScene() {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    bool MakeMaterial(StringView text, const AssetId& id) noexcept {
        return MakeAsset(text, GeneratedType<Material>::Id(), id);
    }

    bool MakeAsset(StringView text, TypeId type, const AssetId& id) noexcept {
        auto path = ParseLogicalPath(assets.allocator, text);
        auto scope = assets.session.BeginWrite();
        return path && scope && assets.session.Packages().Create(path.Value(), type, id) &&
               assets.session.Packages().Save(id, scope.Value().Lock(), EditorSaveOptions{});
    }

    // 설정 문맥을 새로 만든다. 사용자 층은 아직 읽지 않았다(ReadUserFile).
    bool MakeConfig(Allocator& allocator, bool withUser) noexcept {
        config = nullptr;
        config::ConfigContextOptions options;
        options.mode = config::ConfigMode::Standard;
        options.engineDir = assets.engine.Root();
        options.projectDir = assets.project.Root();
        options.projectName = ToolTestProjectName;
        options.userDataDir = withUser ? user.View() : StringView();
        auto context =
            UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
        if (!context) {
            return false;
        }

        config = Move(context.Value());
        return config->Initialize().IsOk() && config->RegisterSettings<TerrainSettings>().IsOk() &&
               config->RegisterSettings<TerrainEditorUserSettings>().IsOk() &&
               config->Sync().IsOk();
    }

    TerrainToolPreferences Preferences() noexcept {
        return TerrainToolPreferences(config.Get(), platform::PhysicalFileSystem(),
                                      &assets.session.Service(), objects);
    }

    // 사용자 층의 설정 값 하나를 바꾼다(설정 화면의 변경과 같은 길).
    bool Assign(StringView path, StringView value) noexcept {
        return config->AddAssignment(config::ConfigLayer::User, config::UserChangeTag, path, value)
                   .IsOk() &&
               config->Sync().IsOk();
    }

    // 저장된 사용자 층 Editor 파일 글자다(없으면 빈 글자).
    String UserFile() noexcept {
        StringBuilder<> path(assets.allocator);
        String text(assets.allocator);
        Array<uint8> bytes(assets.allocator);
        bool existed = false;
        if (path.TryAppendFormat("{}/{}/Config/Editor.json", user.View(), ToolTestProjectName) &&
            ReadWholeFile(platform::PhysicalFileSystem(), path.View(), ToolTestFileBytes, bytes,
                          existed) &&
            existed) {
            CHECK(text.TryAssign(
                StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())));
        }

        return text;
    }

    uint32 Warnings() noexcept {
        (void)logs.logs.Pump();
        return counter.editorWarnings;
    }

    uint32 Errors() noexcept {
        (void)logs.logs.Pump();
        return counter.editorErrors;
    }

    EditorLogCounter counter;
    TerrainTestLogs logs;
    SessionScene assets;
    ObjectRegistry objects;
    StringBuilder<> user;
    UniquePtr<config::ConfigContext> config;
    bool ready = false;
};

} // namespace

TEST(TerrainToolSettings_StartFillsBeforeRecording) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterToolTestTypes(env.modules));
    TerrainToolDocument document(env.allocator);
    REQUIRE(document.Start(
        env.types, &env.names,
        TerrainToolDocument::Fill::CreateLambda([](TerrainToolSettings& settings) noexcept {
            settings.brushComponentSize = 3;
            settings.material.asset = ToolTestGroundId;
        })));
    CHECK(BrushOf(document) == 3);
    CHECK(document.History().UndoCount() == 0);
    CHECK(document.Document().Contains(document.Settings()));
    {
        auto borrow = document.Read();
        REQUIRE(borrow);
        auto settings = borrow.Value().Get();
        REQUIRE(settings);
        CHECK(settings.Value()->material.asset == ToolTestGroundId);
        // 채우지 않은 값은 기본값이고, 기본 크기는 만들 수 있는 크기다.
        CHECK(settings.Value()->Sizing().Validate().IsOk());
        CHECK(settings.Value()->scale.x == TerrainToolSettings::DefaultScale);
    }

    // 두 번 시작하지 않는다. 앞 값은 그대로다.
    CHECK(document.Start(env.types, &env.names, {}).Error() == ErrorCode::AlreadyExists);
    CHECK(BrushOf(document) == 3);
}

TEST(TerrainToolSettings_BrushSizeClampsAndUndoes) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterToolTestTypes(env.modules));
    TerrainToolDocument document(env.allocator);
    REQUIRE(document.Start(env.types, &env.names, {}));
    REQUIRE(BrushOf(document) == TerrainToolSettings::MinBrushComponentSize);

    // 범위 아래 값은 지금 값과 같아져 기록이 없다.
    REQUIRE(document.SetBrushComponentSize(-5));
    CHECK(BrushOf(document) == TerrainToolSettings::MinBrushComponentSize);
    CHECK(document.History().UndoCount() == 0);

    REQUIRE(document.SetBrushComponentSize(4));
    REQUIRE(document.SetBrushComponentSize(1000));
    CHECK(BrushOf(document) == TerrainToolSettings::MaxBrushComponentSize);
    CHECK(document.History().UndoCount() == 2);
    REQUIRE(document.SetBrushComponentSize(TerrainToolSettings::MaxBrushComponentSize));
    CHECK(document.History().UndoCount() == 2);

    REQUIRE(document.History().Undo());
    CHECK(BrushOf(document) == 4);
    REQUIRE(document.History().Undo());
    CHECK(BrushOf(document) == TerrainToolSettings::MinBrushComponentSize);
    REQUIRE(document.History().Redo());
    CHECK(BrushOf(document) == 4);
}

TEST(TerrainToolSettings_SculptValuesAreOneField) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterToolTestTypes(env.modules));
    TerrainToolDocument document(env.allocator);
    REQUIRE(document.Start(env.types, &env.names, {}));
    const auto sculpt = [&]() noexcept {
        auto borrow = document.Read();
        CHECK(borrow);
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        return settings ? settings.Value()->sculpt : TerrainSculptValues{};
    };
    CHECK(sculpt() == TerrainSculptValues{});

    // 여러 값이 undo 하나로 바뀌고, 범위 밖의 값은 잘린다.
    TerrainSculptValues wanted;
    wanted.strength = 99.0f;
    wanted.smoothRadius = 0;
    wanted.brushShape = TerrainBrushShape::Linear;
    REQUIRE(document.SetSculpt(wanted, "Change Sculpt"));
    CHECK(sculpt().strength == TerrainSculptValues::MaxStrength);
    CHECK(sculpt().smoothRadius == TerrainSculptValues::MinSmoothRadius);
    CHECK(sculpt().brushShape == TerrainBrushShape::Linear);
    CHECK(document.History().UndoCount() == 1);
    CHECK(document.History().NextUndoTitle() == StringView("Change Sculpt"));

    // 자른 뒤 같은 값이면 기록이 없고, 유한하지 않은 값은 받지 않는다.
    REQUIRE(document.SetSculpt(wanted, "Change Sculpt"));
    wanted.flattenHeight = platform::PlatformMath::QuietNaN<float>();
    CHECK(document.SetSculpt(wanted, "Change Sculpt").Error() == ErrorCode::InvalidArgument);
    CHECK(document.History().UndoCount() == 1);
    REQUIRE(document.History().Undo());
    CHECK(sculpt() == TerrainSculptValues{});
}

// Paint 값도 undo 하나로 바뀌고 범위를 자른다. Sculpt 값은 그대로다.
TEST(TerrainToolSettings_PaintValuesAreOneField) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterToolTestTypes(env.modules));
    TerrainToolDocument document(env.allocator);
    REQUIRE(document.Start(env.types, &env.names, {}));
    const auto check = [&](const TerrainPaintValues& expected) noexcept {
        auto borrow = document.Read();
        CHECK(borrow);
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        return settings && settings.Value()->paint == expected &&
               settings.Value()->sculpt == TerrainSculptValues{};
    };
    CHECK(check(TerrainPaintValues{}));
    TerrainPaintValues wanted;
    wanted.strength = 99.0f;
    wanted.brushFalloff = 2.0f;
    wanted.restriction = TerrainPaintingRestriction::AllowList;
    REQUIRE(document.SetPaint(wanted, "Change Paint"));
    CHECK(check(wanted.Clamped()) && !(wanted.Clamped() == wanted));
    REQUIRE(document.SetPaint(wanted, "Change Paint"));
    CHECK(document.History().UndoCount() == 1);
    wanted.targetValue = platform::PlatformMath::QuietNaN<float>();
    CHECK(document.SetPaint(wanted, "Change Paint").Error() == ErrorCode::InvalidArgument);
    REQUIRE(document.History().Undo());
    CHECK(check(TerrainPaintValues{}));
}

TEST(TerrainToolSettings_PlacementLimitsAndRefusals) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterToolTestTypes(env.modules));
    TerrainToolDocument document(env.allocator);
    REQUIRE(document.Start(env.types, &env.names, {}));
    const TerrainSizing sizing;
    const int32 most = TerrainSizing::MaxComponentCount(sizing.ComponentSizeQuads());

    // 네 값이 undo 하나로 바뀌고, component 수는 지금 section 크기의 상한으로 잘린다.
    TerrainNewPlacement placement{.componentCount = IntVec2(most + 10, 0),
                                  .location = Vec3d(100.0, -200.0, 300.0),
                                  .rotation = 45.0,
                                  .scale = Vec3d(200.0, 200.0, 50.0)};
    REQUIRE(document.SetPlacement(placement));
    CHECK(document.History().UndoCount() == 1);
    const TerrainNewPlacement written = PlacementOf(document);
    CHECK((written.componentCount == IntVec2(most, 1)));
    CHECK(written.location == placement.location);
    CHECK(written.rotation == placement.rotation);
    CHECK(written.scale == placement.scale);

    // 쓸 수 없는 값은 아무것도 바꾸지 않는다.
    TerrainNewPlacement refused = written;
    refused.scale.y = 0.0;
    CHECK(document.SetPlacement(refused).Error() == ErrorCode::InvalidArgument);
    refused = written;
    refused.location.x = platform::PlatformMath::QuietNaN<double>();
    CHECK(document.SetPlacement(refused).Error() == ErrorCode::InvalidArgument);
    refused = written;
    refused.rotation = platform::PlatformMath::QuietNaN<double>();
    CHECK(document.SetPlacement(refused).Error() == ErrorCode::InvalidArgument);
    CHECK(document.History().UndoCount() == 1);
    CHECK(PlacementOf(document).location == placement.location);

    REQUIRE(document.History().Undo());
    const TerrainNewPlacement restored = PlacementOf(document);
    CHECK((restored.componentCount ==
           IntVec2(TerrainSizing::DefaultComponentCount, TerrainSizing::DefaultComponentCount)));
    CHECK(restored.location == Vec3d());
    CHECK(restored.scale.z == TerrainToolSettings::DefaultScale);
}

TEST(TerrainToolSettings_SizingAndScale) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterToolTestTypes(env.modules));
    TerrainToolDocument document(env.allocator);
    REQUIRE(document.Start(env.types, &env.names, {}));
    const auto sizing = [&]() noexcept {
        auto borrow = document.Read();
        CHECK(borrow);
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        return settings ? settings.Value()->Sizing() : TerrainSizing{};
    };

    // section이 커지면 component 수가 새 상한으로 잘린다. undo 하나다.
    TerrainSizing wide = sizing();
    wide.componentCountX = TerrainSizing::MaxComponentCount(wide.ComponentSizeQuads());
    REQUIRE(document.SetSizing(wide, "Change Size"));
    wide.subsectionSizeQuads = 255;
    wide.numSubsections = 2;
    REQUIRE(document.SetSizing(wide, "Change Section Size"));
    CHECK(sizing().componentCountX == TerrainSizing::MaxComponentCount(510));
    CHECK(sizing().subsectionSizeQuads == 255 && sizing().numSubsections == 2);
    CHECK(document.History().UndoCount() == 2);
    CHECK(document.History().NextUndoTitle() == StringView("Change Section Size"));
    REQUIRE(document.SetSizing(sizing(), "Change Size"));
    CHECK(document.History().UndoCount() == 2);
    wide.subsectionSizeQuads = 64;
    CHECK(document.SetSizing(wide, "Change Size").Error() == ErrorCode::InvalidArgument);
    REQUIRE(document.History().Undo());
    CHECK(sizing().subsectionSizeQuads == TerrainSizing::DefaultSubsectionSizeQuads);

    // 0은 받지 않고, X와 Y는 함께 바뀐다.
    REQUIRE(document.SetScaleAxis(1, -40.0));
    CHECK((PlacementOf(document).scale == Vec3d(-40.0, -40.0, TerrainToolSettings::DefaultScale)));
    REQUIRE(document.SetScaleAxis(0, 0.0));
    CHECK((PlacementOf(document).scale == Vec3d(-1.0, -1.0, TerrainToolSettings::DefaultScale)));
    CHECK(document.SetScaleAxis(3, 1.0).Error() == ErrorCode::InvalidArgument);
    CHECK(document.SetScaleAxis(2, platform::PlatformMath::QuietNaN<double>()).Error() ==
          ErrorCode::InvalidArgument);

    // 월드 채우기는 자리와 수를 undo 하나로 바꾼다.
    TerrainNewPlacement moved = PlacementOf(document);
    moved.location = Vec3d(10.0, 20.0, 30.0);
    REQUIRE(document.SetPlacement(moved));
    const usize undo = document.History().UndoCount();
    REQUIRE(document.FillWorld());
    CHECK(document.History().UndoCount() == undo + 1);
    CHECK(PlacementOf(document).location == Vec3d::Zero());
    CHECK(sizing().componentCountY ==
          TerrainSizing::MaxComponentCount(TerrainSizing::DefaultComponentSizeQuads));
    REQUIRE(document.FillWorld());
    CHECK(document.History().UndoCount() == undo + 1);
}

TEST(TerrainToolSettings_ImportFileIsOneTransaction) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterToolTestTypes(env.modules));
    TerrainToolDocument document(env.allocator);
    REQUIRE(document.Start(env.types, &env.names, {}));
    const auto holds = [&](StringView file, bool flipY, const TerrainSizing& sizing) noexcept {
        auto borrow = document.Read();
        REQUIRE(borrow);
        auto settings = borrow.Value().Get();
        REQUIRE(settings);
        const TerrainSizing now = settings.Value()->Sizing();
        CHECK(settings.Value()->heightmapFile.View() == file);
        CHECK(settings.Value()->flipYAxis == flipY);
        CHECK(now.subsectionSizeQuads == sizing.subsectionSizeQuads);
        CHECK(now.numSubsections == sizing.numSubsections);
        CHECK(now.componentCountX == sizing.componentCountX);
        CHECK(now.componentCountY == sizing.componentCountY);
    };

    const TerrainSizing sizing{
        .subsectionSizeQuads = 31, .numSubsections = 2, .componentCountX = 3, .componentCountY = 5};
    REQUIRE(document.SetImport("Maps/Peak.png", true, &sizing));
    holds("Maps/Peak.png", true, sizing);
    CHECK(document.History().UndoCount() == 1);

    // 같은 값은 기록이 없고, 크기 없이는 파일만 바뀐다.
    REQUIRE(document.SetImport("Maps/Peak.png", true, &sizing));
    REQUIRE(document.SetImport("Maps/Peak.png", true, nullptr));
    CHECK(document.History().UndoCount() == 1);
    REQUIRE(document.SetImport("", false, nullptr));
    holds("", false, sizing);
    CHECK(document.History().UndoCount() == 2);

    TerrainSizing refused = sizing;
    refused.subsectionSizeQuads = 30;
    CHECK(document.SetImport("Other.png", false, &refused).Error() == ErrorCode::InvalidArgument);
    holds("", false, sizing);
    CHECK(document.History().UndoCount() == 2);

    REQUIRE(document.History().Undo());
    holds("Maps/Peak.png", true, sizing);
    REQUIRE(document.History().Undo());
    holds("", false, TerrainSizing());
}

TEST(TerrainToolSettings_DragIsOneTransaction) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterToolTestTypes(env.modules));
    TerrainToolDocument document(env.allocator);
    REQUIRE(document.Start(env.types, &env.names, {}));
    const TerrainNewPlacement start = PlacementOf(document);
    const uint64 revision = document.Document().Revision();
    {
        TransactionScope drag(document.History(), "Move New Terrain");
        REQUIRE(drag.IsOpen());
        for (int32 step = 1; step <= 5; ++step) {
            TerrainNewPlacement moved = start;
            moved.location.x += 100.0 * step;
            REQUIRE(document.SetPlacement(moved));
        }
    }

    CHECK(PlacementOf(document).location.x == start.location.x + 500.0);
    CHECK(document.History().UndoCount() == 1);
    CHECK(document.History().NextUndoTitle() == StringView("Move New Terrain"));
    CHECK(document.Document().Revision() != revision);
    REQUIRE(document.History().Undo());
    CHECK(PlacementOf(document).location == start.location);

    // 취소한 끌기는 처음 값으로 돌아가고 기록이 없다.
    {
        TransactionScope drag(document.History(), "Move New Terrain");
        REQUIRE(drag.IsOpen());
        TerrainNewPlacement moved = start;
        moved.location.y = 900.0;
        REQUIRE(document.SetPlacement(moved));
        CHECK(PlacementOf(document).location.y == 900.0);
        REQUIRE(drag.Cancel());
    }

    CHECK(PlacementOf(document).location == start.location);
    CHECK(document.History().UndoCount() == 0);
}

TEST(TerrainToolSettings_PreferencesRoundTrip) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolPreferencesScene scene(env);
    REQUIRE(scene.ready);
    TerrainToolPreferences preferences = scene.Preferences();
    const TerrainToolPreferences::Values initial = preferences.Load();
    CHECK(initial.material.IsNull());
    CHECK(initial.brushComponentSize == 1);

    // 읽은 값 그대로면 파일을 만들지 않는다.
    REQUIRE(preferences.Save(initial));
    CHECK(scene.UserFile().View().IsEmpty());

    REQUIRE(preferences.Save({.material = ToolTestGroundId, .brushComponentSize = 7}));
    const String saved = scene.UserFile();
    CHECK(saved.View().Contains("\"TerrainEditor\""));
    CHECK(saved.View().Contains(ToolTestGroundPath));

    // 저장한 파일을 새 문맥이 읽으면 값이 되살아난다.
    REQUIRE(scene.MakeConfig(env.allocator, true));
    REQUIRE(config::AddUserFileText(*scene.config, config::UserChangeTag, "Editor", "<saved>",
                                    saved.View()));
    REQUIRE(scene.config->Sync());
    TerrainToolPreferences reloaded = scene.Preferences();
    const TerrainToolPreferences::Values values = reloaded.Load();
    CHECK(values.material == ToolTestGroundId);
    CHECK(values.brushComponentSize == 7);

    // 다시 저장하면 앞 값을 바꾼다(입력이 쌓이지 않는다).
    REQUIRE(reloaded.Save({.material = ToolTestCliffId, .brushComponentSize = 2}));
    CHECK(!scene.UserFile().View().Contains(ToolTestGroundPath));
    TerrainToolPreferences again = scene.Preferences();
    CHECK(again.Load().material == ToolTestCliffId);
    CHECK(scene.Warnings() == 0 && scene.Errors() == 0);
}

// Sculpt 값은 struct 하나로 저장되고 필드마다 되살아난다.
TEST(TerrainToolSettings_PreferencesKeepSculptValues) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolPreferencesScene scene(env);
    REQUIRE(scene.ready);
    TerrainToolPreferences preferences = scene.Preferences();
    TerrainToolPreferences::Values values = preferences.Load();
    CHECK(values.sculpt == TerrainSculptValues{} && values.applyWithoutMovingSculpt);
    CHECK(preferences.BrushSizeUiMax() == 8192.0f && preferences.BrushSizeClampMax() == 65536.0f);
    values.sculpt.strength = 0.123f;
    values.sculpt.flattenMode = TerrainFlattenMode::Terrace;
    values.sculpt.brushShape = TerrainBrushShape::Tip;
    values.sculpt.smoothRadius = 9;
    values.sculpt.usesRegion = false;
    values.applyWithoutMovingSculpt = false;
    CHECK(values.paint == TerrainPaintValues{} && values.applyWithoutMovingPaint);
    values.paint.targetValue = 0.75f;
    values.paint.usesTargetValue = true;
    values.paint.restriction = TerrainPaintingRestriction::ExistingOnly;
    values.paint.exclusiveMode = TerrainExclusivePaintMode::Never;
    values.applyWithoutMovingPaint = false;
    CHECK(values.showsUnusedLayers);
    values.showsUnusedLayers = false;
    CHECK(values.splines.autoRotates && !values.splines.rotatesForward);
    values.splines = {.autoRotates = false, .rotatesForward = true};
    REQUIRE(preferences.Save(values));
    const String saved = scene.UserFile();

    REQUIRE(scene.MakeConfig(env.allocator, true));
    REQUIRE(config::AddUserFileText(*scene.config, config::UserChangeTag, "Editor", "<saved>",
                                    saved.View()));
    REQUIRE(scene.config->Sync());
    TerrainToolPreferences reloaded = scene.Preferences();
    CHECK((reloaded.Load() == values));

    // 범위 밖의 값은 자르고, 유한하지 않은 값이 있으면 모두 기본값이다.
    REQUIRE(scene.Assign("Editor.TerrainEditor.sculpt.strength", "50"));
    CHECK(reloaded.Load().sculpt.strength == TerrainSculptValues::MaxStrength);
    CHECK(reloaded.Load().sculpt.smoothRadius == 9);
    REQUIRE(scene.Assign("Editor.TerrainEditor.paint.brushRadius", "-3"));
    CHECK((reloaded.Load().paint.brushRadius ==
           TerrainPaintValues{.brushRadius = -3.0f}.Clamped().brushRadius));
    CHECK(scene.Warnings() == 0);
    REQUIRE(scene.Assign("Editor.TerrainEditor.sculpt.flattenHeight", "nan"));
    CHECK(reloaded.Load().sculpt == TerrainSculptValues{});
    CHECK(scene.Warnings() == 1 && scene.Errors() == 0);
}

// layer info 폴더는 값과 함께 저장하고 되살린다. 값만 저장하면 폴더는 그대로다.
TEST(TerrainToolSettings_PreferencesKeepLayerInfoFolder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolPreferencesScene scene(env);
    REQUIRE(scene.ready);
    TerrainToolPreferences preferences = scene.Preferences();
    const TerrainToolPreferences::Values values = preferences.Load();
    CHECK(!preferences.LayerInfoFolder().isUsed && preferences.LayerInfoFolder().path.IsEmpty());
    TerrainLayerInfoFolder folder(env.allocator);
    REQUIRE(folder.path.TryAssign("/Game/Terrain/Layers"));
    folder.isUsed = true;
    REQUIRE(preferences.Save(values, folder));
    CHECK(preferences.LayerInfoFolder().path.View() == folder.path.View());
    REQUIRE(preferences.Save({.brushComponentSize = 4}));
    const String saved = scene.UserFile();

    REQUIRE(scene.MakeConfig(env.allocator, true));
    REQUIRE(config::AddUserFileText(*scene.config, config::UserChangeTag, "Editor", "<saved>",
                                    saved.View()));
    REQUIRE(scene.config->Sync());
    TerrainToolPreferences reloaded = scene.Preferences();
    CHECK(reloaded.Load().brushComponentSize == 4);
    CHECK(reloaded.LayerInfoFolder().isUsed &&
          reloaded.LayerInfoFolder().path.View() == "/Game/Terrain/Layers");
    // 폴더만 바뀌어도 저장한다.
    folder.isUsed = false;
    REQUIRE(reloaded.Save(reloaded.Load(), folder));
    TerrainToolPreferences again = scene.Preferences();
    (void)again.Load();
    CHECK(!again.LayerInfoFolder().isUsed &&
          again.LayerInfoFolder().path.View() == "/Game/Terrain/Layers");
    CHECK(scene.Warnings() == 0 && scene.Errors() == 0);
}

// Mirror의 방식과 폭은 저장하고, 지형마다 다른 선의 자리는 저장하지 않는다.
TEST(TerrainToolSettings_PreferencesKeepMirror) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolPreferencesScene scene(env);
    REQUIRE(scene.ready);
    TerrainToolPreferences preferences = scene.Preferences();
    TerrainToolPreferences::Values values = preferences.Load();
    CHECK(values.mirror == TerrainMirrorValues{});
    values.mirror.operation = TerrainMirrorOperation::RotatePlusYToMinusY;
    values.mirror.smoothingWidth = 12;
    REQUIRE(preferences.Save(values));
    const String saved = scene.UserFile();
    CHECK(!saved.View().Contains("mirrorPoint"));

    REQUIRE(scene.MakeConfig(env.allocator, true));
    REQUIRE(config::AddUserFileText(*scene.config, config::UserChangeTag, "Editor", "<saved>",
                                    saved.View()));
    REQUIRE(scene.config->Sync());
    TerrainToolPreferences reloaded = scene.Preferences();
    CHECK((reloaded.Load() == values));
    REQUIRE(scene.Assign("Editor.TerrainEditor.mirror.smoothingWidth", "1000000"));
    const TerrainMirrorValues clamped = reloaded.Load().mirror;
    CHECK(clamped.smoothingWidth == TerrainMirrorValues::MaxSmoothingWidth);
    CHECK(clamped.operation == TerrainMirrorOperation::RotatePlusYToMinusY);
    CHECK(scene.Warnings() == 0 && scene.Errors() == 0);
}

// 편집 모드가 놓는 처음 자리는 undo에 남지 않는다. 문서의 revision은 올라 화면이 따라온다.
TEST(TerrainToolSettings_MirrorPoint) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterToolTestTypes(env.modules));
    TerrainToolDocument document(env.allocator);
    REQUIRE(document.Start(env.types, &env.names, {}));
    const auto point = [&document]() noexcept {
        auto borrow = document.Read();
        CHECK(borrow);
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        return settings ? settings.Value()->mirrorPoint : Vec2d();
    };
    const uint64 revision = document.Document().Revision();
    REQUIRE(document.PlaceMirrorPoint(Vec2d(10.5, 7.0)));
    CHECK(point() == Vec2d(10.5, 7.0));
    CHECK(document.History().UndoCount() == 0);
    const uint64 placed = document.Document().Revision();
    CHECK(placed > revision);
    REQUIRE(document.PlaceMirrorPoint(Vec2d(10.5, 7.0)));
    CHECK(document.Document().Revision() == placed);

    REQUIRE(document.SetMirrorPoint(Vec2d(3.0, 7.0), "Move"));
    REQUIRE(document.SetMirrorPoint(Vec2d(3.0, 7.0), "Move"));
    CHECK(document.History().UndoCount() == 1);
    CHECK(document.History().NextUndoTitle() == StringView("Move"));
    REQUIRE(document.History().Undo());
    CHECK(point() == Vec2d(10.5, 7.0));

    const Vec2d bad(platform::PlatformMath::QuietNaN<double>(), 0.0);
    CHECK(document.SetMirrorPoint(bad, "Move").Error() == ErrorCode::InvalidArgument);
    CHECK(document.PlaceMirrorPoint(bad).Error() == ErrorCode::InvalidArgument);
    {
        editor::TransactionScope drag(document.History(), "Drag");
        REQUIRE(drag.IsOpen());
        CHECK(document.PlaceMirrorPoint(Vec2d(1.0, 1.0)).Error() == ErrorCode::Busy);
    }

    CHECK(point() == Vec2d(10.5, 7.0));
}

TEST(TerrainToolSettings_PreferencesKeepRegion) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolPreferencesScene scene(env);
    REQUIRE(scene.ready);
    TerrainToolPreferences preferences = scene.Preferences();
    TerrainToolPreferences::Values values = preferences.Load();
    CHECK(values.region == TerrainRegionToolValues{});
    values.region.pasteMode = TerrainPasteMode::Lower;
    values.region.copiesAllLayers = false;
    values.region.snap = TerrainRegionSnap::Vertex;
    values.region.smoothsEdge = false;
    REQUIRE(preferences.Save(values));
    // 상자의 자리는 레벨의 것이라 저장하지 않는다.
    const String saved = scene.UserFile();
    CHECK(!saved.View().Contains("regionLocation") && !saved.View().Contains("regionSize"));

    REQUIRE(scene.MakeConfig(env.allocator, true));
    REQUIRE(config::AddUserFileText(*scene.config, config::UserChangeTag, "Editor", "<saved>",
                                    saved.View()));
    REQUIRE(scene.config->Sync());
    TerrainToolPreferences reloaded = scene.Preferences();
    CHECK((reloaded.Load() == values));
    CHECK(scene.Warnings() == 0 && scene.Errors() == 0);
}

TEST(TerrainToolSettings_PreferencesKeepResizeMode) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolPreferencesScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.Preferences().Load().resizeMode == TerrainResizeMode::Expand);
    for (const TerrainResizeMode mode : {TerrainResizeMode::Clip, TerrainResizeMode::Resample}) {
        TerrainToolPreferences preferences = scene.Preferences();
        TerrainToolPreferences::Values values = preferences.Load();
        values.resizeMode = mode;
        REQUIRE(preferences.Save(values));
        // 새 크기는 지형마다 다른 값이라 저장하지 않는다.
        const String saved = scene.UserFile();
        CHECK(!saved.View().Contains("resizeQuadsPerSection"));

        REQUIRE(scene.MakeConfig(env.allocator, true));
        REQUIRE(config::AddUserFileText(*scene.config, config::UserChangeTag, "Editor", "<saved>",
                                        saved.View()));
        REQUIRE(scene.config->Sync());
        TerrainToolPreferences reloaded = scene.Preferences();
        CHECK((reloaded.Load() == values));
    }

    CHECK(scene.Warnings() == 0 && scene.Errors() == 0);
}

// 새 지형의 region 격자는 저장하고, 범위 밖 값은 자른다. Resize의 새 격자는 저장하지 않는다.
TEST(TerrainToolSettings_PreferencesKeepRegionGrid) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolPreferencesScene scene(env);
    REQUIRE(scene.ready);
    TerrainToolPreferences preferences = scene.Preferences();
    TerrainToolPreferences::Values values = preferences.Load();
    CHECK(values.newRegionGridSize == TerrainRegionGrid::DefaultSize);
    values.newRegionGridSize = 8;
    REQUIRE(preferences.Save(values));
    CHECK(!scene.UserFile().View().Contains("resizeGridSize"));
    TerrainToolPreferences reloaded = scene.Preferences();
    CHECK((reloaded.Load() == values));

    REQUIRE(scene.Assign("Editor.TerrainEditor.newRegionGridSize", "0"));
    CHECK(scene.Preferences().Load().newRegionGridSize == 1);
    REQUIRE(scene.Assign("Editor.TerrainEditor.newRegionGridSize", "9999"));
    CHECK(scene.Preferences().Load().newRegionGridSize == TerrainRegionGrid::MaxSize);
}

TEST(TerrainToolSettings_PreferencesKeepImportTransform) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolPreferencesScene scene(env);
    REQUIRE(scene.ready);
    CHECK(scene.Preferences().Load().importTransform == TerrainImportTransform::Expand);
    for (const TerrainImportTransform transform :
         {TerrainImportTransform::Original, TerrainImportTransform::Resample,
          TerrainImportTransform::Subregion}) {
        TerrainToolPreferences preferences = scene.Preferences();
        TerrainToolPreferences::Values values = preferences.Load();
        values.importTransform = transform;
        REQUIRE(preferences.Save(values));
        // 자리와 파일은 지형과 작업마다 다른 값이라 저장하지 않는다.
        const String saved = scene.UserFile();
        CHECK(!saved.View().Contains("importPosition") && !saved.View().Contains("heightmap"));

        REQUIRE(scene.MakeConfig(env.allocator, true));
        REQUIRE(config::AddUserFileText(*scene.config, config::UserChangeTag, "Editor", "<saved>",
                                        saved.View()));
        REQUIRE(scene.config->Sync());
        TerrainToolPreferences reloaded = scene.Preferences();
        CHECK((reloaded.Load() == values));
    }

    CHECK(scene.Warnings() == 0 && scene.Errors() == 0);
}

TEST(TerrainToolSettings_PreferencesKeepAlphamapType) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolPreferencesScene scene(env);
    REQUIRE(scene.ready);
    TerrainToolPreferences preferences = scene.Preferences();
    TerrainToolPreferences::Values values = preferences.Load();
    CHECK(values.alphamapType == TerrainAlphamapType::Additive);
    values.alphamapType = TerrainAlphamapType::Layered;
    REQUIRE(preferences.Save(values));
    const String saved = scene.UserFile();
    // 칠 layer의 값은 머티리얼과 작업마다 다른 값이라 저장하지 않는다.
    CHECK(!saved.View().Contains("newLayers"));

    REQUIRE(scene.MakeConfig(env.allocator, true));
    REQUIRE(config::AddUserFileText(*scene.config, config::UserChangeTag, "Editor", "<saved>",
                                    saved.View()));
    REQUIRE(scene.config->Sync());
    TerrainToolPreferences reloaded = scene.Preferences();
    CHECK((reloaded.Load() == values));
    CHECK(scene.Warnings() == 0 && scene.Errors() == 0);
}

// 새 지형의 칠 layer는 여럿을 undo 하나로 바꾸고, 기본값이 된 것은 목록에서 빠진다.
TEST(TerrainToolSettings_NewLayers) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterToolTestTypes(env.modules));
    TerrainToolDocument document(env.allocator);
    REQUIRE(document.Start(env.types, &env.names, {}));
    // layer의 지금 값이 layerInfo와 file인지와 목록의 크기다.
    const auto isKept = [&document](StringView layer, const AssetId& layerInfo, StringView file,
                                    usize count) noexcept {
        auto borrow = document.Read();
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        return settings && settings.Value()->newLayers.Size() == count &&
               TerrainNewLayerValues::Of(settings.Value()->FindNewLayer(layer)) ==
                   TerrainNewLayerValues{.layerInfo = layerInfo, .file = file};
    };
    const TerrainNewLayerChange both[] = {
        {.layer = "Grass", .values = {.layerInfo = ToolTestGroundId}},
        {.layer = "Rock", .values = {.file = "C:/Rock.png"}},
        {.layer = "grass", .values = {.layerInfo = ToolTestCliffId}}};
    REQUIRE(document.SetNewLayers(both, "Test"));
    // 같은 layer를 두 번 주면 마지막 것이다. 이름은 대소문자를 가리지 않는다.
    CHECK(isKept("GRASS", ToolTestCliffId, {}, 2) && isKept("Rock", {}, "C:/Rock.png", 2));
    CHECK(document.History().UndoCount() == 1);
    REQUIRE(document.SetNewLayers(Span<const TerrainNewLayerChange>(both + 1, 1), "Test"));
    CHECK(document.History().UndoCount() == 1);

    const TerrainNewLayerChange cleared[] = {{.layer = "Grass"}, {.layer = "Moss"}};
    REQUIRE(document.SetNewLayers(cleared, "Test"));
    CHECK(isKept("Grass", {}, {}, 1) && document.History().UndoCount() == 2);
    REQUIRE(document.History().Undo());
    CHECK(isKept("Grass", ToolTestCliffId, {}, 2));
    const TerrainNewLayerChange unnamed;
    CHECK(document.SetNewLayers(Span<const TerrainNewLayerChange>(&unnamed, 1), "Test").Error() ==
          ErrorCode::InvalidArgument);
}

// 가져올 자리와 내보낼 파일은 undo 하나씩이고, 모드가 되돌린 자리는 undo에 남지 않는다.
TEST(TerrainToolSettings_ImportPositionAndExportFile) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterToolTestTypes(env.modules));
    TerrainToolDocument document(env.allocator);
    REQUIRE(document.Start(env.types, &env.names, {}));
    const auto position = [&document]() noexcept {
        auto borrow = document.Read();
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        CHECK(settings);
        return settings ? settings.Value()->importPosition : IntVec2();
    };
    REQUIRE(document.PlaceImportPosition(IntVec2(3, -2)));
    CHECK(position() == IntVec2(3, -2) && document.History().UndoCount() == 0);
    REQUIRE(document.SetImportPosition(IntVec2(5, 6), "Test"));
    REQUIRE(document.SetImportPosition(IntVec2(5, 6), "Test"));
    CHECK(position() == IntVec2(5, 6) && document.History().UndoCount() == 1);
    REQUIRE(document.History().Undo());
    CHECK(position() == IntVec2(3, -2));

    constexpr int32 Max = TerrainToolSettings::MaxImportOffset;
    REQUIRE(document.SetImportPosition(IntVec2(Max + 1, -Max - 1), "Test"));
    CHECK(position() == IntVec2(Max, -Max));
    {
        // 끌기 안에서는 모드가 옮기지 않는다.
        TransactionScope drag(document.History(), "Drag");
        CHECK(document.PlaceImportPosition(IntVec2()).Error() == ErrorCode::Busy);
        CHECK(drag.Cancel());
    }

    CHECK(position() == IntVec2(Max, -Max));

    const usize undo = document.History().UndoCount();
    REQUIRE(document.SetExportFile("Peak.png") && document.SetExportFile("Peak.png"));
    CHECK(document.History().UndoCount() == undo + 1);
    // 상자의 파일은 따로다.
    REQUIRE(document.SetRegionFile("Box.png") && document.SetRegionFile("Box.png"));
    CHECK(document.History().UndoCount() == undo + 2);
    {
        auto borrow = document.Read();
        REQUIRE(borrow);
        auto settings = borrow.Value().Get();
        REQUIRE(settings);
        CHECK(settings.Value()->heightmapExportFile.View() == "Peak.png");
        CHECK(settings.Value()->regionHeightmapFile.View() == "Box.png");
        CHECK(settings.Value()->exportEditLayer);
    }

    REQUIRE(document.History().Undo() && document.History().Undo());
    auto borrow = document.Read();
    REQUIRE(borrow);
    auto settings = borrow.Value().Get();
    REQUIRE(settings);
    CHECK(settings.Value()->heightmapExportFile.IsEmpty());
    CHECK(settings.Value()->regionHeightmapFile.IsEmpty());
}

// 새 크기는 undo 하나씩이고, 처음 값으로 되돌리는 것은 undo에 남지 않는다.
TEST(TerrainToolSettings_ResizeSections) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterToolTestTypes(env.modules));
    TerrainToolDocument document(env.allocator);
    REQUIRE(document.Start(env.types, &env.names, {}));
    const auto sections = [&document]() noexcept {
        auto borrow = document.Read();
        auto settings =
            borrow ? borrow.Value().Get() : Result<TerrainToolSettings*>::Failure(borrow.Error());
        CHECK(settings);
        return settings ? IntVec2(settings.Value()->resizeQuadsPerSection,
                                  settings.Value()->resizeSectionsPerComponent)
                        : IntVec2();
    };
    CHECK(sections() == IntVec2(63, 1));
    REQUIRE(document.PlaceResize(7, 2, 4));
    CHECK(sections() == IntVec2(7, 2) && document.History().UndoCount() == 0);

    REQUIRE(document.SetResizeSections(31, 1, "Test"));
    REQUIRE(document.SetResizeSections(31, 1, "Test"));
    CHECK(sections() == IntVec2(31, 1) && document.History().UndoCount() == 1);
    CHECK(document.SetResizeSections(32, 1, "Test").Error() == ErrorCode::InvalidArgument);
    CHECK(document.SetResizeSections(31, 3, "Test").Error() == ErrorCode::InvalidArgument);
    CHECK(document.PlaceResize(0, 0, 0).Error() == ErrorCode::InvalidArgument);
    CHECK(sections() == IntVec2(31, 1) && document.History().UndoCount() == 1);
    REQUIRE(document.History().Undo());
    CHECK(sections() == IntVec2(7, 2));
}

// 상자를 놓는 것은 undo에 남지 않고, 옮기는 것과 간격을 바꾸는 것은 하나씩이다.
TEST(TerrainToolSettings_RegionBox) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterToolTestTypes(env.modules));
    TerrainToolDocument document(env.allocator);
    REQUIRE(document.Start(env.types, &env.names, {}));
    const auto state = [&document]() noexcept {
        const Optional<TerrainRegionToolState> read = TerrainRegionToolState::Read(document);
        CHECK(read);
        return read ? *read : TerrainRegionToolState{};
    };
    CHECK(!state().isPlaced);
    const TerrainRegionBox placed{Vec3d(1.0, 2.0, 3.0), 10.0, Vec3d(100.0, -200.0, 50.0)};
    const TerrainRegionBox moved{Vec3d(5.0, 2.0, 3.0), 20.0, Vec3d(100.0, 200.0, 50.0)};
    const TerrainRegionHeightFit heights{0.25, 2.0};
    REQUIRE(document.PlaceRegion(placed, heights));
    CHECK(state().isPlaced && state().box == placed && state().heights == heights);
    CHECK(document.History().UndoCount() == 0);

    REQUIRE(document.SetRegionBox(moved, "Move") && document.SetRegionBox(moved, "Move"));
    CHECK(document.History().UndoCount() == 1 && state().box == moved);
    REQUIRE(document.SetRegionSnap(TerrainRegionSnap::Vertex, &placed, "Snap"));
    CHECK(document.History().UndoCount() == 2);
    CHECK(state().values.snap == TerrainRegionSnap::Vertex && state().box == placed);
    REQUIRE(document.History().Undo());
    CHECK(state().values.snap == TerrainRegionSnap::None && state().box == moved);
    REQUIRE(document.SetRegionHeights({}, "Heights"));
    CHECK(state().heights == TerrainRegionHeightFit{});

    // 놓지 않은 것으로 돌린다.
    REQUIRE(document.PlaceRegion({}, {}));
    CHECK(!state().isPlaced);
    const double nan = platform::PlatformMath::QuietNaN<double>();
    CHECK(
        document.SetRegionBox({Vec3d(nan, 0.0, 0.0), 0.0, Vec3d(1.0, 1.0, 1.0)}, "Move").Error() ==
        ErrorCode::InvalidArgument);
    CHECK(document.SetRegionHeights({nan, 1.0}, "Heights").Error() == ErrorCode::InvalidArgument);
}

// 붓 그림 값은 struct 하나로, 텍스처는 경로로 저장된다. 기본 텍스처는 비워 둔다.
TEST(TerrainToolSettings_PreferencesKeepBrushImage) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolPreferencesScene scene(env);
    REQUIRE(scene.ready);
    REQUIRE(scene.MakeAsset(ToolTestStampPath, GeneratedType<Texture2D>::Id(), ToolTestStampId));
    TerrainToolPreferences preferences = scene.Preferences();
    TerrainToolPreferences::Values values = preferences.Load();
    CHECK(values.brushTexture == TerrainToolSettings::DefaultBrushTexture);
    CHECK(values.brushComponentIncludesBorder && values.brushImage == TerrainBrushImageValues{});
    values.brushTexture = ToolTestStampId;
    values.brushComponentIncludesBorder = false;
    values.brushImage.channel = TerrainImageChannel::Alpha;
    values.brushImage.followsStroke = false;
    values.brushImage.usesWorldSpace = true;
    values.brushImage.scale = 0.125f;
    values.brushImage.rotation = -30.5f;
    values.brushImage.panU = 0.25f;
    values.brushImage.origin = Vec2d(-1234.5, 99.0);
    values.brushImage.repeatSize = 800.0f;
    REQUIRE(preferences.Save(values));
    const String saved = scene.UserFile();
    CHECK(saved.View().Contains(ToolTestStampPath));

    REQUIRE(scene.MakeConfig(env.allocator, true));
    REQUIRE(config::AddUserFileText(*scene.config, config::UserChangeTag, "Editor", "<saved>",
                                    saved.View()));
    REQUIRE(scene.config->Sync());
    TerrainToolPreferences reloaded = scene.Preferences();
    CHECK((reloaded.Load() == values));

    // 비운 텍스처와 기본 텍스처는 같은 글로 저장되고, 다음에는 기본 텍스처다.
    for (const AssetId& texture : {AssetId{}, TerrainToolSettings::DefaultBrushTexture}) {
        values.brushTexture = texture;
        REQUIRE(reloaded.Save(values));
        CHECK(!scene.UserFile().View().Contains(ToolTestStampPath));
        CHECK(reloaded.Load().brushTexture == TerrainToolSettings::DefaultBrushTexture);
        values.brushTexture = ToolTestStampId;
        REQUIRE(reloaded.Save(values));
    }

    CHECK(scene.Warnings() == 0);

    // 없는 텍스처는 알리고 비운다. 유한하지 않은 값이 있으면 그 묶음만 기본값이다.
    REQUIRE(scene.Assign("Editor.TerrainEditor.brushTexture", "/Game/Brushes/Missing"));
    CHECK(reloaded.Load().brushTexture.IsNull());
    CHECK(scene.Warnings() == 1);
    REQUIRE(scene.Assign("Editor.TerrainEditor.brushTexture", ToolTestStampPath));
    REQUIRE(scene.Assign("Editor.TerrainEditor.sculpt.smoothRadius", "9"));
    REQUIRE(scene.Assign("Editor.TerrainEditor.brushImage.scale", "50"));
    CHECK(reloaded.Load().brushImage.scale == TerrainBrushImageValues::MaxScale);
    CHECK(scene.Warnings() == 1);
    REQUIRE(scene.Assign("Editor.TerrainEditor.brushImage.panV", "nan"));
    const TerrainToolPreferences::Values checked = reloaded.Load();
    CHECK(checked.brushImage == TerrainBrushImageValues{});
    CHECK(checked.sculpt.smoothRadius == 9 && checked.brushTexture == ToolTestStampId);
    CHECK(scene.Warnings() == 2 && scene.Errors() == 0);
}

// 상수의 id가 저장소의 엔진 텍스처를 가리킨다(다시 만들기: Engine/SourceArt/Editor/Terrain/
// import_terrain_editor.sh).
TEST(TerrainToolSettings_DefaultBrushTextureAsset) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Array<uint8> bytes(env.allocator);
    REQUIRE(service_support::ServiceReadEngineFile(ToolTestDefaultBrush, env.allocator, bytes));
    PackageReadOptions options;
    options.expectedKind = PackageKind::Editor;
    auto contents = ReadPackage(env.allocator, bytes.View(), options);
    REQUIRE(contents);
    CHECK(contents.Value().header.assetId == TerrainToolSettings::DefaultBrushTexture);
}

TEST(TerrainToolSettings_PreferencesCheckStoredValues) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolPreferencesScene scene(env);
    REQUIRE(scene.ready);

    // 사용자 값이 비면 프로젝트 설정의 머티리얼이고, 범위 밖 붓은 잘린다.
    REQUIRE(scene.config->AddAssignment(config::ConfigLayer::User, config::UserChangeTag,
                                        "Engine.Terrain.defaultTerrainMaterial",
                                        ToolTestCliffPath));
    REQUIRE(scene.Assign("Editor.TerrainEditor.brushComponentSize", "500"));
    TerrainToolPreferences preferences = scene.Preferences();
    TerrainToolPreferences::Values values = preferences.Load();
    CHECK(values.material == ToolTestCliffId);
    CHECK(values.brushComponentSize == TerrainToolSettings::MaxBrushComponentSize);
    CHECK(scene.Warnings() == 0);

    // 사용자 값이 프로젝트 설정보다 앞선다.
    REQUIRE(scene.Assign("Editor.TerrainEditor.material", ToolTestGroundPath));
    CHECK(preferences.Load().material == ToolTestGroundId);

    // 색인에 없는 경로는 알리고 비운다.
    REQUIRE(scene.Assign("Editor.TerrainEditor.material", "/Game/Materials/Missing"));
    CHECK(preferences.Load().material.IsNull());
    CHECK(scene.Warnings() == 1);

    // 그 사이 지운 머티리얼과 붓 텍스처는 알리고 비운다. 나머지 설정은 저장한다.
    TerrainToolPreferences::Values gone;
    gone.material = AssetId{Guid{1, 2}};
    gone.brushTexture = AssetId{Guid{3, 4}};
    gone.brushComponentSize = 7;
    REQUIRE(preferences.Save(gone));
    CHECK(scene.Warnings() == 3);
    CHECK(!scene.UserFile().View().IsEmpty());
    const TerrainToolPreferences::Values kept = preferences.Load();
    CHECK(kept.material == ToolTestCliffId);
    CHECK(kept.brushTexture == TerrainToolSettings::DefaultBrushTexture);
    CHECK(kept.brushComponentSize == 7);
    CHECK(scene.Errors() == 0);
}

TEST(TerrainToolSettings_PreferencesWithoutPlaceToSave) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolPreferencesScene scene(env, false);
    REQUIRE(scene.ready);
    // 사용자 폴더가 없으면 값은 메모리에 남고 성공이다.
    TerrainToolPreferences preferences = scene.Preferences();
    (void)preferences.Load();
    REQUIRE(preferences.Save({.material = ToolTestGroundId, .brushComponentSize = 5}));
    CHECK(preferences.Load().material == ToolTestGroundId);
    CHECK(preferences.Load().brushComponentSize == 5);

    // 설정 문맥이 없으면 기본값이고 저장은 할 일이 없다.
    TerrainToolPreferences detached(nullptr, platform::PhysicalFileSystem(), nullptr,
                                    scene.objects);
    CHECK(detached.BrushSizeUiMax() == 8192.0f && detached.BrushSizeClampMax() == 65536.0f);
    CHECK((detached.Load() == TerrainToolPreferences::Values{}));
    CHECK(detached.Save({.material = ToolTestGroundId, .brushComponentSize = 5}));
    CHECK(detached.ControlType() == TerrainEditorControlType::IgnoreCtrl);
    CHECK(scene.Warnings() == 0 && scene.Errors() == 0);
}

TEST(TerrainToolSettings_ControlTypeFollowsSettings) {
    AssetEnv env;
    REQUIRE(env.Ready());
    ToolPreferencesScene scene(env);
    REQUIRE(scene.ready);
    TerrainToolPreferences preferences = scene.Preferences();
    CHECK(preferences.ControlType() == TerrainEditorControlType::IgnoreCtrl);
    REQUIRE(scene.Assign("Editor.TerrainEditor.terrainEditorControlType", "RequireCtrl"));
    CHECK(preferences.ControlType() == TerrainEditorControlType::RequireCtrl);

    // 도구 값을 저장해도 Ctrl 규칙은 그대로다.
    (void)preferences.Load();
    REQUIRE(preferences.Save({.material = AssetId{}, .brushComponentSize = 9}));
    CHECK(preferences.ControlType() == TerrainEditorControlType::RequireCtrl);
}

} // namespace rocks::test::terrain_editor::tool_settings_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
