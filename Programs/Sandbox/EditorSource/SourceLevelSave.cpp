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
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/Array.h>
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
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Object/AssetId.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Actors/TerrainProxy.h>
#include <Terrain/Polyte/TerrainPolyteGroup.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Polyte/TerrainPolyteGroupBuild.h>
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

// path의 레벨 id다. 레벨이 없으면 새 id이고 isNew가 참이다(패키지는 만들지 않는다).
Result<AssetId> FindLevelId(EditorAssetSourceProject& project, const LogicalPath& path,
                            bool& isNew) noexcept {
    auto found = project.Index().FindByPath(path);
    isNew = false;
    if (found) {
        return found.Value()->type == GeneratedType<LevelAsset>::Id()
                   ? Result<AssetId>::Success(found.Value()->id)
                   : Result<AssetId>::Failure(ErrorCode::TypeMismatch);
    }

    if (found.Error() != ErrorCode::NotFound) {
        return Result<AssetId>::Failure(found.Error());
    }

    isNew = true;
    return AssetId::TryNew();
}

// World의 모든 지형 Actor가 path의 머티리얼을 쓰게 한다. 머티리얼이 아닌 에셋은 TypeMismatch다.
Result<void> AssignTerrainMaterial(Allocator& allocator, EditorAssetSourceProject& project,
                                   World& world, StringView path) noexcept {
    auto logical = ParseLogicalPath(allocator, path);
    if (!logical) {
        return Result<void>::Failure(logical.Error());
    }

    auto found = project.Index().FindByPath(logical.Value());
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (found.Value()->type != GeneratedType<Material>::Id() &&
        found.Value()->type != GeneratedType<MaterialInstance>::Id()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto* terrains = world.GetSubsystem<TerrainWorldSubsystem>();
    if (terrains == nullptr || terrains->InfoCount() == 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const AssetId material = found.Value()->id;
    for (usize index = 0; index < terrains->InfoCount(); ++index) {
        for (const ObjectHandle proxy : terrains->InfoAt(index).Proxies()) {
            auto assigned = world.With<TerrainProxy>(proxy, [&](TerrainProxy& value) noexcept {
                return value.terrainMaterial.TryAssign(material, StringView());
            });
            if (!assigned) {
                return assigned;
            }
        }
    }

    return Result<void>::Success();
}

// World의 모든 지형 Actor에 Polyte를 켜고 묶음을 적는다. 에디터의 저장 전 처리와 같은 묶음이다.
Result<void> WritePolyteGroups(World& world, AssetId level) noexcept {
    auto* terrains = world.GetSubsystem<TerrainWorldSubsystem>();
    if (terrains == nullptr || terrains->InfoCount() == 0) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    for (usize index = 0; index < terrains->InfoCount(); ++index) {
        for (const ObjectHandle proxy : terrains->InfoAt(index).Proxies()) {
            auto enabled = world.With<TerrainProxy>(
                proxy, [](TerrainProxy& value) noexcept { value.enablePolyte = true; });
            if (!enabled) {
                return enabled;
            }

            Array<TerrainPolyteGroup> groups(TerrainAllocator());
            if (auto built = BuildTerrainPolyteGroups(world, proxy, level, groups); !built) {
                return built;
            }

            auto written = world.With<TerrainProxy>(
                proxy, [&](TerrainProxy& value) noexcept { value.polyteGroups = Move(groups); });
            if (!written) {
                return written;
            }
        }
    }

    return Result<void>::Success();
}

// 저장할 레벨이다.
struct SaveTarget {
    AssetId id;
    bool isNew = false;
};

// 채운 World를 저장할 모습으로 맞추고 저장할 레벨을 정한다. 장면은 persistent Level에 있다.
bool PrepareFilledWorld(Allocator& allocator, EditorAssetSourceProject& project, World& world,
                        const LogicalPath& path, const SourceLevelSaveRequest& request,
                        SaveTarget& out) noexcept {
    const StringView levelPath = request.level;
    if (auto settled = world.Settle(); !settled) {
        return FailLevelSave(levelPath, "the world did not settle", settled.Error());
    }

    auto level = FindLevelId(project, path, out.isNew);
    if (!level) {
        return FailLevelSave(levelPath, "no level can be stored at this path", level.Error());
    }

    if (!request.terrainMaterial.IsEmpty()) {
        if (auto assigned =
                AssignTerrainMaterial(allocator, project, world, request.terrainMaterial);
            !assigned) {
            return FailLevelSave(levelPath, "the given terrain material could not be assigned",
                                 assigned.Error());
        }
    }

    if (request.usesPolyte) {
        if (auto written = WritePolyteGroups(world, level.Value()); !written) {
            return FailLevelSave(levelPath, "the Polyte groups of its terrain could not be built",
                                 written.Error());
        }
    }

    out.id = level.Value();
    return true;
}

// 빈 레벨을 만든다. 임시 Registry에 객체를 만들므로 다른 World의 접근 범위 안에서 부르면 안 된다.
bool CreateEmptyLevel(Allocator& allocator, EditorAssetSourceProject& project,
                      const LogicalPath& path, AssetId level, StringView levelPath) noexcept {
    AssetDiagnostic failure;
    if (auto made =
            NewLevelAsset(allocator, project.Packages(), project.Types(), path, level, &failure);
        !made) {
        return FailLevelSave(levelPath,
                             failure.code == AssetDiagnosticCode::None
                                 ? StringView("the level could not be created")
                                 : StringView(AssetDiagnosticName(failure.code)),
                             made.Error());
    }

    return true;
}

// 갖춘 World를 있는 레벨에 저장한다.
bool SavePreparedWorld(Allocator& allocator, EditorAssetSourceProject& project,
                       const AssetDatabaseLock& lock, World& world, AssetId level,
                       StringView levelPath) noexcept {
    AssetDiagnostic failure;
    auto saved = SaveLevel(allocator, project.Packages(), lock, world, world.PersistentLevel(),
                           level, &failure);
    if (!saved) {
        return FailLevelSave(levelPath,
                             failure.code == AssetDiagnosticCode::None
                                 ? StringView("the level package could not be written")
                                 : StringView(AssetDiagnosticName(failure.code)),
                             saved.Error());
    }

    Log::Info(LogSourceLevelSave,
              "Level {Level} saved: {Asset}, {Actors} actors, {Objects} objects", levelPath,
              level.value, saved.Value().actors, saved.Value().objects);
    return true;
}

} // namespace

bool SaveSourceShowcaseLevel(Allocator& allocator, ModuleLoader& modules,
                             config::ConfigContext& settings, SandboxShowcase showcase,
                             StringView projectDirectory,
                             const SourceLevelSaveRequest& request) noexcept {
    const StringView levelPath = request.level;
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

    // 레벨이 참조할 쇼케이스 에셋을 먼저 저장한다(PUD451 — 실패하면 레벨을 쓰지 않는다).
    if (auto assets = made.Value()->SaveAssets(lock); !assets) {
        return FailLevelSave(levelPath, "the showcase assets could not be saved", assets.Error());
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

    bool prepared = false;
    SaveTarget target;
    {
        // 장면 채우기는 엔진 콜백 밖에서 부르므로 접근 범위를 연다.
        ObjectAccessScope scope(world.Access());
        if (auto filled = made.Value()->Populate(world); !filled) {
            (void)FailLevelSave(levelPath, "the scene could not be built", filled.Error());
        } else if (auto completed = made.Value()->Complete(world); !completed) {
            (void)FailLevelSave(levelPath, "the scene could not be completed", completed.Error());
        } else {
            prepared = PrepareFilledWorld(allocator, project, world, path.Value(), request, target);
        }
    }

    // 장면이 다 갖춰진 다음에 만든다. 앞에서 실패하면 빈 레벨이 남지 않는다. 만들기와 저장은 임시
    // Registry를 쓰므로 위 접근 범위 밖이다.
    const bool saved = prepared &&
                       (!target.isNew ||
                        CreateEmptyLevel(allocator, project, path.Value(), target.id, levelPath)) &&
                       SavePreparedWorld(allocator, project, lock, world, target.id, levelPath);
    made.Value()->LeaveWorld();
    if (auto closed = world.Shutdown(); !closed) {
        return FailLevelSave(levelPath, "the editor world did not close", closed.Error());
    }

    return saved;
}

int RunSourceLevelSave(launch::ApplicationContext& context, const EngineHostOptions& options,
                       const SourceLevelSaveRequest& request) noexcept {
    HostSettings settings(context.DefaultAllocator());
    char engineDirectory[SandboxEngineDirectoryBytes] = {};
    if (const int failed =
            StartSandboxSettings(settings, context.Modules(), options, Span<char>(engineDirectory));
        failed != 0) {
        return failed;
    }

    return SaveSourceShowcaseLevel(context.DefaultAllocator(), context.Modules(),
                                   settings.Context(), options.showcase,
                                   StringView(options.editorSourceProject), request)
               ? 0
               : 1;
}

} // namespace sandbox
