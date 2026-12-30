#include <EditorBackend/ProjectBuild/SparksPackageFolders.h>

#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/ProjectBuild/SparksSourceScan.h>
#include <Platform/File.h>

namespace rocks::editor {
namespace {

constexpr usize PackageFolderProblemBytes = 256;

bool IsFolderSeparator(char value) noexcept {
    return value == '/' || value == '\\';
}

StringView TrimSeparators(StringView path) noexcept {
    usize bytes = path.ByteCount();
    while (bytes > 1 && IsFolderSeparator(path.Data()[bytes - 1])) {
        --bytes;
    }

    return StringView(path.Data(), bytes);
}

// 두 폴더 경로가 같은지다. 구분자의 종류와 ASCII 대소문자를 가리지 않는다.
bool IsSameFolder(StringView left, StringView right) noexcept {
    if (left.ByteCount() != right.ByteCount()) {
        return false;
    }

    for (usize at = 0; at < left.ByteCount(); ++at) {
        const char a = left.Data()[at];
        const char b = right.Data()[at];
        const bool same = IsFolderSeparator(a)
                              ? IsFolderSeparator(b)
                              : EqualsIgnoringAsciiCase(StringView(&a, 1), StringView(&b, 1));
        if (!same) {
            return false;
        }
    }

    return true;
}

// 폴더 하나의 항목을 모은다.
struct FolderListing {
    FolderListing(platform::FileSystem& fileSystem, Allocator& allocator) noexcept
        : files(fileSystem), folder(allocator), folders(allocator), link(allocator) {
    }

    static bool Visit(const platform::DirectoryEntry& entry, void* context) noexcept {
        return static_cast<FolderListing*>(context)->Note(entry);
    }

    bool Note(const platform::DirectoryEntry& entry) noexcept {
        const StringView name(entry.name, entry.nameBytes);
        if (EqualsIgnoringAsciiCase(name, SparksPackageFileName) &&
            entry.info.type != platform::FileType::Directory) {
            package = true;
            packageLink = entry.info.isLink;
            return true;
        }

        // 링크가 아닌 파일은 볼 일이 없다. 링크의 type은 OS마다 달라(POSIX는 폴더 링크도
        // Directory가 아니다) 아래에서 대상을 본다.
        if (entry.info.type != platform::FileType::Directory && !entry.info.isLink) {
            return true;
        }

        String child(folder.GetAllocator());
        Result<void> made = child.TryAssign(folder.View());
        if (made) {
            made = child.TryAppend("/");
        }

        if (made) {
            made = child.TryAppend(name);
        }

        if (!made) {
            error = made.Error();
            return false;
        }

        const StringView relative(child.View().Data() + rootBytes + 1,
                                  child.ByteCount() - rootBytes - 1);
        if (IsSparksExcludedPath(relative, true) || IsSameFolder(child.View(), skip)) {
            return true;
        }

        if (entry.info.isLink) {
            // 파일 링크는 빌드 도구도 막지 않는다. 대상이 없는 링크도 폴더가 아니다.
            platform::FileInfo target;
            if (entry.info.type != platform::FileType::Directory &&
                (!files.Stat(child.View().Data(), child.ByteCount(), target) ||
                 target.type != platform::FileType::Directory)) {
                return true;
            }

            // 이 폴더가 패키지면 안의 링크는 여기서 볼 일이 아니다. 다 모은 뒤에 정한다.
            if (link.IsEmpty()) {
                link = Move(child);
            }

            return true;
        }

        if (auto pushed = folders.TryPushBack(Move(child)); !pushed) {
            error = pushed.Error();
            return false;
        }

        return true;
    }

    platform::FileSystem& files;
    String folder;
    usize rootBytes = 0;
    StringView skip;
    Array<String> folders;
    String link;
    bool package = false;
    bool packageLink = false;
    ErrorCode error = ErrorCode::None;
};

Result<bool> Refuse(StringView reason, StringView path, String& problem) noexcept {
    StringBuilder<PackageFolderProblemBytes> text(problem.GetAllocator());
    text.AppendFormat("{}: {}", path, reason);
    if (text.HasFailed()) {
        return Result<bool>::Failure(text.Status().Error());
    }

    if (auto assigned = problem.TryAssign(text.View()); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    return Result<bool>::Success(false);
}

Result<bool> CollectPackageFolders(platform::FileSystem& files, StringView project, StringView skip,
                                   Array<String>& found, String& problem) noexcept {
    Allocator& allocator = found.GetAllocator();
    Array<String> pending(allocator);
    String first(allocator);
    if (auto assigned = first.TryAssign(project); !assigned) {
        return Result<bool>::Failure(assigned.Error());
    }

    if (auto pushed = pending.TryPushBack(Move(first)); !pushed) {
        return Result<bool>::Failure(pushed.Error());
    }

    while (!pending.IsEmpty()) {
        auto next = pending.TryPopBack();
        FolderListing listing(files, allocator);
        listing.folder = Move(next.Value());
        listing.rootBytes = project.ByteCount();
        listing.skip = skip;
        const platform::FileStatus listed =
            files.EnumerateDirectory(listing.folder.View().Data(), listing.folder.ByteCount(),
                                     &FolderListing::Visit, &listing);
        if (listing.error != ErrorCode::None) {
            return Result<bool>::Failure(listing.error);
        }

        if (!listed) {
            return Result<bool>::Failure(FileErrorCode(listed));
        }

        const bool top = listing.folder.ByteCount() == project.ByteCount();
        if (listing.package && top) {
            return Refuse("the project folder is a Sparks package; put the Sparks packages in "
                          "folders below the project, such as Scripts",
                          project, problem);
        }

        if (listing.packageLink) {
            return Refuse("the SparksPackage.json5 in this folder is a link", listing.folder.View(),
                          problem);
        }

        if (listing.package) {
            if (auto pushed = found.TryPushBack(Move(listing.folder)); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }

            continue;
        }

        if (!listing.link.IsEmpty()) {
            return Refuse("Sparks packages are not looked for through links", listing.link.View(),
                          problem);
        }

        for (String& folder : listing.folders) {
            if (auto pushed = pending.TryPushBack(Move(folder)); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }
    }

    found.Sort([](const String& left, const String& right) noexcept {
        return StringView::CompareBytes(left.View(), right.View()) < 0;
    });
    return Result<bool>::Success(true);
}

} // namespace

Result<bool> FindSparksPackageFolders(platform::FileSystem& files, StringView projectDirectory,
                                      StringView skipFolder, Array<String>& out,
                                      String& problem) noexcept {
    out.Clear();
    problem.Clear();
    if (projectDirectory.IsEmpty()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    Array<String> found(out.GetAllocator());
    auto collected = CollectPackageFolders(files, TrimSeparators(projectDirectory),
                                           TrimSeparators(skipFolder), found, problem);
    if (collected && collected.Value()) {
        out = Move(found);
    }

    return collected;
}

} // namespace rocks::editor
