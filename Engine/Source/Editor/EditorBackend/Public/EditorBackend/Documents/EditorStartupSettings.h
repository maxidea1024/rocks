#pragma once

#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 에디터 시작 기록이다(Docs/Design/RocksStrata/38-StartupLevel.ko.md STD205 — UE
// EditorPerProjectUserSettings의 [EditorStartup] LastLevel). Editor branch의 설정 struct이고 값은
// 사용자 층(`<UserData>/<Project>/Config/Editor.json`)에 저장된다. 설정 화면에는 나오지 않는다(Edit
// 아님 — UE도 LastLevel을 화면에서 고치지 않는다). EditorFramework 모듈이 등록하고 셸
// 레벨(ShellStartupLevel)이 연 레벨이 바뀔 때 쓰고, LevelLoadAtStartup::LastOpened일 때 시작에서
// 읽는다.
//
// 사용 예:
//   EditorStartupSettings settings(allocator);
//   settings.lastLevel = String("/Game/Maps/Arena", allocator);
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "EditorStartup"), DisplayName = "Editor Startup",
             Help = "What the editor opened last.")
struct EditorStartupSettings {
    ROCKS_GENERATED_BODY()

    explicit EditorStartupSettings(Allocator& allocator) noexcept : lastLevel(allocator) {
    }

    // 마지막으로 연 레벨의 패키지 경로다(`/Game/...` — 비어 있으면 기록 없음).
    ROCKS_PROPERTY(UserConfig) String lastLevel;
};

} // namespace rocks::editor
