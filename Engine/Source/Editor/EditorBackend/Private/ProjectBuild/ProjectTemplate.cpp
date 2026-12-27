#include <Core/Diagnostics/Log.h>
#include <Core/FileRead.h>
#include <Core/Text/Json.h>
#include <Core/Text/Path.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/ProjectBuildLog.h>
#include <EditorBackend/ProjectBuild/ProjectTemplate.h>
#include <Platform/File.h>

namespace rocks::editor {

namespace {

constexpr StringView TemplatesFolder = "Templates/Game";
constexpr StringView TemplateFileName = "Template.json";
constexpr int64 TemplateFileVersion = 1;
constexpr uint64 MaxTemplateFileBytes = 256 * 1024;

// Template.json의 키다(ProjectFiles 11.2절). 나머지 칸은 만드는 명령이 읽는다.
constexpr StringView TemplateVersionKey = "fileVersion";
constexpr StringView TemplateNameKey = "templateName";
constexpr StringView TemplateDescriptionKey = "description";
constexpr StringView TemplateDisplayNameKey = "displayName";
constexpr StringView TemplateCategoryKey = "category";
constexpr StringView TemplateSortKey = "sortKey";

// `Media/<templateName>` 뒤의 그림 파일 이름 끝이다.
constexpr StringView TemplateIconSuffix = ".svg";
constexpr StringView TemplatePreviewSuffix = "_Preview.svg";

// key의 글을 out에 담는다. 칸이 없으면 fallback이다. 글이 아니면 CorruptData다.
Result<void> ReadTemplateText(const JsonValue& root, StringView key, StringView fallback,
                              String& out) noexcept {
    const JsonValue value = root.Find(key);
    if (!value.IsValid()) {
        return out.TryAssign(fallback);
    }

    return value.IsString() ? out.TryAssign(value.GetString())
                            : Result<void>::Failure(ErrorCode::CorruptData);
}

// 선택 칸이다. 적었으면 비지 않아야 한다(`new-project`와 같은 규칙).
Result<void> ReadOptionalTemplateText(const JsonValue& root, StringView key, StringView fallback,
                                      String& out) noexcept {
    if (auto read = ReadTemplateText(root, key, fallback, out); !read) {
        return read;
    }

    return out.IsEmpty() ? Result<void>::Failure(ErrorCode::CorruptData) : Result<void>::Success();
}

// 그림 파일이 있으면 out에 경로를 담는다. 없으면 비운다.
Result<void> FindTemplatePicture(const ProjectTemplate& from, StringView suffix,
                                 String& out) noexcept {
    StringBuilder<> path(out.GetAllocator());
    if (auto made =
            path.TryAppendFormat("{}/Media/{}{}", from.directory, from.templateName, suffix);
        !made) {
        return made;
    }

    bool exists = false;
    const platform::FileStatus status = platform::PhysicalFileSystem().FileExists(
        path.View().Data(), path.View().ByteCount(), exists);
    if (!status || !exists) {
        out.Clear();
        return Result<void>::Success();
    }

    return out.TryAssign(path.View());
}

// 폴더 하나의 템플릿이다. Template.json이 없으면 found가 거짓이다.
Result<void> ReadProjectTemplate(Allocator& allocator, StringView folder, ProjectTemplate& out,
                                 bool& found) noexcept {
    found = false;
    StringBuilder<> path(allocator);
    if (auto made = path.TryAppendFormat("{}/{}", out.directory, TemplateFileName); !made) {
        return made;
    }

    Array<uint8> bytes(allocator);
    bool exists = false;
    if (auto read = ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxTemplateFileBytes,
                                  bytes, exists);
        !read || !exists) {
        return read;
    }

    JsonDocument document(allocator);
    const JsonError error =
        document.Parse(StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()));
    if (!error.Succeeded()) {
        return Result<void>::Failure(error.code == JsonErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::CorruptData);
    }

    const JsonValue root = document.Root();
    if (!root.IsObject()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    const JsonValue version = root.Find(TemplateVersionKey);
    const auto number = version.IsValid() && version.IsNumber()
                            ? version.TryGetInt64()
                            : Result<int64>::Failure(ErrorCode::CorruptData);
    if (!number || number.Value() != TemplateFileVersion) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    Result<void> read = ReadTemplateText(root, TemplateNameKey, {}, out.templateName);
    if (read && out.templateName.IsEmpty()) {
        read = Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (read) {
        read = ReadTemplateText(root, TemplateDescriptionKey, {}, out.description);
    }

    if (read) {
        read = ReadOptionalTemplateText(root, TemplateDisplayNameKey, out.templateName.View(),
                                        out.displayName);
    }

    if (read) {
        read = ReadOptionalTemplateText(root, TemplateCategoryKey, DefaultProjectTemplateCategory,
                                        out.category);
    }

    if (read) {
        read = ReadOptionalTemplateText(root, TemplateSortKey, folder, out.sortKey);
    }

    if (read) {
        read = FindTemplatePicture(out, TemplateIconSuffix, out.icon);
    }

    if (read) {
        read = FindTemplatePicture(out, TemplatePreviewSuffix, out.preview);
    }

    found = read.IsOk();
    return read;
}

bool ComesBefore(const ProjectTemplate& left, const ProjectTemplate& right) noexcept {
    const int order = StringView::CompareBytes(left.sortKey.View(), right.sortKey.View());
    return order != 0 ? order < 0
                      : StringView::CompareBytes(left.directory.View(), right.directory.View()) < 0;
}

} // namespace

Result<void> FindProjectTemplates(Allocator& allocator, StringView engineDirectory,
                                  Array<ProjectTemplate>& out) noexcept {
    out.Clear();
    if (engineDirectory.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto parent = Path::Parent(engineDirectory);
    if (!parent) {
        return Result<void>::Failure(parent.Error());
    }

    auto root = Path::Join(allocator, parent.Value(), TemplatesFolder);
    if (!root) {
        return Result<void>::Failure(root.Error());
    }

    Array<String> folders(allocator);
    bool exists = false;
    if (auto listed = ListDirectoryFolders(platform::PhysicalFileSystem(), root.Value().View(),
                                           folders, exists);
        !listed) {
        return listed;
    }

    for (const String& folder : folders) {
        ProjectTemplate made(allocator);
        StringBuilder<> path(allocator);
        Result<void> read = path.TryAppendFormat("{}/{}", root.Value(), folder);
        if (read) {
            read = made.directory.TryAssign(path.View());
        }

        bool found = false;
        if (read) {
            read = ReadProjectTemplate(allocator, folder.View(), made, found);
        }

        if (read && found) {
            read = out.TryPushBack(Move(made));
        }

        if (read) {
            continue;
        }

        if (read.Error() == ErrorCode::OutOfMemory) {
            out.Clear();
            return read;
        }

        Log::Warning(LogProjectBuild, "The project template '{Path}' could not be read ({Error})",
                     path.View(), ErrorCodeName(read.Error()));
    }

    out.Sort(ComesBefore);
    return Result<void>::Success();
}

} // namespace rocks::editor
