#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/Path.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <Platform/Process.h>
#include <SparksTools/SparksCommand.h>
#include <TestSupport/Test.h>

// `sparks` 명령 시험의 공용 준비다(Docs/Design/SparksTools/02-StagesStructure.ko.md 5절·7.3절):
// 출력 버퍼, 임시 폴더, 경로 표기.
namespace rocks::test::sparks_tools {

using namespace rocks::sparks::tools;

// 출력을 모으는 명령 출력 대상이다.
class BufferOutput final : public CommandOutput {
public:
    explicit BufferOutput(Allocator& allocator) noexcept : output(allocator), error(allocator) {
    }

    Result<void> WriteOutput(StringView text) noexcept override {
        return output.TryAppend(text);
    }

    Result<void> WriteError(StringView text) noexcept override {
        return error.TryAppend(text);
    }

    String output;
    String error;
};

// 시험마다 쓰는 임시 폴더다(끝에 지운다).
class TempFolder final {
public:
    explicit TempFolder(Allocator& allocator) noexcept : root_(allocator), allocator_(&allocator) {
        CHECK(root_.TryAppendFormat("rocks-sparks-tools-{}-{}", platform::CurrentProcessId(),
                                    platform::MonotonicTicks()));
    }

    ~TempFolder() noexcept {
        static_cast<void>(platform::DeleteDirectoryTree(platform::PhysicalFileSystem(),
                                                        root_.View().Data(), root_.ByteCount()));
    }

    StringView Root() const noexcept {
        return root_.View();
    }

    // relative(`/` 구분)에 content를 쓴다(폴더를 만든다). 옆에 쓴 뒤 교체한다 — 있던 파일을 바로
    // 자르면 백신·색인기가 방금 바뀐 그 파일을 열고 있는 순간에 실패할 수 있다. 교체는 그때도 된다.
    bool Write(StringView relative, StringView content) noexcept {
        platform::FileSystem& files = platform::PhysicalFileSystem();
        auto path = Path::Combine(*allocator_, root_.View(), relative);
        if (!path) {
            return false;
        }

        const StringView full = path.Value().View();
        usize slash = full.ByteCount();
        while (slash > 0 && full.Data()[slash - 1] != '/' && full.Data()[slash - 1] != '\\') {
            --slash;
        }

        if (slash > 0 && !platform::MakeDirectoryTree(files, full.Data(), slash - 1)) {
            return false;
        }

        String fresh(*allocator_);
        if (!fresh.TryAssign(full) || !fresh.TryAppend(".fresh")) {
            return false;
        }

        platform::File file;
        if (!file.Open(files, fresh.Data(), fresh.ByteCount(),
                       platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        const platform::FileTransfer written = file.WriteAll(content.Data(), content.ByteCount());
        const bool closed = static_cast<bool>(file.Close());
        return static_cast<bool>(written.status) && closed &&
               static_cast<bool>(files.Move(fresh.Data(), fresh.ByteCount(), full.Data(),
                                            full.ByteCount(), true));
    }

    // root 아래 relative의 경로다.
    String PathOf(StringView relative) const noexcept {
        auto path = Path::Combine(*allocator_, root_.View(), relative);
        CHECK(path);
        return path ? Move(path.Value()) : String(*allocator_);
    }

private:
    StringBuilder<128> root_;
    Allocator* allocator_;
};

inline constexpr StringView Manifest = "{ name: \"Game\", sparks: 1, profile: \"core\" }\n";

// 실제 파일 시스템 앞에 끼우는 시험 wrapper다: 잠금 파일(`*.lock`)을 CreateNew로 만든 직후 hook을
// 부르고(잠금 아래 동시 변경 — 시각에 기대지 않는 gate), Replace나 잠금 파일 지우기를 실패시킬 수
// 있다.
class HookedFileSystem final : public platform::FileSystem {
public:
    using Hook = void (*)(void* context) noexcept;

    platform::FileStatus Open(const char* path, usize pathBytes, platform::FileOpenMode mode,
                              platform::FileHandle*& out) noexcept override {
        const platform::FileStatus status = inner_.Open(path, pathBytes, mode, out);
        if (status && mode == platform::FileOpenMode::CreateNew && onLock != nullptr &&
            StringView(path, pathBytes).EndsWith(".lock", StringComparison::CaseSensitive)) {
            onLock(hookContext);
        }

        return status;
    }

    platform::FileStatus FileExists(const char* path, usize pathBytes,
                                    bool& exists) noexcept override {
        return inner_.FileExists(path, pathBytes, exists);
    }

    platform::FileStatus Delete(const char* path, usize pathBytes) noexcept override {
        if (failLockDelete &&
            StringView(path, pathBytes).EndsWith(".lock", StringComparison::CaseSensitive)) {
            return platform::FileStatus{platform::FileCode::AccessDenied, 0};
        }

        return inner_.Delete(path, pathBytes);
    }

    platform::FileStatus Stat(const char* path, usize pathBytes,
                              platform::FileInfo& info) noexcept override {
        return inner_.Stat(path, pathBytes, info);
    }

    platform::FileStatus DirectoryExists(const char* path, usize pathBytes,
                                         bool& exists) noexcept override {
        return inner_.DirectoryExists(path, pathBytes, exists);
    }

    platform::FileStatus MakeDirectory(const char* path, usize pathBytes) noexcept override {
        return inner_.MakeDirectory(path, pathBytes);
    }

    platform::FileStatus DeleteDirectory(const char* path, usize pathBytes) noexcept override {
        return inner_.DeleteDirectory(path, pathBytes);
    }

    platform::FileStatus EnumerateDirectory(const char* path, usize pathBytes,
                                            platform::DirectoryVisitor visitor,
                                            void* context) noexcept override {
        return inner_.EnumerateDirectory(path, pathBytes, visitor, context);
    }

    platform::FileStatus Move(const char* from, usize fromBytes, const char* to, usize toBytes,
                              bool replaceExisting) noexcept override {
        return inner_.Move(from, fromBytes, to, toBytes, replaceExisting);
    }

    platform::FileStatus Copy(const char* from, usize fromBytes, const char* to, usize toBytes,
                              bool replaceExisting) noexcept override {
        return inner_.Copy(from, fromBytes, to, toBytes, replaceExisting);
    }

    platform::FileStatus Replace(const char* from, usize fromBytes, const char* to,
                                 usize toBytes) noexcept override {
        if (failReplace) {
            return platform::FileStatus{platform::FileCode::AccessDenied, 0};
        }

        const platform::FileStatus status = inner_.Replace(from, fromBytes, to, toBytes);
        if (status && notDurableReplace) {
            return platform::FileStatus{platform::FileCode::NotDurable, 0};
        }

        return status;
    }

    platform::FileStatus SetModifiedTime(const char* path, usize pathBytes,
                                         int64 modifiedTicks) noexcept override {
        return inner_.SetModifiedTime(path, pathBytes, modifiedTicks);
    }

    platform::FileStatus SyncDirectory(const char* path, usize pathBytes) noexcept override {
        return inner_.SyncDirectory(path, pathBytes);
    }

    bool failReplace = false;
    bool failLockDelete = false;
    bool notDurableReplace = false; // 실제로 교체한 뒤 NotDurable을 돌려준다
    Hook onLock = nullptr;
    void* hookContext = nullptr;

private:
    platform::FileSystem& inner_ = platform::PhysicalFileSystem();
};

// 폴더 경로 표기(`\` → `/`)다 — 진단 경로 기대값을 만든다.
inline String Slashed(Allocator& allocator, StringView path) noexcept {
    // `\` 사이 구간을 통째로 붙인다(String은 UTF-8 sequence를 쪼개 붙일 수 없다).
    String out(allocator);
    usize run = 0;
    for (usize at = 0; at <= path.ByteCount(); ++at) {
        if (at < path.ByteCount() && path.Data()[at] != '\\') {
            continue;
        }

        CHECK(out.TryAppend(StringView(path.Data() + run, at - run)));
        if (at < path.ByteCount()) {
            CHECK(out.TryAppend("/"));
        }

        run = at + 1;
    }

    return out;
}

} // namespace rocks::test::sparks_tools
