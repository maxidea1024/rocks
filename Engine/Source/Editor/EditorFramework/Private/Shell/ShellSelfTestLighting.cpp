#include "ShellSelfTestLighting.h"

#include "ShellAssets.h"
#include "ShellCapture.h"
#include "ShellExitPrompts.h"
#include "ShellLevels.h"
#include "ShellLightBake.h"
#include "ShellLightingPreferences.h"
#include "ShellLightingResults.h"
#include "ShellUnbuiltLighting.h"

#include <AssetDatabase/LogicalPath.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Platform/Clock.h>
#include <StaticLightingWorld/LevelLightingRegistry.h>
#include <StaticLightingWorld/Preview/LightmapPreview.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <World/Actor.generated.h>
#include <World/Editor/EditorSpriteIds.h>
#include <World/LightBake/LightBakeImportanceVolume.generated.h>
#include <World/LightBake/LightBakeImportanceVolume.h>
#include <World/Lights/LightComponent.generated.h>
#include <World/Lights/LightComponent.h>
#include <World/Lights/PointLight.generated.h>
#include <World/Lights/PointLight.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/Rendering/RenderSceneConnection.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

namespace rocks::editor {

namespace ShellSelfTestLighting_cpp {

namespace {

constexpr StringView BakeLevelPath = "/Game/SelfTest/LightingBuild";
constexpr StringView OtherLevelPath = "/Game/SelfTest/LightingBuildOther";
// 라이트맵 UV가 겹치지 않는 도형이다.
constexpr StringView FloorPath = "/Engine/BasicShapes/Plane";
constexpr Vec3d LightLocation{0.0, 0.0, 200.0};
// 바닥과 광원을 덮는 중요도 볼륨의 배율이다(없으면 IGN006 경고가 남는다).
constexpr Vec3d ImportanceScale{4.0, 4.0, 4.0};
// 짧게 끝나도록 texel과 표본을 줄인다.
constexpr int32 FloorLightmapResolution = 8;
constexpr int32 GiSamples = 1;
// 다시 굽기 전에 바꾸는 광원의 세기다(놓을 때는 기본값이다).
constexpr float RebakeIntensity = 1234.0f;
// 굽는 동안 바꾸는 세기다. 저마다 다른 장면이 된다.
constexpr float FollowedIntensity = 2345.0f;
constexpr float BlockedIntensity = 3456.0f;
constexpr float LastIntensity = 4567.0f;
constexpr StringView LightIntensityField = "intensity";
// 바닥과 광원이다.
constexpr usize UnbuiltObjects = 2;
// 다시 구워야 한다는 viewport 안내 캡처다.
constexpr StringView UnbuiltCaptureFileName = "LightingUnbuilt.ppm";
// 서로 겹치는 Stationary 광원이다. 정적 그림자 채널이 넷이라 하나는 받지 못한다. X가 광원 색을
// 띠지 않는지 보도록 파란색으로 놓는다(RocksStrata 45.9절).
constexpr usize OverlappingLights = 5;
constexpr usize LightsWithoutChannel = 1;
// 아이콘을 알아볼 만큼 처음 카메라 가까이에 놓는다.
constexpr double OverlappingLightSpacing = 60.0;
constexpr double OverlappingLightDepth = 600.0;
constexpr double OverlappingLightHeight = 400.0;
constexpr Color OverlappingLightColor{0, 0, 255, 255};
constexpr StringView NoShadowChannelCaptureFileName = "LightNoShadowChannel.ppm";
// 끝나지 않을 때의 실패 판정만이다. 판정은 상태로 한다.
constexpr double WaitSeconds = 120.0;

// done이 참이 될 때까지 셸 프레임을 돌린다.
template <class Fn>
bool StepUntil(ui::UiWindowSet& windows, Fn&& done) noexcept {
    const uint64 frequency = platform::MonotonicTickFrequency();
    const uint64 start = platform::MonotonicTicks();
    while (!done()) {
        const double elapsed = static_cast<double>(platform::MonotonicTicks() - start) /
                               static_cast<double>(frequency);
        if (elapsed > WaitSeconds || !windows.Step()) {
            return false;
        }
    }

    return true;
}

bool HasEntry(MenuRegistry& menus, Allocator& allocator, StringView menu,
              StringView entry) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    if (!menus.Outline(menu, outline)) {
        return false;
    }

    for (const MenuOutlineItem& item : outline) {
        if (item.kind == MenuOutlineKind::Entry && item.name == entry) {
            return true;
        }
    }

    return false;
}

bool PlaceScene(Allocator& allocator, World& world, AssetId floorMesh) noexcept {
    const auto edited = world.WithWorldSettings<WorldSettings>(
        [](WorldSettings& settings) noexcept { settings.lightBakeSettings.giSamples = GiSamples; });
    // 레벨을 주지 않으면 저장하지 않는 persistent level에 놓인다.
    const ObjectHandle level = world.MainLevel();
    auto floor = world.SpawnActor<StaticMeshActor>(SpawnParams::At(Transform(), level));
    auto light = world.SpawnActor<PointLight>(
        SpawnParams::At(Transform(Quatd(), LightLocation, Vec3d::One()), level));
    auto importance = world.SpawnActor<LightBakeImportanceVolume>(
        SpawnParams::At(Transform(Quatd(), Vec3d(), ImportanceScale), level));
    if (!edited || !floor || !light || !importance) {
        return false;
    }

    ObjectHandle meshPart{};
    ObjectHandle lightPart{};
    (void)world.With<Actor>(floor.Value(),
                            [&](Actor& actor) noexcept { meshPart = actor.RootComponent(); });
    (void)world.With<Actor>(light.Value(),
                            [&](Actor& actor) noexcept { lightPart = actor.RootComponent(); });
    auto meshed =
        world.With<StaticMeshComponent>(meshPart, [&](StaticMeshComponent& component) noexcept {
            SoftObjectRef<StaticMesh> mesh(allocator);
            return mesh.TryAssign(floorMesh, "").IsOk() && component.SetStaticMesh(mesh).IsOk() &&
                   component.SetOverriddenLightMapRes(FloorLightmapResolution).IsOk();
        });
    auto fixed = world.With<SceneComponent>(lightPart, [](SceneComponent& component) noexcept {
        component.SetMobility(ComponentMobility::Static);
    });
    return meshed && meshed.Value() && fixed && world.Settle();
}

// 겹치는 Stationary 광원을 화면 가로로 한 줄 놓는다.
bool PlaceOverlappingLights(World& world) noexcept {
    const ObjectHandle level = world.MainLevel();
    for (usize index = 0; index < OverlappingLights; ++index) {
        const double column =
            static_cast<double>(index) - static_cast<double>(OverlappingLights - 1) * 0.5;
        const Vec3d location{column * OverlappingLightSpacing, OverlappingLightDepth,
                             OverlappingLightHeight};
        auto light = world.SpawnActor<PointLight>(
            SpawnParams::At(Transform(Quatd(), location, Vec3d::One()), level));
        if (!light) {
            return false;
        }

        ObjectHandle part{};
        (void)world.With<Actor>(light.Value(),
                                [&](Actor& actor) noexcept { part = actor.RootComponent(); });
        auto colored = world.With<LightComponent>(part, [](LightComponent& component) noexcept {
            component.SetMobility(ComponentMobility::Stationary);
            return component.SetLightColor(OverlappingLightColor).IsOk();
        });
        if (!colored || !colored.Value()) {
            return false;
        }
    }

    return world.Settle().IsOk();
}

// 그림자 채널이 없다고 표시한 광원의 수다.
usize CountLightsWithoutChannel(World& world) noexcept {
    usize count = 0;
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        ObjectHandle part{};
        (void)world.With<Actor>(actor,
                                [&](Actor& value) noexcept { part = value.RootComponent(); });
        (void)world.With<LightComponent>(part, [&](LightComponent& light) noexcept {
            count += light.IsEditorShadowChannelMissing() ? 1 : 0;
        });
    });
    return count;
}

// 놓은 점광원의 세기를 편집 명령으로 바꾼다. 바닥과 광원이 모두 다시 구워야 하는 것이 된다. 다시
// 구울 수는 문서의 판이 바뀔 때 다시 세므로(Docs/Design/Ignis 14.16.7절) World의 값을 바로 바꾸면
// 표시가 따라오지 않는다.
bool ChangeLight(Allocator& allocator, EditorLevelSession& session, float intensity) noexcept {
    World* world = session.GetWorld();
    const WorldDocument* document = session.Document();
    if (world == nullptr || document == nullptr) {
        return false;
    }

    ObjectHandle light{};
    world->ForEachActor([&](ObjectHandle actor) noexcept {
        if (world->Resolve<PointLight>(actor)) {
            (void)world->With<Actor>(actor,
                                     [&](Actor& value) noexcept { light = value.RootComponent(); });
        }
    });

    PropertyPathBuffer path;
    if (light.IsNull() ||
        !ParsePropertyPath(world->Objects(), world->Access(), light, LightIntensityField, path)) {
        return false;
    }

    FieldValue value(allocator);
    value.kind = ValueKind::Float32;
    value.float32 = intensity;
    const ObjectHandle targets[] = {light};
    return session.Commands()
               .SetProperty({.document = document->Id(), .expectedRevision = document->Revision()},
                            targets, path.View(), value)
               .IsSuccess() &&
           world->Settle();
}

// 마지막 편집을 되돌리거나 다시 한다.
bool StepHistory(EditorLevelSession& session, bool isUndo) noexcept {
    const WorldDocument* document = session.Document();
    if (document == nullptr) {
        return false;
    }

    const CommandHeader header{.document = document->Id(),
                               .expectedRevision = document->Revision()};
    EditCommands& commands = session.Commands();
    return (isUndo ? commands.Undo(header) : commands.Redo(header)).IsSuccess();
}

// 화면이 쓰는 구운 조명이다: 올린 자료의 게시와, 기다리는 자료가 없는지다.
struct ShownLighting {
    Guid publishId;
    AssetId data;
    bool isSettled = false;
};

ShownLighting ShownLightingOf(World* world) noexcept {
    ShownLighting shown;
    auto* registry = world != nullptr ? world->GetSubsystem<LevelLightingRegistry>() : nullptr;
    if (registry == nullptr) {
        return shown;
    }

    const LevelLightingRegistryStats stats = registry->Stats();
    const auto data = world->GetLevelLightingData(world->MainLevel());
    shown.publishId = registry->RegisteredPublishId(world->MainLevel());
    shown.data = data ? data.Value() : AssetId{};
    shown.isSettled = stats.registered == 1 && stats.pending == 0 && stats.outdated == 0;
    return shown;
}

bool SetBackend(World& world, LightBakeBackend backend) noexcept {
    return world
        .WithWorldSettings<WorldSettings>([backend](WorldSettings& settings) noexcept {
            settings.lightBakeSettings.backend = backend;
        })
        .IsOk();
}

// 굽는 동안 고친 것을 굽기가 따라가는지다(Docs/Design/Ignis 14.20.9절). 고친 것은 다음 Tick이
// Update보다 먼저 알리므로, 계산이 그사이 끝났어도 앞의 장면으로 저장하지 않는다. 끝나면 광원의
// 세기는 LastIntensity다. expect(조건, 이름)은 조건을 돌려주고, 거짓이면 이름을 남긴다. 처음 틀린
// 곳에서 그만두며, 그때 굽기는 돌고 있을 수 있다.
template <class Expect>
bool CheckFollowedEdits(Allocator& allocator, ui::UiWindowSet& windows, EditorLevelSession& session,
                        const ShellLightingParts& lighting, const Expect& expect) noexcept {
    const ShellLightBake& shell = *lighting.bake;
    const LightBakeSession& bake = shell.Session();
    World& world = *session.GetWorld();
    // 굽기가 그사이 끝나면 더 기다리지 않는다.
    const auto reaches = [&](auto&& isDone) noexcept {
        return StepUntil(windows, [&]() noexcept { return !bake.IsRunning() || isDone(); }) &&
               bake.IsRunning();
    };
    const auto isBlocked = [&]() noexcept {
        return bake.EditStatus().state == LightBakeEditState::Blocked;
    };
    if (!expect(reaches([&]() noexcept { return shell.PreviewPrioritySent() != 0; }),
                "the second lighting build sends the objects in view to the worker")) {
        return false;
    }

    const uint32 sent = shell.PreviewPrioritySent();
    if (!expect(ChangeLight(allocator, session, FollowedIntensity) && reaches([&]() noexcept {
                    return bake.EditStatus().restarts == 1 &&
                           bake.EditStatus().state == LightBakeEditState::Current;
                }),
                "changing the light restarts the running build") ||
        !expect(reaches([&]() noexcept { return shell.PreviewPrioritySent() > sent; }),
                "the restarted build sends the objects in view again")) {
        return false;
    }

    // GPU 백엔드가 없으므로 이 장면은 구울 수 없다. 설정은 명령으로 바꾸지 않아 광원이 알린다.
    if (!expect(SetBackend(world, LightBakeBackend::Gpu) &&
                    ChangeLight(allocator, session, BlockedIntensity) && reaches(isBlocked),
                "a scene that cannot be built blocks the running build") ||
        !expect(lighting.results->ProblemCount() != 0,
                "the lighting results say why the scene cannot be built")) {
        return false;
    }

    // 고쳤지만 여전히 구울 수 없으면 다시 읽고도 그대로다. 같은 까닭이라 목록도 그대로다. 막힌
    // 동안에는 고치지 않아도 되풀이해 읽을 수 있어, 고친 것 때문에 읽었는지는 가리지 않는다.
    const uint64 shown = lighting.results->Version();
    const uint32 blocks = bake.EditStatus().blocks;
    if (!expect(ChangeLight(allocator, session, FollowedIntensity) &&
                    reaches([&]() noexcept { return bake.EditStatus().blocks > blocks; }) &&
                    isBlocked(),
                "the scene still cannot be built after it is read again") ||
        !expect(lighting.results->Version() == shown,
                "the same reason leaves the lighting results alone")) {
        return false;
    }

    if (!expect(SetBackend(world, LightBakeBackend::Auto) &&
                    ChangeLight(allocator, session, LastIntensity) &&
                    reaches([&]() noexcept { return !isBlocked(); }),
                "a scene that can be built again continues the build") ||
        !expect(lighting.results->Count() == 0, "the reason is gone from the lighting results")) {
        return false;
    }

    return expect(StepUntil(windows, [&]() noexcept { return !bake.IsRunning(); }),
                  "the second lighting build ends") &&
           expect(bake.Outcome().result == LightBakeResult::Succeeded,
                  "the second lighting build succeeds") &&
           expect(bake.Outcome().restarts == 2, "the second lighting build restarted twice");
}

// 굽는 중의 미리보기가 설정을 따르는지다. 방금 시작한 굽기에서 부른다. worker가 뜨기 전이라 굽기는
// 이 안에서 끝나지 않는다. 고친 것을 따라가지 않는 굽기여야 한다. 따라가면 미리보기가 뒤에 생긴다.
bool PreviewFollowsSettings(ShellLightBake& bake, ShellLightingPreferences& preferences,
                            World& world) noexcept {
    auto* registry = world.GetSubsystem<LevelLightingRegistry>();
    const auto isHidden = [&](bool expected) noexcept {
        // 바뀐 설정은 다음 Update가 옮긴다.
        bake.Tick();
        bake.Tick();
        const LightmapPreview* preview = registry->Preview();
        return preview != nullptr && preview->IsHidden() == expected;
    };
    bool isFollowing = registry != nullptr && isHidden(false);
    preferences.SetShowsPreview(false);
    isFollowing = isFollowing && isHidden(true);
    preferences.SetShowsPreview(true);
    return isFollowing && isHidden(false);
}

} // namespace

} // namespace ShellSelfTestLighting_cpp

bool RunLightingSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                         ShellLevels& levels, ShellExitPrompts& exits,
                         const ShellLightingParts& lighting) noexcept {
    using namespace ShellSelfTestLighting_cpp;
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Shell lighting check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };

    ShellLightBake& bake = *lighting.bake;
    MenuRegistry& menus = *lighting.menus;
    expect(HasEntry(menus, allocator, ShellBuildMenuName, ShellBuildLightingEntry) &&
               HasEntry(menus, allocator, ShellBuildMenuName, ShellLightingQualityEntry) &&
               HasEntry(menus, allocator, ShellBuildMenuName, ShellPreviewLightingEntry) &&
               HasEntry(menus, allocator, ShellBuildMenuName, ShellFollowEditsEntry) &&
               HasEntry(menus, allocator, ShellBuildMenuName, ShellLightingBarsEntry) &&
               HasEntry(menus, allocator, ShellBuildMenuName, ShellCancelLightingEntry),
           "the Build menu has the lighting entries");
    expect(bake.OffReason() == LightBakeOffReason::NoLevel,
           "Build Lighting is disabled without a level");

    EditorLevelSession& session = levels.Session();
    auto path = ParseLogicalPath(allocator, FloorPath);
    auto floor = path ? assets.Session().Service().Index().FindByPath(path.Value())
                      : Result<const AssetIndexEntry*>::Failure(path.Error());
    // 레벨을 만들면 색인이 바뀌어 찾은 항목이 사라진다.
    const AssetId floorMesh = floor ? floor.Value()->id : AssetId{};
    AssetOperationReport report(allocator);
    AssetOperationReport other(allocator);
    if (!expect(!floorMesh.IsNull() && assets.Session().CreateLevel(OtherLevelPath, other).IsOk() &&
                    assets.Session().CreateLevel(BakeLevelPath, report).IsOk() &&
                    session.Open(report.id).IsOk() &&
                    PlaceScene(allocator, *session.GetWorld(), floorMesh),
                "the lighting self-test level is made and opened")) {
        return false;
    }

    // 도형을 읽고 다 셀 때까지 돈다.
    expect(StepUntil(windows,
                     [&]() noexcept { return lighting.unbuilt->UnbuiltCount() == UnbuiltObjects; }),
           "the floor and the light need lighting to be rebuilt");
    {
        ui::UiWindow* primary = windows.Primary();
        ShellImage image(allocator);
        expect(primary != nullptr && CaptureShellWindow(windows, *primary, image) &&
                   WriteShellCapture(allocator, image, UnbuiltCaptureFileName),
               "the lighting needs to be rebuilt notice is captured");
    }

    if (expect(bake.OffReason() == LightBakeOffReason::None,
               "Build Lighting is enabled with an open level")) {
        lighting.preferences->SetFollowsEdits(false);
        bake.Build();
    }

    if (expect(bake.IsBuilding(), "the lighting build starts")) {
        auto opened = levels.OpenLevel(other.id);
        expect(!opened && opened.Error() == ErrorCode::Busy && session.LevelId() == report.id,
               "another level cannot be opened while lighting is being built");
        expect(!exits.RequestExit(), "the editor does not close while lighting is being built");
        expect(PreviewFollowsSettings(bake, *lighting.preferences, *session.GetWorld()),
               "the preview of the lighting build follows the settings");
        expect(bake.PreviewPriority().Size() == 1, "the floor in view is built first");
        bool isFollowing = bake.Session().EditStatus().state != LightBakeEditState::Off;
        expect(StepUntil(windows,
                         [&]() noexcept {
                             isFollowing = isFollowing || bake.Session().EditStatus().state !=
                                                              LightBakeEditState::Off;
                             return !bake.IsBuilding();
                         }),
               "the lighting build ends");
        expect(!isFollowing && bake.Session().Outcome().restarts == 0,
               "the first lighting build does not follow edits");
    }

    lighting.preferences->SetFollowsEdits(true);
    expect(lighting.results->ProblemCount() == 0, "the lighting build has no problems");
    for (usize index = 0; index < lighting.results->Count(); ++index) {
        const MessageLogMessageView message = lighting.results->At(index);
        Log::Info(LogEditorFramework, "Lighting result: {Code} {Location}: {Text}", message.code,
                  message.location.path, message.text);
    }

    expect(StepUntil(windows, [&]() noexcept { return lighting.unbuilt->UnbuiltCount() == 0; }),
           "nothing needs lighting to be rebuilt after the build");
    World* world = session.GetWorld();
    const ShownLighting first = ShownLightingOf(world);
    expect(!first.data.IsNull() && first.isSettled && !(first.publishId == Guid{}),
           "the level has its built lighting");

    // 다시 구우면 같은 id의 새 판이 올라온다(Docs/Design/Ignis 14.16.3절). 렌더 캐시와 등록부가 옛
    // 판을 쥔 채다.
    const auto showsUnbuilt = [&](usize count) noexcept {
        return StepUntil(windows,
                         [&]() noexcept { return lighting.unbuilt->UnbuiltCount() == count; });
    };
    if (expect(ChangeLight(allocator, session, RebakeIntensity) && showsUnbuilt(UnbuiltObjects),
               "changing the light needs lighting to be rebuilt")) {
        expect(StepHistory(session, true) && showsUnbuilt(0),
               "undoing the change of the light needs no lighting to be rebuilt");
        expect(StepHistory(session, false) && showsUnbuilt(UnbuiltObjects),
               "redoing the change of the light needs lighting to be rebuilt");
        bake.Build();
        expect(bake.IsBuilding(), "the second lighting build starts");
        if (CheckFollowedEdits(allocator, windows, session, lighting, expect)) {
            expect(bake.PreviewPriority().Size() == 1, "the rebuilt floor in view is built first");
            expect(StepUntil(windows,
                             [&]() noexcept { return lighting.unbuilt->UnbuiltCount() == 0; }),
                   "nothing needs lighting to be rebuilt after the second build");
            const ShownLighting second = ShownLightingOf(world);
            expect(second.data == first.data && second.isSettled &&
                       !(second.publishId == first.publishId),
                   "the second build replaces the lighting that is shown");
        } else {
            // 뒤의 검사가 도는 굽기에 막히지 않게 한다.
            (void)SetBackend(*world, LightBakeBackend::Auto);
            bake.Cancel();
            (void)StepUntil(windows, [&]() noexcept { return !bake.IsBuilding(); });
        }
    }

    // 바꾼 아이콘의 그림까지 준비된 뒤에 찍는다.
    if (expect(world != nullptr && PlaceOverlappingLights(*world),
               "the overlapping stationary lights are placed")) {
        const auto* scene = world->GetSubsystem<RenderSceneSubsystem>();
        expect(scene != nullptr && StepUntil(windows,
                                             [&]() noexcept {
                                                 return CountLightsWithoutChannel(*world) ==
                                                            LightsWithoutChannel &&
                                                        !scene->IsWaitingForVisualizerTextures();
                                             }),
               "one overlapping light is marked as having no shadow channel");
        TextureRenderInfo picture;
        expect(
            scene != nullptr && scene->Connection() != nullptr &&
                scene->Connection()->FindTexture(editor_sprites::LightNoShadowChannel, picture) &&
                picture.state == TextureRenderState::Ready,
            "the icon of a light without a shadow channel is loaded");
        ui::UiWindow* primary = windows.Primary();
        ShellImage image(allocator);
        expect(primary != nullptr && CaptureShellWindow(windows, *primary, image) &&
                   WriteShellCapture(allocator, image, NoShadowChannelCaptureFileName),
               "the light without a shadow channel is captured");
    }

    expect(session.Close(true).IsOk(), "the lighting self-test level closes");
    (void)DrawShellFrames(windows);
    return passed;
}

} // namespace rocks::editor
