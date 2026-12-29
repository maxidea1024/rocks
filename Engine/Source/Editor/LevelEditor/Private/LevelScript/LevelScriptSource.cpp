#include "LevelScriptSource.h"

#include <Core/Move.h>
#include <Localization/Loc.h>

namespace rocks::editor {

namespace level_script_source_file {

namespace {

constexpr TextLiteral BaseInCorePackageText =
    Loc("LevelEditor.LevelScript.BaseInCorePackage",
        "The default level script class {Base} is a Sparks class, and the core package {Package} "
        "cannot derive from Sparks classes. Use a C++ class as the default, or change the package "
        "to the full profile.");
constexpr TextLiteral BaseNotOpenText =
    Loc("LevelEditor.LevelScript.BaseNotOpen",
        "The default level script class {Base} cannot be derived from. Declare it as an open "
        "class.");
constexpr TextLiteral BaseNotExtensibleText =
    Loc("LevelEditor.LevelScript.BaseNotExtensible",
        "The default level script class {Base} cannot be extended in Sparks. Choose a class that "
        "Sparks can see and derive from, and that has no abstract functions.");
constexpr TextLiteral BaseNotDependencyText =
    Loc("LevelEditor.LevelScript.BaseNotDependency",
        "The default level script class {Base} is in the package {BasePackage}. Add {BasePackage} "
        "to the dependencies of the package {Package}.");

bool IsSparksClass(const LevelScriptBase& base) noexcept {
    return !base.modulePath.IsEmpty();
}

// parts를 순서대로 out 끝에 붙인다.
template <typename... Parts>
Result<void> AppendAll(String& out, const Parts&... parts) noexcept {
    const StringView values[] = {StringView(parts)...};
    for (const StringView part : values) {
        if (auto added = out.TryAppend(part); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

} // namespace level_script_source_file

using namespace level_script_source_file;

LevelScriptBaseProblem CheckLevelScriptBase(const LevelScriptTarget& target,
                                            const LevelScriptBase& base) noexcept {
    if (!IsSparksClass(base)) {
        return base.canDerive ? LevelScriptBaseProblem::None
                              : LevelScriptBaseProblem::NotExtensible;
    }

    if (!target.fullProfile) {
        return LevelScriptBaseProblem::CorePackage;
    }

    if (!base.canDerive) {
        return LevelScriptBaseProblem::NotOpen;
    }

    if (base.packageName == target.packageName) {
        return LevelScriptBaseProblem::None;
    }

    for (const StringView dependency : target.dependencies) {
        if (dependency == base.packageName) {
            return LevelScriptBaseProblem::None;
        }
    }

    return LevelScriptBaseProblem::NotDependency;
}

Text LevelScriptBaseProblemText(LevelScriptBaseProblem problem, const LevelScriptTarget& target,
                                const LevelScriptBase& base) noexcept {
    const Text baseName = Text::FromValue(base.className);
    const Text package = Text::FromValue(target.packageName);
    switch (problem) {
    case LevelScriptBaseProblem::None:
        break;
    case LevelScriptBaseProblem::CorePackage:
        return Text::Format(BaseInCorePackageText, {{"Base", baseName}, {"Package", package}});
    case LevelScriptBaseProblem::NotOpen:
        return Text::Format(BaseNotOpenText, {{"Base", baseName}});
    case LevelScriptBaseProblem::NotExtensible:
        return Text::Format(BaseNotExtensibleText, {{"Base", baseName}});
    case LevelScriptBaseProblem::NotDependency:
        return Text::Format(BaseNotDependencyText,
                            {{"Base", baseName},
                             {"BasePackage", Text::FromValue(base.packageName)},
                             {"Package", package}});
    }

    return {};
}

Result<void> MakeLevelScriptSource(const LevelScriptTarget& target, const LevelScriptBase& base,
                                   String& out) noexcept {
    if (target.className.IsEmpty() || base.className.IsEmpty() ||
        target.className == base.className ||
        CheckLevelScriptBase(target, base) != LevelScriptBaseProblem::None) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    String text(out.GetAllocator());
    auto made = Result<void>::Success();
    if (IsSparksClass(base)) {
        // 같은 패키지의 모듈은 패키지 이름 없이 import한다(SparksLanguage 3.4절).
        const bool samePackage = base.packageName == target.packageName;
        made = AppendAll(text, "import ", samePackage ? StringView() : base.packageName,
                         samePackage ? "" : ".", base.modulePath, ";\n\n");
    }

    if (made) {
        made = AppendAll(text, "class ", target.className, " : ", base.className,
                         " {\n    on Start() {\n    }\n}\n");
    }

    if (made) {
        out = Move(text);
    }

    return made;
}

} // namespace rocks::editor
