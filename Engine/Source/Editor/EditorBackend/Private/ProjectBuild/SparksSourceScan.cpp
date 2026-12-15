#include <ContentHashing/ContentHasher.h>
#include <Core/FileError.h>
#include <Platform/Memory.h>
#include <EditorBackend/ProjectBuild/SparksSourceScan.h>
#include <Platform/File.h>

namespace rocks::editor {
namespace {

// 최상위에서 빼는 폴더 이름이다(Rocks.Build GameProjectLayout.ExcludedTopDirectories).
constexpr StringView ExcludedTopDirectories[] = {"out", "Saved", "Intermediate"};
constexpr usize ExcludedTopDirectoryCount =
    sizeof(ExcludedTopDirectories) / sizeof(ExcludedTopDirectories[0]);

bool IsSeparator(char value) noexcept {
    return value == '/' || value == '\\';
}

bool IsDotFolder(StringView name) noexcept {
    return name.ByteCount() > 1 && name.Data()[0] == '.';
}

bool IsExcludedTop(StringView name) noexcept {
    for (usize at = 0; at < ExcludedTopDirectoryCount; ++at) {
        if (EqualsIgnoringAsciiCase(name, ExcludedTopDirectories[at])) {
            return true;
        }
    }

    return false;
}

// 훑기 상태다(경로 칸 하나를 깊이마다 늘였다 줄인다).
struct ScanState {
    platform::FileSystem* files = nullptr;
    char path[SparksSourceScanPathBytes]{};
    usize pathBytes = 0;
    // 지금 폴더의 깊이다(프로젝트 폴더 = 0).
    uint32 depth = 0;
    // 프로젝트 폴더 경로의 byte 수다(상대 경로는 그 뒤 '/' 다음부터).
    usize rootBytes = 0;
    SparksSourceScan* out = nullptr;
    // 원천 폴더 알림이다(없으면 null).
    SparksSourceFolderVisitor visitor = nullptr;
    void* visitorContext = nullptr;
    // 내려간 폴더에서 난 오류다(Descend가 열거를 멈출 때 둔다).
    ErrorCode error = ErrorCode::None;
};

Result<void> ScanFolder(ScanState& state) noexcept;

struct FolderVisit {
    ScanState* state = nullptr;
    // 이 폴더에서 본 하위 폴더 수다(두 번째 열거에서 차례로 내려간다).
    uint32 folders = 0;
};

// 원천 파일 하나의 fingerprint 몫이다: (상대 경로, 크기, 수정 시각)의 BLAKE3 앞 8 byte.
uint64 SparksSourceFingerprint(const ScanState& state, StringView name,
                               const platform::FileInfo& info) noexcept {
    ContentHasher hasher;
    if (state.pathBytes > state.rootBytes) {
        // 프로젝트 폴더 뒤 '/'를 빼고 하위 폴더 경로와 '/'를 넣는다.
        hasher.Update(
            Span<const uint8>(reinterpret_cast<const uint8*>(state.path) + state.rootBytes + 1,
                              state.pathBytes - state.rootBytes - 1));
        constexpr uint8 Separator = '/';
        hasher.Update(Span<const uint8>(&Separator, 1));
    }

    hasher.Update(Span<const uint8>(reinterpret_cast<const uint8*>(name.Data()), name.ByteCount()));
    uint8 values[sizeof(uint64) + sizeof(int64)];
    platform::MemoryCopy(values, &info.size, sizeof(uint64));
    platform::MemoryCopy(values + sizeof(uint64), &info.modifiedTicks, sizeof(int64));
    hasher.Update(Span<const uint8>(values, sizeof(values)));
    const ContentHash hash = hasher.Finish();
    uint64 head = 0;
    platform::MemoryCopy(&head, hash.bytes, sizeof(head));
    return head;
}

void NoteFile(ScanState& state, StringView name, const platform::FileInfo& info) noexcept {
    if (!IsSparksSourceFileName(name)) {
        return;
    }

    const bool package = EqualsIgnoringAsciiCase(name, SparksPackageFileName);
    state.out->fingerprint += SparksSourceFingerprint(state, name, info);

    if (package) {
        ++state.out->packages;
    } else {
        ++state.out->sources;
    }

    if (info.modifiedTicks > state.out->newestModifiedTicks) {
        state.out->newestModifiedTicks = info.modifiedTicks;
    }
}

// 폴더 하나의 항목을 본다: 파일은 센다. 하위 폴더는 Descend가 따로 내려간다.
bool VisitFiles(const platform::DirectoryEntry& entry, void* context) noexcept {
    auto& visit = *static_cast<FolderVisit*>(context);
    const StringView name(entry.name, entry.nameBytes);
    if (entry.info.isLink) {
        return true;
    }

    if (entry.info.type == platform::FileType::Directory) {
        ++visit.folders;
        return true;
    }

    if (entry.info.type == platform::FileType::File) {
        NoteFile(*visit.state, name, entry.info);
    }

    return true;
}

// 하위 폴더 하나에 내려간다(빠지는 폴더·링크는 건너뛴다).
bool Descend(const platform::DirectoryEntry& entry, void* context) noexcept {
    auto& state = *static_cast<ScanState*>(context);
    const StringView name(entry.name, entry.nameBytes);
    if (entry.info.isLink || entry.info.type != platform::FileType::Directory ||
        IsDotFolder(name) || (state.depth == 0 && IsExcludedTop(name))) {
        return true;
    }

    const usize saved = state.pathBytes;
    if (saved + 1 + name.ByteCount() + 1 > sizeof(state.path)) {
        state.error = ErrorCode::CapacityExceeded;
        return false;
    }

    state.path[state.pathBytes++] = '/';
    for (usize at = 0; at < name.ByteCount(); ++at) {
        state.path[state.pathBytes++] = name.Data()[at];
    }

    state.path[state.pathBytes] = '\0';
    ++state.depth;
    auto scanned = ScanFolder(state);
    --state.depth;
    state.pathBytes = saved;
    state.path[state.pathBytes] = '\0';
    if (!scanned) {
        state.error = scanned.Error();
        return false;
    }

    return true;
}

Result<void> ScanFolder(ScanState& state) noexcept {
    FolderVisit visit{.state = &state};
    const uint32 before = state.out->packages + state.out->sources;
    if (const platform::FileStatus listed =
            state.files->EnumerateDirectory(state.path, state.pathBytes, &VisitFiles, &visit);
        !listed) {
        return Result<void>::Failure(FileErrorCode(listed));
    }

    if (state.visitor != nullptr && state.out->packages + state.out->sources != before) {
        // 프로젝트 폴더 뒤 '/'를 뺀 상대 경로다(프로젝트 폴더 자신은 빈 문자열).
        const StringView relative = state.pathBytes > state.rootBytes
                                        ? StringView(state.path + state.rootBytes + 1,
                                                     state.pathBytes - state.rootBytes - 1)
                                        : StringView();
        state.visitor(relative, state.visitorContext);
    }

    if (visit.folders == 0) {
        return Result<void>::Success();
    }

    // 하위 폴더는 둘째 열거에서 내려간다. 열거 중 재귀는 OS 핸들을 깊이만큼 쥐지만 경로 칸 하나로
    // 끝난다(할당 없음).
    if (const platform::FileStatus listed =
            state.files->EnumerateDirectory(state.path, state.pathBytes, &Descend, &state);
        !listed) {
        return Result<void>::Failure(FileErrorCode(listed));
    }

    if (state.error != ErrorCode::None) {
        return Result<void>::Failure(state.error);
    }

    return Result<void>::Success();
}

} // namespace

bool IsSparksSourceFileName(StringView name) noexcept {
    // 확장자는 SparksTools Workspace와 같다(대소문자 구분, 확장자만인 이름 제외). 패키지 기술자는
    // Rocks.Build가 File.Exists로 찾으므로 Windows에서 대소문자를 가리지 않는다.
    return EqualsIgnoringAsciiCase(name, SparksPackageFileName) ||
           (name.ByteCount() > SparksSourceExtension.ByteCount() &&
            name.EndsWith(SparksSourceExtension, StringComparison::CaseSensitive));
}

bool IsSparksExcludedPath(StringView relative, bool directory) noexcept {
    usize start = 0;
    uint32 segment = 0;
    while (start < relative.ByteCount()) {
        usize end = start;
        while (end < relative.ByteCount() && !IsSeparator(relative.Data()[end])) {
            ++end;
        }

        const StringView name(relative.Data() + start, end - start);
        const bool last = end >= relative.ByteCount();
        const bool folder = !last || directory;
        if (!name.IsEmpty() && folder) {
            if (IsDotFolder(name) || (segment == 0 && IsExcludedTop(name))) {
                return true;
            }
        }

        if (!name.IsEmpty()) {
            ++segment;
        }

        start = end + 1;
    }

    return false;
}

Result<void> ScanSparksSources(platform::FileSystem& files, StringView projectDirectory,
                               SparksSourceScan& out) noexcept {
    return ScanSparksSources(files, projectDirectory, out, nullptr, nullptr);
}

Result<void> ScanSparksSources(platform::FileSystem& files, StringView projectDirectory,
                               SparksSourceScan& out, SparksSourceFolderVisitor visitor,
                               void* context) noexcept {
    out = SparksSourceScan{};
    if (projectDirectory.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ScanState state;
    usize bytes = projectDirectory.ByteCount();
    while (bytes > 1 && IsSeparator(projectDirectory.Data()[bytes - 1])) {
        --bytes;
    }

    if (bytes + 1 > sizeof(state.path)) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (usize at = 0; at < bytes; ++at) {
        state.path[at] = projectDirectory.Data()[at];
    }

    state.pathBytes = bytes;
    state.rootBytes = bytes;
    state.files = &files;
    state.out = &out;
    state.visitor = visitor;
    state.visitorContext = context;
    if (auto scanned = ScanFolder(state); !scanned) {
        out = SparksSourceScan{};
        return scanned;
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
