#include <EditorFramework/SourceCode/SourceCodeAccess.h>

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/SourceCode/SourceCodeAccessSettings.generated.h>
#include <EditorBackend/SourceCode/SourceCodeAccessSettings.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <Localization/Loc.h>
#include <SourceCodeAccess/SourceCodeLauncher.h>
#include <UiFramework/Notifications/NotificationInfo.h>

namespace rocks::editor {

namespace {

// 열기 실패 알림이다(32.122절 d1-D2).
constexpr TextLiteral SourceOpenFailedText =
    Loc("Shell.SourceCode.OpenFailed", "Could not open {Path} in {Editor}");
// 알림에 보이는 편집기 이름이다(설정 값 표시 이름과 같다).
constexpr TextLiteral SourceEditorVisualStudioCodeText =
    Loc("Shell.SourceCode.Editor.VisualStudioCode", "Visual Studio Code");
constexpr TextLiteral SourceEditorVisualStudioText =
    Loc("Shell.SourceCode.Editor.VisualStudio", "Visual Studio");
constexpr TextLiteral SourceEditorSystemDefaultText =
    Loc("Shell.SourceCode.Editor.SystemDefault", "the default application");
// VS Code의 줄 이동 인자다(UE VisualStudioCodeSourceCodeAccessor).
constexpr StringView VisualStudioCodeGotoOption = "-g";
// VS Code 인자의 최대 수다(프로젝트 폴더·-g·위치).
constexpr usize VisualStudioCodeArgumentCount = 3;
// 주소를 여는 인자다. OS가 `vscode:` 주소를 넘길 때와 같은 모양이다.
constexpr StringView VisualStudioCodeOpenUrlOption = "--open-url";
constexpr StringView VisualStudioCodeEndOfOptions = "--";
constexpr StringView VisualStudioCodeUrlScheme = "vscode://";
// Visual Studio를 띄워 파일을 여는 인자다(UE VisualStudioSourceCodeAccessor의 /Edit).
constexpr StringView VisualStudioEditOption = "/Edit";
// 줄·열의 첫 값이다(0은 이 값으로 본다).
constexpr uint32 SourceFirstPosition = 1;

// 로그에 쓰는 편집기 이름이다(실행 메시지는 영어).
StringView SourceEditorLogName(SourceCodeEditor editor) noexcept {
    switch (editor) {
    case SourceCodeEditor::VisualStudioCode:
        return "Visual Studio Code";
    case SourceCodeEditor::VisualStudio:
        return "Visual Studio";
    case SourceCodeEditor::SystemDefault:
        return "the default application";
    }
}

const TextLiteral& SourceEditorText(SourceCodeEditor editor) noexcept {
    switch (editor) {
    case SourceCodeEditor::VisualStudioCode:
        return SourceEditorVisualStudioCodeText;
    case SourceCodeEditor::VisualStudio:
        return SourceEditorVisualStudioText;
    case SourceCodeEditor::SystemDefault:
        return SourceEditorSystemDefaultText;
    }
}

uint32 SourcePosition(uint32 value) noexcept {
    return value == 0 ? SourceFirstPosition : value;
}

} // namespace

SourceCodeAccess::SourceCodeAccess(Allocator& allocator, source_code::SourceCodeLauncher& launcher,
                                   const config::ConfigContext* settings,
                                   EditorNotifications& notifications) noexcept
    : allocator_(allocator), launcher_(launcher), settings_(settings),
      notifications_(notifications), projectDirectory_(allocator), pendingPath_(allocator) {
}

Result<void> SourceCodeAccess::SetProjectDirectory(StringView directory) noexcept {
    auto assigned = projectDirectory_.TryAssign(directory);
    if (!assigned) {
        projectDirectory_ = String(allocator_);
    }

    return assigned;
}

Result<void> SourceCodeAccess::OpenFileAtLine(StringView path, uint32 line,
                                              uint32 column) noexcept {
    const SourceCodeEditor editor = Editor();
    // 새 열기가 앞의 대기 열기를 바꾼다(32.125절 d2-D2).
    ClearPendingOpen();
    Result<void> opened = path.IsEmpty() ? Result<void>::Failure(ErrorCode::InvalidArgument)
                                         : launcher_.CheckSourceFile(path);
    if (opened) {
        switch (editor) {
        case SourceCodeEditor::VisualStudioCode:
            opened = OpenInVisualStudioCode(path, line, column);
            break;
        case SourceCodeEditor::VisualStudio:
            opened = OpenInVisualStudio(path, line, column);
            break;
        case SourceCodeEditor::SystemDefault:
            opened = launcher_.OpenWithDefaultApp(path);
            break;
        }
    }

    if (!opened) {
        ReportFailure(path, editor, opened.Error());
    }

    return opened;
}

SourceCodeEditor SourceCodeAccess::Editor() const noexcept {
    if (settings_ != nullptr) {
        if (const void* value =
                settings_->FindSettings(GeneratedType<SourceCodeAccessSettings>::Id());
            value != nullptr) {
            return static_cast<const SourceCodeAccessSettings*>(value)->editor;
        }
    }

    return SourceCodeEditor::VisualStudioCode;
}

Result<void> SourceCodeAccess::OpenVisualStudioCodeUrl(StringView url, StringView path) noexcept {
    ClearPendingOpen();
    Result<void> opened = path.IsEmpty() || !url.StartsWith(VisualStudioCodeUrlScheme)
                              ? Result<void>::Failure(ErrorCode::InvalidArgument)
                              : launcher_.CheckSourceFile(path);
    if (opened) {
        const StringView arguments[] = {VisualStudioCodeOpenUrlOption, VisualStudioCodeEndOfOptions,
                                        url};
        opened = LaunchVisualStudioCode(arguments);
    }

    if (!opened) {
        ReportFailure(path, SourceCodeEditor::VisualStudioCode, opened.Error());
    }

    return opened;
}

void SourceCodeAccess::ReportFailure(StringView path, SourceCodeEditor editor,
                                     ErrorCode error) noexcept {
    Log::Warning(LogEditorFramework, "Could not open {Path} in {Editor} ({Error})", path,
                 SourceEditorLogName(editor), ErrorCodeName(error));
    ui::NotificationInfo info(allocator_);
    info.text = Text::Format(SourceOpenFailedText, {{"Path", Text::FromValue(path)},
                                                    {"Editor", Text(SourceEditorText(editor))}});
    info.subText = Text::FromValue(ErrorCodeName(error));
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications_.AddShowLogLink(info);
    // 띄우지 못하면 Add가 Warning을 남긴다(27.5절 2).
    (void)notifications_.Add(Move(info));
}

void SourceCodeAccess::Tick(double nowSeconds) noexcept {
    if (!pending_) {
        return;
    }

    if (!pendingTimed_) {
        pendingTimed_ = true;
        pendingStartSeconds_ = nowSeconds;
        pendingAttemptSeconds_ = nowSeconds;
        return;
    }

    if (nowSeconds - pendingStartSeconds_ >= PendingTimeoutSeconds) {
        Log::Warning(LogEditorFramework,
                     "Visual Studio did not become ready to move to line {Line} of {Path}",
                     pendingLine_, pendingPath_.View());
        ClearPendingOpen();
        return;
    }

    if (nowSeconds - pendingAttemptSeconds_ < PendingRetrySeconds) {
        return;
    }

    pendingAttemptSeconds_ = nowSeconds;
    const auto running =
        launcher_.OpenInRunningVisualStudio(pendingPath_.View(), pendingLine_, pendingColumn_);
    if (!running) {
        Log::Warning(LogEditorFramework,
                     "Could not move to line {Line} of {Path} in Visual Studio ({Error})",
                     pendingLine_, pendingPath_.View(), ErrorCodeName(running.Error()));
        ClearPendingOpen();
        return;
    }

    switch (running.Value()) {
    case source_code::VisualStudioOpen::Opened:
        ClearPendingOpen();
        break;
    case source_code::VisualStudioOpen::OpenedWithoutLine:
        NoteOpenedWithoutLine(pendingPath_.View(), pendingLine_);
        ClearPendingOpen();
        break;
    case source_code::VisualStudioOpen::NoInstance:
    case source_code::VisualStudioOpen::Busy:
        break;
    }
}

Result<void> SourceCodeAccess::OpenInVisualStudioCode(StringView path, uint32 line,
                                                      uint32 column) noexcept {
    auto location =
        TryFormat(allocator_, "{}:{}:{}", path, SourcePosition(line), SourcePosition(column));
    if (!location) {
        return Result<void>::Failure(location.Error());
    }

    StringView arguments[VisualStudioCodeArgumentCount];
    usize count = 0;
    if (!projectDirectory_.IsEmpty()) {
        arguments[count++] = projectDirectory_.View();
    }

    arguments[count++] = VisualStudioCodeGotoOption;
    arguments[count++] = location.Value().View();
    return LaunchVisualStudioCode(Span<const StringView>(arguments, count));
}

Result<void> SourceCodeAccess::LaunchVisualStudioCode(Span<const StringView> arguments) noexcept {
    String executable(allocator_);
    if (auto found = launcher_.FindVisualStudioCode(executable); !found) {
        return found;
    }

    auto launched = launcher_.Launch(executable.View(), arguments);
    if (!launched) {
        return Result<void>::Failure(launched.Error());
    }

    NoteLaunch(launched.Value(), SourceEditorLogName(SourceCodeEditor::VisualStudioCode));
    return Result<void>::Success();
}

Result<void> SourceCodeAccess::OpenInVisualStudio(StringView path, uint32 line,
                                                  uint32 column) noexcept {
    const uint32 targetLine = SourcePosition(line);
    const uint32 targetColumn = SourcePosition(column);
    const auto running = launcher_.OpenInRunningVisualStudio(path, targetLine, targetColumn);
    if (!running) {
        return Result<void>::Failure(running.Error());
    }

    switch (running.Value()) {
    case source_code::VisualStudioOpen::Opened:
        return Result<void>::Success();
    case source_code::VisualStudioOpen::OpenedWithoutLine:
        NoteOpenedWithoutLine(path, targetLine);
        return Result<void>::Success();
    case source_code::VisualStudioOpen::Busy:
        return SetPendingOpen(path, targetLine, targetColumn);
    case source_code::VisualStudioOpen::NoInstance:
        break;
    }

    String devenv(allocator_);
    if (auto found = launcher_.FindVisualStudio(devenv); !found) {
        return found;
    }

    // devenv는 Windows 구분자를 받는다(`//server` 꼴이 스위치로 읽히지 않게 — UE
    // MakePlatformFilename).
    String windowsPath(allocator_);
    if (auto copied = windowsPath.TryAssign(path); !copied) {
        return copied;
    }

    if (auto replaced = windowsPath.TryReplace("/", "\\", StringComparison::CaseSensitive);
        !replaced) {
        return Result<void>::Failure(replaced.Error());
    }

    const StringView arguments[] = {VisualStudioEditOption, windowsPath.View()};
    auto launched = launcher_.Launch(devenv.View(), arguments);
    if (!launched) {
        return Result<void>::Failure(launched.Error());
    }

    NoteLaunch(launched.Value(), SourceEditorLogName(SourceCodeEditor::VisualStudio));
    return SetPendingOpen(path, targetLine, targetColumn);
}

Result<void> SourceCodeAccess::SetPendingOpen(StringView path, uint32 line,
                                              uint32 column) noexcept {
    if (auto copied = pendingPath_.TryAssign(path); !copied) {
        ClearPendingOpen();
        return copied;
    }

    pendingLine_ = line;
    pendingColumn_ = column;
    pending_ = true;
    pendingTimed_ = false;
    return Result<void>::Success();
}

void SourceCodeAccess::ClearPendingOpen() noexcept {
    pending_ = false;
    pendingTimed_ = false;
    pendingPath_.Clear();
}

void SourceCodeAccess::NoteOpenedWithoutLine(StringView path, uint32 line) noexcept {
    Log::Warning(LogEditorFramework,
                 "Visual Studio opened {Path} but could not move to line {Line}", path, line);
}

void SourceCodeAccess::NoteLaunch(const source_code::SourceLaunch& launched,
                                  StringView editor) noexcept {
    if (!launched.boundToParentJob || jobWarned_) {
        return;
    }

    jobWarned_ = true;
    Log::Warning(LogEditorFramework,
                 "{Editor} was started inside the editor's job and closes when that job ends",
                 editor);
}

} // namespace rocks::editor
