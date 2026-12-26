#include <Projects/PluginCatalog.h>

#include "ProjectsAllocator.h"

#include <Core/Algorithms.h>
#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <Platform/File.h>
#include <Projects/DescriptorValues.h>

namespace rocks {

namespace {

// 훑지 않는 폴더 이름이다(C# PluginCatalog.Visit와 같다).
constexpr StringView SkippedFolders[] = {"bin", "obj", "out", ".git"};
// 플러그인이 쓸 수 없는 이름과 그 이름을 이미 쓰는 것이다(C# PluginCatalog와 같다). 콘텐츠 마운트와
// 에셋 원본 루트가 플러그인 이름을 그대로 쓴다(Docs/Design/AssetSystem 4.8절 2·7).
struct ReservedPluginName {
    StringView name;
    StringView use;
};

constexpr ReservedPluginName ReservedNames[] = {{"Game", "the '/Game' content mount"},
                                                {"Engine", "the '/Engine' content mount"},
                                                {"Project", "the 'Project' asset source root"}};
// 폴더 이름 조각 하나의 byte 상한이다(파일 시스템 이름 한도 255 + 여유).
constexpr usize MaxFolderNameBytes = 260;

bool IsFolderSeparator(char value) noexcept {
    return value == '/' || value == '\\';
}

// 폴더 하나의 자식 폴더 이름을 NUL로 이어 모은다.
struct ChildFolders {
    explicit ChildFolders(Allocator& allocator) noexcept : text(allocator), starts(allocator) {
    }

    StringView At(usize index) const noexcept {
        return StringView(text.Data() + starts[index]);
    }

    Array<char> text;
    Array<usize> starts;
    bool outOfMemory = false;
};

bool CollectChildFolder(const platform::DirectoryEntry& entry, void* raw) noexcept {
    auto& children = *static_cast<ChildFolders*>(raw);
    const StringView name(entry.name, entry.nameBytes);
    // link를 따라가 같은 플러그인을 두 번 찾거나 뿌리 밖을 읽지 않는다.
    if (entry.info.type != platform::FileType::Directory || entry.info.isLink) {
        return true;
    }

    for (const StringView skipped : SkippedFolders) {
        if (name == skipped) {
            return true;
        }
    }

    const usize start = children.text.Size();
    children.outOfMemory =
        children.outOfMemory || !children.starts.TryPushBack(start) ||
        !children.text.TryAppend(Span<const char>(name.Data(), name.ByteCount())) ||
        !children.text.TryPushBack('\0');
    return !children.outOfMemory;
}

} // namespace

// TryDiscover의 훑기 상태다(경로 칸 하나를 늘이고 줄이며 내려간다).
class PluginCatalogScan final {
public:
    explicit PluginCatalogScan(PluginCatalog& catalog) noexcept
        : catalog_(catalog), path_(detail::ProjectsAllocator()) {
    }

    // root 아래를 훑는다. 없는 뿌리는 건너뛴다.
    bool Run(StringView root, PluginOrigin origin) noexcept {
        path_.Clear();
        if (!path_.TryAppend(Span<const char>(root.Data(), root.ByteCount()))) {
            return OutOfMemory();
        }

        // 끝 구분자는 뗀다(이름은 마지막 경로 조각이다).
        while (path_.Size() > 1 && IsFolderSeparator(path_[path_.Size() - 1])) {
            (void)path_.TryResize(path_.Size() - 1);
        }

        platform::FileInfo info;
        if (!platform::PhysicalFileSystem().Stat(path_.Data(), path_.Size(), info) ||
            info.type != platform::FileType::Directory) {
            return true;
        }

        return Visit(origin);
    }

    ErrorCode Code() const noexcept {
        return code_;
    }

private:
    template <typename... Args>
    bool Fail(ErrorCode code, StringView format, const Args&... args) noexcept {
        FixedStringBuilder message{Span<char>(catalog_.error_, PluginCatalog::ErrorTextBytes - 1)};
        (void)message.TryAppendFormat(format, args...);
        catalog_.error_[message.ByteCount()] = '\0';
        code_ = code;
        return false;
    }

    bool OutOfMemory() noexcept {
        return Fail(ErrorCode::OutOfMemory, "Out of memory while discovering plugins");
    }

    StringView Path() const noexcept {
        return StringView(path_.Data(), path_.Size());
    }

    // path_ 폴더를 본다: `<이름>/<이름>.rocksplugin`이 있으면 읽고 끝, 없으면 자식 폴더로 내려간다.
    bool Visit(PluginOrigin origin) noexcept {
        const usize directoryBytes = path_.Size();
        usize nameStart = directoryBytes;
        while (nameStart != 0 && !IsFolderSeparator(path_[nameStart - 1])) {
            --nameStart;
        }

        // 이름 조각을 복사해 둔다(아래에서 path_가 늘면 주소가 바뀔 수 있다).
        char name[MaxFolderNameBytes];
        const usize nameBytes = directoryBytes - nameStart;
        if (nameBytes >= sizeof(name)) {
            return Fail(ErrorCode::CapacityExceeded, "Plugin folder name is too long: {}", Path());
        }

        for (usize index = 0; index < nameBytes; ++index) {
            name[index] = path_[nameStart + index];
        }

        const StringView folderName(name, nameBytes);
        if (!path_.TryPushBack('/') ||
            !path_.TryAppend(Span<const char>(folderName.Data(), folderName.ByteCount())) ||
            !path_.TryAppend(Span<const char>(PluginDescriptorExtension.Data(),
                                              PluginDescriptorExtension.ByteCount()))) {
            return OutOfMemory();
        }

        platform::FileInfo info;
        const bool found = platform::PhysicalFileSystem().Stat(path_.Data(), path_.Size(), info) &&
                           info.type == platform::FileType::File;
        if (found) {
            const bool added = Add(origin);
            (void)path_.TryResize(directoryBytes);
            return added;
        }

        (void)path_.TryResize(directoryBytes);
        Allocator& allocator = detail::ProjectsAllocator();
        ChildFolders children(allocator);
        if (const platform::FileStatus listed = platform::PhysicalFileSystem().EnumerateDirectory(
                path_.Data(), path_.Size(), CollectChildFolder, &children);
            !listed) {
            return children.outOfMemory
                       ? OutOfMemory()
                       : Fail(FileErrorCode(listed), "Plugin folder {} cannot be listed ({})",
                              Path(), StringView(ErrorCodeName(FileErrorCode(listed))));
        }

        if (children.outOfMemory) {
            return OutOfMemory();
        }

        algo::Sort(children.starts.View(), [&children](usize left, usize right) noexcept {
            return StringView::CompareBytes(StringView(children.text.Data() + left),
                                            StringView(children.text.Data() + right)) < 0;
        });
        for (usize index = 0; index < children.starts.Size(); ++index) {
            const StringView child = children.At(index);
            if (!path_.TryPushBack('/') ||
                !path_.TryAppend(Span<const char>(child.Data(), child.ByteCount()))) {
                return OutOfMemory();
            }

            if (!Visit(origin)) {
                return false;
            }

            (void)path_.TryResize(directoryBytes);
        }

        return true;
    }

    // path_ 기술자를 읽어 카탈로그에 더한다.
    bool Add(PluginOrigin origin) noexcept {
        auto made = UniquePtr<PluginDescriptor>::TryMake(detail::ProjectsAllocator());
        if (!made) {
            return OutOfMemory();
        }

        PluginDescriptor& plugin = *made.Value();
        if (auto read = plugin.TryRead(Path()); !read) {
            return Fail(read.Error(), "{}", plugin.ErrorText());
        }

        for (const ReservedPluginName& reserved : ReservedNames) {
            if (EqualsIgnoringAsciiCase(reserved.name, plugin.Name())) {
                return Fail(ErrorCode::CorruptData, "{}: plugin name '{}' is reserved for {}.",
                            plugin.FilePath(), plugin.Name(), reserved.use);
            }
        }

        for (const PluginCatalog::Entry& existing : catalog_.entries_) {
            if (EqualsIgnoringAsciiCase(existing.descriptor->Name(), plugin.Name())) {
                return Fail(ErrorCode::CorruptData, "{}: duplicate plugin '{}' (also at {}).",
                            plugin.FilePath(), plugin.Name(), existing.descriptor->FilePath());
            }
        }

        if (!catalog_.entries_.TryPushBack(
                PluginCatalog::Entry{.descriptor = Move(made.Value()), .origin = origin})) {
            return OutOfMemory();
        }

        return true;
    }

    PluginCatalog& catalog_;
    Array<char> path_;
    ErrorCode code_ = ErrorCode::None;
};

PluginCatalog::PluginCatalog() noexcept : entries_(detail::ProjectsAllocator()) {
}

PluginCatalog::~PluginCatalog() noexcept = default;

const PluginDescriptor& PluginCatalog::At(usize index) const noexcept {
    if (index >= entries_.Size()) {
        platform::Fatal("PluginCatalog::At index out of range");
    }

    return *entries_[index].descriptor;
}

PluginOrigin PluginCatalog::OriginAt(usize index) const noexcept {
    if (index >= entries_.Size()) {
        platform::Fatal("PluginCatalog::OriginAt index out of range");
    }

    return entries_[index].origin;
}

usize PluginCatalog::Find(StringView name) const noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].descriptor->Name() == name) {
            return index;
        }
    }

    return IndexNone;
}

StringView PluginCatalog::ErrorText() const noexcept {
    return StringView(error_);
}

Result<void> PluginCatalog::TryDiscover(Span<const StringView> engineRoots,
                                        StringView projectRoot) noexcept {
    entries_.Clear();
    error_[0] = '\0';
    PluginCatalogScan scan(*this);
    bool scanned = true;
    for (usize index = 0; scanned && index < engineRoots.Size(); ++index) {
        scanned = scan.Run(engineRoots[index], PluginOrigin::Engine);
    }

    if (scanned && !projectRoot.IsEmpty()) {
        scanned = scan.Run(projectRoot, PluginOrigin::Project);
    }

    if (!scanned) {
        entries_.Clear();
        return Result<void>::Failure(scan.Code());
    }

    algo::Sort(entries_.View(), [](const Entry& left, const Entry& right) noexcept {
        return StringView::CompareBytes(left.descriptor->Name(), right.descriptor->Name()) < 0;
    });
    return Result<void>::Success();
}

} // namespace rocks
