#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Gameplay/GameInstance.h>
#include <Gameplay/GameplayTypes.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks {

// BuildGameStartConfig의 입력이다(Docs/Design/EngineRuntime 40장 ERD136). 모든 칸은 빌린 값이고
// 호출 동안만 살아 있으면 된다(결과는 문자열을 복사해 소유한다).
struct GameStartSources {
    // 맵·Director·클래스 이름을 읽을 설정 문맥이다(MapsSettings·GameplayClassesSettings — 보통
    // HostSettings 문맥). null이면 그 칸들이 빈다. 문맥의 소유 스레드에서 불러야 한다.
    const config::ConfigContext* settings = nullptr;
    // 시작할 NetMode다. DedicatedServer면 설정의 서버 칸(서버 맵·서버 Director)을 쓴다.
    NetMode netMode = NetMode::Standalone;
    // 액션 이름 원천 폴더의 뿌리다(`<폴더>/Config/InputActions`). 빈 칸은 건너뛴다.
    StringView engineDirectory;
    StringView projectDirectory;
    // 플러그인 폴더다(넘긴 순서대로 프로젝트 뒤에 붙는다).
    Span<const StringView> pluginDirectories;
};

// 설정에서 만든 게임 시작 설명이다(40장 ERD136). 게임 실행 파일과 Strata Tryout이 같은
// BuildGameStartConfig로 채워 같은 설정에서 같은 게임을 시작한다.
//
// Game()의 GameInstanceConfig는 이 객체가 소유한 문자열(맵 이름·클래스 이름·액션 폴더)을
// 가리킨다. 그래서 복사·이동을 막고, Game()을 넘겨받은 GameInstanceClient가 살아 있는 동안 이
// 객체도 살아 있어야 한다. 그동안 같은 객체로 BuildGameStartConfig를 다시 부르면 client가 쥔
// view가 매달린다(다시 만들려면 새 GameStartConfig를 쓴다).
//
// 사용 예(Tryout):
//   GameStartConfig start;
//   auto built = BuildGameStartConfig({&tryoutSettings, NetMode::Standalone, engineDir,
//   projectDir},
//                                     start);
//   if (!built) { return built; }
//   args.game = start.Game();   // start는 세션보다 오래 산다. defaultMap의 kind·prepare·populate는
//                               // TryoutSession이 덮어쓴다(게임 실행 파일은 설정의 레벨을 연다)
class ROCKS_GAMEPLAY_API GameStartConfig {
public:
    // 소유 문자열·배열은 Gameplay 모듈의 기본 할당자를 쓴다(보통 이것).
    GameStartConfig() noexcept;
    // 소유 문자열·배열이 allocator를 쓴다(할당 실패 주입 시험·전용 할당자를 쓰는 호스트 —
    // allocator는 이 객체보다 오래 살아야 한다).
    explicit GameStartConfig(Allocator& allocator) noexcept;
    ~GameStartConfig() noexcept;

    GameStartConfig(const GameStartConfig&) = delete;
    GameStartConfig& operator=(const GameStartConfig&) = delete;
    GameStartConfig(GameStartConfig&&) = delete;
    GameStartConfig& operator=(GameStartConfig&&) = delete;

    // 만든 게임 설명이다. 호출자는 BuildGameStartConfig 뒤에 timeStep·추가 Subsystem 같은 칸을
    // 고칠 수 있다. 맵을 코드로 채우려면 defaultMap을 새 MapDesc로 통째로 바꾼다(이름만 바꾸면
    // 레벨 패키지로 연다). 문자열 칸을 다른 곳으로 바꾸면 그 수명은 호출자 몫이다.
    GameInstanceConfig& Game() noexcept {
        return game_;
    }

    const GameInstanceConfig& Game() const noexcept {
        return game_;
    }

    // 설정을 읽어 out을 채운다. out을 먼저 비운다(앞 결과는 버린다).
    //   - 맵: 전용 서버면 MapsSettings::serverDefaultMap, 아니면 gameDefaultMap(UE처럼 서로
    //     대신하지 않는다 — 비면 빈 이름이고 StartGameInstance가 InvalidArgument다). 차 있으면 그
    //     경로의 레벨 패키지를 여는 LevelPackageMap이다(ERD230).
    //   - Director 클래스 이름: 전용 서버이고 globalDefaultServerDirector가 차 있으면 그것, 아니면
    //     globalDefaultDirector.
    //   - GameInstance·LocalPlayer 클래스 이름: MapsSettings::gameInstanceClass·
    //     GameplayClassesSettings::localPlayerClass(해석은 Engine 시작 때 — ERD133).
    //   - netMode = sources.netMode, moduleSubsystems = true(Subsystem 목록 칸은 빈다).
    //   - 액션 이름 폴더: 비어 있지 않은 엔진 → 프로젝트 → 플러그인 폴더마다
    //     `<폴더>/Config/InputActions`.
    // 오류: 설정 문맥이 있는데 MapsSettings 또는 GameplayClassesSettings가 등록되지
    // 않음(LevelAssets· Gameplay 모듈이 HostSettings에 없는 호스트)이면 Error 로그와 NotFound, 할당
    // 실패면 OutOfMemory 등 그 오류다. 실패하면 out은 빈 상태다.
    friend ROCKS_GAMEPLAY_API Result<void> BuildGameStartConfig(const GameStartSources& sources,
                                                                GameStartConfig& out) noexcept;

private:
    void Reset() noexcept;

    Allocator* allocator_;
    GameInstanceConfig game_;
    String mapName_;
    String directorClass_;
    String gameInstanceClass_;
    String localPlayerClass_;
    Array<String> actionDirectories_;
    Array<StringView> actionDirectoryViews_;
};

ROCKS_GAMEPLAY_API Result<void> BuildGameStartConfig(const GameStartSources& sources,
                                                     GameStartConfig& out) noexcept;

} // namespace rocks
