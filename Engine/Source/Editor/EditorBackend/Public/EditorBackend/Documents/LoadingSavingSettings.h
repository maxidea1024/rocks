#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// 자동 저장 주기 기본값이다(분 — UE AutoSaveTimeMinutes 10분).
inline constexpr uint32 AutosaveDefaultIntervalMinutes = 10;
// 마지막 조작 뒤 자동 저장을 미루는 기본 시간이다(초 — UE AutoSaveInteractionDelayInSeconds).
inline constexpr uint32 AutosaveDefaultInteractionDelaySeconds = 15;
// 자동 저장 전 화면 알림을 띄우는 기본 시간이다(초 — UE AutoSaveWarningInSeconds).
inline constexpr uint32 AutosaveDefaultWarningSeconds = 10;
// 분을 초로 바꾸는 수다.
inline constexpr uint32 AutosaveSecondsPerMinute = 60;

// 에디터를 켤 때 어떤 레벨을 열지 고르는 값이다(38장 STD204 — UE ELoadLevelAtStartup과 같은 셋).
ROCKS_ENUM()
enum class LevelLoadAtStartup : uint8 {
    // 레벨을 열지 않고 시작한다.
    None = 0,
    // 프로젝트의 Editor Startup Level(MapsSettings::editorStartupLevel)을 연다.
    ProjectDefault ROCKS_ENUMERATOR(DisplayName = "Project Default") = 1,
    // 마지막으로 연 레벨(EditorStartupSettings::lastLevel)을 열고, 없으면 ProjectDefault처럼 한다.
    LastOpened ROCKS_ENUMERATOR(DisplayName = "Last Opened") = 2
};

// 불러오기·저장 설정이다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.7절, 32장 STD140,
// 38장 STD205 — UE UEditorLoadingSavingSettings의 Startup·AutoSave 범주). Editor branch의 설정
// struct라 Editor Preferences의 Loading & Saving 절에 서고, 바꾼 값은 사용자
// 층(사용자·프로젝트별)에 저장된다. EditorFramework 모듈이 등록하고, 셸 자동 저장(ShellAutosave)이
// 자동 저장 값을 AutosaveService::SetSettings로 넘기며, 셸 시작 레벨(ShellStartupLevel)이 시작
// 레벨을 고를 때 loadLevelAtStartup을 읽는다.
//
// 사용 예:
//   LoadingSavingSettings settings;
//   settings.intervalMinutes = 5;
//   service.SetSettings(settings);
ROCKS_STRUCT(Settings(Branch = "Editor", Section = "LoadingSaving"),
             DisplayName = "Loading & Saving", Help = "How the editor saves and restores work.")
struct LoadingSavingSettings {
    ROCKS_GENERATED_BODY()

    // 에디터를 켤 때 열 레벨이다(UE LoadLevelAtStartup, 기본 ProjectDefault).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Startup", DisplayName = "Load Level at Startup",
                   Help = "Which level to load when the editor starts.")
    LevelLoadAtStartup loadLevelAtStartup = LevelLoadAtStartup::ProjectDefault;

    // 자동 저장을 한다.
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Auto Save", DisplayName = "Enable AutoSave",
                   Help = "Whether to automatically save after a time interval.")
    bool enabled = true;
    // 레벨 패키지를 자동 저장한다(레벨을 쓰는 참여자가 있을 때 — UE bAutoSaveMaps).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Auto Save", DisplayName = "Save Maps",
                   Help = "Whether to automatically save maps during an autosave.")
    bool levels = true;
    // 에셋 패키지를 자동 저장한다(UE bAutoSaveContent).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Auto Save", DisplayName = "Save Content",
                   Help = "Whether to automatically save content packages during an autosave.")
    bool assets = true;
    // 자동 저장 주기다(분).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Auto Save", DisplayName = "Frequency in Minutes",
                   Min = 1, Help = "The time interval after which to auto save.")
    uint32 intervalMinutes = AutosaveDefaultIntervalMinutes;
    // 마지막 조작 뒤 기다리는 시간이다(초).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Auto Save",
                   DisplayName = "Interaction Delay in Seconds", Min = 15,
                   Help = "The minimum number of seconds to wait after the last user interaction "
                          "before an autosave can start.")
    uint32 interactionDelaySeconds = AutosaveDefaultInteractionDelaySeconds;
    // 자동 저장 전 알림을 띄우는 시간이다(초).
    ROCKS_PROPERTY(Edit, UserConfig, Category = "Auto Save", DisplayName = "Warning in seconds",
                   Min = 0, SliderMax = 20,
                   Help = "The number of seconds of warning before an autosave.")
    uint32 warningSeconds = AutosaveDefaultWarningSeconds;
};

} // namespace rocks::editor
