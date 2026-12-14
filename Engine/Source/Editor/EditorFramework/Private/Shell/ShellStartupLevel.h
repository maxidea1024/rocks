#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

class EditorAssetSession;
class EditorLevelSession;
class EditorNotifications;

// 시작 레벨을 어디서 열었는지다(시험·로그).
enum class StartupLevelSource : uint8 {
    // 아직 열지 않았거나 열 레벨이 없었다.
    None,
    // 명령줄 `--level=`.
    CommandLine,
    // Editor Preferences Load Level at Startup이 Last Opened일 때의 마지막 레벨.
    LastOpened,
    // Project Settings › Maps & Modes의 Editor Startup Map.
    ProjectDefault
};

// 시작 레벨 이유 문자열이다(로그 — "command line"·"last opened level"·"project default"·"none").
StringView StartupLevelSourceName(StartupLevelSource source) noexcept;

// 에디터 시작 레벨과 마지막 레벨 기록이다(Docs/Design/RocksStrata/38-StartupLevel.ko.md STD204·
// STD205·세부 1·2 — UE FEditorFileUtils::LoadDefaultMapAtStartup과 LastLevel 쓰기).
//
// Begin이 명령줄 `--level=` → (Last Opened면) lastLevel → (None이 아니면) editorStartupLevel 순으로
// 보고 처음 열린 것에서 멈춘다. 비었거나 열지 못한 단계는 건너뛴다(Warning — 명령줄·프로젝트 기본은
// 알림도, 실패한 lastLevel은 지운다). 자동 저장 복구 창이 기다리고 있으면 Begin은 기억만 하고 셸이
// 창이 닫힌 뒤 Resume을 부른다(복구가 레벨을 열었으면 건너뛴다).
//
// Tick은 열린 레벨의 논리 경로가 바뀔 때마다(열기·이름 바꾸기·이동) 사용자 층 EditorStartupSettings
// ::lastLevel을 쓰고 저장한다(files가 있을 때만 — 사람 없는 실행은 쓰지 않는다).
//
// 사용 예(셸):
//   ShellStartupLevel startup(allocator, levels.Session(), open, assets.Session(), notifications,
//                             args.settings, &platform::PhysicalFileSystem());
//   startup.Begin(args.startupLevel, autosave && autosave->HasPendingRestore());
//   ... 프레임마다: if (startup.IsWaiting() && restoreSettled) { startup.Resume(); }
//   ...            startup.Tick();
//
// 수명: session·assets·notifications·settings·files와 open이 가리키는 것은 이 객체보다 오래 산다.
// settings가 없으면 명령줄만 보고 lastLevel을 쓰지 않는다. UI 스레드 전용이다.
class ShellStartupLevel final {
public:
    // 레벨을 물음·대화상자 없이 연다(셸은 ShellLevels::OpenLevelQuiet — 실패 진단은 두 번째 인자).
    using OpenFunction = Delegate<Result<void>(AssetId, AssetDiagnostic*)>;

    ShellStartupLevel(Allocator& allocator, const EditorLevelSession& session, OpenFunction&& open,
                      EditorAssetSession& assets, EditorNotifications& notifications,
                      config::ConfigContext* settings, platform::FileSystem* files) noexcept;

    ShellStartupLevel(const ShellStartupLevel&) = delete;
    ShellStartupLevel& operator=(const ShellStartupLevel&) = delete;

    // 시작 레벨을 연다. commandLine은 `--level=` 값(비면 없음 — 복사한다)이다. waitForRestore면
    // Resume까지 미룬다. 두 번째 호출은 Warning과 무시다.
    void Begin(StringView commandLine, bool waitForRestore) noexcept;

    // 미룬 시작 레벨을 연다(자동 저장 복구 창이 닫힌 뒤). 레벨이 이미 열렸으면(복구가 열었다)
    // Info와 건너뛰기다. 기다리지 않을 때는 아무것도 하지 않는다.
    void Resume() noexcept;

    bool IsWaiting() const noexcept {
        return waiting_;
    }

    // 프레임 한 번이다: 열린 레벨 경로가 config의 지금 lastLevel과 다르면 lastLevel을 쓴다(세션
    // 세대·색인 revision이 바뀐 프레임만 본다).
    void Tick() noexcept;

    // 시작 레벨을 연 곳이다(시험).
    StartupLevelSource OpenedFrom() const noexcept {
        return openedFrom_;
    }

    // 마지막으로 lastLevel과 맞춘 경로다(시험 — 비면 아직 보지 않았다).
    StringView RememberedLevel() const noexcept {
        return remembered_.View();
    }

private:
    // 순서대로 열어 본다(Begin·Resume 공용).
    void OpenFirst() noexcept;
    // path 레벨을 연다. 실패하면 Warning을 남기고 거짓이다.
    bool TryOpen(StringView path, StartupLevelSource source) noexcept;
    // path의 LevelAsset id다(색인 → 별칭 — 실패는 Warning을 남기고 오류).
    Result<AssetId> FindLevel(StringView path, StartupLevelSource source) noexcept;
    // 실패 알림이다(명령줄·프로젝트 기본).
    void NotifyFailure(StringView path) noexcept;
    // lastLevel을 path로 쓰고 저장한다(실패는 Warning — 봉인은 Info 한 번).
    void WriteLastLevel(StringView path) noexcept;

    Allocator& allocator_;
    const EditorLevelSession& session_;
    OpenFunction open_;
    EditorAssetSession& assets_;
    EditorNotifications& notifications_;
    config::ConfigContext* settings_;
    platform::FileSystem* files_;
    String commandLine_;
    String remembered_;
    // Tick이 마지막으로 본 세션 세대와 색인 revision이다(바뀔 때만 경로를 다시 만든다).
    uint64 seenGeneration_ = 0;
    uint64 seenRevision_ = 0;
    StartupLevelSource openedFrom_ = StartupLevelSource::None;
    bool begun_ = false;
    bool waiting_ = false;
    bool seen_ = false;
    // 사용자 층 폴더가 없어 저장하지 못함을 알렸는지다(한 번만 Info).
    bool unsavedNoted_ = false;
};

} // namespace rocks::editor
