#pragma once

#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// 프로젝트 맵 설정이다(Docs/Design/RocksStrata/38-StartupLevel.ko.md STD205 — UE
// UGameMapsSettings의 Default Maps 범주). Engine branch의 설정 struct라 Project Settings의 Maps &
// Modes 절에 서고, 값은 프로젝트 층(`<Project>/Config/Engine.json5`)에 저장된다. LevelAssets 모듈
// 진입점의 RegisterSettings가 등록하고, 에디터 셸 시작 레벨(ShellStartupLevel)이 시작 레벨을 고를
// 때 editorStartupLevel을 읽는다. 게임 시작 칸(기본 맵·Director·GameInstance 클래스 — UE
// GameDefaultMap·ServerDefaultMap·GlobalDefaultGameMode·GlobalDefaultServerGameMode·
// GameInstanceClass)은 Gameplay BuildGameStartConfig가 읽어 게임 실행 파일과 Tryout이 같은 게임을
// 시작한다(Docs/Design/EngineRuntime 40장 ERD131). 클래스 칸은 타입 도구 이름 또는 TypeId 텍스트
// 문자열이고(UE FSoftClassPath처럼 이름으로 저장 — 설정을 읽을 때는 게임 모듈 클래스가 없다) Engine
// 시작 때 엔진 TypeRegistry로 해석한다(ERD133). 빈 문자열은 지정하지 않음이다.
//
// UE와 다른 점(38.6절 6): UE는 EditorStartupMap을 WITH_EDITORONLY_DATA 안에 두지만 Rocks는 게임
// 빌드에도 필드를 둔다. 게임 호스트가 같은 Engine 설정 파일을 읽을 때 UnknownProperty가 나지 않게
// 하려는 것이고, 런타임은 이 값을 읽지 않는다. 설정 화면 범주는 Project가 아니라 Engine이다.
//
// 사용 예:
//   MapsSettings maps(allocator);
//   maps.editorStartupLevel = String("/Game/Maps/Arena", allocator);
//   maps.gameDefaultMap = String("/Game/Maps/Arena", allocator);
//   maps.globalDefaultDirector = String("ArenaDirector", allocator);   // 타입 도구 이름
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "Maps"), DisplayName = "Maps & Modes",
             Help = "Default maps of the project.")
struct MapsSettings {
    ROCKS_GENERATED_BODY()

    explicit MapsSettings(Allocator& allocator) noexcept
        : editorStartupLevel(allocator), gameDefaultMap(allocator), serverDefaultMap(allocator),
          globalDefaultDirector(allocator), globalDefaultServerDirector(allocator),
          gameInstanceClass(allocator) {
    }

    // 에디터를 켤 때 여는 레벨의 패키지 경로다(`/Game/...` — 비어 있으면 레벨 없이 시작, UE
    // EditorStartupMap).
    ROCKS_PROPERTY(Edit, Category = "Default Maps", DisplayName = "Editor Startup Map",
                   Help = "If set, this map will be loaded when the Editor starts up.")
    String editorStartupLevel;

    // 게임(전용 서버 아님)이 시작할 때 여는 레벨의 패키지 경로다(UE GameDefaultMap).
    ROCKS_PROPERTY(Edit, Category = "Default Maps", DisplayName = "Game Default Map",
                   Help = "The map that will be loaded by default when no other map is loaded.")
    String gameDefaultMap;

    // 전용 서버가 시작할 때 여는 레벨의 패키지 경로다(UE ServerDefaultMap — 비어도 게임 맵으로
    // 대신하지 않는다).
    ROCKS_PROPERTY(Edit, Category = "Default Maps", DisplayName = "Server Default Map", Advanced,
                   Help = "The map that will be loaded by default when no other map is loaded "
                          "(DEDICATED SERVER).")
    String serverDefaultMap;

    // 맵이 Director를 정하지 않을 때 쓰는 GameDirector 클래스다(타입 도구 이름 또는 TypeId 텍스트 —
    // UE GlobalDefaultGameMode, 비면 GameDirector).
    ROCKS_PROPERTY(Edit, Category = "Default Modes", DisplayName = "Default Director",
                   Help = "Director to use if not specified in any other way (e.g. per-map default "
                          "director). Type tool name or TypeId.")
    String globalDefaultDirector;

    // 전용 서버의 기본 GameDirector 클래스다(UE GlobalDefaultServerGameMode — 비면
    // globalDefaultDirector).
    ROCKS_PROPERTY(Edit, Category = "Default Modes", DisplayName = "Global Default Server Director",
                   Advanced,
                   Help = "Director to use if not specified in any other way (DEDICATED SERVERS). "
                          "If not set, the Default Director value will be used. Type tool "
                          "name or TypeId.")
    String globalDefaultServerDirector;

    // 게임 세션이 만드는 GameInstance 클래스다(타입 도구 이름 또는 TypeId 텍스트 — UE
    // GameInstanceClass, 비면 GameInstance).
    ROCKS_PROPERTY(Edit, Category = "Game Instance", DisplayName = "Game Instance Class",
                   Help = "The class to use when instantiating the transient GameInstance class. "
                          "Type tool name or TypeId.")
    String gameInstanceClass;
};

} // namespace rocks
