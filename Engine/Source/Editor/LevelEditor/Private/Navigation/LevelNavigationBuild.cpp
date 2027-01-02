// 레벨 하나의 navmesh 짓기(Docs/Design/Navigation 14.12절).
#include "LevelNavigationBuild.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/EditorWorldServices.h>
#include <EditorFramework/Rendering/ShellSceneRendering.h>
#include <EditorFramework/Shell/ShellCommandletContext.h>
#include <EditorFramework/Shell/ShellCommandletLevel.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Platform/Clock.h>
#include <Platform/Thread.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Navigation/NavigationSystem.h>
#include <World/World.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::editor {

namespace {

constexpr uint32 NoTimeLimit = NumericLimits<uint32>::Max();
// 적는 메시의 상한이다. 나머지는 수만 적는다.
constexpr uint32 MaxReportedMeshes = 20;
// 짓기가 끝나지 않을 때 다시 해 보는 횟수다. 한 번이 끝까지 짓고, 그사이 미룬 편집이 있으면 더
// 돈다.
constexpr uint32 MaxBuildRounds = 16;
constexpr uint32 IdleSleepMilliseconds = 1;

// 메시를 읽지 못한 정적 메시다. navmesh에 형상을 내지 않는 컴포넌트는 보지 않는다.
bool LacksMesh(const StaticMeshComponent& component) noexcept {
    return component.IsRegistered() && component.IsNavigationRelevant() &&
           !component.GetStaticMesh().IsNull() && !component.HasLoadedMeshInfo();
}

} // namespace

template <typename... Args>
LevelNavigationBuild::Outcome LevelNavigationBuild::Fail(StringView format,
                                                         const Args&... args) noexcept {
    auto printed = context_.Print(CommandletStream::Error, format, command_, args...);
    return printed ? Outcome::Success(LevelNavigationOutcome::Failed)
                   : Outcome::Failure(printed.Error());
}

Result<bool> LevelNavigationBuild::Open(StringView path) noexcept {
    // 지난 레벨에서 저장하지 않은 것은 버린다. 남아 있으면 다음 레벨을 열 수 없다.
    if (auto closed = context_.levels.Close(true); !closed) {
        auto failed = Fail("{}: the level before {} could not be closed ({})\n", path,
                           ErrorCodeName(closed.Error()));
        return failed ? Result<bool>::Success(false) : Result<bool>::Failure(failed.Error());
    }

    return OpenCommandletLevel(context_, command_, path);
}

Result<LevelNavigationOutcome> LevelNavigationBuild::Check(StringView path) noexcept {
    auto opened = Open(path);
    if (!opened) {
        return Outcome::Failure(opened.Error());
    }

    if (!opened.Value()) {
        return Outcome::Success(LevelNavigationOutcome::Failed);
    }

    const NavigationSystem* navigation = context_.levels.GetWorld()->GetNavigationSystem();
    if (navigation == nullptr || !navigation->HasNavigation()) {
        return Outcome::Success(LevelNavigationOutcome::Skipped);
    }

    return Outcome::Success(navigation->BuildStatus().NeedsFullBuild()
                                ? LevelNavigationOutcome::Outdated
                                : LevelNavigationOutcome::Current);
}

Result<LevelNavigationOutcome> LevelNavigationBuild::Build(StringView path) noexcept {
    auto opened = Open(path);
    if (!opened) {
        return Outcome::Failure(opened.Error());
    }

    if (!opened.Value()) {
        return Outcome::Success(LevelNavigationOutcome::Failed);
    }

    World& world = *context_.levels.GetWorld();
    NavigationSystem* navigation = world.GetNavigationSystem();
    if (navigation == nullptr || !navigation->HasNavigation()) {
        return Outcome::Success(LevelNavigationOutcome::Skipped);
    }

    auto nothing = HasNothingToBuild(*navigation);
    if (!nothing) {
        return Outcome::Failure(nothing.Error());
    }

    if (nothing.Value()) {
        return Outcome::Success(LevelNavigationOutcome::Skipped);
    }

    if (context_.levels.IsReadOnly()) {
        return Fail("{}: the level {} is read-only\n", path);
    }

    if (!WaitForGeometry(world, *navigation)) {
        return Fail("{}: the meshes of {} did not finish loading; the level was not saved\n", path);
    }

    auto unread = ReportUnreadMeshes(world, path);
    if (!unread) {
        return Outcome::Failure(unread.Error());
    }

    if (unread.Value() != 0) {
        return Fail("{}: {} meshes of {} could not be read; the level was not saved\n",
                    unread.Value(), path);
    }

    if (auto requested = navigation->RequestBuild(); !requested) {
        return Fail("{}: the navigation of {} could not be built ({})\n", path,
                    ErrorCodeName(requested.Error()));
    }

    for (uint32 round = 0; round < MaxBuildRounds; ++round) {
        if (navigation->FinishBuild(NoTimeLimit) && !navigation->BuildStatus().building) {
            break;
        }

        context_.levels.UpdateWorldFrame(0.0);
        context_.worldServices.Tick();
    }

    const NavigationBuildStatus status = navigation->BuildStatus();
    if (status.building || status.IsOutdated()) {
        return Fail("{}: the navigation of {} was not finished ({} tiles left); see the log, the "
                    "level was not saved\n",
                    path, status.remainingTiles);
    }

    // navmesh는 편집 기록에 없으므로 레벨이 바뀐 것을 따로 적는다.
    if (!context_.levels.NoteNavigationRebuilt()) {
        return Fail("{}: the level {} is busy and was not saved\n", path);
    }

    auto saved = SaveCommandletLevel(context_, command_, path);
    if (!saved) {
        return Outcome::Failure(saved.Error());
    }

    if (!saved.Value()) {
        return Outcome::Success(LevelNavigationOutcome::Failed);
    }

    if (context_.levels.IsNavigationSavedOutdated()) {
        return Fail("{}: {} was saved, but its navigation is older than the level\n", path);
    }

    return Outcome::Success(LevelNavigationOutcome::Built);
}

Result<bool> LevelNavigationBuild::HasNothingToBuild(NavigationSystem& navigation) noexcept {
    if (navigation.BuildStatus().NeedsFullBuild()) {
        return Result<bool>::Success(false);
    }

    // 경계 volume이 없으면 빈 데이터가 나온다.
    Array<uint8> bytes(context_.allocator);
    const auto exported = navigation.ExportLevelData(context_.levels.Level(), {}, bytes);
    if (!exported) {
        return exported.Error() == ErrorCode::OutOfMemory ? Result<bool>::Failure(exported.Error())
                                                          : Result<bool>::Success(false);
    }

    return Result<bool>::Success(bytes.IsEmpty());
}

bool LevelNavigationBuild::WaitForGeometry(World& world,
                                           const NavigationSystem& navigation) noexcept {
    const auto* loader = world.GetSubsystem<ComponentAssetLoader>();
    uint64 settled = NumericLimits<uint64>::Max();
    uint64 changedAt = platform::MonotonicNanoseconds();
    for (;;) {
        context_.levels.UpdateWorldFrame(0.0);
        context_.worldServices.Tick();
        const bool isLoading = loader != nullptr && loader->HasPendingAssets();
        if (!isLoading && !navigation.BuildStatus().waitingForGeometry) {
            return true;
        }

        // 에셋은 장면 연결이 읽는다. 없으면 기다려도 오지 않는다.
        if (context_.scenes == nullptr) {
            return false;
        }

        context_.scenes->Advance();
        uint64 left = context_.scenes->PendingContentCount();
        if (loader != nullptr) {
            const ComponentAssetLoaderStats stats = loader->Stats();
            left += uint64{stats.pending} + stats.refreshing;
        }

        const uint64 now = platform::MonotonicNanoseconds();
        if (left != settled) {
            settled = left;
            changedAt = now;
            continue;
        }

        if (now - changedAt >= uint64{DefaultStallMilliseconds} * 1'000'000u) {
            return false;
        }

        // 쿠킹 워커를 기다리는 동안 이 스레드가 코어를 다 쓰지 않게 한다.
        platform::SleepFor(IdleSleepMilliseconds);
    }
}

Result<uint32> LevelNavigationBuild::ReportUnreadMeshes(World& world, StringView path) noexcept {
    uint32 count = 0;
    Result<void> printed = Result<void>::Success();
    auto report = [&](const StaticMeshComponent& component) noexcept {
        if (!LacksMesh(component)) {
            return;
        }

        ++count;
        if (printed && count <= MaxReportedMeshes) {
            printed =
                context_.Print(CommandletStream::Error, "{}: {}: the mesh {} could not be read\n",
                               command_, path, component.GetStaticMesh().asset);
        }
    };
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        (void)world.With<Actor>(actor, [&](const Actor& value) noexcept {
            for (const ObjectHandle component : value.Components()) {
                (void)world.With<StaticMeshComponent>(component, report);
            }
        });
    });
    return printed ? Result<uint32>::Success(count) : Result<uint32>::Failure(printed.Error());
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
