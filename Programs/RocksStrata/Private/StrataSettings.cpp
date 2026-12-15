#include "StrataSettings.h"

#include "StrataLog.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <Projects/EngineDirectory.h>

namespace rocks::editor {

namespace {

// 엔진 폴더 경로의 byte 상한이다(FindEngineDirectory).
constexpr usize StrataSettingsEngineDirectoryBytes = 4096;
// 프로젝트·엔진 폴더 아래 Saved 폴더 이름이다(ConfigSystem 4.3절 경로 이름 값).
constexpr StringView StrataSavedFolderName = "Saved";
// 셸이 준 Session 층 대입의 출처 태그다(config 출처 스택 — 명령줄 `--set`과 가른다).
constexpr StringView StrataShellAssignmentTag = "strata.shell";

} // namespace

bool BootStrataSettings(HostSettings& settings, const StrataSettingsInput& input) noexcept {
    if (input.allocator == nullptr || input.modules == nullptr) {
        Log::Error(LogRocksStrata, "The settings boot needs an allocator and the module loader");
        return false;
    }

    Allocator& allocator = *input.allocator;
    char engineBytes[StrataSettingsEngineDirectoryBytes];
    auto found = FindEngineDirectory(Span<char>(engineBytes));
    if (!found) {
        Log::Error(LogRocksStrata,
                   "The settings could not start: the engine folder was not found "
                   "({Error})",
                   ErrorCodeName(found.Error()));
        return false;
    }

    const StringView engineDirectory(engineBytes, found.Value());
    // 사람 실행만 사용자 층을 읽는다(STD36 — 사람 없는 실행은 사용자 파일을 보지 않는다).
    String userData(allocator);
    if (!input.unattended) {
        if (auto located = UserDataDirectory(userData); !located) {
            Log::Error(LogRocksStrata,
                       "The settings could not start: the user data folder was not found ({Error})",
                       ErrorCodeName(located.Error()));
            return false;
        }
    }

    const StringView savedBase =
        input.projectDirectory.IsEmpty() ? engineDirectory : input.projectDirectory;
    auto saved = Path::Join(allocator, savedBase, StrataSavedFolderName);
    if (!saved) {
        Log::Error(LogRocksStrata,
                   "The settings could not start: the Saved folder of {Path} is "
                   "not a valid path ({Error})",
                   savedBase, ErrorCodeName(saved.Error()));
        return false;
    }

    HostSettingsOptions options;
    options.mode = input.unattended ? config::ConfigMode::Sealed : config::ConfigMode::Standard;
    options.engineDir = engineDirectory;
    options.projectDir = input.projectDirectory;
    options.projectName = input.projectName;
    options.userDataDir = userData.View();
    options.savedDir = saved.Value().View();
    options.modules = input.modules;
    options.processDefault = input.processDefault;
    // 단계마다 실패는 HostSettings가 진단과 함께 기록한다(여기서 다시 남기지 않는다).
    if (!settings.Initialize(options) || !settings.LoadFiles()) {
        return false;
    }

    // 셸이 준 대입은 명령줄 앞이다(같은 Session 층 — 사람이 준 `--set`이 뒤에 들어가 이긴다).
    for (const ShellSettingAssignment& assignment : input.sessionAssignments) {
        if (auto added = settings.Context().AddAssignment(config::ConfigLayer::Session,
                                                          StrataShellAssignmentTag,
                                                          assignment.target, assignment.value);
            !added) {
            Log::Error(LogRocksStrata, "The setting {Target} could not be assigned ({Error})",
                       assignment.target, ErrorCodeName(added.Error()));
            return false;
        }
    }

    if (!settings.ApplyCommandLine(input.arguments) || !settings.CompleteStartup()) {
        return false;
    }

    // 사람 실행은 설정 파일 hot reload를 켠다(31장 세부 11 — 셸 프레임 Sync가 적용한다). 사람 없는
    // 실행은 파일 감시가 결정적 검사를 흔들지 않게 켜지 않는다. 켜지 못해도 실행은 계속한다(그
    // 오류는 HostSettings가 기록했다).
    if (!input.unattended && input.hotReload) {
        if (auto watched = settings.StartHotReload();
            !watched && watched.Error() == ErrorCode::Unsupported) {
            Log::Info(LogRocksStrata, "Settings hot reload is off (release rules)");
        }
    }

    Log::Info(LogRocksStrata, "{Kind} started ({Mode}; engine {Engine}; project {Project})",
              input.processDefault ? StringView("Settings") : StringView("Tryout settings"),
              input.unattended ? StringView("sealed") : StringView("standard"), engineDirectory,
              input.projectDirectory.IsEmpty() ? StringView("none") : input.projectDirectory);
    return true;
}

bool BootStrataTryoutSettings(HostSettings& settings,
                              Span<const ShellSettingAssignment> assignments,
                              void* state) noexcept {
    if (state == nullptr) {
        Log::Error(LogRocksStrata, "The Tryout settings boot has no shell settings input");
        return false;
    }

    StrataSettingsInput input = *static_cast<const StrataSettingsInput*>(state);
    input.processDefault = false;
    input.hotReload = false;
    input.sessionAssignments = assignments;
    return BootStrataSettings(settings, input);
}

} // namespace rocks::editor
