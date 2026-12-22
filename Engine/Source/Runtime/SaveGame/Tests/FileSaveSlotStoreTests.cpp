#include "SaveGameTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Encoding/ByteWriter.h>
#include <Core/Hash/Crc32.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/NFailAllocator.h>

using namespace rocks;
namespace file_save_slot_store_tests_file {

using namespace rocks::savegametest;

// 파일 저장소 시험이다(Docs/Design/SaveGame.ko.md SV-D4·SV-D6).

// 내용 첫 byte의 위치다("Main" 슬롯의 헤더 크기).
constexpr usize MainContentAt = 101;

Result<SaveWriteOutcome> WriteText(FileSaveSlotStore& store, const SaveSlotKey& slot,
                                   StringView text) noexcept {
    return store.Write(slot, MakeDescription(), TextBytes(text));
}

// slot의 내용이 text이고 복구 여부가 restored인지다.
bool ReadsText(FileSaveSlotStore& store, const SaveSlotKey& slot, StringView text,
               bool restored = false) noexcept {
    SystemAllocator allocator;
    Array<uint8> content(allocator);
    const auto read = store.Read(slot, content);
    return read && read.Value().restoredFromBackup == restored &&
           SameBytes(content.View(), TextBytes(text));
}

ErrorCode ReadError(FileSaveSlotStore& store, const SaveSlotKey& slot) noexcept {
    SystemAllocator allocator;
    Array<uint8> content(allocator);
    (void)content.TryPushBack(uint8{1});
    const auto read = store.Read(slot, content);
    // 실패하면 앞선 내용이 남아 있지 않아야 한다.
    return read ? ErrorCode::None : (content.IsEmpty() ? read.Error() : ErrorCode::Busy);
}

// 파일을 더 새로운 엔진이 쓴 것으로 바꾼다.
bool MakeNewer(const SaveScratchDirectory& folder, StringView relative) noexcept {
    SystemAllocator allocator;
    Array<uint8> file(allocator);
    if (!folder.Read(relative, file) || file.Size() < MainContentAt) {
        return false;
    }

    file[4] = 2;
    ByteWriter(file).PatchLittleEndian<uint32>(
        MainContentAt - 4, Crc32(Span<const uint8>(file.Data(), MainContentAt - 4)));
    return folder.Write(relative, file.View());
}

TEST(SaveGame_StoreRoundTrip) {
    SystemAllocator allocator;
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    // 폴더는 첫 저장 때 만든다.
    StringBuilder<192> root(allocator);
    REQUIRE(root.TryAppendFormat("{}/Game/SaveGames", folder.View()));
    FileSaveSlotStore store(platform::PhysicalFileSystem(), allocator);
    REQUIRE(store.Initialize(root.View()));

    const SaveSlotKey main = MakeKey("Main");
    CHECK(ReadError(store, main) == ErrorCode::NotFound);
    CHECK(!store.Exists(main).Value());
    CHECK(!store.Delete(main).Value());

    const auto first = WriteText(store, main, "one");
    REQUIRE(first);
    CHECK(!first.Value().previousDamaged);
    CHECK(!first.Value().previousUnreadable);
    CHECK(store.Exists(main).Value());
    CHECK(folder.Has("Game/SaveGames/main.sav"));
    CHECK(!folder.Has("Game/SaveGames/main.sav.bak"));
    CHECK(ReadsText(store, main, "one"));

    // 대소문자만 다른 이름은 같은 슬롯이다.
    REQUIRE(WriteText(store, MakeKey("MAIN"), "two"));
    CHECK(ReadsText(store, main, "two"));
    CHECK(folder.Has("Game/SaveGames/main.sav.bak"));

    Array<uint8> content(allocator);
    const auto read = store.Read(main, content);
    REQUIRE(read);
    CHECK(read.Value().header.SlotName() == "MAIN");
    CHECK(read.Value().header.description.dataVersion == 3);

    CHECK(store.Delete(main).Value());
    CHECK(!folder.Has("Game/SaveGames/main.sav"));
    CHECK(!folder.Has("Game/SaveGames/main.sav.bak"));
    CHECK(ReadError(store, main) == ErrorCode::NotFound);
}

TEST(SaveGame_StoreSeparatesUsers) {
    SystemAllocator allocator;
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    FileSaveSlotStore store(platform::PhysicalFileSystem(), allocator);
    REQUIRE(store.Initialize(folder.View()));
    REQUIRE(WriteText(store, MakeKey("Main", 0), "zero"));
    REQUIRE(WriteText(store, MakeKey("Main", 1), "one"));
    REQUIRE(WriteText(store, MakeKey("Main", 4294967295u), "last"));
    CHECK(folder.Has("main.sav"));
    CHECK(folder.Has("User1/main.sav"));
    CHECK(folder.Has("User4294967295/main.sav"));
    CHECK(ReadsText(store, MakeKey("Main", 0), "zero"));
    CHECK(ReadsText(store, MakeKey("Main", 1), "one"));
    CHECK(ReadsText(store, MakeKey("Main", 4294967295u), "last"));
    CHECK(ReadError(store, MakeKey("Main", 2)) == ErrorCode::NotFound);

    Array<SaveSlotInfo> slots(allocator);
    REQUIRE(store.List(1, slots));
    REQUIRE(slots.Size() == 1);
    CHECK(slots[0].key == MakeKey("Main", 1));
    REQUIRE(store.List(2, slots));
    CHECK(slots.IsEmpty());
}

TEST(SaveGame_StoreRestoresFromBackup) {
    SystemAllocator allocator;
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    FileSaveSlotStore store(platform::PhysicalFileSystem(), allocator);
    REQUIRE(store.Initialize(folder.View()));
    const SaveSlotKey main = MakeKey("Main");
    REQUIRE(WriteText(store, main, "one"));
    REQUIRE(WriteText(store, main, "two"));

    // 내용이 깨진 본 파일.
    REQUIRE(folder.Damage(allocator, "main.sav", MainContentAt));
    CHECK(ReadsText(store, main, "one", true));

    // 깨진 본 파일은 백업을 덮지 않는다. 그래서 다음 저장까지 깨져도 되살릴 것이 남는다.
    const auto written = WriteText(store, main, "three");
    REQUIRE(written);
    CHECK(written.Value().previousDamaged);
    CHECK(ReadsText(store, main, "three"));
    REQUIRE(folder.Damage(allocator, "main.sav", 0));
    CHECK(ReadsText(store, main, "one", true));

    // 본 파일이 없다.
    REQUIRE(WriteText(store, main, "four"));
    REQUIRE(folder.Delete("main.sav"));
    CHECK(store.Exists(main).Value());
    CHECK(ReadsText(store, main, "one", true));

    // 둘 다 깨졌으면 "없음"이 아니라 손상이다.
    REQUIRE(folder.Damage(allocator, "main.sav.bak", MainContentAt));
    CHECK(ReadError(store, main) == ErrorCode::CorruptData);
    REQUIRE(folder.Write("main.sav", TextBytes("not a save")));
    CHECK(ReadError(store, main) == ErrorCode::CorruptData);
    CHECK(store.Exists(main).Value());
    CHECK(store.Delete(main).Value());
}

TEST(SaveGame_StoreKeepsNewerVersionFiles) {
    SystemAllocator allocator;
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    FileSaveSlotStore store(platform::PhysicalFileSystem(), allocator);
    REQUIRE(store.Initialize(folder.View()));
    const SaveSlotKey main = MakeKey("Main");
    REQUIRE(WriteText(store, main, "one"));
    REQUIRE(WriteText(store, main, "two"));
    REQUIRE(MakeNewer(folder, "main.sav"));

    // 온전한 새 형식은 백업으로 되돌리지 않고 알린다.
    CHECK(ReadError(store, main) == ErrorCode::Unsupported);
    // 옛 엔진의 저장은 새 저장을 덮지 않고 거부한다. 두 파일 모두 그대로다.
    Array<uint8> newer(allocator);
    REQUIRE(folder.Read("main.sav", newer));
    for (uint32 attempt = 0; attempt < 2; ++attempt) {
        const auto refused = WriteText(store, main, "three");
        REQUIRE(!refused);
        CHECK(refused.Error() == ErrorCode::Unsupported);
    }

    Array<uint8> kept(allocator);
    REQUIRE(folder.Read("main.sav", kept));
    CHECK(SameBytes(kept.View(), newer.View()));
    REQUIRE(folder.Delete("main.sav"));
    CHECK(ReadsText(store, main, "one", true));

    // 본 파일이 없거나 깨져 읽기가 새 형식의 백업을 볼 때도 같다.
    REQUIRE(MakeNewer(folder, "main.sav.bak"));
    CHECK(ReadError(store, main) == ErrorCode::Unsupported);
    CHECK(WriteText(store, main, "three").Error() == ErrorCode::Unsupported);
    REQUIRE(folder.Write("main.sav", TextBytes("damaged")));
    CHECK(WriteText(store, main, "three").Error() == ErrorCode::Unsupported);

    // 지우고 나면 저장할 수 있다.
    CHECK(store.Delete(main).Value());
    REQUIRE(WriteText(store, main, "three"));
    CHECK(ReadsText(store, main, "three"));
}

// 파일 시스템이 준 Unsupported는 새 형식이라는 뜻이 아니다. 백업을 건드리지 않고 읽기 오류로
// 알린다.
TEST(SaveGame_StoreSeparatesUnsupportedFilesFromNewerVersion) {
    SystemAllocator allocator;
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    FileSaveSlotStore disk(platform::PhysicalFileSystem(), allocator);
    REQUIRE(disk.Initialize(folder.View()));
    const SaveSlotKey main = MakeKey("Main");
    REQUIRE(WriteText(disk, main, "one"));
    REQUIRE(WriteText(disk, main, "two"));
    Array<uint8> backup(allocator);
    REQUIRE(folder.Read("main.sav.bak", backup));

    SteppedFileSystem files;
    files.fault = platform::FileStatus{platform::FileCode::Unsupported, 7};
    FileSaveSlotStore store(files, allocator);
    REQUIRE(store.Initialize(folder.View()));
    // 첫 연산은 본 파일 열기, 셋째는 읽기다.
    for (const uint32 step : {1u, 3u}) {
        files.FailOnly(step);
        CHECK(ReadError(store, main) == ErrorCode::IoError);
        files.FailOnly(step);
        const auto written = WriteText(store, main, "three");
        REQUIRE(written);
        CHECK(written.Value().previousUnreadable);
        Array<uint8> after(allocator);
        REQUIRE(folder.Read("main.sav.bak", after));
        CHECK(SameBytes(after.View(), backup.View()));
    }

    // 쓰기, 확인, 지우기, 목록의 모든 연산에서도 Unsupported가 새어 나오지 않는다.
    Array<SaveSlotInfo> slots(allocator);
    for (const uint32 operation : {0u, 1u, 2u, 3u}) {
        bool finished = false;
        for (uint32 step = 1; !finished; ++step) {
            REQUIRE(step < 100);
            REQUIRE(WriteText(disk, main, "one"));
            files.FailOnly(step);
            ErrorCode error = ErrorCode::None;
            if (operation == 0) {
                const auto written = WriteText(store, main, "two");
                error = written ? ErrorCode::None : written.Error();
            } else if (operation == 1) {
                const auto exists = store.Exists(main);
                error = exists ? ErrorCode::None : exists.Error();
            } else if (operation == 2) {
                const auto deleted = store.Delete(main);
                error = deleted ? ErrorCode::None : deleted.Error();
            } else {
                const auto listed = store.List(0, slots);
                error = listed ? ErrorCode::None : listed.Error();
            }

            finished = files.Steps() < step;
            CHECK(error == ErrorCode::None || error == ErrorCode::IoError);
        }
    }
}

TEST(SaveGame_StoreListsSlots) {
    SystemAllocator allocator;
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    FileSaveSlotStore store(platform::PhysicalFileSystem(), allocator);
    REQUIRE(store.Initialize(folder.View()));
    for (const StringView name : {"Zoo", "Main", "beta", "Alpha", "Gone", "Lost"}) {
        REQUIRE(WriteText(store, MakeKey(name), "first"));
        REQUIRE(WriteText(store, MakeKey(name), "second"));
    }

    REQUIRE(MakeNewer(folder, "main.sav"));
    REQUIRE(folder.Damage(allocator, "beta.sav", 0));
    REQUIRE(folder.Damage(allocator, "gone.sav", 0));
    REQUIRE(folder.Damage(allocator, "gone.sav.bak", 0));
    REQUIRE(folder.Delete("lost.sav"));

    // 손으로 복사한 파일은 파일 이름으로 보인다. 저장이 아닌 파일과 폴더는 나오지 않는다.
    Array<uint8> copy(allocator);
    REQUIRE(folder.Read("zoo.sav", copy));
    REQUIRE(folder.Write("copy.sav", copy.View()));
    REQUIRE(folder.Write("bad name.sav", copy.View()));
    REQUIRE(folder.Write("notes.txt", copy.View()));
    REQUIRE(folder.Write("zoo.sav.00000000-0000-0000-0000-000000000000.tmp", copy.View()));
    REQUIRE(WriteText(store, MakeKey("Other", 1), "user"));

    struct Expected {
        StringView name;
        SaveSlotState state;
    };

    const Expected expected[] = {
        {"Alpha", SaveSlotState::Ready},     {"beta", SaveSlotState::Restorable},
        {"copy", SaveSlotState::Ready},      {"gone", SaveSlotState::Damaged},
        {"Lost", SaveSlotState::Restorable}, {"main", SaveSlotState::NewerVersion},
        {"Zoo", SaveSlotState::Ready},
    };
    Array<SaveSlotInfo> slots(allocator);
    REQUIRE(store.List(0, slots));
    REQUIRE(slots.Size() == sizeof(expected) / sizeof(expected[0]));
    for (usize index = 0; index < slots.Size(); ++index) {
        const SaveSlotInfo& slot = slots[index];
        CHECK(slot.key.Name() == expected[index].name);
        CHECK(slot.key.User() == 0);
        CHECK(slot.state == expected[index].state);
        if (slot.state == SaveSlotState::Ready) {
            CHECK(slot.contentBytes == StringView("second").ByteCount());
            CHECK(slot.description.dataVersion == 3);
            CHECK(slot.description.classId == MakeDescription().classId);
        } else if (slot.state == SaveSlotState::Restorable) {
            CHECK(slot.contentBytes == StringView("first").ByteCount());
        }
    }
}

TEST(SaveGame_StoreRemovesOldLeftovers) {
    SystemAllocator allocator;
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    static TimeSpan age;
    FileSaveSlotStore store(platform::PhysicalFileSystem(), allocator,
                            []() noexcept { return DateTime::UtcNow() + age; });
    REQUIRE(store.Initialize(folder.View()));
    constexpr StringView Leftover = "old.sav.01234567-89ab-cdef-0123-456789abcdef.tmp";
    constexpr StringView BackupLeftover = "old.sav.bak.01234567-89ab-cdef-0123-456789abcdef.tmp";
    constexpr StringView NotOurs = "old.txt.01234567-89ab-cdef-0123-456789abcdef.tmp";
    constexpr StringView ShortName = ".sav.tmp";
    for (const StringView name : {Leftover, BackupLeftover, NotOurs, ShortName}) {
        REQUIRE(folder.Write(name, TextBytes("half")));
    }

    // 하루가 지나지 않은 것은 다른 프로세스가 쓰는 중일 수 있어 남긴다.
    age = TimeSpan::TryFromHours(23).Value();
    REQUIRE(WriteText(store, MakeKey("Main"), "one"));
    CHECK(folder.Has(Leftover));
    CHECK(folder.Has(BackupLeftover));
    age = TimeSpan::TryFromHours(25).Value();
    REQUIRE(WriteText(store, MakeKey("Main"), "one"));
    CHECK(!folder.Has(Leftover));
    CHECK(!folder.Has(BackupLeftover));
    CHECK(folder.Has(NotOurs));
    CHECK(folder.Has(ShortName));
    CHECK(ReadsText(store, MakeKey("Main"), "one"));
}

// 저장의 모든 파일 연산을 하나씩, 또 그 뒤 전부 실패시킨다. 어느 자리에서 멈춰도 앞이나 뒤의 저장
// 가운데 하나가 온전히 읽힌다.
TEST(SaveGame_StoreSurvivesFailureAtEveryStep) {
    SystemAllocator allocator;
    const SaveSlotKey main = MakeKey("Main");
    for (const bool crash : {false, true}) {
        for (const bool previousDamaged : {false, true}) {
            bool finished = false;
            for (uint32 step = 1; !finished; ++step) {
                REQUIRE(step < 100);
                SaveScratchDirectory folder;
                REQUIRE(folder.created);
                FileSaveSlotStore disk(platform::PhysicalFileSystem(), allocator);
                REQUIRE(disk.Initialize(folder.View()));
                REQUIRE(WriteText(disk, main, "one"));
                REQUIRE(WriteText(disk, main, "two"));
                if (previousDamaged) {
                    REQUIRE(folder.Damage(allocator, "main.sav", MainContentAt));
                }

                SteppedFileSystem files;
                FileSaveSlotStore store(files, allocator);
                REQUIRE(store.Initialize(folder.View()));
                if (crash) {
                    files.FailFrom(step);
                } else {
                    files.FailOnly(step);
                }

                const auto written = WriteText(store, main, "three");
                finished = files.Steps() < step;
                const bool latest = ReadsText(disk, main, "three");
                const bool earlier = previousDamaged ? ReadsText(disk, main, "one", true)
                                                     : ReadsText(disk, main, "two");
                REQUIRE(latest || earlier);
                // 됐다고 답했으면 새 저장이 읽히고, 실패라고 답했으면 앞의 저장이 읽힌다.
                REQUIRE(static_cast<bool>(written) == latest);
                REQUIRE(!finished || written);

                // 멈춘 자리에서 다시 저장할 수 있다.
                REQUIRE(WriteText(disk, main, "four"));
                REQUIRE(ReadsText(disk, main, "four"));
            }
        }
    }
}

// 읽기·확인·지우기·목록의 파일 연산이 실패하면 "없음"이 아니라 오류로 알린다.
TEST(SaveGame_StoreReportsReadFailures) {
    SystemAllocator allocator;
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    FileSaveSlotStore disk(platform::PhysicalFileSystem(), allocator);
    REQUIRE(disk.Initialize(folder.View()));
    const SaveSlotKey main = MakeKey("Main");
    REQUIRE(WriteText(disk, main, "one"));
    REQUIRE(WriteText(disk, main, "two"));

    SteppedFileSystem files;
    FileSaveSlotStore store(files, allocator);
    REQUIRE(store.Initialize(folder.View()));
    bool finished = false;
    for (uint32 step = 1; !finished; ++step) {
        REQUIRE(step < 100);
        files.FailOnly(step);
        const ErrorCode error = ReadError(store, main);
        finished = files.Steps() < step;
        CHECK(error == (finished ? ErrorCode::None : ErrorCode::DependencyFailed));
    }

    files.FailOnly(1);
    const auto exists = store.Exists(main);
    REQUIRE(!exists);
    CHECK(exists.Error() == ErrorCode::DependencyFailed);

    Array<SaveSlotInfo> slots(allocator);
    files.FailOnly(1);
    CHECK(!store.List(0, slots));
    files.FailOnly(2);
    CHECK(!store.List(0, slots));
    files.FailOnly(3);
    REQUIRE(store.List(0, slots));
    REQUIRE(slots.Size() == 1);
    CHECK(slots[0].state == SaveSlotState::Unreadable);

    // 백업을 지운 뒤 멈추면 본 파일은 그대로다. 되살아난 옛 저장이 읽히지 않는다.
    files.FailOnly(2);
    CHECK(!store.Delete(main));
    CHECK(ReadsText(disk, main, "two"));
    files.FailOnly(1);
    CHECK(!store.Delete(main));
    CHECK(ReadsText(disk, main, "two"));
    files.FailOnly(0);
    CHECK(store.Delete(main).Value());
}

TEST(SaveGame_StoreReportsUnverifiedDurability) {
    SystemAllocator allocator;
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    SteppedFileSystem files;
    files.replaceNotDurable = true;
    FileSaveSlotStore store(files, allocator);
    REQUIRE(store.Initialize(folder.View()));
    const auto written = WriteText(store, MakeKey("Main"), "one");
    REQUIRE(written);
    CHECK(written.Value().notDurable);
    CHECK(ReadsText(store, MakeKey("Main"), "one"));
}

TEST(SaveGame_StoreNeedsInitialize) {
    SystemAllocator allocator;
    FileSaveSlotStore store(platform::PhysicalFileSystem(), allocator);
    const auto empty = store.Initialize("");
    REQUIRE(!empty);
    CHECK(empty.Error() == ErrorCode::InvalidArgument);
    const SaveSlotKey main = MakeKey("Main");
    Array<SaveSlotInfo> slots(allocator);
    CHECK(WriteText(store, main, "one").Error() == ErrorCode::WrongContext);
    CHECK(ReadError(store, main) == ErrorCode::WrongContext);
    CHECK(store.Exists(main).Error() == ErrorCode::WrongContext);
    CHECK(store.Delete(main).Error() == ErrorCode::WrongContext);
    CHECK(store.List(0, slots).Error() == ErrorCode::WrongContext);
}

TEST(SaveGame_StoreAllocationFailures) {
    SystemAllocator system;
    SaveScratchDirectory folder;
    REQUIRE(folder.created);
    // 긴 폴더 이름이라 경로 글자도 할당한다.
    StringBuilder<512> root(system);
    REQUIRE(root.TryAppendFormat("{}/", folder.View()));
    for (uint32 index = 0; index < 5; ++index) {
        REQUIRE(root.TryAppendFormat("{}/", "long-folder-name-that-fills-the-inline-path-text"));
    }

    REQUIRE(root.TryAppendFormat("end"));
    FileSaveSlotStore disk(platform::PhysicalFileSystem(), system);
    REQUIRE(disk.Initialize(root.View()));
    const SaveSlotKey main = MakeKey("Main");
    REQUIRE(WriteText(disk, main, "one"));

    test::NFailAllocator allocator(system);
    FileSaveSlotStore store(platform::PhysicalFileSystem(), allocator);
    REQUIRE(store.Initialize(root.View()));
    enum class Operation : uint8 {
        Write,
        Read,
        Exists,
        List,
        Delete
    };
    for (const Operation operation : {Operation::Write, Operation::Read, Operation::Exists,
                                      Operation::List, Operation::Delete}) {
        bool finished = false;
        for (uint64 attempt = 1; !finished; ++attempt) {
            REQUIRE(attempt < 200);
            REQUIRE(WriteText(disk, main, "one"));
            Array<uint8> content(allocator);
            Array<SaveSlotInfo> slots(allocator);
            allocator.FailOnAttempt(attempt);
            ErrorCode error = ErrorCode::None;
            switch (operation) {
            case Operation::Write: {
                const auto result = WriteText(store, main, "two");
                error = result ? ErrorCode::None : result.Error();
                break;
            }

            case Operation::Read: {
                const auto result = store.Read(main, content);
                error = result ? ErrorCode::None : result.Error();
                break;
            }

            case Operation::Exists: {
                const auto result = store.Exists(main);
                error = result ? ErrorCode::None : result.Error();
                break;
            }

            case Operation::List: {
                const auto result = store.List(0, slots);
                error = result ? ErrorCode::None : result.Error();
                break;
            }

            case Operation::Delete: {
                const auto result = store.Delete(main);
                error = result ? ErrorCode::None : result.Error();
                break;
            }
            }

            finished = allocator.Attempts() < attempt;
            allocator.DisableFailure();
            REQUIRE(error == ErrorCode::None || error == ErrorCode::OutOfMemory);
            REQUIRE(!finished || error == ErrorCode::None);
            if (operation == Operation::Write) {
                REQUIRE(ReadsText(disk, main, error == ErrorCode::None ? "two" : "one"));
            } else if (operation != Operation::Delete) {
                REQUIRE(ReadsText(disk, main, "one"));
            }
        }
    }
}

} // namespace file_save_slot_store_tests_file
