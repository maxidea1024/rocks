#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Core/ScopeExit.h>
#include <Gameplay/GameStartConfig.h>
#include <Gameplay/GameplayClassesSettings.generated.h>
#include <Gameplay/GameplayClassesSettings.h>
#include <Gameplay/LevelPackageMap.h>
#include <LevelAssets/MapsSettings.generated.h>
#include <LevelAssets/MapsSettings.h>

#include "GameplayAllocator.h"

// 설정에서 게임 시작 설명을 만든다(Docs/Design/EngineRuntime 40장 ERD136).
namespace rocks {

namespace {

// 폴더 뿌리 아래 액션 이름 원천 폴더다(Docs/Design/InputActions 8.5절).
constexpr StringView GameStartActionNameFolder = "Config/InputActions";

// 설정 문맥에서 등록한 설정 struct T를 찾는다. 없으면 Error 로그와 NotFound다(그 struct를
// 등록하는 모듈이 HostSettings에 없는 호스트).
template <class T>
Result<const T*> FindGameStartSettings(const config::ConfigContext& settings, StringView structName,
                                       StringView moduleName) noexcept {
    const auto* value = static_cast<const T*>(settings.FindSettings(GeneratedType<T>::Id()));
    if (value == nullptr) {
        Log::Error(LogGameplay,
                   "BuildGameStartConfig: the settings context has no {Struct} section; load the "
                   "{Module} module in the host settings or pass no settings context",
                   structName, moduleName);
        return Result<const T*>::Failure(ErrorCode::NotFound);
    }

    return Result<const T*>::Success(value);
}

// 단계 이름과 오류를 Error 로그 한 줄로 남기고 그 오류로 실패한다(호출자는 따로 기록하지 않는다
// — 40장 ERD136).
Result<void> FailGameStartStage(StringView stage, ErrorCode error) noexcept {
    Log::Error(LogGameplay, "BuildGameStartConfig: {Stage} failed: {Error}", stage,
               ErrorCodeName(error));
    return Result<void>::Failure(error);
}

// 비어 있지 않은 뿌리면 `<뿌리>/Config/InputActions`를 folders 끝에 붙인다.
Result<void> AppendGameStartActionFolder(Allocator& allocator, StringView root,
                                         Array<String>& folders) noexcept {
    if (root.IsEmpty()) {
        return Result<void>::Success();
    }

    String base(allocator);
    if (auto assigned = base.TryAssign(root); !assigned) {
        return assigned;
    }

    auto joined = base / GameStartActionNameFolder;
    if (!joined) {
        return Result<void>::Failure(joined.Error());
    }

    return folders.TryPushBack(Move(joined.Value()));
}

} // namespace

GameStartConfig::GameStartConfig() noexcept : GameStartConfig(detail::GameplayAllocator()) {
}

GameStartConfig::GameStartConfig(Allocator& allocator) noexcept
    : allocator_(&allocator), mapName_(allocator), directorClass_(allocator),
      gameInstanceClass_(allocator), localPlayerClass_(allocator), actionDirectories_(allocator),
      actionDirectoryViews_(allocator) {
}

GameStartConfig::~GameStartConfig() noexcept = default;

void GameStartConfig::Reset() noexcept {
    game_ = GameInstanceConfig{};
    mapName_.Clear();
    directorClass_.Clear();
    gameInstanceClass_.Clear();
    localPlayerClass_.Clear();
    actionDirectoryViews_.Clear();
    actionDirectories_.Clear();
}

Result<void> BuildGameStartConfig(const GameStartSources& sources, GameStartConfig& out) noexcept {
    out.Reset();
    // 실패하면 반쯤 채운 값 대신 빈 상태로 돌려준다.
    auto resetOnFailure = MakeScopeExit([&out]() noexcept { out.Reset(); });

    const bool dedicated = sources.netMode == NetMode::DedicatedServer;
    if (sources.settings != nullptr) {
        auto maps =
            FindGameStartSettings<MapsSettings>(*sources.settings, "MapsSettings", "LevelAssets");
        if (!maps) {
            return Result<void>::Failure(maps.Error());
        }

        auto classes = FindGameStartSettings<GameplayClassesSettings>(
            *sources.settings, "GameplayClassesSettings", "Gameplay");
        if (!classes) {
            return Result<void>::Failure(classes.Error());
        }

        const MapsSettings& mapSettings = *maps.Value();
        // UE처럼 서버 맵과 게임 맵은 서로 대신하지 않는다(40장 ERD136).
        const String& map = dedicated ? mapSettings.serverDefaultMap : mapSettings.gameDefaultMap;
        const String& director = dedicated && !mapSettings.globalDefaultServerDirector.IsEmpty()
                                     ? mapSettings.globalDefaultServerDirector
                                     : mapSettings.globalDefaultDirector;
        if (auto assigned = out.mapName_.TryAssign(map.View()); !assigned) {
            return FailGameStartStage("copying the default map", assigned.Error());
        }

        if (auto assigned = out.directorClass_.TryAssign(director.View()); !assigned) {
            return FailGameStartStage("copying the default director class", assigned.Error());
        }

        if (auto assigned = out.gameInstanceClass_.TryAssign(mapSettings.gameInstanceClass.View());
            !assigned) {
            return FailGameStartStage("copying the game instance class", assigned.Error());
        }

        if (auto assigned =
                out.localPlayerClass_.TryAssign(classes.Value()->localPlayerClass.View());
            !assigned) {
            return FailGameStartStage("copying the local player class", assigned.Error());
        }
    }

    Allocator& allocator = *out.allocator_;
    if (auto added =
            AppendGameStartActionFolder(allocator, sources.engineDirectory, out.actionDirectories_);
        !added) {
        return FailGameStartStage("adding the engine action name folder", added.Error());
    }

    if (auto added = AppendGameStartActionFolder(allocator, sources.projectDirectory,
                                                 out.actionDirectories_);
        !added) {
        return FailGameStartStage("adding the project action name folder", added.Error());
    }

    for (StringView plugin : sources.pluginDirectories) {
        if (auto added = AppendGameStartActionFolder(allocator, plugin, out.actionDirectories_);
            !added) {
            return FailGameStartStage("adding a plugin action name folder", added.Error());
        }
    }

    // view는 String 저장소를 가리킨다(String 이동은 저장소를 옮기지 않지만 목록을 다 만든 뒤에
    // 모은다).
    if (auto reserved = out.actionDirectoryViews_.TryReserve(out.actionDirectories_.Size());
        !reserved) {
        return FailGameStartStage("reserving the action name folder views", reserved.Error());
    }

    for (const String& folder : out.actionDirectories_) {
        if (auto pushed = out.actionDirectoryViews_.TryPushBack(folder.View()); !pushed) {
            return FailGameStartStage("collecting the action name folder views", pushed.Error());
        }
    }

    GameInstanceConfig& game = out.game_;
    game.netMode = sources.netMode;
    game.moduleSubsystems = true;
    if (!out.mapName_.IsEmpty()) {
        game.defaultMap = LevelPackageMap(out.mapName_.View());
    }

    game.defaultDirectorClass = out.directorClass_.View();
    game.gameInstanceClass = out.gameInstanceClass_.View();
    game.localPlayerClass = out.localPlayerClass_.View();
    game.actionNameDirectories = out.actionDirectoryViews_.View();
    resetOnFailure.Dismiss();
    return Result<void>::Success();
}

} // namespace rocks
