#pragma once

#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// 프로젝트 맵 설정이다(Docs/Design/RocksStrata/38-StartupLevel.ko.md STD205 — UE
// UGameMapsSettings의 Default Maps 범주). Engine branch의 설정 struct라 Project Settings의 Maps &
// Modes 절에 서고, 값은 프로젝트 층(`<Project>/Config/Engine.json5`)에 저장된다. LevelAssets 모듈
// 진입점의 RegisterSettings가 등록하고, 에디터 셸 시작 레벨(ShellStartupLevel)이 시작 레벨을 고를
// 때 editorStartupLevel을 읽는다.
//
// UE와 다른 점(38.6절 6): UE는 EditorStartupMap을 WITH_EDITORONLY_DATA 안에 두지만 Rocks는 게임
// 빌드에도 필드를 둔다. 게임 호스트가 같은 Engine 설정 파일을 읽을 때 UnknownProperty가 나지 않게
// 하려는 것이고, 런타임은 이 값을 읽지 않는다. 설정 화면 범주는 Project가 아니라 Engine이다.
//
// 사용 예:
//   MapsSettings maps(allocator);
//   maps.editorStartupLevel = String("/Game/Maps/Arena", allocator);
ROCKS_STRUCT(Settings(Branch = "Engine", Section = "Maps"), DisplayName = "Maps & Modes",
             Help = "Default maps of the project.")
struct MapsSettings {
    ROCKS_GENERATED_BODY()

    explicit MapsSettings(Allocator& allocator) noexcept : editorStartupLevel(allocator) {
    }

    // 에디터를 켤 때 여는 레벨의 패키지 경로다(`/Game/...` — 비어 있으면 레벨 없이 시작, UE
    // EditorStartupMap).
    ROCKS_PROPERTY(Edit, Category = "Default Maps", DisplayName = "Editor Startup Map",
                   Help = "If set, this map will be loaded when the Editor starts up.")
    String editorStartupLevel;
};

} // namespace rocks
