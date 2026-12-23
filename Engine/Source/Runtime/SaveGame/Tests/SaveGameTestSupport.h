#pragma once

#include <Core/Containers/Array.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Hash/Crc32.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/File.h>
#include <SaveGame/FileSaveSlotStore.h>
#include <TestSupport/Test.h>

// SaveGame 시험이 나눠 쓰는 도우미다(Docs/Design/SaveGame.ko.md SV1).
namespace rocks::savegametest {

inline SaveSlotKey MakeKey(StringView name, uint32 user = 0) noexcept {
    return SaveSlotKey::TryMake(SaveSlot{name, user}).Value();
}

inline SaveDescription MakeDescription(uint32 dataVersion = 3) noexcept {
    SaveDescription description;
    description.savedAt = DateTime::TryFromDate(2026, 12, 22, 9, 30).Value();
    description.dataVersion = dataVersion;
    description.classId = Guid{0x0123456789abcdefull, 0xfedcba9876543210ull};
    return description;
}

inline Span<const uint8> TextBytes(StringView text) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(text.Data()), text.ByteCount());
}

inline bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 작업 폴더 아래 시험 전용 폴더다(소멸 때 지운다). 이름은 실행과 시험마다 다르다.
struct SaveScratchDirectory {
    SaveScratchDirectory() noexcept {
        static uint32 counter = 0;
        FixedStringBuilder text{Span<char>(root)};
        (void)text.TryAppendFormat(
            "rocks-save-{}-{}", platform::MonotonicNanoseconds(),
            platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&counter, 1u));
        length = text.ByteCount();
        created = static_cast<bool>(platform::PhysicalFileSystem().MakeDirectory(root, length));
    }

    ~SaveScratchDirectory() noexcept {
        (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), root, length);
    }

    SaveScratchDirectory(const SaveScratchDirectory&) = delete;
    SaveScratchDirectory& operator=(const SaveScratchDirectory&) = delete;

    StringView View() const noexcept {
        return StringView(root, length);
    }

    bool Write(StringView relative, Span<const uint8> bytes) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        platform::File file;
        if (!builder.TryAppendFormat("{}/{}", View(), relative) ||
            !file.Open(platform::PhysicalFileSystem(), path, builder.ByteCount(),
                       platform::FileOpenMode::CreateAlways)) {
            return false;
        }

        const platform::FileTransfer written = file.WriteAll(bytes.Data(), bytes.Size());
        return static_cast<bool>(file.Close()) && static_cast<bool>(written.status);
    }

    // 파일을 읽어 out에 담는다. 없으면 거짓이다.
    bool Read(StringView relative, Array<uint8>& out) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        platform::File file;
        uint64 bytes = 0;
        if (!builder.TryAppendFormat("{}/{}", View(), relative) ||
            !file.Open(platform::PhysicalFileSystem(), path, builder.ByteCount(),
                       platform::FileOpenMode::ReadExisting)) {
            return false;
        }

        const bool read = static_cast<bool>(file.Size(bytes)) &&
                          static_cast<bool>(out.TryResize(static_cast<usize>(bytes))) &&
                          static_cast<bool>(file.ReadExact(out.Data(), out.Size()).status);
        return static_cast<bool>(file.Close()) && read;
    }

    bool Has(StringView relative) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        bool exists = false;
        return builder.TryAppendFormat("{}/{}", View(), relative) &&
               platform::PhysicalFileSystem().FileExists(path, builder.ByteCount(), exists) &&
               exists;
    }

    bool Delete(StringView relative) const noexcept {
        char path[256]{};
        FixedStringBuilder builder{Span<char>(path)};
        return builder.TryAppendFormat("{}/{}", View(), relative) &&
               platform::PhysicalFileSystem().Delete(path, builder.ByteCount());
    }

    // 파일의 한 byte를 뒤집는다.
    bool Damage(Allocator& allocator, StringView relative, usize offset) const noexcept {
        Array<uint8> bytes(allocator);
        if (!Read(relative, bytes) || offset >= bytes.Size()) {
            return false;
        }

        bytes[offset] = static_cast<uint8>(bytes[offset] ^ 0x40u);
        return Write(relative, bytes.View());
    }

    char root[160]{};
    usize length = 0;
    bool created = false;
};

// 저장 파일을 더 새로운 엔진이 쓴 것으로 바꾼다(형식 버전을 올리고 헤더 검사값을 맞춘다).
inline bool MakeNewer(const SaveScratchDirectory& folder, StringView relative) noexcept {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    if (!folder.Read(relative, file) || file.Size() < 8) {
        return false;
    }

    // 6은 헤더 byte 수의 자리이고 헤더의 끝 4 byte가 검사값이다(SaveGame.ko.md 4절).
    const usize headerBytes = file[6] | (static_cast<usize>(file[7]) << 8);
    if (headerBytes < 12 || file.Size() < headerBytes) {
        return false;
    }

    file[4] = 2;
    ByteWriter(file).PatchLittleEndian<uint32>(
        headerBytes - 4, Crc32(Span<const uint8>(file.Data(), headerBytes - 4)));
    return folder.Write(relative, file.View());
}

// 실제 파일 시스템에 넘기되 정한 순번의 파일 연산부터(또는 그 하나만) 실패시킨다. FailFrom은 그
// 순간 프로세스가 꺼진 것과 같다. 뒤의 정리도 하지 못하고, 쓰던 파일은 절반만 남는다.
class SteppedFileSystem final : public platform::FileSystem {
public:
    // 실패하는 연산이 돌려줄 상태다.
    platform::FileStatus fault{platform::FileCode::SystemError, 7};

    void FailOnly(uint32 oneBasedStep) noexcept {
        steps_ = 0;
        failAt_ = oneBasedStep;
        persistent_ = false;
    }

    void FailFrom(uint32 oneBasedStep) noexcept {
        steps_ = 0;
        failAt_ = oneBasedStep;
        persistent_ = true;
    }

    uint32 Steps() const noexcept {
        return steps_;
    }

    // 다음 Replace부터 교체는 하되 NotDurable을 돌려준다.
    bool replaceNotDurable = false;

    platform::FileStatus Open(const char* path, usize pathBytes, platform::FileOpenMode mode,
                              platform::FileHandle*& out) noexcept override {
        if (Step()) {
            return fault;
        }

        platform::FileHandle* inner = nullptr;
        const platform::FileStatus opened =
            platform::PhysicalFileSystem().Open(path, pathBytes, mode, inner);
        if (!opened) {
            return opened;
        }

        for (Handle& handle : handles_) {
            if (handle.inner == nullptr) {
                handle.inner = inner;
                handle.owner = this;
                handle.writable = mode != platform::FileOpenMode::ReadExisting;
                out = &handle;
                return opened;
            }
        }

        (void)inner->Close();
        inner->Destroy();
        return fault;
    }

    platform::FileStatus FileExists(const char* path, usize pathBytes,
                                    bool& exists) noexcept override {
        return Step() ? fault : platform::PhysicalFileSystem().FileExists(path, pathBytes, exists);
    }

    platform::FileStatus Delete(const char* path, usize pathBytes) noexcept override {
        return Step() ? fault : platform::PhysicalFileSystem().Delete(path, pathBytes);
    }

    platform::FileStatus Stat(const char* path, usize pathBytes,
                              platform::FileInfo& info) noexcept override {
        return Step() ? fault : platform::PhysicalFileSystem().Stat(path, pathBytes, info);
    }

    platform::FileStatus MakeDirectory(const char* path, usize pathBytes) noexcept override {
        return Step() ? fault : platform::PhysicalFileSystem().MakeDirectory(path, pathBytes);
    }

    platform::FileStatus EnumerateDirectory(const char* path, usize pathBytes,
                                            platform::DirectoryVisitor visitor,
                                            void* context) noexcept override {
        return Step() ? fault
                      : platform::PhysicalFileSystem().EnumerateDirectory(path, pathBytes, visitor,
                                                                          context);
    }

    platform::FileStatus Replace(const char* from, usize fromBytes, const char* to,
                                 usize toBytes) noexcept override {
        if (Step()) {
            return fault;
        }

        const platform::FileStatus replaced =
            platform::PhysicalFileSystem().Replace(from, fromBytes, to, toBytes);
        return replaced && replaceNotDurable
                   ? platform::FileStatus{platform::FileCode::NotDurable, 5}
                   : replaced;
    }

private:
    struct Handle final : platform::FileHandle {
        platform::FileTransfer Read(void* destination, usize bytes) noexcept override {
            return owner->Step() ? platform::FileTransfer{owner->fault, 0}
                                 : inner->Read(destination, bytes);
        }

        platform::FileTransfer Write(const void* source, usize bytes) noexcept override {
            if (owner->Step()) {
                (void)inner->Write(source, bytes / 2);
                return platform::FileTransfer{owner->fault, 0};
            }

            return inner->Write(source, bytes);
        }

        platform::FileStatus Seek(int64 offset, platform::FileSeekOrigin origin,
                                  uint64& position) noexcept override {
            return inner->Seek(offset, origin, position);
        }

        platform::FileStatus Size(uint64& bytes) noexcept override {
            return owner->Step() ? owner->fault : inner->Size(bytes);
        }

        platform::FileStatus Flush() noexcept override {
            return owner->Step() ? owner->fault : inner->Flush();
        }

        // 실패로 답해도 실제 핸들은 닫는다(File은 Close 결과와 관계없이 소유를 끝낸다). 읽기 핸들의
        // 닫기는 실제로 실패하지 않으므로 단계로 세지 않는다.
        platform::FileStatus Close() noexcept override {
            const bool failed = writable && owner->Step();
            const platform::FileStatus closed = inner->Close();
            return failed ? owner->fault : closed;
        }

        void Destroy() noexcept override {
            inner->Destroy();
            inner = nullptr;
        }

        platform::FileHandle* inner = nullptr;
        SteppedFileSystem* owner = nullptr;
        bool writable = false;
    };

    bool Step() noexcept {
        ++steps_;
        return failAt_ != 0 && (steps_ == failAt_ || (persistent_ && steps_ > failAt_));
    }

    Handle handles_[4];
    uint32 steps_ = 0;
    uint32 failAt_ = 0;
    bool persistent_ = false;
};

} // namespace rocks::savegametest
