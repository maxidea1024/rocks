#include "ShellSelfTestNavigation.h"

#include "ShellAssets.h"
#include "ShellCapture.h"
#include "ShellLevels.h"
#include "ShellNavigationBuild.h"
#include "ShellNavigationPreferences.h"

#include <AssetDatabase/LogicalPath.h>
#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Menus/MenuRegistry.h>
#include <EditorFramework/Shell/ShellMenuNames.h>
#include <Object/TypeRegistry.h>
#include <Platform/Clock.h>
#include <UiWindowHost/Window/UiWindowSet.h>
#include <World/Actor.generated.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::editor {

namespace ShellSelfTestNavigation_cpp {

namespace {

constexpr StringView NavigationLevelPath = "/Game/SelfTest/NavigationBuild";
constexpr StringView OtherLevelPath = "/Game/SelfTest/NavigationBuildOther";
// 한 변이 100 cm인 상자다.
constexpr StringView FloorPath = "/Engine/BasicShapes/Cube";
// 셸은 Navigation 모듈에 기대지 않으므로 이름으로 찾는다.
constexpr StringView BoundsVolumeType = "NavMeshBoundsVolume";
// 바닥은 x와 y가 [−1000, 1000]이고 윗면이 z 50이다. 옮기면 x가 [−400, 1600]이다.
constexpr Vec3d FloorScale{20.0, 20.0, 1.0};
constexpr Vec3d MovedFloor{600.0, 0.0, 0.0};
// 경계 volume(한 변 200 cm)은 두 자리의 바닥을 모두 덮는다.
constexpr Vec3d VolumeScale{20.0, 12.0, 4.0};
// 바닥을 옮기기 전에만, 옮긴 뒤에만, 늘 걸을 수 있는 자리다.
constexpr Vec3d OnlyBefore{-800.0, 0.0, 50.0};
constexpr Vec3d OnlyAfter{1400.0, 0.0, 50.0};
constexpr Vec3d Always{200.0, 0.0, 50.0};
constexpr Vec3d ProjectExtent{50.0, 50.0, 100.0};
// 다시 지으라는 viewport 안내 캡처다.
constexpr StringView UnbuiltCaptureFileName = "NavigationUnbuilt.ppm";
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

bool HasEntry(MenuRegistry& menus, Allocator& allocator, StringView entry) noexcept {
    Array<MenuOutlineItem> outline(allocator);
    if (!menus.Outline(ShellBuildMenuName, outline)) {
        return false;
    }

    for (const MenuOutlineItem& item : outline) {
        if (item.kind == MenuOutlineKind::Entry && item.name == entry) {
            return true;
        }
    }

    return false;
}

// 바닥과 경계 volume을 놓고 바닥 Actor를 돌려준다. 실패하면 null이다.
ObjectHandle PlaceScene(Allocator& allocator, EditorLevelSession& session,
                        AssetId floorMesh) noexcept {
    World& world = *session.GetWorld();
    auto volumeType = session.Types()->AcquireByToolName(
        Span<const char>(BoundsVolumeType.Data(), BoundsVolumeType.ByteCount()));
    if (!volumeType) {
        return {};
    }

    // 레벨을 주지 않으면 저장하지 않는 persistent level에 놓인다.
    const ObjectHandle level = world.MainLevel();
    auto floor = world.SpawnActor<StaticMeshActor>(
        SpawnParams::At(Transform(Quatd(), Vec3d(), FloorScale), level));
    auto volume =
        world.SpawnActor(volumeType.Value().Schema().id,
                         SpawnParams::At(Transform(Quatd(), Vec3d(), VolumeScale), level));
    if (!floor || !volume) {
        return {};
    }

    ObjectHandle meshPart{};
    (void)world.With<Actor>(floor.Value(),
                            [&](Actor& actor) noexcept { meshPart = actor.RootComponent(); });
    auto meshed =
        world.With<StaticMeshComponent>(meshPart, [&](StaticMeshComponent& component) noexcept {
            SoftObjectRef<StaticMesh> mesh(allocator);
            return mesh.TryAssign(floorMesh, "").IsOk() && component.SetStaticMesh(mesh).IsOk();
        });
    return meshed && meshed.Value() && world.Settle() ? floor.Value() : ObjectHandle{};
}

bool MoveFloor(World& world, ObjectHandle floor) noexcept {
    auto moved = world.With<Actor>(
        floor, [](Actor& actor) noexcept { return actor.SetActorLocation(MovedFloor).IsOk(); });
    return moved && moved.Value() && world.Settle();
}

bool IsWalkable(const EditorLevelSession& session, const Vec3d& point) noexcept {
    World* world = session.GetWorld();
    NavigationSystem* navigation = world == nullptr ? nullptr : world->GetNavigationSystem();
    return navigation != nullptr && navigation->ProjectPoint(point, ProjectExtent).IsOk();
}

bool IsUpToDate(const EditorLevelSession& session) noexcept {
    World* world = session.GetWorld();
    const NavigationSystem* navigation = world == nullptr ? nullptr : world->GetNavigationSystem();
    return navigation != nullptr && !navigation->BuildStatus().IsOutdated();
}

} // namespace

} // namespace ShellSelfTestNavigation_cpp

bool RunNavigationSelfTest(Allocator& allocator, ui::UiWindowSet& windows, ShellAssets& assets,
                           ShellLevels& levels, const ShellNavigationParts& navigation) noexcept {
    using namespace ShellSelfTestNavigation_cpp;
    bool passed = true;
    const auto expect = [&passed](bool condition, StringView what) noexcept {
        if (!condition) {
            Log::Error(LogEditorFramework, "Shell navigation check failed: {Check}", what);
            passed = false;
        }

        return condition;
    };

    ShellNavigationBuild& build = *navigation.build;
    ShellNavigationPreferences& preferences = *navigation.preferences;
    MenuRegistry& menus = *navigation.menus;
    expect(HasEntry(menus, allocator, ShellBuildPathsEntry) &&
               HasEntry(menus, allocator, ShellCancelNavigationEntry) &&
               HasEntry(menus, allocator, ShellUpdateNavigationEntry),
           "the Build menu has the navigation entries");
    expect(build.OffReason() == NavigationBuildOffReason::NoLevel,
           "Build Paths is disabled without a level");

    EditorLevelSession& session = levels.Session();
    auto path = ParseLogicalPath(allocator, FloorPath);
    auto floorEntry = path ? assets.Session().Service().Index().FindByPath(path.Value())
                           : Result<const AssetIndexEntry*>::Failure(path.Error());
    // 레벨을 만들면 색인이 바뀌어 찾은 항목이 사라진다.
    const AssetId floorMesh = floorEntry ? floorEntry.Value()->id : AssetId{};
    AssetOperationReport report(allocator);
    AssetOperationReport other(allocator);
    if (!expect(!floorMesh.IsNull() && assets.Session().CreateLevel(OtherLevelPath, other).IsOk() &&
                    assets.Session().CreateLevel(NavigationLevelPath, report).IsOk() &&
                    session.Open(report.id).IsOk(),
                "the navigation self-test level is made and opened")) {
        return false;
    }

    const bool updatedAutomatically = preferences.UpdatesAutomatically();
    preferences.SetUpdatesAutomatically(true);
    const ObjectHandle floor = PlaceScene(allocator, session, floorMesh);
    expect(!floor.IsNull(), "the floor and the navmesh bounds volume are placed");
    // 바닥의 충돌 형상이 온 뒤 저절로 지어진다.
    expect(StepUntil(
               windows,
               [&]() noexcept { return IsWalkable(session, OnlyBefore) && IsUpToDate(session); }),
           "the navmesh is built where the level changes");
    expect(IsWalkable(session, Always) && !IsWalkable(session, OnlyAfter),
           "the navmesh covers the floor only");
    expect(!build.NeedsRebuild(), "nothing asks for a rebuild while the navmesh follows the level");
    expect(!session.IsDirty(), "following the level does not mark it as changed");

    preferences.SetUpdatesAutomatically(false);
    expect(DrawShellFrames(windows) && MoveFloor(*session.GetWorld(), floor) &&
               StepUntil(windows, [&]() noexcept { return build.NeedsRebuild(); }),
           "moving the floor asks for a rebuild when the automatic update is off");
    expect(IsWalkable(session, OnlyBefore), "the navmesh stays as it was until it is rebuilt");
    {
        ui::UiWindow* primary = windows.Primary();
        ShellImage image(allocator);
        expect(primary != nullptr && CaptureShellWindow(windows, *primary, image) &&
                   WriteShellCapture(allocator, image, UnbuiltCaptureFileName),
               "the navmesh needs to be rebuilt notice is captured");
    }

    expect(build.OffReason() == NavigationBuildOffReason::None,
           "Build Paths is enabled with an open level");
    build.Build();
    expect(build.IsBuilding(), "Build Paths starts");
    expect(StepUntil(windows, [&]() noexcept { return !build.IsBuilding(); }), "Build Paths ends");
    expect(IsWalkable(session, OnlyAfter) && IsWalkable(session, Always) &&
               !IsWalkable(session, OnlyBefore),
           "Build Paths builds the navmesh at the new place of the floor");
    expect(IsUpToDate(session) && !build.NeedsRebuild(),
           "nothing asks for a rebuild after Build Paths");
    expect(session.IsDirty(), "Build Paths marks the level as changed");

    expect(session.Save().IsOk() && !session.IsDirty() && !session.IsNavigationSavedOutdated(),
           "the level is saved with its navmesh");
    // 자동 갱신이 꺼져 있으므로 다시 연 레벨의 navmesh는 저장한 것이다.
    if (expect(session.Open(other.id).IsOk() && DrawShellFrames(windows) &&
                   session.Open(report.id).IsOk(),
               "the saved level opens again")) {
        expect(StepUntil(windows, [&]() noexcept { return IsUpToDate(session); }),
               "the saved navmesh is up to date");
        expect(IsWalkable(session, OnlyAfter) && !IsWalkable(session, OnlyBefore),
               "the saved navmesh is used without building it");
        expect(!build.NeedsRebuild() && !session.IsDirty(),
               "opening the level neither changes it nor asks for a rebuild");
    }

    preferences.SetUpdatesAutomatically(updatedAutomatically);
    expect(session.Close(true).IsOk(), "the navigation self-test level closes");
    (void)DrawShellFrames(windows);
    return passed;
}

} // namespace rocks::editor
