#include <SaveGame/FileSaveSlotStore.h>

#include <Core/Algorithms.h>
#include <Core/AtomicFileWrite.h>
#include <Core/FileError.h>
#include <Core/FileRead.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>

namespace rocks {

namespace {

constexpr usize SavePathTextBytes = 256;
constexpr usize SaveFileNameTextBytes = MaxSaveSlotNameBytes + 16;
constexpr StringView SaveExtension = ".sav";
constexpr StringView SaveBackupExtension = ".sav.bak";
// WriteFileAtomically가 붙이는 `.<guid>.tmp`의 guid 글자 수다.
constexpr usize AtomicTempGuidBytes = 36;
// 이보다 오래된 임시 파일만 지운다. 같은 폴더를 쓰는 다른 프로세스가 지금 쓰는 파일을 피한다.
constexpr int64 LeftoverAgeTicks = int64{24} * 60 * 60 * platform::FileTicksPerSecond;

using SavePath = StringBuilder<SavePathTextBytes>;

enum class SaveCopy : uint8 {
    Primary,
    Backup
};

StringView ExtensionOf(SaveCopy copy) noexcept {
    return copy == SaveCopy::Primary ? SaveExtension : SaveBackupExtension;
}

Result<void> BuildFolder(StringView root, uint32 user, SavePath& folder) noexcept {
    return user == 0 ? folder.TryAppendFormat("{}", root)
                     : folder.TryAppendFormat("{}/User{}", root, user);
}

Result<void> BuildFilePath(StringView root, const SaveSlotKey& slot, SaveCopy copy,
                           SavePath& path) noexcept {
    if (auto folder = BuildFolder(root, slot.User(), path); !folder) {
        return folder;
    }

    return path.TryAppendFormat("/{}{}", slot.FileStem(), ExtensionOf(copy));
}

// 파일 하나를 끝까지 읽어 푼 결과다.
enum class SaveCopyState : uint8 {
    Good,
    Missing,
    Damaged,
    // 더 새로운 엔진이 쓴 형식이다. 파일 시스템이 준 Unsupported와 섞지 않는다.
    Newer,
    // 읽지 못했다. error가 원인이다.
    Failed
};

struct SaveCopyRead {
    SaveCopyState state = SaveCopyState::Missing;
    ErrorCode error = ErrorCode::None;
    SaveFileHeader header;
};

SaveCopyRead ReadWithError(SaveCopyState state, ErrorCode error) noexcept {
    SaveCopyRead read;
    read.state = state;
    read.error = error;
    return read;
}

// 파일 일의 오류를 저장소의 오류로 바꾼다. 밖에서 Unsupported는 "새 엔진의 저장"이라는 뜻이므로
// 파일 시스템이 준 것은 IoError로 알린다.
ErrorCode StoreError(ErrorCode error) noexcept {
    return error == ErrorCode::Unsupported ? ErrorCode::IoError : error;
}

// 파일을 읽다 난 오류다.
SaveCopyRead FailedRead(ErrorCode error) noexcept {
    return ReadWithError(SaveCopyState::Failed, StoreError(error));
}

SaveCopyRead ClassifyHeader(const Result<SaveFileHeader>& header) noexcept {
    if (!header) {
        switch (header.Error()) {
        case ErrorCode::CorruptData:
            return ReadWithError(SaveCopyState::Damaged, header.Error());

        case ErrorCode::Unsupported:
            return ReadWithError(SaveCopyState::Newer, header.Error());

        default:
            return FailedRead(header.Error());
        }
    }

    SaveCopyRead read;
    read.state = SaveCopyState::Good;
    read.header = header.Value();
    return read;
}

// path 파일의 byte를 file에 담는다. Good은 담았다는 뜻이고 내용은 아직 확인하지 않았다.
SaveCopyRead LoadCopyBytes(platform::FileSystem& files, StringView path,
                           Array<uint8>& file) noexcept {
    bool existed = false;
    if (auto read = ReadWholeFile(files, path, MaxSaveFileBytes, file, existed); !read) {
        // 상한을 넘는 파일은 이 형식일 수 없다.
        return read.Error() == ErrorCode::CapacityExceeded
                   ? ReadWithError(SaveCopyState::Damaged, ErrorCode::CorruptData)
                   : FailedRead(read.Error());
    }

    SaveCopyRead loaded;
    loaded.state = existed ? SaveCopyState::Good : SaveCopyState::Missing;
    return loaded;
}

SaveCopyRead ReadCopy(platform::FileSystem& files, StringView root, const SaveSlotKey& slot,
                      SaveCopy copy, Array<uint8>& content) noexcept {
    Allocator& allocator = content.GetAllocator();
    SavePath path(allocator);
    if (auto built = BuildFilePath(root, slot, copy, path); !built) {
        return FailedRead(built.Error());
    }

    Array<uint8> file(allocator);
    const SaveCopyRead loaded = LoadCopyBytes(files, path.View(), file);
    return loaded.state == SaveCopyState::Good
               ? ClassifyHeader(DecodeSaveFile(file.View(), content))
               : loaded;
}

// 헤더만 읽는다(목록용).
SaveCopyRead ReadCopyHeader(platform::FileSystem& files, Allocator& allocator, StringView root,
                            const SaveSlotKey& slot, SaveCopy copy) noexcept {
    SavePath path(allocator);
    if (auto built = BuildFilePath(root, slot, copy, path); !built) {
        return FailedRead(built.Error());
    }

    platform::File file;
    if (auto opened = file.Open(files, path.View().Data(), path.View().ByteCount(),
                                platform::FileOpenMode::ReadExisting);
        !opened) {
        return opened.code == platform::FileCode::NotFound ? SaveCopyRead{}
                                                           : FailedRead(FileErrorCode(opened));
    }

    uint8 prefix[MaxSaveFileHeaderBytes];
    uint64 fileBytes = 0;
    platform::FileStatus status = file.Size(fileBytes);
    const usize prefixBytes =
        fileBytes < sizeof(prefix) ? static_cast<usize>(fileBytes) : sizeof(prefix);
    if (status) {
        status = file.ReadExact(prefix, prefixBytes).status;
    }

    (void)file.Close();
    if (!status) {
        return FailedRead(FileErrorCode(status));
    }

    return ClassifyHeader(ReadSaveFileHeader(Span<const uint8>(prefix, prefixBytes), fileBytes));
}

// 이름이 `<슬롯>.sav.<guid>.tmp`나 `<슬롯>.sav.bak.<guid>.tmp` 모양인지다.
bool IsLeftoverName(StringView name) noexcept {
    const usize suffixBytes = 1 + AtomicTempGuidBytes + AtomicTempSuffix.ByteCount();
    if (name.ByteCount() <= suffixBytes ||
        !name.EndsWith(AtomicTempSuffix, StringComparison::CaseSensitive)) {
        return false;
    }

    const usize stemBytes = name.ByteCount() - suffixBytes;
    const StringView stem(name.Data(), stemBytes);
    return name.Data()[stemBytes] == '.' &&
           (stem.EndsWith(SaveExtension, StringComparison::CaseSensitive) ||
            stem.EndsWith(SaveBackupExtension, StringComparison::CaseSensitive));
}

struct LeftoverSearch {
    Array<String>* names = nullptr;
    int64 olderThan = 0;
};

bool CollectLeftover(const platform::DirectoryEntry& entry, void* raw) noexcept {
    auto& search = *static_cast<LeftoverSearch*>(raw);
    const StringView name(entry.name, entry.nameBytes);
    if (entry.info.type != platform::FileType::File || entry.info.isLink ||
        entry.info.modifiedTicks == 0 || entry.info.modifiedTicks > search.olderThan ||
        !IsLeftoverName(name)) {
        return true;
    }

    String copy(search.names->GetAllocator());
    // 정리는 다음 저장 때 다시 하므로 할당에 실패하면 여기까지만 지운다.
    return static_cast<bool>(copy.TryAssign(name)) &&
           static_cast<bool>(search.names->TryPushBack(Move(copy)));
}

// 도중에 꺼져 남은 임시 파일을 지운다. 정리하지 못해도 저장에는 문제가 없으므로 오류를 버린다.
void RemoveLeftovers(platform::FileSystem& files, Allocator& allocator, StringView folder,
                     DateTime now) noexcept {
    Array<String> names(allocator);
    LeftoverSearch search;
    search.names = &names;
    search.olderThan = now.Ticks() - LeftoverAgeTicks;
    (void)files.EnumerateDirectory(folder.Data(), folder.ByteCount(), &CollectLeftover, &search);
    for (const String& name : names) {
        SavePath path(allocator);
        if (path.TryAppendFormat("{}/{}", folder, name.View())) {
            (void)files.Delete(path.View().Data(), path.View().ByteCount());
        }
    }
}

struct SlotSearch {
    Array<SaveSlotKey>* keys = nullptr;
    uint32 user = 0;
    ErrorCode error = ErrorCode::None;
};

bool CollectSlot(const platform::DirectoryEntry& entry, void* raw) noexcept {
    auto& search = *static_cast<SlotSearch*>(raw);
    const StringView name(entry.name, entry.nameBytes);
    if (entry.info.type == platform::FileType::Directory) {
        return true;
    }

    // 대소문자를 가리지 않는 파일 시스템에서는 `Main.SAV`도 같은 파일이다. 가리는 곳에서는 뒤에서
    // 소문자 경로로 열 때 없는 것으로 걸러진다.
    const StringView extension =
        name.EndsWith(SaveBackupExtension) ? SaveBackupExtension : SaveExtension;
    if (!name.EndsWith(extension)) {
        return true;
    }

    const StringView stem(name.Data(), name.ByteCount() - extension.ByteCount());
    const auto key = SaveSlotKey::TryMake(SaveSlot{stem, search.user});
    if (!key) {
        return true;
    }

    if (auto pushed = search.keys->TryPushBack(key.Value()); !pushed) {
        search.error = pushed.Error();
        return false;
    }

    return true;
}

// 헤더의 표기가 파일 이름과 같은 슬롯이면 그 표기를 쓴다.
SaveSlotKey DisplayKey(const SaveSlotKey& file, const SaveFileHeader& header) noexcept {
    const auto written = SaveSlotKey::TryMake(SaveSlot{header.SlotName(), file.User()});
    return written && written.Value() == file ? written.Value() : file;
}

void FillReady(SaveSlotInfo& info, const SaveCopyRead& read, SaveSlotState state) noexcept {
    info.key = DisplayKey(info.key, read.header);
    info.state = state;
    info.description = read.header.description;
    info.contentBytes = read.header.contentBytes;
}

// info를 채운다. 두 파일이 모두 없으면 거짓이다. 오류는 할당 실패뿐이다.
Result<bool> InspectSlot(platform::FileSystem& files, Allocator& allocator, StringView root,
                         SaveSlotInfo& info) noexcept {
    constexpr SaveCopy Order[] = {SaveCopy::Primary, SaveCopy::Backup};
    bool damaged = false;
    for (const SaveCopy copy : Order) {
        const SaveCopyRead read = ReadCopyHeader(files, allocator, root, info.key, copy);
        switch (read.state) {
        case SaveCopyState::Good:
            FillReady(info, read,
                      copy == SaveCopy::Primary ? SaveSlotState::Ready : SaveSlotState::Restorable);
            return Result<bool>::Success(true);

        case SaveCopyState::Failed:
            if (read.error == ErrorCode::OutOfMemory) {
                return Result<bool>::Failure(read.error);
            }

            info.state = SaveSlotState::Unreadable;
            return Result<bool>::Success(true);

        case SaveCopyState::Newer:
            info.state = SaveSlotState::NewerVersion;
            return Result<bool>::Success(true);

        case SaveCopyState::Damaged:
            damaged = true;
            break;

        case SaveCopyState::Missing:
            break;
        }
    }

    info.state = SaveSlotState::Damaged;
    return Result<bool>::Success(damaged);
}

} // namespace

Result<void> FileSaveSlotStore::Initialize(StringView root) noexcept {
    if (root.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return root_.TryAssign(root);
}

Result<SaveWriteOutcome> FileSaveSlotStore::Write(const SaveSlotKey& slot,
                                                  const SaveDescription& description,
                                                  Span<const uint8> content) noexcept {
    using Out = SaveWriteOutcome;
    if (root_.View().IsEmpty()) {
        return Result<Out>::Failure(ErrorCode::WrongContext);
    }

    Array<uint8> file(*allocator_);
    if (auto encoded = EncodeSaveFile(slot, description, content, file); !encoded) {
        return Result<Out>::Failure(encoded.Error());
    }

    SavePath folder(*allocator_);
    SavePath primaryPath(*allocator_);
    StringBuilder<SaveFileNameTextBytes> primaryName(*allocator_);
    StringBuilder<SaveFileNameTextBytes> backupName(*allocator_);
    if (auto built = BuildFolder(root_.View(), slot.User(), folder); !built) {
        return Result<Out>::Failure(built.Error());
    }

    if (auto built = BuildFilePath(root_.View(), slot, SaveCopy::Primary, primaryPath); !built) {
        return Result<Out>::Failure(built.Error());
    }

    if (auto built = primaryName.TryAppendFormat("{}{}", slot.FileStem(), SaveExtension); !built) {
        return Result<Out>::Failure(built.Error());
    }

    if (auto built = backupName.TryAppendFormat("{}{}", slot.FileStem(), SaveBackupExtension);
        !built) {
        return Result<Out>::Failure(built.Error());
    }

    Out outcome;
    {
        // 온전한 본 파일만 백업으로 남긴다. 깨진 파일로 좋은 백업을 덮으면 되살릴 것이 없어진다.
        Array<uint8> previous(*allocator_);
        SaveCopyRead read = LoadCopyBytes(*files_, primaryPath.View(), previous);
        if (read.state == SaveCopyState::Good) {
            read = ClassifyHeader(CheckSaveFile(previous.View()));
        }

        // 본 파일이 없거나 깨졌으면 읽기는 백업을 본다. 그 백업이 새 형식이어도 덮지 않는다.
        SaveCopyState shown = read.state;
        if (shown == SaveCopyState::Missing || shown == SaveCopyState::Damaged) {
            const SaveCopyRead backup =
                ReadCopyHeader(*files_, *allocator_, root_.View(), slot, SaveCopy::Backup);
            if (backup.error == ErrorCode::OutOfMemory) {
                return Result<Out>::Failure(backup.error);
            }

            shown = backup.state;
        }

        if (shown == SaveCopyState::Newer) {
            return Result<Out>::Failure(ErrorCode::Unsupported);
        }

        if (read.state == SaveCopyState::Good) {
            const auto kept = WriteFileAtomically(*files_, *allocator_, folder.View(),
                                                  backupName.View(), previous.View());
            if (!kept) {
                return Result<Out>::Failure(StoreError(kept.Error()));
            }

            outcome.notDurable = kept.Value().notDurable;
        } else if (read.state == SaveCopyState::Damaged) {
            outcome.previousDamaged = true;
        } else if (read.state == SaveCopyState::Failed) {
            if (read.error == ErrorCode::OutOfMemory) {
                return Result<Out>::Failure(read.error);
            }

            outcome.previousUnreadable = true;
        }
    }

    const auto written =
        WriteFileAtomically(*files_, *allocator_, folder.View(), primaryName.View(), file.View());
    if (!written) {
        return Result<Out>::Failure(StoreError(written.Error()));
    }

    outcome.notDurable = outcome.notDurable || written.Value().notDurable;
    RemoveLeftovers(*files_, *allocator_, folder.View(), now_());
    return Result<Out>::Success(outcome);
}

Result<SaveReadOutcome> FileSaveSlotStore::Read(const SaveSlotKey& slot,
                                                Array<uint8>& content) noexcept {
    using Out = SaveReadOutcome;
    content.Clear();
    if (root_.View().IsEmpty()) {
        return Result<Out>::Failure(ErrorCode::WrongContext);
    }

    const SaveCopyRead primary = ReadCopy(*files_, root_.View(), slot, SaveCopy::Primary, content);
    if (primary.state == SaveCopyState::Good) {
        return Result<Out>::Success(Out{primary.header, false});
    }

    // 잠깐 열지 못한 것과 더 새로운 형식은 깨진 것이 아니다. 백업으로 되돌리면 진행을 잃는다.
    if (primary.state == SaveCopyState::Failed || primary.state == SaveCopyState::Newer) {
        return Result<Out>::Failure(primary.error);
    }

    const SaveCopyRead backup = ReadCopy(*files_, root_.View(), slot, SaveCopy::Backup, content);
    if (backup.state == SaveCopyState::Good) {
        return Result<Out>::Success(Out{backup.header, true});
    }

    if (backup.state == SaveCopyState::Failed || backup.state == SaveCopyState::Newer) {
        return Result<Out>::Failure(backup.error);
    }

    const bool missing =
        primary.state == SaveCopyState::Missing && backup.state == SaveCopyState::Missing;
    return Result<Out>::Failure(missing ? ErrorCode::NotFound : ErrorCode::CorruptData);
}

Result<bool> FileSaveSlotStore::Exists(const SaveSlotKey& slot) noexcept {
    if (root_.View().IsEmpty()) {
        return Result<bool>::Failure(ErrorCode::WrongContext);
    }

    constexpr SaveCopy Order[] = {SaveCopy::Primary, SaveCopy::Backup};
    for (const SaveCopy copy : Order) {
        SavePath path(*allocator_);
        if (auto built = BuildFilePath(root_.View(), slot, copy, path); !built) {
            return Result<bool>::Failure(built.Error());
        }

        bool exists = false;
        if (const platform::FileStatus checked =
                files_->FileExists(path.View().Data(), path.View().ByteCount(), exists);
            !checked) {
            return Result<bool>::Failure(StoreError(FileErrorCode(checked)));
        }

        if (exists) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<bool> FileSaveSlotStore::Delete(const SaveSlotKey& slot) noexcept {
    if (root_.View().IsEmpty()) {
        return Result<bool>::Failure(ErrorCode::WrongContext);
    }

    // 백업을 먼저 지운다. 본 파일부터 지우다 멈추면 지운 저장이 백업에서 되살아난다.
    constexpr SaveCopy Order[] = {SaveCopy::Backup, SaveCopy::Primary};
    bool removed = false;
    for (const SaveCopy copy : Order) {
        SavePath path(*allocator_);
        if (auto built = BuildFilePath(root_.View(), slot, copy, path); !built) {
            return Result<bool>::Failure(built.Error());
        }

        const platform::FileStatus deleted =
            files_->Delete(path.View().Data(), path.View().ByteCount());
        if (deleted) {
            removed = true;
        } else if (deleted.code != platform::FileCode::NotFound) {
            return Result<bool>::Failure(StoreError(FileErrorCode(deleted)));
        }
    }

    return Result<bool>::Success(removed);
}

Result<void> FileSaveSlotStore::List(uint32 user, Array<SaveSlotInfo>& slots) noexcept {
    slots.Clear();
    if (root_.View().IsEmpty()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    SavePath folder(*allocator_);
    if (auto built = BuildFolder(root_.View(), user, folder); !built) {
        return built;
    }

    bool exists = false;
    if (const platform::FileStatus checked =
            files_->DirectoryExists(folder.View().Data(), folder.View().ByteCount(), exists);
        !checked) {
        return Result<void>::Failure(StoreError(FileErrorCode(checked)));
    }

    if (!exists) {
        return Result<void>::Success();
    }

    Array<SaveSlotKey> keys(*allocator_);
    SlotSearch search;
    search.keys = &keys;
    search.user = user;
    const platform::FileStatus listed = files_->EnumerateDirectory(
        folder.View().Data(), folder.View().ByteCount(), &CollectSlot, &search);
    if (search.error != ErrorCode::None) {
        return Result<void>::Failure(search.error);
    }

    if (!listed) {
        return Result<void>::Failure(StoreError(FileErrorCode(listed)));
    }

    algo::Sort(keys.View(), [](const SaveSlotKey& left, const SaveSlotKey& right) noexcept {
        return StringView::CompareBytes(left.FileStem(), right.FileStem()) < 0;
    });

    for (usize index = 0; index < keys.Size(); ++index) {
        // 본 파일과 백업은 이웃한 같은 슬롯으로 나온다.
        if (index != 0 && keys[index] == keys[index - 1]) {
            continue;
        }

        SaveSlotInfo info{keys[index]};
        const auto found = InspectSlot(*files_, *allocator_, root_.View(), info);
        if (!found) {
            slots.Clear();
            return Result<void>::Failure(found.Error());
        }

        if (!found.Value()) {
            continue;
        }

        if (auto pushed = slots.TryPushBack(info); !pushed) {
            slots.Clear();
            return pushed;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
