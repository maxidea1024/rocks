// bake-lighting을 이 프로세스에서 부르는 시험이다(Docs/Design/Ignis 14.16.10절 "명령"). worker는
// 진짜 IgnisWorker 프로세스다. 구운 값이 맞는지는 Ignis의 시험이 보고, 여기서는 저장된 자료가
// 게시하지 않은 결과와 같은지, 무엇을 바꾸고 바꾸지 않는지, 종료 코드를 본다.
#include "../../AssetCommandlets/Tests/AssetCommandletTestSupport.h"
#include "../Private/BakeLightingReport.h"
#include "CornellBoxContent.h"
#include "SponzaContent.h"

#include <Base/InitializerList.h>
#include <Core/FileRead.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NumberText.h>
#include <Core/Text/StringBuilder.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/EffectComponent.h>
#include <IgnisCommandlets/BakeLightingCommandlet.h>
#include <LevelAssetsEditor/LevelStreamingOwners.h>
#include <Platform/File.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabPlacement.h>
#include <PrefabEditor/PrefabEditing.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <ProductAssetHooks/ProductAssetHooks.h>
#include <Progress/ProgressHub.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>
#include <TestSupport/Environment.h>
#include <TestSupport/Test.h>
#include <WorldStreaming/StreamingSourceComponent.generated.h>
#include <WorldStreaming/StreamingSourceComponent.h>
#include <stdio.h>

namespace rocks::bake_lighting_commandlet_tests_file {

namespace {

using namespace rocks::bake_lighting_test;
using namespace rocks::commandlet_test;

constexpr StringView LevelFile = "Content/Maps/CornellBox.rasset";
constexpr StringView LightingFile = "Content/Maps/CornellBox_LightingData.rasset";
constexpr StringView MeshFile = "Content/CornellBox/SM_CornellCube.rasset";
constexpr StringView LevelArgument = "--level=/Game/Maps/CornellBox";
constexpr AssetId BlockPrefabId{Guid{CornellContentHigh, 6}};
constexpr Guid BlockInstance{CornellContentHigh, 7};
constexpr uint64 MaxFileBytes = 64ull * 1024 * 1024;
// 값이 아니라 흐름을 보므로 거칠게 굽는다.
constexpr CornellContentOptions QuickContent{8, 8, 1};
constexpr StringView ExitEarly[] = {"--test-hooks", "--test-exit-after=1"};
constexpr StringView WaitForCancel[] = {"--test-hooks", "--test-wait-cancel-after=1"};
// 이 변수가 있으면 그 프로젝트에 Cornell box 레벨을 저장한다.
constexpr const char* ContentProjectVariable = "ROCKS_CORNELL_BOX_PROJECT";
// 화면에 보일 레벨의 해상도다(한 면이 벽 약 170, 블록 약 85 texel). 굽는 시험이 쓰는
// 기본값(128·64)은 한 면이 41·20 texel뿐이라, 4×4 블록 압축의 오차가 벽과 블록에 줄무늬와 얼룩으로
// 보인다.
constexpr int32 ShownWallResolution = 512;
constexpr int32 ShownBlockResolution = 256;
// 품질을 비교할 때 저장할 레벨의 값을 바꾼다.
constexpr const char* WallResolutionVariable = "ROCKS_CORNELL_BOX_WALL_RESOLUTION";
constexpr const char* BlockResolutionVariable = "ROCKS_CORNELL_BOX_BLOCK_RESOLUTION";
constexpr const char* CompressVariable = "ROCKS_CORNELL_BOX_COMPRESS";
// 이 변수가 있으면 그 프로젝트에 중정 레벨을 저장한다.
constexpr const char* SponzaProjectVariable = "ROCKS_SPONZA_PROJECT";

// 환경 변수가 있으면 value에 읽는다. 값이 수가 아니면 false다.
bool ReadContentOption(Allocator& allocator, const char* name, int32& value) noexcept {
    StringBuilder<32> text(allocator);
    if (!test::ReadEnvironmentVariable(name, text) || text.View().IsEmpty()) {
        return true;
    }

    auto parsed = TryParseInt32(text.View());
    if (!parsed) {
        return false;
    }

    value = parsed.Value();
    return true;
}

// 디스크 프로젝트와 명령의 문맥이다.
struct BakeScene {
    explicit BakeScene(const char* tag) noexcept : project(tag), captured(allocator) {
        assets.allocator = &allocator;
        assets.modules = &test::ProcessModules();
        assets.typeHooks.registerHooks = &RegisterProductTypeHooks;
        command.assets = &assets;
        ready = project.ready;
    }

    // project를 쓰기로 연다.
    bool OpenForWrite(StringView directory, EditSession& session) noexcept {
        auto failure = Result<int32>::Success(1);
        CommandletOutput output = captured.Output();
        const bool isOpen = OpenSession(output, allocator, "cornell-box", directory, StringView(),
                                        StringView(), true, session, failure);
        PrintProblems();
        return isOpen;
    }

    // project에 레벨을 저장한다.
    bool SaveContent(StringView directory, const CornellContentOptions& options) noexcept {
        EditSession session(assets);
        return OpenForWrite(directory, session) &&
               CornellBoxContent(allocator, session, options).Save();
    }

    // 프로젝트 인자를 더해 부른다. 실행 오류면 -1이다.
    int32 Run(std::initializer_list<StringView> given) noexcept {
        captured.out.Clear();
        captured.error.Clear();
        String projectArgument(allocator);
        CHECK((projectArgument.TryAssign("--project=") &&
               projectArgument.TryAppend(project.root.Root())));
        Array<StringView> args(allocator);
        CHECK(args.TryAppend(Span<const StringView>(given.begin(), given.size())));
        CHECK(args.TryPushBack(projectArgument.View()));
        CommandletOutput output = captured.Output();
        auto code = RunBakeLightingCommand(&command, args.View(), output);
        return code ? code.Value() : -1;
    }

    void PrintProblems() const noexcept {
        printf("%.*s", static_cast<int>(captured.error.ByteCount()), captured.error.Data());
    }

    // 상대 경로의 파일을 읽는다. 없으면 빈 배열이다.
    Array<uint8> Read(StringView relative) noexcept {
        Array<uint8> bytes(allocator);
        bool exists = false;
        auto path = TryFormat(allocator, "{}/{}", project.root.Root(), relative);
        CHECK((path && ReadWholeFile(platform::PhysicalFileSystem(), path.Value().View(),
                                     MaxFileBytes, bytes, exists)));
        return bytes;
    }

    SystemAllocator allocator;
    CommandScene project;
    AssetCommandContext assets;
    BakeLightingCommandContext command;
    Captured captured;
    bool ready = false;
};

bool IsSame(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    return left.Size() == right.Size() &&
           platform::MemoryCompare(left.Data(), right.Data(), left.Size()) == 0;
}

StringView TextOf(const Array<uint8>& bytes) noexcept {
    return StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size());
}

// 저장된 레벨을 다시 열어 fn(World&, 레벨, 세션)을 부른다.
template <class Fn>
bool WithSavedLevel(BakeScene& scene, StringView directory, AssetId id, Fn&& fn) noexcept {
    EditSession session(scene.assets);
    auto failure = Result<int32>::Success(1);
    CommandletOutput output = scene.captured.Output();
    if (!OpenSession(output, scene.allocator, "cornell-box", directory, StringView(), StringView(),
                     false, session, failure)) {
        return false;
    }

    EditorLevelWorld world(scene.allocator);
    AssetDiagnostic diagnostic;
    if (!OpenSessionWorld(session, world)) {
        return false;
    }

    auto level = world.OpenLevel(id, true, &diagnostic);
    if (!level || level.Value().readOnly) {
        return false;
    }

    fn(world.Get(), level.Value(), session);
    return true;
}

// 진행 줄이다. 출력 스레드에서 온다.
void CountLine(void* context, StringView) noexcept {
    platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(static_cast<uint32*>(context), 1u);
}

// 추출이 끝나 굽고 있으면 참이다. 굽는 단계의 작업은 Background이고 추출은 Blocking이다.
bool IsBaking(void* context) noexcept {
    ProgressSnapshot snapshot(*static_cast<Allocator*>(context));
    uint64 cursor = 0;
    if (!ProgressHub::Get().Snapshot(snapshot, cursor)) {
        return false;
    }

    for (const ProgressTaskView& task : snapshot.tasks) {
        if (task.parent == NoProgressTask &&
            task.presentation == ProgressPresentation::Background) {
            return true;
        }
    }

    return false;
}

// 낮은 블록을 prefab으로 만들어 레벨에 하나 더 놓고 저장한다.
Result<void> PlaceBlockPrefab(BakeScene& scene, EditSession& session) noexcept {
    EditorPackageSet& packages = session.service->Packages();
    auto path = ParseLogicalPath(scene.allocator, "/Game/CornellBox/P_Block");
    EditorLevelWorld world(scene.allocator);
    AssetDiagnostic diagnostic;
    if (!path || !OpenSessionWorld(session, world)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto level = world.OpenLevel(CornellLevelId, true, &diagnostic);
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    if (auto made = packages.Create(path.Value(), GeneratedType<PrefabAsset>::Id(), BlockPrefabId);
        !made) {
        return Result<void>::Failure(made.Error());
    }

    const ObjectHandle roots[] = {world.Get().FindActorByEntityId(ignis_test::detail::CornellEntity(
        static_cast<uint64>(CornellPart::ShortBlock), CornellContentSeed))};
    auto prefab = SavePrefab(scene.allocator, packages, session.lock, world.Get(),
                             MakePrefabBodySaveInput(roots), BlockPrefabId);
    if (!prefab) {
        return Result<void>::Failure(prefab.Error());
    }

    PrefabArchetypeCache cache(scene.allocator);
    PrefabEditorArchetypes source{&packages, &cache, &session.types.Types(), &scene.allocator};
    const PrefabPlacementArchetypes archetypes = MakePrefabPlacementArchetypes(source);
    auto archetype = archetypes.resolve(BlockPrefabId, nullptr, archetypes.user);
    if (!archetype) {
        return Result<void>::Failure(archetype.Error());
    }

    PrefabPlacement placement(scene.allocator);
    placement.instanceGuid = BlockInstance;
    placement.baseRevision = archetype.Value().archetype->ResolvedRevision();
    if (auto assigned = placement.prefab.TryAssign(BlockPrefabId, StringView()); !assigned) {
        return assigned;
    }

    auto sync = PrefabPlacementSync::Create(scene.allocator, world.Placements());
    if (!sync) {
        return Result<void>::Failure(sync.Error());
    }

    if (auto placed = SpawnPrefabPlacement(world.Placements(), level.Value().level, placement);
        !placed) {
        return Result<void>::Failure(placed.Error());
    }

    if (auto settled = world.Get().Settle(); !settled) {
        return settled;
    }

    auto saved = SaveLevel(scene.allocator, packages, session.lock, world.Get(),
                           level.Value().level, CornellLevelId, &diagnostic);
    return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
}

// 시작 지점의 Actor다. 조명과 상관없는 컴포넌트를 여기에 둔다.
ObjectHandle StartActor(World& world) noexcept {
    return world.FindActorByEntityId(
        ignis_test::detail::CornellEntity(CornellStartRole, CornellContentSeed));
}

// 조명과 상관없는 컴포넌트 둘을 시작 지점에 더하고 저장한다. 두 타입의 모듈은 에셋 타입 모듈이
// 직접 부르지 않는다.
Result<void> AddUnrelatedComponents(BakeScene& scene, EditSession& session) noexcept {
    CommandletOutput output = scene.captured.Output();
    auto failure = Result<int32>::Success(1);
    if (!StartLevelTypeModules(output, scene.allocator, "cornell-box", session, "Ignis", failure)) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    EditorLevelWorld world(scene.allocator);
    if (!OpenSessionWorld(session, world)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    AssetDiagnostic diagnostic;
    auto level = world.OpenLevel(CornellLevelId, true, &diagnostic);
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    const ObjectHandle start = StartActor(world.Get());
    if (auto effect = world.Get().AddComponent<EffectComponent>(start); !effect) {
        return Result<void>::Failure(effect.Error());
    }

    if (auto source = world.Get().AddComponent<StreamingSourceComponent>(start); !source) {
        return Result<void>::Failure(source.Error());
    }

    if (auto settled = world.Get().Settle(); !settled) {
        return settled;
    }

    auto saved = SaveLevel(scene.allocator, session.service->Packages(), session.lock, world.Get(),
                           level.Value().level, CornellLevelId, &diagnostic);
    return saved ? Result<void>::Success() : Result<void>::Failure(saved.Error());
}

// 저장된 레벨을 쿠킹하면 나올 셀을 본다(Docs/Design/Ignis 14.17.9절의 표). 셀 번호는 셀 표의
// 순서(단계, x, y)라, 번호가 모두 맞으면 셀의 자리도 맞다.
void CheckStreamingCells(BakeScene& scene, World& world, ObjectHandle level, EditSession& session,
                         bool streaming) noexcept {
    LevelStreamingOwners owners(scene.allocator);
    REQUIRE(ListLevelStreamingOwners(scene.allocator, world, level, session.service->Packages(),
                                     LevelStreamingRowSource::SavedLevel, owners));
    if (!streaming) {
        CHECK(owners.actors.IsEmpty());
        return;
    }

    struct Expected {
        uint64 role;
        uint32 cell;
    };

    constexpr Expected Actors[] = {{static_cast<uint64>(CornellPart::ShortBlock), 0},
                                   {static_cast<uint64>(CornellPart::TallBlock), 1},
                                   {CornellLightRole, 2},
                                   {static_cast<uint64>(CornellPart::Left), 3},
                                   {static_cast<uint64>(CornellPart::Floor), 4},
                                   {static_cast<uint64>(CornellPart::Ceiling), 4},
                                   {static_cast<uint64>(CornellPart::Back), 4},
                                   {static_cast<uint64>(CornellPart::Right), 4},
                                   {CornellVolumeRole, 4}};
    // PlayerStart와 WorldSettings는 항상 로드라 셀이 없다.
    CHECK(owners.actors.Count() == Span<const Expected>(Actors).Size());
    for (const Expected& expected : Actors) {
        const uint32* cell = owners.actors.Find(
            ignis_test::detail::CornellEntity(expected.role, CornellContentSeed));
        CHECK((cell != nullptr && *cell == expected.cell));
    }
}

// 저장된 조각 하나가 배치 표의 자리와 방향, 이동 방식, 메시, 천을 갖는지 본다.
void CheckSponzaPiece(World& world, usize index, bool isStandIn) noexcept {
    const SponzaPlace& place = SponzaPlaces[index];
    const ObjectHandle actor = world.FindActorByEntityId(SponzaEntity(SponzaPieceRole + index));
    REQUIRE(!actor.IsNull());
    auto component = world.With<StaticMeshActor>(
        actor, [](StaticMeshActor& value) noexcept { return value.StaticMeshComponentHandle(); });
    REQUIRE(component);
    CHECK(world.With<StaticMeshComponent>(
        component.Value(), [&](StaticMeshComponent& value) noexcept {
            CHECK(value.Mobility() ==
                  (place.isMovable ? ComponentMobility::Movable : ComponentMobility::Static));
            const Transform& at = value.RelativeTransform();
            CHECK((at.translation - Vec3d(place.x, place.y, place.z)).Length() < 1e-6);
            const Quatd heading = Rotator<double>(0.0, place.yaw, 0.0).ToQuaternion();
            CHECK((at.rotation.GetForwardVector() - heading.GetForwardVector()).Length() < 1e-6);
            if (!isStandIn) {
                CHECK(value.GetStaticMesh().asset == SponzaAsset(SponzaMeshes[place.mesh]));
            }

            const SoftObjectRef<MaterialBase>* cloth = value.OverrideMaterial(SponzaClothSlot);
            CHECK((cloth != nullptr) == (place.cloth >= 0));
            if (cloth != nullptr && place.cloth >= 0) {
                CHECK(cloth->asset == SponzaAsset(SponzaCloths[place.cloth]));
            }
        }));
}

// 시점이 표의 눈 자리에서 표적을 보고, 그 태그를 갖는지 본다.
void CheckSponzaView(World& world, usize index) noexcept {
    const SponzaView& view = SponzaViews[index];
    const ObjectHandle actor = world.FindActorByEntityId(SponzaEntity(SponzaViewRole + index));
    REQUIRE(!actor.IsNull());
    auto tag = world.Objects().Names()->TryFind(view.tag);
    REQUIRE(tag);
    auto root = world.With<PlayerStart>(actor, [&](PlayerStart& value) noexcept {
        CHECK(value.HasTag(tag.Value()));
        return value.RootComponent();
    });
    REQUIRE(root);
    auto at = world.With<SceneComponent>(
        root.Value(), [](SceneComponent& value) noexcept { return value.TryWorldTransform(); });
    REQUIRE(at);
    const Vec3d eye(view.eye[0], view.eye[1], view.eye[2]);
    const Vec3d toTarget = Vec3d(view.target[0], view.target[1], view.target[2]) - eye;
    CHECK((at.Value().translation - eye).Length() < 1e-6);
    CHECK((at.Value().rotation.GetForwardVector() * toTarget.Length() - toTarget).Length() < 1e-3);
}

// 광원 role의 컴포넌트를 Mobility와 함께 본다.
ObjectHandle CheckSponzaLight(World& world, uint64 role, ComponentMobility mobility) noexcept {
    const ObjectHandle actor = world.FindActorByEntityId(SponzaEntity(role));
    CHECK(!actor.IsNull());
    auto light = ignis_test::detail::LightComponentOf(world, actor);
    CHECK(light);
    if (!light) {
        return ObjectHandle{};
    }

    CHECK(world.With<SceneComponent>(light.Value(), [&](SceneComponent& value) noexcept {
        CHECK(value.Mobility() == mobility);
    }));
    return light.Value();
}

// 색은 8 bit sRGB로 저장되므로 그만큼의 차이는 받는다.
bool IsNearColor(const LinearColor& color, const float (&expected)[3]) noexcept {
    constexpr float Tolerance = 0.01f;
    return math::Abs(color.r - expected[0]) < Tolerance &&
           math::Abs(color.g - expected[1]) < Tolerance &&
           math::Abs(color.b - expected[2]) < Tolerance;
}

// 해, 하늘, 등의 값이 Docs/Design/Ignis 13.3.2절의 표와 같은지 본다.
void CheckSponzaLights(World& world) noexcept {
    const ObjectHandle sun = CheckSponzaLight(world, SponzaSunRole, ComponentMobility::Stationary);
    CHECK(world.With<DirectionalLightComponent>(sun, [](DirectionalLightComponent& value) noexcept {
        // 고도 60°, 긴 축에서 35°다. Y를 뒤집은 엔진 축으로 따로 적는다.
        const Vec3d expected(0.409576, -0.286788, -0.866025);
        const Vec3d forward = value.RelativeTransform().rotation.GetForwardVector();
        CHECK((forward - expected).Length() < 1e-5);
        CHECK(value.Intensity() == 75000.0f);
        CHECK(value.IsAtmosphereSunLight());
        CHECK(IsNearColor(value.LinearLightColor(), SponzaSunColor));
    }));
    (void)CheckSponzaLight(world, SponzaSkyRole, ComponentMobility::Static);
    CHECK(!world.FindActorByEntityId(SponzaEntity(SponzaAtmosphereRole)).IsNull());
    for (usize index = 0; index < SponzaLampCount; ++index) {
        const ObjectHandle lamp =
            CheckSponzaLight(world, SponzaLampRole + index, ComponentMobility::Static);
        CHECK(world.With<PointLightComponent>(lamp, [&](PointLightComponent& value) noexcept {
            const double* at = SponzaLamps[index];
            CHECK((value.RelativeTransform().translation - Vec3d(at[0], at[1], at[2])).Length() <
                  1e-6);
            CHECK(value.IntensityUnits() == LightUnits::Candelas);
            CHECK(value.Intensity() == 60.0f);
            CHECK(value.SourceRadius() == SponzaLampRadius);
            CHECK(value.AttenuationRadius() == SponzaLampReach);
            CHECK(IsNearColor(value.LinearLightColor(), SponzaLampColor));
        }));
    }
}

// 반사 capture의 상자가 표와 같고, 눈 자리마다 어느 상자 안에 드는지 본다.
void CheckSponzaReflections(World& world) noexcept {
    bool isCovered[SponzaViewCount] = {};
    for (usize index = 0; index < SponzaReflectionCount; ++index) {
        const SponzaReflection& box = SponzaReflections[index];
        const Vec3d middle(box.middle[0], box.middle[1], box.middle[2]);
        const Vec3d extent(box.extent[0], box.extent[1], box.extent[2]);
        const ObjectHandle actor =
            world.FindActorByEntityId(SponzaEntity(SponzaReflectionRole + index));
        const ObjectHandle capture = world.FindComponent<BoxReflectionCaptureComponent>(actor);
        REQUIRE(!capture.IsNull());
        CHECK(world.With<BoxReflectionCaptureComponent>(
            capture, [&](BoxReflectionCaptureComponent& value) noexcept {
                CHECK((value.RelativeTransform().translation - middle).Length() < 1e-6);
                CHECK((value.WorldScale3D() - extent).Length() < 1e-6);
                CHECK(value.BoxTransitionDistance() == SponzaReflectionTransition);
            }));
        for (usize view = 0; view < SponzaViewCount; ++view) {
            const double* eye = SponzaViews[view].eye;
            isCovered[view] |= math::Abs(eye[0] - middle.x) < extent.x &&
                               math::Abs(eye[1] - middle.y) < extent.y &&
                               math::Abs(eye[2] - middle.z) < extent.z;
        }
    }

    for (const bool covered : isCovered) {
        CHECK(covered);
    }
}

// 노출이 어디서나 같은 값으로 고정되는지 본다.
void CheckSponzaExposure(World& world) noexcept {
    const ObjectHandle actor = world.FindActorByEntityId(SponzaEntity(SponzaExposureRole));
    const ObjectHandle volume = world.FindComponent<PostProcessComponent>(actor);
    REQUIRE(!volume.IsNull());
    CHECK(world.With<PostProcessComponent>(volume, [](PostProcessComponent& v) noexcept {
        const PostProcessSettings& settings = v.Settings();
        CHECK(v.IsUnbound() && v.IsPostProcessEnabled());
        CHECK(settings.overrideAutoExposureMinBrightness);
        CHECK(settings.overrideAutoExposureMaxBrightness);
        CHECK(settings.autoExposureMinBrightness == SponzaExposureEv100);
        CHECK(settings.autoExposureMaxBrightness == SponzaExposureEv100);
        CHECK(settings.overrideAutoExposureBias && settings.autoExposureBias == 0.0f);
    }));
}

// 중요도 볼륨과 표본 간격, 기본 시점(Spawn 순번이 가장 작은 PlayerStart)을 본다.
void CheckSponzaSettings(World& world) noexcept {
    const ObjectHandle volume = world.FindActorByEntityId(SponzaEntity(SponzaVolumeRole));
    auto bounds = world.With<LightBakeImportanceVolume>(
        volume, [](LightBakeImportanceVolume& value) noexcept { return value.BoundsHandle(); });
    REQUIRE(bounds);
    CHECK(world.With<BoxComponent>(bounds.Value(), [](BoxComponent& value) noexcept {
        const Vec3d extent(SponzaVolumeExtent[0], SponzaVolumeExtent[1], SponzaVolumeExtent[2]);
        CHECK((value.UnscaledBoxExtent() - extent).Length() < 1e-6);
    }));
    CHECK(world.WithWorldSettings<WorldSettings>([](WorldSettings& settings) noexcept {
        CHECK(settings.lightBakeSettings.volumeLightmapDetailCellSize == SponzaVolumeSpacing);
    }));

    CHECK(StringView(SponzaViews[0].tag) == StringView("Courtyard"));
    auto first = world.GetSpawnOrder(world.FindActorByEntityId(SponzaEntity(SponzaViewRole)));
    REQUIRE(first);
    for (usize index = 1; index < SponzaViewCount; ++index) {
        auto order =
            world.GetSpawnOrder(world.FindActorByEntityId(SponzaEntity(SponzaViewRole + index)));
        CHECK((order && order.Value() > first.Value()));
    }
}

} // namespace

// 게시하지 않으면 프로젝트가 그대로이고, 구우면 같은 결과가 저장된다. 다시 구울 것이 없으면 쉰다.
TEST(BakeLightingCommand_BakesAndSkips) {
    BakeScene scene("BakeLighting");
    REQUIRE((scene.ready && scene.SaveContent(scene.project.root.Root(), QuickContent)));
    const Array<uint8> level = scene.Read(LevelFile);
    REQUIRE(!level.IsEmpty());

    // 에디터가 프로젝트를 쥐고 있어도 된다.
    auto folder = TryFormat(scene.allocator, "--out-only={}/Out", scene.project.root.Root());
    REQUIRE(folder);
    {
        EditSession holder(scene.assets);
        REQUIRE(scene.OpenForWrite(scene.project.root.Root(), holder));
        CHECK(scene.Run({LevelArgument, folder.Value().View()}) == 0);
        scene.PrintProblems();
        CHECK(scene.Run({LevelArgument}) == BakeLightingCheckFailed);
    }

    CHECK(!scene.project.Exists(LightingFile));
    CHECK(IsSame(level, scene.Read(LevelFile)));
    const Array<uint8> table = scene.Read("Out/lightmaps.json");
    REQUIRE(!table.IsEmpty());
    CHECK(TextOf(table).Contains("volume.rigv"));
    CHECK(scene.project.Exists("Out/volume.rigv"));

    CHECK(scene.Run({LevelArgument, "--no-progress"}) == 0);
    scene.PrintProblems();
    CHECK(scene.captured.out.View().Contains("/Game/Maps/CornellBox: 7 objects, 1 atlases"));
    CHECK(scene.captured.out.View().Contains(" volume lightmap bricks ("));
    CHECK(scene.captured.out.View().Contains("volume lightmap: "));
    CHECK(scene.captured.out.View().Contains("bake-lighting: succeeded in"));
    REQUIRE(scene.project.Exists(LightingFile));
    CHECK(!IsSame(level, scene.Read(LevelFile)));

    // 저장된 레벨이 자료를 가리키고, 그 결과는 게시하지 않은 것과 같다.
    AssetId lighting{};
    char checksum[ContentHash::HexBytes + 1] = {};
    CHECK(WithSavedLevel(
        scene, scene.project.root.Root(), CornellLevelId,
        [&](World& world, const LevelOpenResult& opened, EditSession& session) noexcept {
            auto data = world.GetLevelLightingData(opened.level);
            REQUIRE((data && !data.Value().IsNull()));
            lighting = data.Value();
            EditorPackageSet& packages = session.service->Packages();
            auto package = packages.Open(lighting);
            REQUIRE(package);
            auto object = packages.Registry().FindChild(packages.Access(), package.Value(), "");
            REQUIRE(object);
            auto borrowed =
                packages.Registry().Resolve<LevelLightingData>(packages.Access(), object.Value());
            REQUIRE(borrowed);
            auto value = borrowed.Value().Get();
            REQUIRE(value);
            CHECK((value.Value()->Validate() && value.Value()->instances.Size() == 7));
            value.Value()->checksum.ToHex(checksum);
        }));
    CHECK(!lighting.IsNull());
    CHECK(TextOf(table).Contains(checksum));

    const Array<uint8> baked = scene.Read(LightingFile);
    CHECK(scene.Run({LevelArgument, "--if-stale"}) == 0);
    CHECK(scene.captured.out.View().Contains("up to date"));
    CHECK(IsSame(baked, scene.Read(LightingFile)));

    // 다시 구우면 자료만 바뀐다. 레벨은 이미 그 자료를 가리킨다. jsonl이면 표준 출력에는 진행 줄만
    // 나가고 표도 표준 오류로 간다.
    const Array<uint8> linked = scene.Read(LevelFile);
    uint32 lines = 0;
    scene.command.progress.jsonlWrite = &CountLine;
    scene.command.progress.jsonlContext = &lines;
    CHECK(scene.Run({LevelArgument, "--if-stale", "--seed=5", "--progress=jsonl"}) == 0);
    CHECK(!IsSame(baked, scene.Read(LightingFile)));
    CHECK(IsSame(linked, scene.Read(LevelFile)));
    CHECK(scene.captured.out.IsEmpty());
    CHECK(scene.captured.error.View().Contains("/Game/Maps/CornellBox: 7 objects"));
    CHECK(scene.captured.error.View().Contains("bake-lighting: succeeded in"));
    CHECK(lines > 0);
}

// 레벨에 놓은 prefab도 굽는다.
TEST(BakeLightingCommand_BakesPlacedPrefabs) {
    BakeScene scene("BakeLightingPrefab");
    REQUIRE((scene.ready && scene.SaveContent(scene.project.root.Root(), QuickContent)));
    {
        EditSession session(scene.assets);
        REQUIRE(scene.OpenForWrite(scene.project.root.Root(), session));
        REQUIRE(PlaceBlockPrefab(scene, session));
    }

    CHECK(scene.Run({LevelArgument, "--no-progress"}) == 0);
    scene.PrintProblems();
    CHECK(scene.captured.out.View().Contains("/Game/Maps/CornellBox: 8 objects"));
}

// 이펙트와 스트리밍 소스가 있는 레벨도 굽고, 연결을 저장해도 그 컴포넌트가 남는다.
TEST(BakeLightingCommand_KeepsUnrelatedComponents) {
    BakeScene scene("BakeLightingComponents");
    REQUIRE((scene.ready && scene.SaveContent(scene.project.root.Root(), QuickContent)));
    {
        EditSession session(scene.assets);
        REQUIRE(scene.OpenForWrite(scene.project.root.Root(), session));
        REQUIRE(AddUnrelatedComponents(scene, session));
    }

    CHECK(scene.Run({LevelArgument, "--no-progress"}) == 0);
    scene.PrintProblems();
    bool isKept = false;
    CHECK(WithSavedLevel(scene, scene.project.root.Root(), CornellLevelId,
                         [&](World& world, const LevelOpenResult&, EditSession&) noexcept {
                             const ObjectHandle start = StartActor(world);
                             isKept =
                                 !world.FindComponent<EffectComponent>(start).IsNull() &&
                                 !world.FindComponent<StreamingSourceComponent>(start).IsNull();
                         }));
    CHECK(isKept);
}

// 스트리밍 레벨은 쿠킹할 셀대로 atlas를 나눈다. 명령은 저장된 행을 쓰고, 그 행의 bounds는 레벨을
// 저장할 때 메시 에셋에서 읽은 것이다.
TEST(BakeLightingCommand_GroupsAtlasesByCookedCells) {
    BakeScene scene("BakeLightingCells");
    REQUIRE((scene.ready && scene.SaveContent(scene.project.root.Root(), QuickContent)));
    CHECK(scene.Run({"--level=/Game/Maps/CornellBoxStreaming", "--no-progress"}) == 0);
    scene.PrintProblems();
    // 광원만 든 셀에는 라이트맵이 없다.
    CHECK(
        scene.captured.out.View().Contains("/Game/Maps/CornellBoxStreaming: 7 objects, 4 atlases"));
    CHECK(scene.captured.out.View().Contains(", 4 streaming cells with lightmaps"));
}

// 종료 코드와 그 까닭이다. 실패는 프로젝트를 바꾸지 않는다.
TEST(BakeLightingCommand_ReportsFailures) {
    BakeScene scene("BakeLightingFailures");
    REQUIRE((scene.ready && scene.SaveContent(scene.project.root.Root(), QuickContent)));
    CommandletOutput output = scene.captured.Output();
    auto unbound = RunBakeLightingCommand(nullptr, Span<const StringView>(), output);
    CHECK((!unbound && unbound.Error() == ErrorCode::InvalidArgument));

    const StringView help[] = {"--help"};
    scene.captured.out.Clear();
    auto helped = RunBakeLightingCommand(&scene.command, Span<const StringView>(help), output);
    CHECK((helped && helped.Value() == 0));
    CHECK(scene.captured.out.View().StartsWith("usage: bake-lighting"));

    CHECK(scene.Run({}) == BakeLightingCheckFailed);
    CHECK(scene.captured.error.View().Contains("--level is missing"));
    CHECK(scene.captured.error.View().Contains("usage: bake-lighting"));

    // 레벨이 없거나, 이름이 틀렸거나, 레벨이 아니다.
    CHECK(scene.Run({"--level=/Game/Maps/Missing"}) == BakeLightingCheckFailed);
    CHECK(scene.captured.error.View().Contains("/Game/Maps/Missing: no package"));
    CHECK(scene.Run({"--level=CornellBox"}) == BakeLightingCheckFailed);
    CHECK(scene.Run({"--level=/Game/CornellBox/SM_CornellCube"}) == BakeLightingCheckFailed);
    CHECK(scene.captured.error.View().Contains("/Game/CornellBox/SM_CornellCube"));

    CHECK(scene.Run({LevelArgument, "--backend=Gpu"}) == BakeLightingCheckFailed);
    CHECK(scene.captured.error.View().Contains("IGN016 error"));

    scene.command.workerPath = "no-such-worker.exe";
    CHECK(scene.Run({LevelArgument}) == BakeLightingCheckFailed);
    CHECK(scene.captured.error.View().Contains("IGN017 error"));

    scene.command.workerPath = {};
    scene.command.extraWorkerArguments = Span<const StringView>(ExitEarly);
    CHECK(scene.Run({LevelArgument}) == BakeLightingComputeFailed);
    CHECK(scene.captured.error.View().Contains("IGN017 error"));

    // Ctrl-C다. 굽기 시작한 뒤에 누르고, worker는 취소를 기다리므로 먼저 끝나지 않는다.
    scene.command.extraWorkerArguments = Span<const StringView>(WaitForCancel);
    scene.command.progress.terminationRequested = &IsBaking;
    scene.command.progress.terminationContext = &scene.allocator;
    CHECK(scene.Run({LevelArgument}) == CommandletCancelledExitCode);
    CHECK(scene.captured.out.View().Contains("bake-lighting: cancelled in"));
    CHECK(!scene.project.Exists(LightingFile));

    // 에셋이 사라져 저장할 수 없는 레벨은 굽기 전에 거부한다.
    scene.command.extraWorkerArguments = {};
    scene.command.progress = {};
    REQUIRE(scene.project.RemoveFile(MeshFile));
    CHECK(scene.Run({LevelArgument}) == BakeLightingCheckFailed);
    scene.PrintProblems();
    CHECK(scene.captured.error.View().Contains("MissingDependency"));
}

// 굽지 못한 까닭과 남은 일을 이름으로 적는다.
TEST(BakeLightingReport_NamesEverything) {
    BakeScene scene("BakeLightingReport");
    REQUIRE((scene.ready && scene.SaveContent(scene.project.root.Root(), QuickContent)));
    CHECK(WithSavedLevel(scene, scene.project.root.Root(), CornellLevelId,
                         [&](World& world, const LevelOpenResult&, EditSession& session) noexcept {
                             LightBakeOutcome outcome;
                             outcome.result = LightBakeResult::PublishFailed;
                             BakeDiagnostic diagnostic(scene.allocator);
                             diagnostic.code = IgnisDiagnosticCode::WorkerFailed;
                             diagnostic.severity = IgnisDiagnosticSeverity::Warning;
                             diagnostic.asset = CornellContentMaterials.red;
                             REQUIRE(outcome.diagnostics.TryPushBack(Move(diagnostic)));
                             BakePublishLevelResult failed;
                             failed.level = CornellLevelId;
                             failed.error = ErrorCode::PermissionDenied;
                             REQUIRE(outcome.levels.TryPushBack(Move(failed)));
                             REQUIRE(outcome.staleLevels.TryPushBack(CornellStationaryLevelId));
                             scene.captured.out.Clear();
                             scene.captured.error.Clear();
                             CommandletOutput output = scene.captured.Output();
                             BakeLightingReport report{scene.allocator, output,
                                                       CommandletStream::Output, world,
                                                       session.service->Index()};
                             REQUIRE(report.Write(outcome));
                         }));
    const StringView error = scene.captured.error.View();
    CHECK(error.Contains("IGN017 warning: /Game/CornellBox/M_Red: "));
    CHECK(
        error.Contains("PermissionDenied: /Game/Maps/CornellBox: cannot save the baked lighting"));
    CHECK(error.Contains("warning: /Game/Maps/CornellBoxStationary: "));
    CHECK(scene.captured.out.View().Contains("bake-lighting: "));
}

// Cornell box 레벨을 저장하는 도구다. ROCKS_CORNELL_BOX_PROJECT가 있으면 그 프로젝트에 쓴다. 이미
// 있는 레벨과 에셋은 먼저 지운다. 예:
//   ROCKS_CORNELL_BOX_PROJECT=Programs/Sandbox/TestContent EngineTests --filter CornellBoxContent_
//   RocksCommandlet bake-lighting --project=Programs/Sandbox/TestContent
//   --level=/Game/Maps/CornellBox
TEST(CornellBoxContent_SavesLevels) {
    BakeScene scene("CornellBoxContent");
    StringBuilder<512> given(scene.allocator);
    (void)test::ReadEnvironmentVariable(ContentProjectVariable, given);
    const StringView directory = given.View().IsEmpty() ? scene.project.root.Root() : given.View();
    CornellContentOptions options;
    options.wallResolution = ShownWallResolution;
    options.blockResolution = ShownBlockResolution;
    int32 compress = options.compressLightmaps ? 1 : 0;
    REQUIRE(ReadContentOption(scene.allocator, WallResolutionVariable, options.wallResolution));
    REQUIRE(ReadContentOption(scene.allocator, BlockResolutionVariable, options.blockResolution));
    REQUIRE(ReadContentOption(scene.allocator, CompressVariable, compress));
    options.compressLightmaps = compress != 0;
    REQUIRE((scene.ready && scene.SaveContent(directory, options)));
    for (const AssetId id : {CornellLevelId, CornellStationaryLevelId, CornellStreamingLevelId}) {
        CHECK(WithSavedLevel(
            scene, directory, id,
            [&](World& world, const LevelOpenResult& opened, EditSession& session) noexcept {
                // 벽 다섯, 블록 둘, 광원, 볼륨, PlayerStart, WorldSettings다.
                CHECK(opened.actors == 11);
                const ObjectHandle light = world.FindActorByEntityId(
                    ignis_test::detail::CornellEntity(CornellLightRole, CornellContentSeed));
                REQUIRE(!light.IsNull());
                auto component = ignis_test::detail::LightComponentOf(world, light);
                REQUIRE(component);
                CHECK(world.With<SceneComponent>(
                    component.Value(), [&](SceneComponent& value) noexcept {
                        CHECK(value.Mobility() == (id == CornellStationaryLevelId
                                                       ? ComponentMobility::Stationary
                                                       : ComponentMobility::Static));
                    }));
                CheckStreamingCells(scene, world, opened.level, session,
                                    id == CornellStreamingLevelId);
            }));
    }
}

// 중정 레벨을 저장하는 도구다(Docs/Design/Ignis 13.3.2절). ROCKS_SPONZA_PROJECT가 있으면 그
// 프로젝트에 쓰고, 없으면 임시 프로젝트에 같은 배치를 정육면체로 저장한다. 이미 있는 레벨과 구운
// 자료는 먼저 지운다. 예:
//   ROCKS_SPONZA_PROJECT=Programs/Sandbox/TestContentSponza EngineTests --filter SponzaContent_
TEST(SponzaContent_SavesLevel) {
    BakeScene scene("SponzaContent");
    REQUIRE(scene.ready);
    StringBuilder<512> given(scene.allocator);
    (void)test::ReadEnvironmentVariable(SponzaProjectVariable, given);
    const bool isTemporary = given.View().IsEmpty();
    const StringView directory = isTemporary ? scene.project.root.Root() : given.View();
    {
        EditSession session(scene.assets);
        REQUIRE(scene.OpenForWrite(directory, session));
        AssetId standIn;
        if (isTemporary) {
            BakeTestMeshSpec spec;
            spec.path = "/Game/Sponza/SM_StandIn";
            EditorPackageSet& packages = session.service->Packages();
            auto mesh = MakeBakeTestMesh(packages, SponzaContentSeed, spec);
            REQUIRE(mesh);
            standIn = mesh.Value();
            REQUIRE(packages.Save(standIn, session.lock, EditorSaveOptions{}));
        }

        REQUIRE(SponzaContent(scene.allocator, session, standIn).Save());
    }

    CHECK(WithSavedLevel(scene, directory, SponzaLevelId,
                         [&](World& world, const LevelOpenResult& opened, EditSession&) noexcept {
                             CHECK(opened.actors == SponzaActorCount);
                             for (usize index = 0; index < SponzaPlaceCount; ++index) {
                                 CheckSponzaPiece(world, index, isTemporary);
                             }

                             for (usize index = 0; index < SponzaViewCount; ++index) {
                                 CheckSponzaView(world, index);
                             }

                             CheckSponzaLights(world);
                             CheckSponzaExposure(world);
                             CheckSponzaReflections(world);
                             CheckSponzaSettings(world);
                         }));
}

} // namespace rocks::bake_lighting_commandlet_tests_file
