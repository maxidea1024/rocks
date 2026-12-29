#include "../Private/Placement/PlacementCatalog.h"

#include <Base/Compiler.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorFramework/Style/ClassIconCache.h>
#include <EditorFramework/Style/ClassIcons.h>
#include <Gameplay/Ai/AiController.generated.h>
#include <Gameplay/Camera/CameraDirector.generated.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameDirector.generated.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/LocalPlayer.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/PlayerController.generated.h>
#include <Localization/CultureTag.h>
#include <Localization/TextCollator.h>
#include <Localization/TextContext.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavModifierVolume.generated.h>
#include <Navigation/NavigationModule.h>
#include <Object/EditorDisplayText.h>
#include <Object/ModuleRegistration.h>
#include <Object/TypeRegistry.h>
#include <Platform/Fatal.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLightComponent.generated.h>
#include <World/Lights/SpotLight.generated.h>
#include <World/Physics/PhysicsVolume.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/Volume.generated.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/VirtualTextureVolume.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>
#include <WorldTestFixtures/PlacementFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <string.h>

// 배치 목록 시험이다(Docs/Design/RocksStrata 36.3절 14·36.4절 PA2a):
// 분류 표의 UE 순서, 없는 타입 빠짐과 Info(이름마다 한 번), 기본 도형(Shapes — UE 순서·도형 경로·
// StaticMeshActor가 없으면 빠짐·Recent 경로), Volumes(`Volume`
// 파생 — PhysicsVolume·NavMeshBoundsVolume·NavModifierVolume·fixture 볼륨), All에서 Abstract·
// Deprecated·NotPlaceable·HiddenInPicker 빠짐과 표시 이름 순서, Recent 이름 순서와 모르는 이름
// 빠짐, 아이콘 부모 사슬(아이콘 없는 파생은 Actor, 볼륨 파생은 Volume).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace placement_catalog_tests_file {

using editor::ClassIcons;
using editor::IsPlacementAssetName;
using editor::MakePlacementAssetName;
using editor::ParsePlacementAssetName;
using editor::PlacementAsset;
using editor::PlacementAssetFinder;
using editor::PlacementCatalog;
using editor::PlacementCategory;
using editor::PlacementItem;
using world_fixture::PlacementFixtureFixedActor;
using world_fixture::PlacementFixtureHiddenActor;
using world_fixture::PlacementFixtureOldActor;
using world_fixture::PlacementFixturePlainActor;
using world_fixture::PlacementFixtureZoneVolume;

namespace {

// 빠짐 Info 문구 틀이다(PlacementCatalog.cpp와 같다).
constexpr const char* PlacementLeftOutTemplate =
    "The placement entry '{Type}' is not a registered placeable actor type; it is left out";
constexpr const char* PlacementShapeLeftOutTemplate =
    "The placement entry '{Path}' is not a basic shape; it is left out";

// 시험 동안 남은 로그 틀을 센다.
class PlacementLogCapture final : public RuntimeLogSink {
public:
    static constexpr uint32 MaxRecords = 64;
    static constexpr usize TextBytes = 256;

    Result<void> Write(const LogEvent& event) noexcept override {
        if (count < MaxRecords) {
            levels[count] = event.level;
            const usize bytes = event.messageTemplate.ByteCount() < TextBytes - 1
                                    ? event.messageTemplate.ByteCount()
                                    : TextBytes - 1;
            memcpy(templates[count], event.messageTemplate.Data(), bytes);
            templates[count][bytes] = 0;
            ++count;
        }

        return Result<void>::Success();
    }

    uint32 Count(LogLevel level, const char* text) const noexcept {
        uint32 matches = 0;
        for (uint32 index = 0; index < count; ++index) {
            if (levels[index] == level && strcmp(templates[index], text) == 0) {
                ++matches;
            }
        }

        return matches;
    }

    LogLevel levels[MaxRecords]{};
    char templates[MaxRecords][TextBytes]{};
    uint32 count = 0;
};

// Manual LogSystem에 capture를 붙여 설치한다(앞 시험이 남긴 알림은 버리는 설치로 비운다).
struct PlacementLogs {
    PlacementLogs() noexcept : logs(allocator, MakeConfig()) {
        {
            LogSystem reset(allocator, LogSystemConfig::ForTool());
            (void)reset.Start();
            LogInstallScope drained(reset);
        }

        if (!logs.Start() || !logs.AddSink(capture)) {
            platform::Fatal("Manual log system did not start");
        }
    }

    static LogSystemConfig MakeConfig() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count(LogLevel level, const char* text) noexcept {
        (void)logs.Pump();
        return capture.Count(level, text);
    }

    SystemAllocator allocator;
    PlacementLogCapture capture;
    LogSystem logs;
    LogInstallScope install{logs};
};

// World·Gameplay·WorldIntegration·Navigation·World fixture 타입을 등록한 등록부다. meshActors가
// 거짓이면 StaticMeshActor가 있는 WorldIntegration과 그에 기대는 Navigation을 뺀다.
struct PlacementTypes {
    explicit PlacementTypes(bool meshActors = true) noexcept
        : types(allocator), modules(types, allocator) {
        registered = RegisterWorldTypes(modules).IsOk() && RegisterGameplayTypes(modules).IsOk() &&
                     generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk() &&
                     (!meshActors || (RegisterWorldIntegrationTypes(modules).IsOk() &&
                                      RegisterNavigationTypes(modules).IsOk()));
    }

    ~PlacementTypes() {
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
};

bool SameNames(const Array<PlacementItem>& items, Span<const StringView> names) noexcept {
    if (items.Size() != names.Size()) {
        return false;
    }

    for (usize index = 0; index < names.Size(); ++index) {
        if (items[index].typeName.View() != names[index]) {
            return false;
        }
    }

    return true;
}

const PlacementItem* FindPlacementItem(const Array<PlacementItem>& items, TypeId type) noexcept {
    for (const PlacementItem& item : items) {
        if (item.type == type) {
            return &item;
        }
    }

    return nullptr;
}

// 표시 이름 순인지다.
bool IsOrdered(const Array<PlacementItem>& items) noexcept {
    for (usize index = 1; index < items.Size(); ++index) {
        if (TextCollator::Root().Compare(items[index - 1].displayName.SourcePattern(),
                                         items[index].displayName.SourcePattern(),
                                         TextCompareLevel::Identical) > 0) {
            return false;
        }
    }

    return true;
}

// text를 pseudo 문맥으로 풀면 pseudo 꼴(`[`로 시작)인지다(Docs/Design/Localization 6.2절 LZ5a3d —
// 원문 그대로 보이는 자리 찾기). 풀지 못하면 거짓이다.
bool PlacementShowsPseudo(const Text& text, const TextContextSnapshot& pseudo) noexcept {
    auto shown = ResolveText(text, pseudo);
    return shown.IsOk() && shown.Value().value.View().StartsWith("[");
}

// pseudo 언어 문맥이다(만들지 못하면 Fatal).
TextContextSnapshot PlacementPseudoContext() noexcept {
    auto culture = CultureTag::Parse("pseudo");
    if (!culture) {
        platform::Fatal("The pseudo test culture could not be parsed");
    }

    auto context = TextContextSnapshot::Create(culture.Value(), Span<const CatalogSnapshot>());
    if (!context) {
        platform::Fatal("The pseudo test text context could not be created");
    }

    return Move(context.Value());
}

} // namespace

TEST(PlacementCatalog_TablesFollowUeOrder) {
    PlacementLogs logs;
    PlacementTypes fixture;
    REQUIRE(fixture.registered);
    PlacementCatalog catalog(fixture.allocator, fixture.types);
    Array<PlacementItem> items(fixture.allocator);

    REQUIRE(catalog.Collect(PlacementCategory::Basic, {}, items));
    const StringView basic[] = {"Actor",       "Character",  "Pawn",         "PointLight",
                                "PlayerStart", "TriggerBox", "TriggerSphere"};
    CHECK(SameNames(items, basic));
    CHECK(items[0].displayName.SourcePattern() == "Actor" &&
          items[3].displayName.SourcePattern() == "Point Light");
    // 이름·도움말은 타입 메타데이터 Text다(Docs/Design/Localization 6.2절 LZ5a3c — 창 언어로
    // 풀린다).
    {
        const TypeSchema& pointLight = GeneratedType<PointLight>::Schema();
        auto name = TypeDisplayName(pointLight);
        auto help = TypeHelp(pointLight);
        REQUIRE(name.IsOk() && help.IsOk());
        CHECK(items[3].displayName.IsIdentical(name.Value()));
        CHECK(items[3].help.IsIdentical(help.Value()));
        // 도움말이 없는 타입은 빈 Text다(메뉴 툴팁이 이름으로 간다).
        CHECK(items[3].help.IsEmpty());
    }

    REQUIRE(catalog.Collect(PlacementCategory::Lights, {}, items));
    const StringView lights[] = {"DirectionalLight", "PointLight", "SpotLight", "RectLight",
                                 "SkyLight"};
    CHECK(SameNames(items, lights));

    // 없는 둘(PostProcessVolume·PlanarReflection)은 빠지고 이름마다 한 번 Info다.
    REQUIRE(catalog.Collect(PlacementCategory::VisualEffects, {}, items));
    const StringView effects[] = {
        "SkyAtmosphere",           "VolumetricCloud",      "HeightFog", "LocalFogVolume",
        "SphereReflectionCapture", "BoxReflectionCapture", "DecalActor"};
    CHECK(SameNames(items, effects));
    CHECK(logs.Count(LogLevel::Info, PlacementLeftOutTemplate) == 2);
    REQUIRE(catalog.Collect(PlacementCategory::VisualEffects, {}, items));
    CHECK(logs.Count(LogLevel::Info, PlacementLeftOutTemplate) == 2);

    CHECK(PlacementCatalog::CategoryTable(PlacementCategory::Recent).IsEmpty());
    CHECK(PlacementCatalog::CategoryTable(PlacementCategory::Volumes).IsEmpty());
    CHECK(PlacementCatalog::CategoryTable(PlacementCategory::All).IsEmpty());
}

// 남긴 이름 집합을 받으면 여러 목록이 함께 써서 이름마다 한 번만 Info다(36.3절 17 — 메뉴를 열
// 때마다 새 목록).
TEST(PlacementCatalog_SharedLeftOutNotesOnce) {
    PlacementLogs logs;
    PlacementTypes fixture;
    REQUIRE(fixture.registered);
    Array<String> leftOut(fixture.allocator);
    Array<PlacementItem> items(fixture.allocator);
    {
        PlacementCatalog first(fixture.allocator, fixture.types, leftOut);
        REQUIRE(first.Collect(PlacementCategory::VisualEffects, {}, items));
    }

    CHECK(leftOut.Size() == 2);
    PlacementCatalog second(fixture.allocator, fixture.types, leftOut);
    REQUIRE(second.Collect(PlacementCategory::VisualEffects, {}, items));
    CHECK(leftOut.Size() == 2);
    CHECK(logs.Count(LogLevel::Info, PlacementLeftOutTemplate) == 2);
}

TEST(PlacementCatalog_VolumesAndAllFilterTypes) {
    PlacementLogs logs;
    PlacementTypes fixture;
    REQUIRE(fixture.registered);
    PlacementCatalog catalog(fixture.allocator, fixture.types);
    Array<PlacementItem> items(fixture.allocator);

    // Volumes는 Volume 파생이다(추상 Volume 자신은 빠진다).
    REQUIRE(catalog.Collect(PlacementCategory::Volumes, {}, items));
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<PhysicsVolume>()) != nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<NavMeshBoundsVolume>()) != nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<NavModifierVolume>()) != nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<PlacementFixtureZoneVolume>()) != nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<Volume>()) == nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<PointLight>()) == nullptr);
    // Volume의 파생이 아닌 가상 텍스처 볼륨도 함께 줄 서고 한 번만 나온다(36.3절 26).
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<VirtualTextureVolume>()) != nullptr);
    CHECK(IsOrdered(items));
    usize virtualTextureVolumes = 0;
    for (const PlacementItem& item : items) {
        virtualTextureVolumes += item.type == ObjectTypeIdOf<VirtualTextureVolume>() ? 1 : 0;
    }

    CHECK(virtualTextureVolumes == 1);

    // All은 고를 수 있는 Actor 파생 전부다(표시 이름 순).
    REQUIRE(catalog.Collect(PlacementCategory::All, {}, items));
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<Actor>()) != nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<PlacementFixturePlainActor>()) != nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<PlacementFixtureZoneVolume>()) != nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<world_fixture::PlacementFixtureBaseActor>()) ==
          nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<PlacementFixtureHiddenActor>()) == nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<PlacementFixtureFixedActor>()) == nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<PlacementFixtureOldActor>()) == nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<Volume>()) == nullptr);
    // 게임 틀 Actor는 NotPlaceable이다(UE AController·AGameModeBase·AGameStateBase·APlayerState·
    // APlayerCameraManager — 파생도 상속한다).
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<Controller>()) == nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<PlayerController>()) == nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<AiController>()) == nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<GameDirector>()) == nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<GameState>()) == nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<PlayerState>()) == nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<CameraDirector>()) == nullptr);
    CHECK(FindPlacementItem(items, ObjectTypeIdOf<Pawn>()) != nullptr);
    CHECK(IsOrdered(items));
    const PlacementItem* plain =
        FindPlacementItem(items, ObjectTypeIdOf<PlacementFixturePlainActor>());
    REQUIRE(plain != nullptr);
    CHECK(plain->displayName.SourcePattern() == "Placement Plain");
    // 도움말이 있는 타입은 그 메타데이터 Text다.
    {
        auto help = TypeHelp(GeneratedType<PlacementFixturePlainActor>::Schema());
        REQUIRE(help.IsOk());
        CHECK(plain->help.SourcePattern() == "A plain actor to place.");
        CHECK(plain->help.IsIdentical(help.Value()));
    }
    CHECK(logs.Count(LogLevel::Info, PlacementLeftOutTemplate) == 0);
}

// pseudo 문맥으로 모든 항목 이름·도움말이 pseudo 꼴이다(LZ5a3d).
TEST(PlacementCatalog_PseudoShowsEveryName) {
    PlacementLogs logs;
    PlacementTypes fixture;
    REQUIRE(fixture.registered);
    PlacementCatalog catalog(fixture.allocator, fixture.types);
    Array<PlacementItem> items(fixture.allocator);
    REQUIRE(catalog.Collect(PlacementCategory::All, {}, items));
    REQUIRE(!items.IsEmpty());
    const TextContextSnapshot pseudo = PlacementPseudoContext();
    for (const PlacementItem& item : items) {
        CHECK(PlacementShowsPseudo(item.displayName, pseudo));
        CHECK(item.help.IsEmpty() || PlacementShowsPseudo(item.help, pseudo));
    }
}

TEST(PlacementCatalog_RecentKeepsOrderAndDropsUnknown) {
    PlacementLogs logs;
    PlacementTypes fixture;
    REQUIRE(fixture.registered);
    PlacementCatalog catalog(fixture.allocator, fixture.types);
    Array<PlacementItem> items(fixture.allocator);

    // 이름으로 고른 것은 HiddenInPicker도 받는다. 없는 이름·추상·배치 불가는 빠지고 Info다.
    const StringView recent[] = {"SpotLight", "NoSuchActor",
                                 "",          "PlacementFixtureHiddenActor",
                                 "Volume",    "PlacementFixtureFixedActor",
                                 "Actor"};
    REQUIRE(catalog.Collect(PlacementCategory::Recent, recent, items));
    const StringView kept[] = {"SpotLight", "PlacementFixtureHiddenActor", "Actor"};
    CHECK(SameNames(items, kept));
    CHECK(logs.Count(LogLevel::Info, PlacementLeftOutTemplate) == 4);

    // 다른 분류는 recent를 보지 않는다.
    REQUIRE(catalog.Collect(PlacementCategory::Lights, recent, items));
    CHECK(items.Size() == 5);
}

// 기본 도형은 UE 순서 다섯이고 StaticMeshActor + 도형 경로다(36.3절 24 STD230).
TEST(PlacementCatalog_ShapesFollowUeOrder) {
    PlacementLogs logs;
    PlacementTypes fixture;
    REQUIRE(fixture.registered);
    PlacementCatalog catalog(fixture.allocator, fixture.types);
    Array<PlacementItem> items(fixture.allocator);

    REQUIRE(catalog.Collect(PlacementCategory::Shapes, {}, items));
    const StringView names[] = {"Cube", "Sphere", "Cylinder", "Cone", "Plane"};
    const StringView paths[] = {"/Engine/BasicShapes/Cube", "/Engine/BasicShapes/Sphere",
                                "/Engine/BasicShapes/Cylinder", "/Engine/BasicShapes/Cone",
                                "/Engine/BasicShapes/Plane"};
    const StringView icons[] = {"ClassIcons/Cube", "ClassIcons/Sphere", "ClassIcons/Cylinder",
                                "ClassIcons/Cone", "ClassIcons/Plane"};
    REQUIRE(items.Size() == 5);
    for (usize index = 0; index < items.Size(); ++index) {
        const PlacementItem& item = items[index];
        CHECK(item.type == ObjectTypeIdOf<StaticMeshActor>());
        CHECK(item.typeName.View() == "StaticMeshActor");
        CHECK(item.asset == paths[index]);
        CHECK(item.displayName.SourcePattern() == names[index]);
        CHECK(item.help.IsEmpty());
        CHECK(item.iconName == names[index]);
        CHECK(item.icon == ui::VectorImageKey::FromPath(icons[index]));
    }

    // 타입 항목은 에셋이 없다.
    REQUIRE(catalog.Collect(PlacementCategory::Lights, {}, items));
    CHECK(items[0].asset.IsEmpty());

    // Recent의 `/` 이름은 도형 경로다(모르는 경로는 경로 Info 한 번 뒤 빠짐, 타입 이름과 섞인다).
    const StringView recent[] = {"/Engine/BasicShapes/Sphere", "/Engine/BasicShapes/Torus",
                                 "PointLight", "/Engine/BasicShapes/Cube",
                                 "/Engine/BasicShapes/Torus"};
    REQUIRE(catalog.Collect(PlacementCategory::Recent, recent, items));
    REQUIRE(items.Size() == 3);
    CHECK(items[0].asset == "/Engine/BasicShapes/Sphere");
    CHECK(items[1].typeName.View() == "PointLight" && items[1].asset.IsEmpty());
    CHECK(items[2].asset == "/Engine/BasicShapes/Cube");
    CHECK(logs.Count(LogLevel::Info, PlacementShapeLeftOutTemplate) == 1);
    CHECK(logs.Count(LogLevel::Info, PlacementLeftOutTemplate) == 0);
}

// Recent의 `asset:` 이름은 끌어 놓은 에셋이다(36.3절 25 — 지금 이름, 지운 에셋·찾는 길 없음은
// 빠짐).
TEST(PlacementCatalog_RecentShowsDroppedAssets) {
    PlacementLogs logs;
    PlacementTypes fixture(true);
    REQUIRE(fixture.registered);
    static constexpr AssetId MeshAsset{Guid{0xA1ull, 0x1ull}};
    static constexpr AssetId DeletedAsset{Guid{0xA1ull, 0x2ull}};
    static constexpr AssetId AbstractAsset{Guid{0xA1ull, 0x3ull}};
    const ui::VectorImageKey icon = ui::VectorImageKey::FromPath("Test/Mesh");

    String mesh(fixture.allocator);
    String deleted(fixture.allocator);
    String abstracted(fixture.allocator);
    REQUIRE(MakePlacementAssetName(MeshAsset, mesh));
    REQUIRE(MakePlacementAssetName(DeletedAsset, deleted));
    REQUIRE(MakePlacementAssetName(AbstractAsset, abstracted));
    CHECK(mesh.View() == "asset:00000000-0000-00a1-0000-000000000001");
    CHECK(IsPlacementAssetName(mesh.View()));
    CHECK(!IsPlacementAssetName("PointLight"));
    CHECK(!IsPlacementAssetName("/Engine/BasicShapes/Cube"));
    const auto parsed = ParsePlacementAssetName(mesh.View());
    CHECK(parsed && parsed.Value() == MeshAsset);
    CHECK(ParsePlacementAssetName("asset:cube").Error() == ErrorCode::InvalidArgument);
    CHECK(ParsePlacementAssetName("PointLight").Error() == ErrorCode::InvalidArgument);

    const StringView recent[] = {mesh.View(), deleted.View(), "asset:cube", abstracted.View(),
                                 "PointLight"};
    Array<PlacementItem> items(fixture.allocator);
    // 찾는 길이 없으면 에셋 항목이 모두 빠진다.
    {
        PlacementCatalog catalog(fixture.allocator, fixture.types);
        REQUIRE(catalog.Collect(PlacementCategory::Recent, recent, items));
        const StringView kept[] = {"PointLight"};
        CHECK(SameNames(items, kept));
    }

    StringView path = "/Game/Props/Barrel";
    PlacementCatalog catalog(fixture.allocator, fixture.types);
    catalog.SetAssetFinder(
        PlacementAssetFinder::CreateLambda([&path, icon](AssetId id, PlacementAsset& out) noexcept {
            if (id == DeletedAsset) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            out.actor =
                id == MeshAsset ? ObjectTypeIdOf<StaticMeshActor>() : ObjectTypeIdOf<Volume>();
            out.rootField = "staticMesh";
            out.icon = icon;
            return out.path.TryAssign(path);
        }));
    REQUIRE(catalog.Collect(PlacementCategory::Recent, recent, items));
    const StringView kept[] = {"StaticMeshActor", "PointLight"};
    REQUIRE(SameNames(items, kept));
    CHECK(items[0].type == ObjectTypeIdOf<StaticMeshActor>());
    CHECK(items[0].assetId == MeshAsset);
    CHECK(items[0].asset.IsEmpty());
    CHECK(items[0].icon == icon);
    CHECK(items[1].assetId.IsNull());
    CHECK(items[0].displayName.SourcePattern() == "Barrel");

    // 이름을 바꾸면 다음에 열 때 새 이름이다.
    path = "/Game/Props/Keg";
    REQUIRE(catalog.Collect(PlacementCategory::Recent, recent, items));
    REQUIRE(items.Size() == 2);
    CHECK(items[0].displayName.SourcePattern() == "Keg");
}

// StaticMeshActor가 없으면 도형 전체가 빠지고 그 타입 이름으로 Info 한 번이다(하위 메뉴가 없다).
TEST(PlacementCatalog_ShapesNeedStaticMeshActor) {
    PlacementLogs logs;
    PlacementTypes fixture(false);
    REQUIRE(fixture.registered);
    PlacementCatalog catalog(fixture.allocator, fixture.types);
    Array<PlacementItem> items(fixture.allocator);

    REQUIRE(catalog.Collect(PlacementCategory::Shapes, {}, items));
    CHECK(items.IsEmpty());
    REQUIRE(catalog.Collect(PlacementCategory::Shapes, {}, items));
    CHECK(items.IsEmpty());
    CHECK(logs.Count(LogLevel::Info, PlacementLeftOutTemplate) == 1);
}

TEST(PlacementCatalog_IconFollowsParentChain) {
    PlacementTypes fixture;
    REQUIRE(fixture.registered);
    PlacementCatalog catalog(fixture.allocator, fixture.types);

    auto own = ClassIcons::NameOf(fixture.types, ObjectTypeIdOf<PointLight>());
    REQUIRE(own);
    CHECK(own.Value() == "PointLight");
    // 아이콘이 없는 볼륨 파생은 Volume, 아이콘이 없는 Actor 파생은 Actor다.
    auto physics = ClassIcons::NameOf(fixture.types, ObjectTypeIdOf<PhysicsVolume>());
    auto bounds = ClassIcons::NameOf(fixture.types, ObjectTypeIdOf<NavMeshBoundsVolume>());
    auto plain = ClassIcons::NameOf(fixture.types, ObjectTypeIdOf<PlacementFixturePlainActor>());
    REQUIRE(physics && bounds && plain);
    CHECK(physics.Value() == "Volume" && bounds.Value() == "Volume" && plain.Value() == "Actor");

    // 항목의 그림 키는 아이콘 이름의 `ClassIcons/<이름>`이다.
    Array<PlacementItem> items(fixture.allocator);
    REQUIRE(catalog.Collect(PlacementCategory::Volumes, {}, items));
    const PlacementItem* zone =
        FindPlacementItem(items, ObjectTypeIdOf<PlacementFixtureZoneVolume>());
    REQUIRE(zone != nullptr);
    CHECK(zone->iconName == "Volume" &&
          zone->icon == ui::VectorImageKey::FromPath("ClassIcons/Volume"));

    // 등록되지 않은 타입은 등록부 오류다.
    CHECK(ClassIcons::NameOf(fixture.types, TypeId{0x1234u, 0x5678u}).Error() ==
          ErrorCode::NotFound);

    // 컴포넌트는 같은 일을 하는 Actor의 그림을 쓰고, 표에 없으면 부모의 것이다(47.4.1절 2).
    auto light = ClassIcons::NameOf(fixture.types, ObjectTypeIdOf<PointLightComponent>());
    auto scene = ClassIcons::NameOf(fixture.types, ObjectTypeIdOf<SceneComponent>());
    REQUIRE(light && scene);
    CHECK(ClassIcons::KeyOf(light.Value()) ==
          ui::VectorImageKey::FromPath("ClassIcons/PointLight"));
    CHECK(scene.Value() == "SceneComponent");

    // 기억하는 찾기는 같은 답이고, 찾지 못하면 Actor다.
    editor::ClassIconCache cache(fixture.allocator);
    CHECK(cache.Find(&fixture.types, ObjectTypeIdOf<PointLight>()) ==
          ClassIcons::KeyOf("PointLight"));
    CHECK(cache.Find(&fixture.types, ObjectTypeIdOf<PointLight>()) ==
          ClassIcons::KeyOf("PointLight"));
    CHECK(cache.Find(&fixture.types, TypeId{0x1234u, 0x5678u}) == ClassIcons::Fallback());
    CHECK(cache.Find(nullptr, ObjectTypeIdOf<SpotLight>()) == ClassIcons::Fallback());
}

} // namespace placement_catalog_tests_file

#endif
