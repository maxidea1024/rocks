#include <Projects/ProjectLocation.h>

#include <Core/FileError.h>
#include <Core/Move.h>
#include <Platform/File.h>
#include <Platform/Path.h>
#include <Platform/Process.h>

namespace rocks {

namespace {

// 실행 파일 경로의 byte 상한이다(FindProjectDirectory).
constexpr usize ExecutablePathBytes = 4096;

// 경로의 구분자를 '/'로 바꿔 out에 쓴다.
Result<void> AssignForwardSlashes(StringView path, String& out) noexcept {
    if (auto assigned = out.TryAssign(path); !assigned) {
        return assigned;
    }

    auto replaced = out.TryReplace("\\", "/", StringComparison::CaseSensitive);
    return replaced ? Result<void>::Success() : Result<void>::Failure(replaced.Error());
}

// 디렉터리에서 이름 byte 순서로 첫 `*.rocksproject` 파일 이름(확장자 제외)을 찾는다.
struct ProjectScan {
    explicit ProjectScan(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    bool found = false;
    bool failed = false;
};

bool VisitProjectCandidate(const platform::DirectoryEntry& entry, void* raw) noexcept {
    constexpr StringView Extension = ProjectDescriptorExtension;
    auto& scan = *static_cast<ProjectScan*>(raw);
    const StringView name(entry.name, entry.nameBytes);
    if (entry.info.type != platform::FileType::File || name.ByteCount() <= Extension.ByteCount() ||
        !name.EndsWith(Extension, StringComparison::CaseSensitive)) {
        return true;
    }

    const StringView stem = name.TryLeftBytes(name.ByteCount() - Extension.ByteCount()).Value();
    bool earlier = !scan.found;
    if (!earlier) {
        const StringView current = scan.name.View();
        const usize count =
            stem.ByteCount() < current.ByteCount() ? stem.ByteCount() : current.ByteCount();
        usize index = 0;
        while (index < count && stem.Data()[index] == current.Data()[index]) {
            ++index;
        }

        earlier = index < count ? static_cast<uint8>(stem.Data()[index]) <
                                      static_cast<uint8>(current.Data()[index])
                                : stem.ByteCount() < current.ByteCount();
    }

    if (earlier) {
        scan.failed = scan.failed || !scan.name.TryAssign(stem);
        scan.found = true;
    }

    return true;
}

} // namespace

Result<void> FindProjectFrom(StringView start, String& directory, String& name) noexcept {
    Allocator& allocator = directory.GetAllocator();
    String current(allocator);
    if (auto assigned = AssignForwardSlashes(start, current); !assigned) {
        return assigned;
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    while (!current.IsEmpty()) {
        ProjectScan scan(allocator);
        const platform::FileStatus listed = files.EnumerateDirectory(
            current.Data(), current.ByteCount(), &VisitProjectCandidate, &scan);
        if (!listed && listed.code != platform::FileCode::NotFound) {
            return Result<void>::Failure(FileErrorCode(listed));
        }

        if (scan.failed) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (scan.found) {
            if (auto assigned = directory.TryAssign(current.View()); !assigned) {
                return assigned;
            }

            return name.TryAssign(scan.name.View());
        }

        // 부모 폴더로 올라간다(마지막 구분자 앞까지 — 루트에서 멈춘다).
        StringView parent;
        StringView leaf;
        if (!current.View().Split("/", parent, leaf, StringComparison::CaseSensitive,
                                  StringSearchDirection::FromEnd) ||
            parent.IsEmpty() || parent.EndsWith(":", StringComparison::CaseSensitive)) {
            break;
        }

        String next(allocator);
        if (auto assigned = next.TryAssign(parent); !assigned) {
            return assigned;
        }

        current = Move(next);
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

Result<void> ResolveProjectArgument(StringView argument, String& directory, String& name) noexcept {
    if (argument.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = directory.GetAllocator();
    String path(allocator);
    if (auto assigned = AssignForwardSlashes(argument, path); !assigned) {
        return assigned;
    }

    // 끝 '/'를 뗀다(루트 "/"와 드라이브 루트 "C:/"는 남긴다).
    StringView trimmed = path.View();
    while (trimmed.ByteCount() > 1 && trimmed.EndsWith("/", StringComparison::CaseSensitive) &&
           !trimmed.TryLeftBytes(trimmed.ByteCount() - 1)
                .Value()
                .EndsWith(":", StringComparison::CaseSensitive)) {
        trimmed = trimmed.TryLeftBytes(trimmed.ByteCount() - 1).Value();
    }

    platform::FileSystem& files = platform::PhysicalFileSystem();
    platform::FileInfo info;
    if (const platform::FileStatus stat = files.Stat(trimmed.Data(), trimmed.ByteCount(), info);
        !stat) {
        return Result<void>::Failure(
            stat.code == platform::FileCode::NotFound ? ErrorCode::NotFound : FileErrorCode(stat));
    }

    if (info.type == platform::FileType::File) {
        // 구분자가 없는 상대 경로("Scene.rocksproject")는 지금 폴더(".")다.
        StringView parent = ".";
        StringView leaf = trimmed;
        const bool separated = trimmed.Split("/", parent, leaf, StringComparison::CaseSensitive,
                                             StringSearchDirection::FromEnd);
        if (!separated) {
            leaf = trimmed;
        }

        if (!trimmed.EndsWith(ProjectDescriptorExtension, StringComparison::CaseSensitive) ||
            leaf.ByteCount() <= ProjectDescriptorExtension.ByteCount()) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        // 루트·드라이브 루트 바로 아래 기술자("/A.rocksproject"·"C:/A.rocksproject")는 폴더
        // "/"·"C:/"다.
        String folder(allocator);
        Result<void> assigned = folder.TryAssign(separated ? parent : StringView("."));
        if (assigned && separated &&
            (parent.IsEmpty() || parent.EndsWith(":", StringComparison::CaseSensitive))) {
            assigned = folder.TryAppend("/");
        }

        if (!assigned) {
            return assigned;
        }

        if (auto named = name.TryAssign(
                leaf.TryLeftBytes(leaf.ByteCount() - ProjectDescriptorExtension.ByteCount())
                    .Value());
            !named) {
            return named;
        }

        directory = Move(folder);
        return Result<void>::Success();
    }

    if (info.type != platform::FileType::Directory) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ProjectScan scan(allocator);
    if (const platform::FileStatus listed = files.EnumerateDirectory(
            trimmed.Data(), trimmed.ByteCount(), &VisitProjectCandidate, &scan);
        !listed) {
        return Result<void>::Failure(FileErrorCode(listed));
    }

    if (scan.failed) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    if (!scan.found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (auto assigned = directory.TryAssign(trimmed); !assigned) {
        return assigned;
    }

    return name.TryAssign(scan.name.View());
}

Result<void> FindProjectDirectory(String& directory, String& name) noexcept {
    char executable[ExecutablePathBytes];
    usize length = 0;
    if (const platform::FileStatus found =
            platform::GetExecutablePath(executable, sizeof(executable), length);
        !found) {
        return Result<void>::Failure(FileErrorCode(found));
    }

    // 실행 파일이 있는 폴더부터 찾는다.
    StringView folder;
    StringView file;
    String path(directory.GetAllocator());
    if (auto assigned = AssignForwardSlashes(StringView(executable, length), path); !assigned) {
        return assigned;
    }

    if (!path.View().Split("/", folder, file, StringComparison::CaseSensitive,
                           StringSearchDirection::FromEnd)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return FindProjectFrom(folder, directory, name);
}

} // namespace rocks
