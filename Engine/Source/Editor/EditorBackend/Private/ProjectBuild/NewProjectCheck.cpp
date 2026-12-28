#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/NewProjectCheck.h>
#include <Platform/File.h>
#include <Projects/ProjectLocation.h>

// 이름 규칙은 `new-project` 명령(Programs/Rocks.Build.Cli NewProjectCommand.cs ValidateName)과
// 같다. 명령이 마지막에 다시 본다.
namespace rocks::editor {

namespace {

// 엔진 모듈과 소문자로 namespace가 되는 이름이다. 모두 대소문자를 가리지 않고 견준다.
constexpr StringView EngineProjectNames[] = {"Rocks", "RocksSdk", "Engine", "Core", "Std", "Posix"};

// Windows 장치 이름이다. COM과 LPT 뒤에는 숫자 하나가 온다.
constexpr StringView DeviceProjectNames[] = {"CON", "PRN", "AUX", "NUL"};
constexpr StringView NumberedDeviceProjectNames[] = {"COM", "LPT"};

// 표준 C와 플랫폼 헤더의 매크로다.
constexpr StringView MacroProjectNames[] = {"errno", "stdin",     "stdout", "stderr", "near",
                                            "far",   "interface", "linux",  "unix",   "small",
                                            "hyper", "pascal",    "cdecl"};

// C++23의 키워드와 대체 토큰이다. 이름 규칙에 걸리는 짧은 것은 뺐다.
constexpr StringView KeywordProjectNames[] = {
    "alignas",       "alignof",     "and",          "and_eq",    "asm",       "auto",
    "bitand",        "bitor",       "bool",         "break",     "case",      "catch",
    "char",          "char8_t",     "char16_t",     "char32_t",  "class",     "compl",
    "concept",       "const",       "consteval",    "constexpr", "constinit", "const_cast",
    "continue",      "co_await",    "co_return",    "co_yield",  "decltype",  "default",
    "delete",        "double",      "dynamic_cast", "else",      "enum",      "explicit",
    "export",        "extern",      "false",        "float",     "for",       "friend",
    "goto",          "inline",      "int",          "long",      "mutable",   "namespace",
    "new",           "noexcept",    "not",          "not_eq",    "nullptr",   "operator",
    "or_eq",         "private",     "protected",    "public",    "register",  "reinterpret_cast",
    "requires",      "return",      "short",        "signed",    "sizeof",    "static",
    "static_assert", "static_cast", "struct",       "switch",    "template",  "this",
    "thread_local",  "throw",       "true",         "try",       "typedef",   "typeid",
    "typename",      "union",       "unsigned",     "using",     "virtual",   "void",
    "volatile",      "wchar_t",     "while",        "xor",       "xor_eq"};

constexpr StringView DefaultProjectName = "MyProject";
constexpr uint32 MaxDefaultProjectNumber = 999;

bool IsUpperLetter(char value) noexcept {
    return value >= 'A' && value <= 'Z';
}

bool IsProjectNameDigit(char value) noexcept {
    return value >= '0' && value <= '9';
}

bool IsProjectNameByte(char value) noexcept {
    return IsUpperLetter(value) || (value >= 'a' && value <= 'z') || IsProjectNameDigit(value) ||
           value == '_';
}

bool IsListedName(StringView name, Span<const StringView> names) noexcept {
    for (const StringView listed : names) {
        if (EqualsIgnoringAsciiCase(name, listed)) {
            return true;
        }
    }

    return false;
}

bool IsReservedProjectName(StringView name) noexcept {
    for (const StringView device : NumberedDeviceProjectNames) {
        if (name.ByteCount() == device.ByteCount() + 1 && name.StartsWith(device) &&
            IsProjectNameDigit(name.Data()[device.ByteCount()])) {
            return true;
        }
    }

    return IsListedName(name, EngineProjectNames) || IsListedName(name, DeviceProjectNames) ||
           IsListedName(name, MacroProjectNames) || IsListedName(name, KeywordProjectNames);
}

NewProjectProblem CheckProjectName(StringView name, StringView templateName) noexcept {
    if (name.IsEmpty()) {
        return NewProjectProblem::NameMissing;
    }

    if (name.Contains(" ")) {
        return NewProjectProblem::NameHasSpace;
    }

    if (!IsUpperLetter(name.Data()[0])) {
        return NewProjectProblem::NameStart;
    }

    for (usize index = 0; index < name.ByteCount(); ++index) {
        if (!IsProjectNameByte(name.Data()[index])) {
            return NewProjectProblem::NameCharacters;
        }
    }

    if (name.ByteCount() < MinProjectNameLength || name.ByteCount() > MaxProjectNameLength) {
        return NewProjectProblem::NameLength;
    }

    if (IsReservedProjectName(name)) {
        return NewProjectProblem::NameReserved;
    }

    return !templateName.IsEmpty() && name.Contains(templateName)
               ? NewProjectProblem::NameHasTemplate
               : NewProjectProblem::None;
}

// 폴더 하나의 이름으로 쓸 수 없는지다. Windows는 끝의 빈칸과 점을 없앤 폴더를 만들어, 검사한
// 폴더와 만든 폴더가 달라진다.
bool IsBadFolderName(StringView name) noexcept {
    constexpr StringView Forbidden = ROCKS_PLATFORM_WINDOWS ? "<>:\"|?*" : "";
    for (usize index = 0; index < name.ByteCount(); ++index) {
        const char value = name.Data()[index];
        if (static_cast<uint8>(value) < 0x20 || Forbidden.Contains(StringView(&value, 1))) {
            return true;
        }
    }

    return ROCKS_PLATFORM_WINDOWS && name != "." && name != ".." &&
           (name.EndsWith(" ") || name.EndsWith("."));
}

bool HasBadFolderName(StringView location) noexcept {
    const auto folders = Path::Components(location);
    if (!folders) {
        return true;
    }

    for (const StringView folder : folders.Value()) {
        if (IsBadFolderName(folder)) {
            return true;
        }
    }

    return false;
}

bool IsAbsoluteFolder(StringView location) noexcept {
    const auto root = location.IsEmpty() ? Result<PathRoot>::Failure(ErrorCode::InvalidArgument)
                                         : Path::Root(location);
    return root &&
           (root.Value() == PathRoot::PosixRoot || root.Value() == PathRoot::WindowsDriveAbsolute ||
            root.Value() == PathRoot::WindowsUnc);
}

// 둘 다 정규화한 경로다. Windows의 파일 이름은 대소문자를 가리지 않는다.
bool IsInsideFolder(StringView path, StringView folder) noexcept {
    if (path.ByteCount() < folder.ByteCount()) {
        return false;
    }

    const StringView head = path.SliceBytes(0, folder.ByteCount());
    const bool isSame =
        ROCKS_PLATFORM_WINDOWS ? EqualsIgnoringAsciiCase(head, folder) : head == folder;
    return isSame &&
           (path.ByteCount() == folder.ByteCount() || path.Data()[folder.ByteCount()] == '/' ||
            path.Data()[folder.ByteCount()] == '\\');
}

// path(정규화한 경로)가 folder 안이면 problem, 아니거나 folder가 비면 None이다.
Result<NewProjectProblem> CheckOutsideFolder(Allocator& allocator, StringView path,
                                             StringView folder,
                                             NewProjectProblem problem) noexcept {
    using Outcome = Result<NewProjectProblem>;
    if (folder.IsEmpty()) {
        return Outcome::Success(NewProjectProblem::None);
    }

    const auto normalized = Path::Normalize(allocator, folder);
    if (!normalized) {
        return Outcome::Failure(normalized.Error());
    }

    return Outcome::Success(
        IsInsideFolder(path, normalized.Value().View()) ? problem : NewProjectProblem::None);
}

// path가 폴더도 파일도 아니면 참이다(빈 폴더도 참).
bool IsFreeFolder(StringView path) noexcept {
    platform::FileSystem& files = platform::PhysicalFileSystem();
    platform::FileInfo info;
    const platform::FileStatus status = files.Stat(path.Data(), path.ByteCount(), info);
    if (!status) {
        return status.code == platform::FileCode::NotFound;
    }

    if (info.type != platform::FileType::Directory) {
        return false;
    }

    bool isEmpty = true;
    const platform::FileStatus listed = files.EnumerateDirectory(
        path.Data(), path.ByteCount(),
        [](const platform::DirectoryEntry&, void* context) noexcept {
            *static_cast<bool*>(context) = false;
            return false;
        },
        &isEmpty);
    return listed && isEmpty;
}

// 위치가 파일이거나 읽을 수 없는지다. 아직 없는 폴더는 만들 때 생긴다.
bool IsUnusableLocation(StringView location) noexcept {
    platform::FileInfo info;
    const platform::FileStatus status =
        platform::PhysicalFileSystem().Stat(location.Data(), location.ByteCount(), info);
    return status ? info.type != platform::FileType::Directory
                  : status.code != platform::FileCode::NotFound;
}

} // namespace

Result<NewProjectProblem> CheckNewProject(Allocator& allocator,
                                          const NewProjectPlace& place) noexcept {
    using Outcome = Result<NewProjectProblem>;
    if (!IsAbsoluteFolder(place.location) || HasBadFolderName(place.location) ||
        IsUnusableLocation(place.location)) {
        return Outcome::Success(NewProjectProblem::BadLocation);
    }

    if (const NewProjectProblem problem = CheckProjectName(place.name, place.templateName);
        problem != NewProjectProblem::None) {
        return Outcome::Success(problem);
    }

    auto folder = Path::Join(allocator, place.location, place.name);
    if (!folder) {
        return folder.Error() == ErrorCode::OutOfMemory
                   ? Outcome::Failure(folder.Error())
                   : Outcome::Success(NewProjectProblem::BadLocation);
    }

    const StringView path = folder.Value().View();
    const usize fileBytes = 1 + place.name.ByteCount() + ProjectDescriptorExtension.ByteCount();
    const auto length = path.TryCountCodePoints();
    if (!length || length.Value() + fileBytes > MaxProjectPathLength) {
        return Outcome::Success(NewProjectProblem::PathTooLong);
    }

    auto outside =
        CheckOutsideFolder(allocator, path, place.engineDirectory, NewProjectProblem::UnderEngine);
    if (outside && outside.Value() == NewProjectProblem::None) {
        outside = CheckOutsideFolder(allocator, path, place.sdkRoot, NewProjectProblem::UnderSdk);
    }

    if (!outside || outside.Value() != NewProjectProblem::None) {
        return outside;
    }

    return Outcome::Success(IsFreeFolder(path) ? NewProjectProblem::None
                                               : NewProjectProblem::FolderNotEmpty);
}

Result<void> CollectBadProjectNameCharacters(StringView name, String& out) noexcept {
    out.Clear();
    usize next = 0;
    for (usize start = 0; start < name.ByteCount(); start = next) {
        // UTF-8의 이어지는 byte까지가 한 글자다.
        next = start + 1;
        while (next < name.ByteCount() && (static_cast<uint8>(name.Data()[next]) & 0xC0) == 0x80) {
            ++next;
        }

        const StringView letter = name.SliceBytes(start, next - start);
        if ((letter.ByteCount() == 1 && IsProjectNameByte(letter.Data()[0])) ||
            out.View().Contains(letter, StringComparison::CaseSensitive)) {
            continue;
        }

        if (auto added = out.TryAppend(letter); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> MakeDefaultProjectName(Allocator& allocator, const NewProjectPlace& place,
                                    String& out) noexcept {
    NewProjectPlace tried = place;
    StringBuilder<> name(allocator);
    for (uint32 number = 1; number <= MaxDefaultProjectNumber; ++number) {
        name.Clear();
        Result<void> made = name.TryAppend(DefaultProjectName);
        if (made && number > 1) {
            made = name.TryAppendFormat("{}", number);
        }

        if (!made) {
            return made;
        }

        tried.name = name.View();
        auto problem = CheckNewProject(allocator, tried);
        if (!problem) {
            return Result<void>::Failure(problem.Error());
        }

        if (problem.Value() == NewProjectProblem::None) {
            return out.TryAssign(name.View());
        }

        // 다른 이름으로도 풀리지 않는 까닭이다.
        if (problem.Value() != NewProjectProblem::FolderNotEmpty) {
            break;
        }
    }

    return out.TryAssign(DefaultProjectName);
}

} // namespace rocks::editor
