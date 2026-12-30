#pragma once

#include <TestSupport/Test.h>
#include <Core/Commandlet/Commandlet.h>
#include <Core/FileRead.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Localization/TextMemory.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>

// text-* 명령 시험이 나눠 쓰는 도우미다(임시 저장소 폴더, 명령 출력 모으기, `--root=` 인자).
namespace rocks::texttooltest {

// 모듈을 적지 않은 가장 작은 플러그인 기술자다(그 플러그인의 모듈은 모두 게임 모듈로 본다).
inline constexpr StringView PluginDescriptorText =
    "{\"fileVersion\": 1, \"version\": 1, \"versionName\": \"1\", \"friendlyName\": \"Test\"}\n";

// 작업 폴더 아래 시험 전용 폴더다(소멸 때 지운다). 이름은 실행·시험마다 다르다.
struct CommandScratch {
    CommandScratch() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-texttoolcmd-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        (void)platform::PhysicalFileSystem().MakeDirectory(root, length);
    }

    ~CommandScratch() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, length);
    }

    StringView View() const noexcept {
        return StringView(root, length);
    }

    String Path(StringView relative) const {
        String path(TextAllocator());
        CHECK(path.TryAssign(View()));
        CHECK(path.TryAppend("/"));
        CHECK(path.TryAppend(relative));
        return path;
    }

    // relative 파일에 bytes를 쓴다(없는 부모 폴더를 만든다).
    void Write(StringView relative, StringView bytes) const {
        const String path = Path(relative);
        usize slash = 0;
        for (usize index = 0; index < path.View().ByteCount(); ++index) {
            slash = path.View().Data()[index] == '/' ? index : slash;
        }

        CHECK(
            platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path.View().Data(), slash));
        platform::File file;
        CHECK(file.Open(platform::PhysicalFileSystem(), path.View().Data(), path.View().ByteCount(),
                        platform::FileOpenMode::CreateAlways));
        const platform::FileTransfer written = file.WriteAll(bytes.Data(), bytes.ByteCount());
        CHECK(written.status);
        CHECK(file.Close());
    }

    void MakeFolder(StringView relative) const {
        const String path = Path(relative);
        CHECK(platform::MakeDirectoryTree(platform::PhysicalFileSystem(), path.View().Data(),
                                          path.View().ByteCount()));
    }

    // 파일 내용이다. 없으면 "<missing>"이다.
    String Read(StringView relative) const {
        Array<uint8> bytes(TextAllocator());
        bool existed = false;
        CHECK(ReadWholeFile(platform::PhysicalFileSystem(), Path(relative).View(), 1u << 20, bytes,
                            existed));
        String text(TextAllocator());
        CHECK(text.TryAssign(
            existed ? StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size())
                    : StringView("<missing>")));
        return text;
    }

    char root[160]{};
    usize length = 0;
};

// 명령 출력을 모은다.
struct CapturedOutput {
    CapturedOutput() : out(TextAllocator()), err(TextAllocator()) {
    }

    static Result<void> Write(void* context, CommandletStream stream, StringView text) noexcept {
        auto& self = *static_cast<CapturedOutput*>(context);
        return (stream == CommandletStream::Output ? self.out : self.err).TryAppend(text);
    }

    String out;
    String err;
};

// `<option><scratch>[/<relative>]` 인자다(기본은 `--root=<scratch>`).
inline String RootArgument(const CommandScratch& scratch,
                           StringView option = "--root=", StringView relative = StringView()) {
    String argument(TextAllocator());
    CHECK(argument.TryAssign(option));
    CHECK(argument.TryAppend(scratch.View()));
    if (!relative.IsEmpty()) {
        CHECK(argument.TryAppend("/"));
        CHECK(argument.TryAppend(relative));
    }

    return argument;
}

// 언어 파일 하나의 몇 번째 읽기 열기 직전에 그 파일을 바꾸는 실제 파일 시스템 wrapper다(검사와
// 다시 읽기 사이에 번역자가 고친 것과 같다).
class EditingFileSystem final : public platform::FileSystem {
public:
    EditingFileSystem(const CommandScratch& scratch, StringView relative, StringView bytes,
                      usize editAtOpen) noexcept
        : scratch_(scratch), relative_(relative), bytes_(bytes), editAtOpen_(editAtOpen) {
    }

    platform::FileStatus Open(const char* path, usize pathBytes, platform::FileOpenMode mode,
                              platform::FileHandle*& out) noexcept override {
        if (mode == platform::FileOpenMode::ReadExisting &&
            StringView(path, pathBytes).EndsWith(relative_, StringComparison::CaseSensitive)) {
            ++opens_;
            if (opens_ == editAtOpen_) {
                scratch_.Write(relative_, bytes_);
            }
        }

        return inner_.Open(path, pathBytes, mode, out);
    }

    platform::FileStatus FileExists(const char* path, usize pathBytes,
                                    bool& exists) noexcept override {
        return inner_.FileExists(path, pathBytes, exists);
    }

    platform::FileStatus Delete(const char* path, usize pathBytes) noexcept override {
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

    platform::FileStatus EnumerateDirectory(const char* path, usize pathBytes,
                                            platform::DirectoryVisitor visitor,
                                            void* context) noexcept override {
        return inner_.EnumerateDirectory(path, pathBytes, visitor, context);
    }

    platform::FileStatus Move(const char* from, usize fromBytes, const char* to, usize toBytes,
                              bool replaceExisting) noexcept override {
        return inner_.Move(from, fromBytes, to, toBytes, replaceExisting);
    }

    platform::FileStatus Replace(const char* from, usize fromBytes, const char* to,
                                 usize toBytes) noexcept override {
        return inner_.Replace(from, fromBytes, to, toBytes);
    }

    platform::FileStatus SyncDirectory(const char* path, usize pathBytes) noexcept override {
        return inner_.SyncDirectory(path, pathBytes);
    }

    usize Opens() const noexcept {
        return opens_;
    }

private:
    platform::FileSystem& inner_ = platform::PhysicalFileSystem();
    const CommandScratch& scratch_;
    StringView relative_;
    StringView bytes_;
    usize editAtOpen_ = 0;
    usize opens_ = 0;
};

} // namespace rocks::texttooltest
