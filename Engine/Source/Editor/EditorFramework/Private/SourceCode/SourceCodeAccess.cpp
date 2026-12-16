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

    return "an unknown editor";
}

const TextLiteral& SourceEditorText(SourceCodeEditor editor) noexcept {
    switch (editor) {
    case SourceCodeEditor::VisualStudio:
        return SourceEditorVisualStudioText;
    case SourceCodeEditor::SystemDefault:
        return SourceEditorSystemDefaultText;
    case SourceCodeEditor::VisualStudioCode:
        break;
    }

    return SourceEditorVisualStudioCodeText;
}

uint32 SourcePosition(uint32 value) noexcept {
    return value == 0 ? SourceFirstPosition : value;
}

} // namespace

SourceCodeAccess::SourceCodeAccess(Allocator& allocator, source_code::SourceCodeLauncher& launcher,
                                   const config::ConfigContext* settings,
                                   EditorNotifications& notifications) noexcept
    : allocator_(allocator), launcher_(launcher), settings_(settings),
      notifications_(notifications), projectDirectory_(allocator) {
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
    SourceCodeEditor editor = SourceCodeEditor::VisualStudioCode;
    if (settings_ != nullptr) {
        if (const void* value =
                settings_->FindSettings(GeneratedType<SourceCodeAccessSettings>::Id());
            value != nullptr) {
            editor = static_cast<const SourceCodeAccessSettings*>(value)->editor;
        }
    }

    Result<void> opened = Result<void>::Success();
    if (path.IsEmpty()) {
        opened = Result<void>::Failure(ErrorCode::InvalidArgument);
    } else if (editor == SourceCodeEditor::SystemDefault) {
        opened = launcher_.OpenWithDefaultApp(path);
    } else if (editor == SourceCodeEditor::VisualStudio) {
        // EI6f4d2(DTE)가 채운다.
        opened = Result<void>::Failure(ErrorCode::Unsupported);
    } else {
        String executable(allocator_);
        opened = launcher_.FindVisualStudioCode(executable);
        if (opened) {
            auto location = TryFormat(allocator_, "{}:{}:{}", path, SourcePosition(line),
                                      SourcePosition(column));
            if (!location) {
                opened = Result<void>::Failure(location.Error());
            } else {
                StringView arguments[VisualStudioCodeArgumentCount];
                usize count = 0;
                if (!projectDirectory_.IsEmpty()) {
                    arguments[count++] = projectDirectory_.View();
                }

                arguments[count++] = VisualStudioCodeGotoOption;
                arguments[count++] = location.Value().View();
                opened =
                    launcher_.Launch(executable.View(), Span<const StringView>(arguments, count));
            }
        }
    }

    if (opened) {
        return opened;
    }

    Log::Warning(LogEditorFramework, "Could not open {Path} in {Editor} ({Error})", path,
                 SourceEditorLogName(editor), ErrorCodeName(opened.Error()));
    ui::NotificationInfo info(allocator_);
    info.text = Text::Format(SourceOpenFailedText, {{"Path", Text::FromValue(path)},
                                                    {"Editor", Text(SourceEditorText(editor))}});
    info.subText = Text::FromValue(ErrorCodeName(opened.Error()));
    info.defaultState = ui::NotificationCompletionState::Fail;
    (void)notifications_.AddShowLogLink(info);
    // 띄우지 못하면 Add가 Warning을 남긴다(27.5절 2).
    (void)notifications_.Add(Move(info));
    return opened;
}

} // namespace rocks::editor
