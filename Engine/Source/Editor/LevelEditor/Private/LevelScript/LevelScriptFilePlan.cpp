#include "LevelScriptFilePlan.h"

#include "LevelScriptNames.h"

#include <Core/FileError.h>
#include <Core/Move.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/Loc.h>
#include <Platform/File.h>
#include <SparksTools/LevelScriptWorkspace.h>

namespace rocks::editor {

namespace level_script_file_plan_file {

namespace {

using sparks::tools::LevelScriptClass;
using sparks::tools::LevelScriptFileCheck;
using sparks::tools::LevelScriptPathState;
using sparks::tools::LevelScriptWorkspace;

constexpr usize ScriptPathBytes = 512;
constexpr usize PackageTextBytes = 256;
constexpr char ScriptPathSeparator = '/';
constexpr char ScriptNameSeparator = '.';
constexpr StringView ScriptFileExtension = ".spark";
constexpr StringView ScriptPackageFile = "SparksPackage.json5";
// 프로젝트 이름을 패키지 이름으로 쓸 수 없을 때의 이름이다.
constexpr StringView FallbackPackageName = "Game";
// 엔진 패키지의 이름이라 쓸 수 없다(SparksLanguage SD60).
constexpr StringView EngineScriptPackage = "Rocks";
constexpr usize MaxScriptPackageNameBytes = 56;

constexpr TextLiteral ScriptRejectedText =
    Loc("LevelEditor.LevelScript.FileRejected",
        "The level script could not be made because it would not compile. {Reason}");

// 만들 수 있는 이름을 찾는 동안의 상태다. 대리자가 이것 하나만 잡는다.
struct NameSearch {
    const LevelScriptWorkspace* scripts = nullptr;
    const LevelScriptBase* base = nullptr;
    LevelScriptTarget target;
    usize package = 0;
    // 마지막 이름 앞의 경로다(끝 '/' 포함).
    StringView folder;
    StringBuilderBase* path = nullptr;
    String* source = nullptr;
    String* reason = nullptr;
    ErrorCode error = ErrorCode::None;
    bool rejected = false;

    // name이 쓰이는지다. 오류와 거부는 찾기를 끝내려고 쓰이지 않는다고 답하고, 부른 쪽이 상태를
    // 본다.
    bool IsTaken(StringView name) noexcept {
        path->Clear();
        path->Append(folder);
        path->Append(name);
        if (path->HasFailed()) {
            return Fail(path->Status().Error());
        }

        if (scripts->PathState(package, path->View()) == LevelScriptPathState::LevelScript) {
            return true;
        }

        if (name == base->className) {
            return true;
        }

        target.className = name;
        if (auto made = MakeLevelScriptSource(target, *base, *source); !made) {
            return Fail(made.Error());
        }

        auto checked = scripts->CheckNewFile(package, path->View(), source->View(), *reason);
        if (!checked) {
            return Fail(checked.Error());
        }

        rejected = checked.Value() == LevelScriptFileCheck::Rejected;
        return checked.Value() == LevelScriptFileCheck::NameTaken;
    }

    bool Fail(ErrorCode code) noexcept {
        error = code;
        return false;
    }
};

usize LastNameStart(StringView path) noexcept {
    usize start = path.ByteCount();
    while (start > 0 && path.Data()[start - 1] != ScriptPathSeparator) {
        --start;
    }

    return start;
}

// 모듈 경로와 클래스 이름을 도구 이름으로 잇는다.
Result<void> MakeToolName(StringView path, String& out) noexcept {
    StringBuilder<ScriptPathBytes> name(out.GetAllocator());
    for (usize at = 0; at < path.ByteCount(); ++at) {
        const char value = path.Data()[at];
        const char put = value == ScriptPathSeparator ? ScriptNameSeparator : value;
        name.Append(StringView(&put, 1));
    }

    const usize start = LastNameStart(path);
    name.Append(StringView(&ScriptNameSeparator, 1));
    name.Append(StringView(path.Data() + start, path.ByteCount() - start));
    return name.HasFailed() ? Result<void>::Failure(name.Status().Error())
                            : out.TryAssign(name.View());
}

// 있는 파일이면 AlreadyExists다. 쓰다가 실패하면 만든 파일을 지운다.
Result<void> WriteNewTextFile(platform::FileSystem& files, StringView path,
                              StringView text) noexcept {
    auto folder = Path::Parent(path);
    if (!folder) {
        return Result<void>::Failure(folder.Error());
    }

    if (const auto made =
            platform::MakeDirectoryTree(files, folder.Value().Data(), folder.Value().ByteCount());
        !made) {
        return Result<void>::Failure(FileErrorCode(made));
    }

    platform::File file;
    if (const auto opened =
            file.Open(files, path.Data(), path.ByteCount(), platform::FileOpenMode::CreateNew);
        !opened) {
        return Result<void>::Failure(FileErrorCode(opened));
    }

    platform::FileStatus status = file.WriteAll(text.Data(), text.ByteCount()).status;
    const platform::FileStatus closed = file.Close();
    status = status ? closed : status;
    if (!status) {
        (void)files.Delete(path.Data(), path.ByteCount());
        return Result<void>::Failure(FileErrorCode(status));
    }

    return Result<void>::Success();
}

} // namespace

} // namespace level_script_file_plan_file

using namespace level_script_file_plan_file;

Result<void> FindLevelScriptPackages(const LevelScriptWorkspace& scripts,
                                     const LevelScriptPlace& place, Array<usize>& out) noexcept {
    out.Clear();
    Array<usize> found(out.GetAllocator());
    usize nearest = scripts.PackageCount();
    for (usize index = 0; index < scripts.PackageCount(); ++index) {
        const StringView root = scripts.Package(index).root;
        auto holdsLevel = Path::IsUnder(out.GetAllocator(), place.levelFolder, root);
        if (!holdsLevel) {
            return Result<void>::Failure(holdsLevel.Error());
        }

        // 레벨을 담은 패키지끼리는 서로 조상이므로 경로가 긴 쪽이 가깝다.
        if (holdsLevel.Value() && (nearest == scripts.PackageCount() ||
                                   root.ByteCount() > scripts.Package(nearest).root.ByteCount())) {
            nearest = index;
        }

        auto owned = Path::IsUnder(out.GetAllocator(), root, place.ownerFolder);
        for (const StringView plugin : place.pluginFolders) {
            if (!owned || !owned.Value()) {
                break;
            }

            auto inPlugin = Path::IsUnder(out.GetAllocator(), root, plugin);
            owned = inPlugin ? Result<bool>::Success(!inPlugin.Value()) : Move(inPlugin);
        }

        if (!owned) {
            return Result<void>::Failure(owned.Error());
        }

        if (owned.Value()) {
            if (auto pushed = found.TryPushBack(index); !pushed) {
                return pushed;
            }
        }
    }

    if (nearest != scripts.PackageCount()) {
        found.Clear();
        if (auto pushed = found.TryPushBack(nearest); !pushed) {
            return pushed;
        }
    }

    out = Move(found);
    return Result<void>::Success();
}

LevelScriptBase ResolveLevelScriptBase(const LevelScriptWorkspace& scripts,
                                       StringView toolName) noexcept {
    LevelScriptBase base;
    LevelScriptClass found;
    if (scripts.FindClass(toolName, found)) {
        base.className = found.name;
        base.packageName = scripts.Package(found.package).name;
        base.modulePath = found.modulePath;
        base.canDerive = found.open && found.levelScript;
        return base;
    }

    base.className = toolName;
    base.canDerive = scripts.CanDerive(toolName);
    return base;
}

Result<bool> PlanLevelScriptFile(const LevelScriptWorkspace& scripts, usize package,
                                 StringView path, const LevelScriptBase& base,
                                 LevelScriptFilePlan& out, Text& problem) noexcept {
    Allocator& allocator = out.file.GetAllocator();
    LevelScriptFilePlan plan(allocator);
    LevelScriptClass existing;
    if (scripts.PathState(package, path, &existing) == LevelScriptPathState::LevelScript) {
        plan.exists = true;
        StringBuilder<ScriptPathBytes> name(allocator);
        name.AppendFormat("{}.{}", existing.modulePath, existing.name);
        if (name.HasFailed()) {
            return Result<bool>::Failure(name.Status().Error());
        }

        if (!plan.toolName.TryAssign(name.View()) || !plan.file.TryAssign(existing.file)) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        out = Move(plan);
        return Result<bool>::Success(true);
    }

    const auto info = scripts.Package(package);
    const usize start = LastNameStart(path);
    const StringView name(path.Data() + start, path.ByteCount() - start);
    StringBuilder<ScriptPathBytes> made(allocator);
    String reason(allocator);
    NameSearch search;
    search.scripts = &scripts;
    search.base = &base;
    search.target = {.className = name,
                     .packageName = info.name,
                     .fullProfile = info.fullProfile,
                     .dependencies = info.dependencies};
    search.package = package;
    search.folder = StringView(path.Data(), start);
    search.path = &made;
    search.source = &plan.source;
    search.reason = &reason;
    // manifest가 틀린 패키지의 profile과 dependencies는 믿을 수 없다. 그 까닭은 CheckNewFile이
    // 답한다.
    if (info.valid) {
        const LevelScriptBaseProblem unusable = CheckLevelScriptBase(search.target, base);
        if (unusable != LevelScriptBaseProblem::None) {
            problem = LevelScriptBaseProblemText(unusable, search.target, base);
            return Result<bool>::Success(false);
        }
    } else {
        auto checked = scripts.CheckNewFile(package, path, {}, reason);
        if (!checked) {
            return Result<bool>::Failure(checked.Error());
        }

        problem = Text::Format(ScriptRejectedText, {{"Reason", Text::FromValue(reason.View())}});
        return Result<bool>::Success(false);
    }

    String picked(allocator);
    NameSearch* searching = &search;
    auto found = PickLevelScriptName(
        name, LevelScriptNameQuery::CreateLambda([searching](StringView candidate) noexcept {
            return searching->IsTaken(candidate);
        }),
        picked);
    if (search.error != ErrorCode::None) {
        return Result<bool>::Failure(search.error);
    }

    if (!found) {
        return Result<bool>::Failure(found.Error());
    }

    if (search.rejected) {
        problem = Text::Format(ScriptRejectedText, {{"Reason", Text::FromValue(reason.View())}});
        return Result<bool>::Success(false);
    }

    if (auto named = MakeToolName(made.View(), plan.toolName); !named) {
        return Result<bool>::Failure(named.Error());
    }

    StringBuilder<ScriptPathBytes> file(allocator);
    file.AppendFormat("{}/{}{}", info.root, made.View(), ScriptFileExtension);
    if (file.HasFailed()) {
        return Result<bool>::Failure(file.Status().Error());
    }

    if (auto assigned = plan.file.TryAssign(file.View()); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    out = Move(plan);
    return Result<bool>::Success(true);
}

Result<void> WriteLevelScriptFile(platform::FileSystem& files,
                                  const LevelScriptFilePlan& plan) noexcept {
    return WriteNewTextFile(files, plan.file.View(), plan.source.View());
}

Result<void> CreateProjectScriptsPackage(platform::FileSystem& files, StringView projectFolder,
                                         StringView projectName, String& folder) noexcept {
    Allocator& allocator = folder.GetAllocator();
    LevelScriptNameDraft name(allocator);
    if (auto made = MakeLevelScriptName(projectName, FallbackPackageName, name); !made) {
        return made;
    }

    StringView package = name.text.View();
    if (package.ByteCount() > MaxScriptPackageNameBytes ||
        EqualsIgnoringAsciiCase(package, EngineScriptPackage)) {
        package = FallbackPackageName;
    }

    auto root = Path::Combine(allocator, projectFolder, ProjectScriptsFolder);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    auto file = Path::Combine(allocator, root.Value().View(), ScriptPackageFile);
    if (!file) {
        return Result<void>::Failure(file.Error());
    }

    StringBuilder<PackageTextBytes> text(allocator);
    text.AppendFormat("{{\n    name: \"{}\",\n    sparks: 1,\n    profile: \"core\"\n}}\n",
                      package);
    if (text.HasFailed()) {
        return Result<void>::Failure(text.Status().Error());
    }

    if (auto written = WriteNewTextFile(files, file.Value().View(), text.View()); !written) {
        return written;
    }

    folder = Move(root.Value());
    return Result<void>::Success();
}

} // namespace rocks::editor
