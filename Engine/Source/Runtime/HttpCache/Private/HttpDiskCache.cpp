#include <HttpCache/HttpDiskCache.h>

#include "HttpCacheLog.h"

#include <Base/Checked.h>
#include <Base/Endian.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/Log.h>
#include <Core/FileError.h>
#include <Core/Text/Path.h>
#include <Platform/File.h>
#include <Platform/Memory.h>

namespace rocks::http {

namespace {

// 정수는 little-endian이다. 접두부, 응답 헤더 및 본문을 차례로 해싱하므로
// 만료 시각이나 키를 다른 레코드와 바꿔치기한 경우에도 손상을 검출한다.
// 접두부: magic(4) version(4) 저장 UTC ms(8) 수명 ms(8) 헤더 길이(8) 본문 길이(8) 키 해시(32)
// revision(32) = 104 byte(Docs/Design/Networking/HttpCache.ko.md 파일 수명과 장애).
constexpr uint32 Magic = 0x43485452; // RTHC
constexpr uint32 Version = 1;
// 저장소 하위 디렉터리 이름이다(형식 판이 바뀌면 이름도 바뀐다 — 옛 판 파일을 읽지 않는다).
constexpr StringView StoreDirectoryName = "RocksHttpCache-v1";
static_assert(Version == 1, "StoreDirectoryName must follow the record format version");
constexpr usize MagicOffset = 0;
constexpr usize VersionOffset = 4;
constexpr usize StoredUtcOffset = 8;
constexpr usize FreshOffset = 16;
constexpr usize HeaderLengthOffset = 24;
constexpr usize BodyLengthOffset = 32;
constexpr usize KeyOffset = 40;
constexpr usize DigestOffset = KeyOffset + ContentHash::Bytes;
constexpr usize HeaderSize = DigestOffset + ContentHash::Bytes;
constexpr StringView RecordSuffix = ".http";
constexpr StringView StagingName = "replace.tmp";
constexpr StringView LockName = "writer.lock";
constexpr uint32 WriterWaitMs = 250;

ContentHash HashKey(StringView key) noexcept {
    return ContentHasher::Hash({reinterpret_cast<const uint8*>(key.Data()), key.ByteCount()});
}

Result<String> RecordPath(const String& directory, ContentHash key) noexcept {
    char hex[ContentHash::HexBytes + 1];
    key.ToHex(hex);
    auto path = directory / StringView(hex);
    if (path) {
        if (auto suffix = path.Value().TryAppend(RecordSuffix); !suffix) {
            return Result<String>::Failure(suffix.Error());
        }
    }

    return path;
}

ContentHash Revision(const uint8* header, Span<const uint8> headers,
                     Span<const uint8> body) noexcept {
    ContentHasher hasher;
    hasher.Update({header, DigestOffset});
    hasher.Update(headers);
    hasher.Update(body);
    return hasher.Finish();
}

Result<void> CheckDirectory(platform::FileSystem& files, const String& directory,
                            bool create) noexcept {
    if (create) {
        auto made = platform::MakeDirectoryTree(files, directory.Data(), directory.ByteCount());
        if (!made) {
            return Result<void>::Failure(FileErrorCode(made));
        }
    }

    platform::FileInfo info;
    auto status = files.Stat(directory.Data(), directory.ByteCount(), info);
    if (!status) {
        return Result<void>::Failure(FileErrorCode(status));
    }

    return !info.isLink && info.type == platform::FileType::Directory
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<bool> RegularFile(platform::FileSystem& files, const String& path) noexcept {
    platform::FileInfo info;
    auto status = files.Stat(path.Data(), path.ByteCount(), info);
    if (status.code == platform::FileCode::NotFound) {
        return Result<bool>::Success(false);
    }

    if (!status) {
        return Result<bool>::Failure(FileErrorCode(status));
    }

    if (info.isLink || info.type != platform::FileType::File) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<bool>::Success(true);
}

Result<void> LockWriter(platform::FileSystem& files, const String& directory,
                        platform::FileLock& lock) noexcept {
    auto path = directory / LockName;
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    auto regular = RegularFile(files, path.Value());
    if (!regular) {
        return Result<void>::Failure(regular.Error());
    }

    auto status = lock.Acquire(path.Value().Data(), path.Value().ByteCount(), WriterWaitMs);
    return status ? Result<void>::Success() : Result<void>::Failure(FileErrorCode(status));
}

Result<void> ReadExact(platform::File& file, Span<uint8> out) noexcept {
    if (out.IsEmpty()) {
        return Result<void>::Success();
    }

    const auto read = file.ReadExact(out.Data(), out.Size());
    if (read.status.code == platform::FileCode::EndOfFile) {
        // 접두부가 말한 길이보다 짧다 — 잘린 레코드다.
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    return read.status ? Result<void>::Success()
                       : Result<void>::Failure(FileErrorCode(read.status));
}

Result<void> CheckRevision(platform::FileSystem& files, const String& path,
                           const ContentHash* expected) noexcept {
    auto exists = RegularFile(files, path);
    if (!exists) {
        return Result<void>::Failure(exists.Error());
    }

    if (!expected) {
        return Result<void>::Success();
    }

    if (!exists.Value()) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    platform::File file;
    auto opened = file.Open(files, path.CStr(), platform::FileOpenMode::ReadExisting);
    if (!opened) {
        return Result<void>::Failure(FileErrorCode(opened));
    }

    uint8 header[HeaderSize];
    auto read = ReadExact(file, header);
    if (!read && read.Error() != ErrorCode::CorruptData) {
        return read;
    }

    return read && platform::MemoryCompare(expected->bytes, header + DigestOffset,
                                           ContentHash::Bytes) == 0
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::StaleHandle);
}

struct StoredFile {
    ContentHash key;
    uint64 bytes;
    int64 written;
};

struct DirectoryUsage {
    explicit DirectoryUsage(Allocator& allocator, const ContentHash* replaced = nullptr) noexcept
        : candidates(allocator), target(replaced) {
    }

    bool collectCandidates = false;
    Array<StoredFile> candidates;
    const ContentHash* target;
    bool hasStaging = false;
    uint64 bytes = 0;
    ErrorCode error = ErrorCode::None;
};

bool Collect(const platform::DirectoryEntry& entry, void* context) noexcept {
    auto& usage = *static_cast<DirectoryUsage*>(context);
    const StringView name(entry.name, entry.nameBytes);
    if (entry.info.isLink || entry.info.type != platform::FileType::File) {
        return true;
    }

    if (name == StagingName) {
        usage.hasStaging = true;
        return true;
    }

    if (name.ByteCount() != ContentHash::HexBytes + RecordSuffix.ByteCount() ||
        !name.EndsWith(RecordSuffix)) {
        return true;
    }

    // 게시한 이름만 인식한다. 유사한 이름, 디렉터리, link, 임의 파일은 건드리지 않는다.
    const StringView hex = name.SliceBytes(0, ContentHash::HexBytes);
    auto hash = ContentHash::ParseHex(hex);
    if (!hash || (usage.target && hash.Value() == *usage.target)) {
        return true;
    }

    char canonical[ContentHash::HexBytes + 1];
    hash.Value().ToHex(canonical);
    if (hex != StringView(canonical)) {
        return true;
    }

    if (!TryAdd(usage.bytes, entry.info.size, usage.bytes)) {
        usage.error = ErrorCode::Overflow;
        return false;
    }

    if (!usage.collectCandidates) {
        return true;
    }

    auto added =
        usage.candidates.TryPushBack({hash.Value(), entry.info.size, entry.info.modifiedTicks});
    if (!added) {
        usage.error = added.Error();
        return false;
    }

    return true;
}

ErrorCode EnumerateManaged(platform::FileSystem& files, const String& directory,
                           DirectoryUsage& usage) noexcept {
    usage.bytes = 0;
    const auto listed =
        files.EnumerateDirectory(directory.Data(), directory.ByteCount(), &Collect, &usage);
    return listed ? usage.error : FileErrorCode(listed);
}

Result<void> DeleteIfPresent(platform::FileSystem& files, const String& path) noexcept {
    const auto erased = files.Delete(path.Data(), path.ByteCount());
    return erased || erased.code == platform::FileCode::NotFound
               ? Result<void>::Success()
               : Result<void>::Failure(FileErrorCode(erased));
}

Result<void> MakeRoom(platform::FileSystem& files, const String& directory, ContentHash key,
                      uint64 remaining) noexcept {
    DirectoryUsage usage(directory.GetAllocator(), &key);
    if (auto error = EnumerateManaged(files, directory, usage); error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    if (usage.bytes <= remaining) {
        return Result<void>::Success();
    }

    usage.collectCandidates = true;
    if (auto error = EnumerateManaged(files, directory, usage); error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    usage.candidates.Sort(
        [](const StoredFile& a, const StoredFile& b) noexcept { return a.written < b.written; });
    for (const auto& victim : usage.candidates) {
        auto path = RecordPath(directory, victim.key);
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        if (auto erased = DeleteIfPresent(files, path.Value()); !erased) {
            return erased;
        }

        usage.bytes -= victim.bytes;
        if (usage.bytes <= remaining) {
            break;
        }
    }

    return Result<void>::Success();
}

Result<void> WriteStage(platform::FileSystem& files, const String& path, Span<const uint8> prefix,
                        Span<const uint8> headers, Span<const uint8> body) noexcept {
    // 잠금을 보유한 작성자만 이 이름을 사용한다. 이전 프로세스 중단 흔적을 먼저 회수한다.
    auto exists = RegularFile(files, path);
    if (!exists) {
        return Result<void>::Failure(exists.Error());
    }

    if (exists.Value()) {
        auto removed = files.Delete(path.Data(), path.ByteCount());
        if (!removed) {
            return Result<void>::Failure(FileErrorCode(removed));
        }
    }

    platform::File file;
    auto status = file.Open(files, path.CStr(), platform::FileOpenMode::CreateNew);
    if (!status) {
        return Result<void>::Failure(FileErrorCode(status));
    }

    const Span<const uint8> segments[] = {prefix, headers, body};
    for (auto segment : segments) {
        if (!segment.IsEmpty()) {
            status = file.WriteAll(segment.Data(), segment.Size()).status;
            if (!status) {
                break;
            }
        }
    }

    if (status) {
        status = file.Flush();
    }

    auto closed = file.Close();
    if (!status || !closed) {
        // 다음 쓰기가 같은 이름을 먼저 회수하므로 지우지 못해도 쓰기 실패만 알린다.
        if (const auto erased = files.Delete(path.Data(), path.ByteCount());
            !erased && erased.code != platform::FileCode::NotFound) {
            Log::Warning(LogHttpCache, "A failed cache staging file could not be removed ({Error})",
                         ErrorCodeName(FileErrorCode(erased)));
        }

        return Result<void>::Failure(FileErrorCode(status ? closed : status));
    }

    return Result<void>::Success();
}

Result<HttpCacheRecord> ReadRecord(platform::FileSystem& files, const String& path,
                                   ContentHash keyHash, uint64 maxDiskBytes, usize maxHeaderBytes,
                                   usize maxBodyBytes) noexcept {
    using Return = Result<HttpCacheRecord>;
    auto exists = RegularFile(files, path);
    if (!exists || !exists.Value()) {
        return Return::Failure(exists ? ErrorCode::NotFound : exists.Error());
    }

    platform::File file;
    if (auto opened = file.Open(files, path.CStr(), platform::FileOpenMode::ReadExisting);
        !opened) {
        return Return::Failure(FileErrorCode(opened));
    }

    uint64 size = 0;
    if (auto stat = file.Size(size); !stat) {
        return Return::Failure(FileErrorCode(stat));
    }

    if (size < HeaderSize) {
        return Return::Failure(ErrorCode::CorruptData);
    }

    uint8 prefix[HeaderSize];
    if (auto read = ReadExact(file, prefix); !read) {
        return Return::Failure(read.Error());
    }

    const uint64 headerLength = LoadLittleEndian<uint64>(prefix + HeaderLengthOffset);
    const uint64 bodyLength = LoadLittleEndian<uint64>(prefix + BodyLengthOffset);
    if (LoadLittleEndian<uint32>(prefix + MagicOffset) != Magic ||
        LoadLittleEndian<uint32>(prefix + VersionOffset) != Version ||
        platform::MemoryCompare(keyHash.bytes, prefix + KeyOffset, ContentHash::Bytes) != 0 ||
        headerLength > size - HeaderSize || bodyLength != size - HeaderSize - headerLength) {
        return Return::Failure(ErrorCode::CorruptData);
    }

    if (size > maxDiskBytes || headerLength > maxHeaderBytes || bodyLength > maxBodyBytes) {
        return Return::Failure(ErrorCode::CapacityExceeded);
    }

    HttpCacheRecord record(path.GetAllocator());
    auto headers = record.headers.TryAppendUninitialized(static_cast<usize>(headerLength));
    if (!headers) {
        return Return::Failure(headers.Error());
    }

    auto body = record.body.TryAppendUninitialized(static_cast<usize>(bodyLength));
    if (!body) {
        return Return::Failure(body.Error());
    }

    if (auto read = ReadExact(file, headers.Value()); !read) {
        return Return::Failure(read.Error());
    }

    if (auto read = ReadExact(file, body.Value()); !read) {
        return Return::Failure(read.Error());
    }

    record.revision = Revision(prefix, record.headers.View(), record.body.View());
    if (platform::MemoryCompare(prefix + DigestOffset, record.revision.bytes, ContentHash::Bytes) !=
        0) {
        return Return::Failure(ErrorCode::CorruptData);
    }

    record.storedUtcMs = LoadLittleEndian<uint64>(prefix + StoredUtcOffset);
    record.freshMs = LoadLittleEndian<uint64>(prefix + FreshOffset);
    return Return::Success(Move(record));
}

} // namespace

Result<void> HttpDiskCache::Initialize(StringView directory, uint64 maxDiskBytes,
                                       usize maxBodyBytes, usize maxHeaderBytes) noexcept {
    if (!directory_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (directory.IsEmpty() || maxDiskBytes < HeaderSize || !maxBodyBytes || !maxHeaderBytes) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto managed = Path::Join(directory_.GetAllocator(), directory, StoreDirectoryName);
    if (!managed) {
        return Result<void>::Failure(managed.Error());
    }

    directory_ = Move(managed.Value());
    maxDiskBytes_ = maxDiskBytes;
    maxBodyBytes_ = maxBodyBytes;
    maxHeaderBytes_ = maxHeaderBytes;
    return Result<void>::Success();
}

Result<HttpCacheRecord> HttpDiskCache::Read(StringView key) const noexcept {
    using Return = Result<HttpCacheRecord>;
    if (directory_.IsEmpty() || key.IsEmpty()) {
        return Return::Failure(ErrorCode::InvalidArgument);
    }

    auto& files = platform::PhysicalFileSystem();
    if (auto checked = CheckDirectory(files, directory_, false); !checked) {
        return Return::Failure(checked.Error());
    }

    const ContentHash keyHash = HashKey(key);
    auto path = RecordPath(directory_, keyHash);
    if (!path) {
        return Return::Failure(path.Error());
    }

    return ReadRecord(files, path.Value(), keyHash, maxDiskBytes_, maxHeaderBytes_, maxBodyBytes_);
}

Result<void> HttpDiskCache::Write(StringView key, Span<const uint8> headers, Span<const uint8> body,
                                  uint64 storedUtcMs, uint64 freshMs,
                                  const ContentHash* expectedRevision) const noexcept {
    return WriteRecord(key, headers, body, storedUtcMs, freshMs, expectedRevision, false);
}

Result<void> HttpDiskCache::WriteIfAbsent(StringView key, Span<const uint8> headers,
                                          Span<const uint8> body, uint64 storedUtcMs,
                                          uint64 freshMs) const noexcept {
    return WriteRecord(key, headers, body, storedUtcMs, freshMs, nullptr, true);
}

Result<void> HttpDiskCache::WriteRecord(StringView key, Span<const uint8> headers,
                                        Span<const uint8> body, uint64 storedUtcMs, uint64 freshMs,
                                        const ContentHash* expectedRevision,
                                        bool requireMissing) const noexcept {
    uint64 total = HeaderSize;
    if (directory_.IsEmpty() || key.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (headers.Size() > maxHeaderBytes_ || body.Size() > maxBodyBytes_ ||
        !TryAdd(total, static_cast<uint64>(headers.Size()), total) ||
        !TryAdd(total, static_cast<uint64>(body.Size()), total) || total > maxDiskBytes_) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    const auto keyHash = HashKey(key);
    uint8 prefix[HeaderSize];
    StoreLittleEndian<uint32>(prefix + MagicOffset, Magic);
    StoreLittleEndian<uint32>(prefix + VersionOffset, Version);
    StoreLittleEndian<uint64>(prefix + StoredUtcOffset, storedUtcMs);
    StoreLittleEndian<uint64>(prefix + FreshOffset, freshMs);
    StoreLittleEndian<uint64>(prefix + HeaderLengthOffset, headers.Size());
    StoreLittleEndian<uint64>(prefix + BodyLengthOffset, body.Size());
    platform::MemoryCopy(prefix + KeyOffset, keyHash.bytes, ContentHash::Bytes);
    const auto digest = Revision(prefix, headers, body);
    platform::MemoryCopy(prefix + DigestOffset, digest.bytes, ContentHash::Bytes);

    auto path = RecordPath(directory_, keyHash);
    auto staging = directory_ / StagingName;
    if (!path || !staging) {
        return Result<void>::Failure(path ? staging.Error() : path.Error());
    }

    auto& files = platform::PhysicalFileSystem();
    if (auto checked = CheckDirectory(files, directory_, true); !checked) {
        return checked;
    }

    platform::FileLock lock;
    if (auto held = LockWriter(files, directory_, lock); !held) {
        return held;
    }

    if (requireMissing) {
        // 없거나 쓸 수 없는 레코드(손상 · 지금 한도를 넘는 레코드 — 다른 프로세스가 더 큰 한도로
        // 썼거나 한도가 줄었다)는 비어 있는 것으로 보고 교체한다. 정상 레코드가 먼저 있으면
        // 보존한다.
        auto present =
            ReadRecord(files, path.Value(), keyHash, maxDiskBytes_, maxHeaderBytes_, maxBodyBytes_);
        if (present) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        if (present.Error() != ErrorCode::NotFound && present.Error() != ErrorCode::CorruptData &&
            present.Error() != ErrorCode::CapacityExceeded) {
            return Result<void>::Failure(present.Error());
        }
    } else if (auto current = CheckRevision(files, path.Value(), expectedRevision); !current) {
        return current;
    }

    if (auto written = WriteStage(files, staging.Value(), prefix, headers, body); !written) {
        return written;
    }

    auto room = MakeRoom(files, directory_, keyHash, maxDiskBytes_ - total);
    if (room) {
        auto published = files.Replace(staging.Value().Data(), staging.Value().ByteCount(),
                                       path.Value().Data(), path.Value().ByteCount());
        if (published) {
            return Result<void>::Success();
        }

        if (published.code == platform::FileCode::NotDurable) {
            // 교체는 보였지만 디스크 반영을 확인하지 못했다(전원 차단 때 잃을 수 있다) — 캐시라
            // 성공으로 두되 알린다.
            Log::Warning(LogHttpCache, "A cache record was published without a durable flush");
            return Result<void>::Success();
        }

        room = Result<void>::Failure(FileErrorCode(published));
    }

    if (const auto erased = files.Delete(staging.Value().Data(), staging.Value().ByteCount());
        !erased && erased.code != platform::FileCode::NotFound) {
        Log::Warning(LogHttpCache, "A cache staging file could not be removed ({Error})",
                     ErrorCodeName(FileErrorCode(erased)));
    }

    return room;
}

Result<void> HttpDiskCache::Remove(StringView key,
                                   const ContentHash* expectedRevision) const noexcept {
    if (directory_.IsEmpty() || key.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto& files = platform::PhysicalFileSystem();
    if (auto checked = CheckDirectory(files, directory_, false); !checked) {
        if (checked.Error() == ErrorCode::NotFound) {
            return expectedRevision ? Result<void>::Failure(ErrorCode::StaleHandle)
                                    : Result<void>::Success();
        }

        return checked;
    }

    auto path = RecordPath(directory_, HashKey(key));
    if (!path) {
        return Result<void>::Failure(path.Error());
    }

    platform::FileLock lock;
    if (auto held = LockWriter(files, directory_, lock); !held) {
        return held;
    }

    if (auto current = CheckRevision(files, path.Value(), expectedRevision); !current) {
        return current;
    }

    return DeleteIfPresent(files, path.Value());
}

Result<void> HttpDiskCache::Clear() const noexcept {
    if (directory_.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    auto& files = platform::PhysicalFileSystem();
    if (auto directory = CheckDirectory(files, directory_, false); !directory) {
        return directory.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                        : Result<void>::Failure(directory.Error());
    }

    platform::FileLock lock;
    if (auto held = LockWriter(files, directory_, lock); !held) {
        return held;
    }

    // 열거 도중 파일을 삭제하면 OS에 따라 다음 항목을 건너뛸 수 있다. 잠금을 유지한 채
    // 이름을 먼저 모으고 같은 스냅샷을 삭제한다. 호출자 디렉터리·하위 폴더에는 진입하지 않는다.
    DirectoryUsage usage(directory_.GetAllocator());
    usage.collectCandidates = true;
    if (auto error = EnumerateManaged(files, directory_, usage); error != ErrorCode::None) {
        return Result<void>::Failure(error);
    }

    for (const auto& record : usage.candidates) {
        auto path = RecordPath(directory_, record.key);
        if (!path) {
            return Result<void>::Failure(path.Error());
        }

        if (auto removed = DeleteIfPresent(files, path.Value()); !removed) {
            return removed;
        }
    }

    if (usage.hasStaging) {
        auto staging = directory_ / StagingName;
        if (!staging) {
            return Result<void>::Failure(staging.Error());
        }

        return DeleteIfPresent(files, staging.Value());
    }

    return Result<void>::Success();
}

} // namespace rocks::http
