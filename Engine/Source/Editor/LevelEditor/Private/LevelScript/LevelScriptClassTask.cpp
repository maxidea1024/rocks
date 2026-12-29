#include "LevelScriptClassTask.h"

#include <Core/Error.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Localization/Loc.h>
#include <Object/ClassRef.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>
#include <World/World.h>

namespace rocks::editor {

namespace level_script_class_task_file {

namespace {

constexpr TextLiteral WaitingLiteral =
    Loc("LevelEditor.LevelScript.Waiting", "Waiting for the level script to compile");
constexpr TextLiteral AddedLiteral =
    Loc("LevelEditor.LevelScript.Added", "The level script was added to the level");
constexpr TextLiteral NotLevelScriptText =
    Loc("LevelEditor.LevelScript.NotLevelScript",
        "The class {Class} does not derive from LevelScript.");
constexpr TextLiteral CannotAssignText =
    Loc("LevelEditor.LevelScript.CannotAssign",
        "The class {Class} could not be added to the level ({Error}).");

Text CannotAssign(StringView toolName, ErrorCode error) noexcept {
    return Text::Format(CannotAssignText, {{"Class", Text::FromValue(toolName)},
                                           {"Error", Text::FromValue(ErrorCodeName(error))}});
}

} // namespace

} // namespace level_script_class_task_file

using namespace level_script_class_task_file;

LevelScriptClassTask::LevelScriptClassTask(Allocator& allocator, TypeRegistry& types) noexcept
    : types_(types), toolName_(allocator) {
}

Result<void> LevelScriptClassTask::Initialize(StringView toolName) noexcept {
    return toolName_.TryAssign(toolName);
}

Text LevelScriptClassTask::WaitingText() const noexcept {
    return Text(WaitingLiteral);
}

Text LevelScriptClassTask::DoneText() const noexcept {
    return Text(AddedLiteral);
}

bool LevelScriptClassTask::IsObsolete(EditorLevelSession& levels) const noexcept {
    return !levels.GetWorld()->GetLevelScript(levels.Level()).IsNull();
}

LevelScriptWaitResult LevelScriptClassTask::Try(EditorLevelSession& levels,
                                                Text& problem) noexcept {
    ClassReferenceTextFailure failure{};
    auto type =
        ParseClassReferenceText(types_, toolName_.View(), ObjectTypeIdOf<LevelScript>(), &failure);
    if (!type) {
        if (failure == ClassReferenceTextFailure::NotDerived ||
            failure == ClassReferenceTextFailure::NotAClass) {
            problem =
                Text::Format(NotLevelScriptText, {{"Class", Text::FromValue(toolName_.View())}});
        } else if (type.Error() != ErrorCode::NotFound) {
            problem = CannotAssign(toolName_.View(), type.Error());
        }

        return LevelScriptWaitResult::Pending;
    }

    CommandHeader header;
    header.document = levels.Document()->Id();
    const CommandResult made = levels.StructureCommands().SetLevelScript(
        header, levels.Level(), ClassRef<LevelScript>(type.Value()), true);
    if (made.IsSuccess() || !made.created.IsNull()) {
        return LevelScriptWaitResult::Done;
    }

    if (made.issue == CommandIssue::Busy) {
        return LevelScriptWaitResult::Busy;
    }

    // 고친 클래스가 다시 컴파일되면 될 수 있다.
    problem = CannotAssign(toolName_.View(), made.error);
    return LevelScriptWaitResult::Pending;
}

} // namespace rocks::editor
