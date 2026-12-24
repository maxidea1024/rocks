#include "SourceLevelSave.h"

#include "EngineHost.h"
#include "SourceShowcase.h"
#include "SourceShowcases.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/LogicalPath.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <EditorAssetSourceHost/EditorAssetSourceProject.h>
#include <HostConfig/HostSettings.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/World.h>
#include <World/WorldClassesSettings.generated.h>
#include <World/WorldClassesSettings.h>
#include <World/WorldSettingsClassResolve.h>

// 소스 쇼케이스 장면을 레벨로 저장한다(Docs/Design/Terrain 9.7.7절).
namespace sandbox {

using namespace rocks;

namespace {

inline constexpr LogCategory LogSourceLevelSave{"Sandbox.SaveLevel"};

constexpr ContextId SaveWorldContext{0x534156454c45564cull, 1};
constexpr double SaveWorldStep = 1.0 / 60.0;
constexpr double SaveWorldMaxStep = 0.25;
constexpr uint32 SaveWorldMaxSteps = 8;

// 무엇을 못 했는지 남기고 거짓을 돌려준다.
bool FailLevelSave(StringView path, StringView what, ErrorCode error) noexcept {
    Log::Error(LogSourceLevelSave, "Level {Level} was not saved: {What} ({Error})", path, what,
               ErrorCodeName(error));
    return false;
}

// 프로젝트가 고른 WorldSettings 클래스다. 엔진 시작과 같은 규칙이다(Docs/Design/WorldSettings
// 2.6절 — 쓸 수 없는 이름을 기본 클래스로 대신하지 않는다). 못 하면 까닭을 남기고 실패한다.
Result<TypeId> ResolveSaveWorldSettings(TypeRegistry& types, config::ConfigContext& settings,
                                        StringView levelPath) noexcept {
    const auto* classes = static_cast<const WorldClassesSettings*>(
        settings.FindSettings(GeneratedType<WorldClassesSettings>::Id()));
    WorldSettingsClassFailure why{};
    auto type = ResolveWorldSettingsClass(
        types, classes == nullptr ? StringView() : classes->worldSettingsClass.View(), &why);
    if (!type) {
        (void)FailLevelSave(levelPath, StringView(WorldSettingsClassFailureReason(why)),
                            type.Error());
    }

    return type;
}

// path의 레벨을 찾고, 없으면 새로 만든다.
Result<AssetId> FindOrCreateLevel(Allocator& allocator, EditorAssetSourceProject& project,
                                  const LogicalPath& path, AssetDiagnostic& failure) noexcept {
    auto found = project.Index().FindByPath(path);
    if (found) {
        return found.Value()->type == GeneratedType<LevelAsset>::Id()
                   ? Result<AssetId>::Success(found.Value()->id)
                   : Result<AssetId>::Failure(ErrorCode::TypeMismatch);
    }

    if (found.Error() != ErrorCode::NotFound) {
        return Result<AssetId>::Failure(found.Error());
    }

    auto id = AssetId::TryNew();
    if (!id) {
        return Result<AssetId>::Failure(id.Error());
    }

    auto made =
        NewLevelAsset(allocator, project.Packages(), project.Types(), path, id.Value(), &failure);
    return made ? Result<AssetId>::Success(id.Value()) : Result<AssetId>::Failure(made.Error());
}

// 채운 World를 레벨로 저장한다. 장면은 persistent Level에 있다.
bool SaveFilledWorld(Allocator& allocator, EditorAssetSourceProject& project,
                     const AssetDatabaseLock& lock, World& world, const LogicalPath& path,
                     StringView levelPath) noexcept {
    if (auto settled = world.Settle(); !settled) {
        return FailLevelSave(levelPath, "the world did not settle", settled.Error());
    }

    AssetDiagnostic failure;
    auto level = FindOrCreateLevel(allocator, project, path, failure);
    if (!level) {
        return FailLevelSave(levelPath,
                             failure.code == AssetDiagnosticCode::None
                                 ? StringView("no level can be stored at this path")
                                 : StringView(AssetDiagnosticName(failure.code)),
                             level.Error());
    }

    auto saved = SaveLevel(allocator, project.Packages(), lock, world, world.PersistentLevel(),
                           level.Value(), &failure);
    if (!saved) {
        return FailLevelSave(levelPath,
                             failure.code == AssetDiagnosticCode::None
                                 ? StringView("the level package could not be written")
                                 : StringView(AssetDiagnosticName(failure.code)),
                             saved.Error());
    }

    Log::Info(LogSourceLevelSave,
              "Level {Level} saved: {Asset}, {Actors} actors, {Objects} objects", levelPath,
              level.Value().value, saved.Value().actors, saved.Value().objects);
    return true;
}

} // namespace

bool SaveSourceShowcaseLevel(Allocator& allocator, ModuleLoader& modules,
                             config::ConfigContext& settings, SandboxShowcase showcase,
                             StringView projectDirectory, StringView levelPath) noexcept {
    auto path = ParseLogicalPath(allocator, levelPath);
    if (!path) {
        return FailLevelSave(levelPath, "this is not a logical path", path.Error());
    }

    EditorAssetSourceProject project;
    if (auto opened = project.Open(modules, projectDirectory); !opened) {
        return FailLevelSave(levelPath, "the project did not open", opened.Error());
    }

    // 연 뒤 잠그기 전에 다른 도구가 그 레벨을 썼으면 저장이 ExternalModification으로 거부한다.
    AssetDatabaseLock lock;
    if (auto held = lock.Acquire(project.Layout(), 0); !held) {
        return FailLevelSave(levelPath, "the asset database lock is not free", held.Error());
    }

    // 화면을 남기지 않는 실행이다.
    auto made = CreateSourceShowcase(allocator, showcase, project.Packages(), nullptr);
    if (!made) {
        return FailLevelSave(levelPath, "the showcase could not be created", made.Error());
    }

    auto worldSettings = ResolveSaveWorldSettings(project.Types(), settings, levelPath);
    if (!worldSettings) {
        return false;
    }

    const WorldSubsystemType subsystems[] = {PhysicsWorldSubsystem::Type(),
                                             TerrainWorldSubsystem::Type()};
    WorldDesc desc;
    desc.name = levelPath;
    desc.kind = WorldKind::Editor;
    desc.context = SaveWorldContext;
    desc.timeStep = {SaveWorldStep, SaveWorldMaxStep, SaveWorldMaxSteps};
    desc.objects.names = &project.Names();
    desc.subsystems = Span<const WorldSubsystemType>(subsystems);
    desc.settings = &settings;
    desc.worldSettingsType = worldSettings.Value();
    World world(allocator, project.Types(), desc);
    if (auto initialized = world.Initialize(); !initialized) {
        return FailLevelSave(levelPath, "the editor world did not start", initialized.Error());
    }

    bool saved = false;
    {
        // 장면 채우기는 엔진 콜백 밖에서 부르므로 접근 범위를 연다.
        ObjectAccessScope scope(world.Access());
        if (auto filled = made.Value()->Populate(world); !filled) {
            saved = FailLevelSave(levelPath, "the scene could not be built", filled.Error());
        } else {
            saved = SaveFilledWorld(allocator, project, lock, world, path.Value(), levelPath);
        }
    }

    made.Value()->LeaveWorld();
    if (auto closed = world.Shutdown(); !closed) {
        return FailLevelSave(levelPath, "the editor world did not close", closed.Error());
    }

    return saved;
}

int RunSourceLevelSave(launch::ApplicationContext& context, const EngineHostOptions& options,
                       StringView levelPath) noexcept {
    HostSettings settings(context.DefaultAllocator());
    char engineDirectory[SandboxEngineDirectoryBytes] = {};
    if (const int failed =
            StartSandboxSettings(settings, context.Modules(), options, Span<char>(engineDirectory));
        failed != 0) {
        return failed;
    }

    return SaveSourceShowcaseLevel(context.DefaultAllocator(), context.Modules(),
                                   settings.Context(), options.showcase,
                                   StringView(options.editorSourceProject), levelPath)
               ? 0
               : 1;
}

} // namespace sandbox
