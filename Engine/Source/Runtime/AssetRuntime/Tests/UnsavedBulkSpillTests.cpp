#include "StoreTestSupport.h"

#include <Core/FileError.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Path.h>
#include <TestSupport/NFailAllocator.h>

// 저장하지 않은 bulk의 임시 파일과 쥐지 않는 읽기 시험이다(Docs/Design/AssetSystem 7.1절 28 — A2m):
// 자리 잡기·남은 파일 정리·모든 자리 사용 중, 쓰기 실패·크기 변경·내용 변조, 상한을 넘는 bulk의
// 읽기· 빼기·저장·Detach·실행 취소 보존마다 임시 파일이 남지 않음, 할당 실패, ReadTransientBulk가
// 저장소에 남기지 않음과 writer가 그것을 씀.
using namespace rocks;
namespace unsaved_bulk_spill_tests_file {

using namespace rocks::asset_test;

namespace {

// 실제 임시 폴더다(끝나면 지운다).
struct SpillFolder {
    explicit SpillFolder(Allocator& allocator) noexcept : path(allocator) {
        char temporary[4096];
        usize length = 0;
        auto guid = TryNewGuid();
        if (!guid || !platform::GetStandardDirectory(platform::StandardDirectory::Temporary,
                                                     temporary, sizeof(temporary), length)) {
            return;
        }

        auto made = TryFormat(allocator, "{}/RocksUnsavedBulk-{}", StringView(temporary, length),
                              guid.Value());
        ready = made && path.TryAssign(made.Value().View());
    }

    ~SpillFolder() {
        if (ready) {
            (void)platform::DeleteDirectoryTree(platform::PhysicalFileSystem(), path.Data(),
                                                path.ByteCount());
        }
    }

    // 폴더 아래 name의 절대 경로다(실패하면 빈 문자열).
    String At(StringView name) const noexcept {
        String out(path.GetAllocator());
        if (!out.TryAssign(path.View()) || !out.TryAppend("/") || !out.TryAppend(name)) {
            out.Clear();
        }

        return out;
    }

    bool HasFile(StringView name) const noexcept {
        const String full = At(name);
        bool exists = false;
        return platform::PhysicalFileSystem().FileExists(full.Data(), full.ByteCount(), exists) &&
               exists;
    }

    bool HasFolder(StringView name) const noexcept {
        const String full = At(name);
        bool exists = false;
        return platform::PhysicalFileSystem().DirectoryExists(full.Data(), full.ByteCount(),
                                                              exists) &&
               exists;
    }

    // name에 bytes를 쓴다(폴더도 만든다).
    bool Put(StringView folder, StringView name, Span<const uint8> bytes) const noexcept {
        platform::FileSystem& files = platform::PhysicalFileSystem();
        const String parent = At(folder);
        const String full = At(name);
        platform::File file;
        return platform::MakeDirectoryTree(files, parent.Data(), parent.ByteCount()) &&
               file.Open(files, full.Data(), full.ByteCount(),
                         platform::FileOpenMode::CreateAlways) &&
               file.WriteAll(bytes.Data(), bytes.Size()).status && file.Close();
    }

    String path;
    bool ready = false;
};

// 실제 파일 시스템으로 넘기되 쓰기를 실패시킬 수 있다(디스크 부족 흉내 — 앞부분만 쓰고 실패한다).
class FullDisk final : public platform::FileSystem {
public:
    platform::FileStatus Open(const char* path, usize pathBytes, platform::FileOpenMode mode,
                              platform::FileHandle*& out) noexcept override {
        platform::FileHandle* inner = nullptr;
        const platform::FileStatus opened = next_.Open(path, pathBytes, mode, inner);
        if (!opened) {
            return opened;
        }

        handle_.inner = inner;
        handle_.owner = this;
        out = &handle_;
        return opened;
    }

    platform::FileStatus FileExists(const char* path, usize pathBytes,
                                    bool& exists) noexcept override {
        return next_.FileExists(path, pathBytes, exists);
    }

    platform::FileStatus Delete(const char* path, usize pathBytes) noexcept override {
        return next_.Delete(path, pathBytes);
    }

    platform::FileStatus Stat(const char* path, usize pathBytes,
                              platform::FileInfo& info) noexcept override {
        return next_.Stat(path, pathBytes, info);
    }

    platform::FileStatus MakeDirectory(const char* path, usize pathBytes) noexcept override {
        return next_.MakeDirectory(path, pathBytes);
    }

    platform::FileStatus DeleteDirectory(const char* path, usize pathBytes) noexcept override {
        return next_.DeleteDirectory(path, pathBytes);
    }

    platform::FileStatus EnumerateDirectory(const char* path, usize pathBytes,
                                            platform::DirectoryVisitor visitor,
                                            void* context) noexcept override {
        return next_.EnumerateDirectory(path, pathBytes, visitor, context);
    }

    bool full = false;
    // full이어도 이만큼의 쓰기는 성공한다.
    uint32 writesLeft = 0;

private:
    // 한 번에 파일 하나만 연다(spill은 그렇게 쓴다).
    struct Handle final : platform::FileHandle {
        platform::FileTransfer Read(void* destination, usize bytes) noexcept override {
            return inner->Read(destination, bytes);
        }

        platform::FileTransfer Write(const void* source, usize bytes) noexcept override {
            if (!owner->full || owner->writesLeft != 0) {
                owner->writesLeft -= owner->full ? 1 : 0;
                return inner->Write(source, bytes);
            }

            const platform::FileTransfer part = inner->Write(source, bytes / 2);
            return {FakeFileError, part.bytes};
        }

        platform::FileStatus Seek(int64 offset, platform::FileSeekOrigin origin,
                                  uint64& position) noexcept override {
            return inner->Seek(offset, origin, position);
        }

        platform::FileStatus Size(uint64& bytes) noexcept override {
            return inner->Size(bytes);
        }

        platform::FileStatus Close() noexcept override {
            return inner->Close();
        }

        void Destroy() noexcept override {
            inner->Destroy();
            inner = nullptr;
        }

        platform::FileHandle* inner = nullptr;
        FullDisk* owner = nullptr;
    };

    platform::FileSystem& next_ = platform::PhysicalFileSystem();
    Handle handle_;
};

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

// 압축되지 않는 bytes개다.
Array<uint8> SpillBytes(Allocator& allocator, usize bytes, uint32 seed) noexcept {
    Array<uint8> out(allocator);
    FillIncompressible(out, bytes, seed);
    return out;
}

} // namespace

// 자리와 파일: 처음 쓸 때 0번 자리의 잠금 파일과 폴더를 만들고, 같은 폴더를 쓰는 다른 세션은 다음
// 자리를 쓴다. 읽은 내용이 쓴 것과 같다. Remove는 파일을, 소멸자는 폴더를 지우고 잠금 파일은
// 남는다. 쓰지 않은 세션은 아무것도 만들지 않는다.
TEST(UnsavedBulkSpill_Sessions) {
    SystemAllocator allocator;
    SpillFolder folder(allocator);
    REQUIRE(folder.ready);
    const Array<uint8> one = SpillBytes(allocator, 700, 1);
    const Array<uint8> two = SpillBytes(allocator, 300, 2);
    {
        UnsavedBulkSpill first(allocator, platform::PhysicalFileSystem());
        UnsavedBulkSpill second(allocator, platform::PhysicalFileSystem());
        REQUIRE(first.SetDirectory(folder.path.View()) && second.SetDirectory(folder.path.View()));
        CHECK(!folder.HasFolder("0"));
        auto a = first.Write(one.View());
        auto b = second.Write(two.View());
        auto c = first.Write(two.View());
        REQUIRE(a && b && c);
        CHECK(a.Value() == 1 && b.Value() == 1 && c.Value() == 2);
        CHECK(first.FileCount() == 2 && second.FileCount() == 1);
        CHECK(folder.HasFile("0.lock") && folder.HasFile("1.lock") && !folder.HasFile("2.lock"));
        CHECK(folder.HasFile("0/1.bulk") && folder.HasFile("0/2.bulk") &&
              folder.HasFile("1/1.bulk"));
        CHECK(first.SetDirectory(folder.path.View()).Error() == ErrorCode::InvalidArgument);
        Array<uint8> out(allocator);
        REQUIRE(first.Read(1, 700, out));
        CHECK(SameBytes(out.View(), one.View()));
        REQUIRE(second.Read(1, 300, out));
        CHECK(SameBytes(out.View(), two.View()));
        CHECK(first.Read(1, 699, out).Error() == ErrorCode::CorruptData);
        first.Remove(1);
        CHECK(!folder.HasFile("0/1.bulk") && first.FileCount() == 1);
        CHECK(first.Read(1, 700, out).Error() == ErrorCode::NotFound);
    }

    CHECK(!folder.HasFolder("0") && !folder.HasFolder("1"));
    CHECK(folder.HasFile("0.lock") && folder.HasFile("1.lock"));

    UnsavedBulkSpill unset(allocator, platform::PhysicalFileSystem());
    CHECK(unset.SetDirectory("").Error() == ErrorCode::InvalidArgument);
    CHECK(unset.Write(one.View()).Error() == ErrorCode::InvalidArgument);
}

// 남은 파일: RemoveLeftovers는 잠글 수 있는 자리의 폴더만 지우고(쓰이는 중인 자리는 그대로) 지운
// 수를 준다. 없는 폴더는 0이고 만들지 않는다. 남은 파일이 있는 자리를 잡은 세션은 빈 폴더로
// 시작한다. 모든 자리가 쓰이는 중이면 Busy다.
TEST(UnsavedBulkSpill_LeftoversAndBusy) {
    SystemAllocator allocator;
    platform::FileSystem& files = platform::PhysicalFileSystem();
    SpillFolder folder(allocator);
    REQUIRE(folder.ready);
    auto none = UnsavedBulkSpill::RemoveLeftovers(allocator, files, folder.path.View());
    CHECK(none && none.Value() == 0 && !folder.HasFolder(""));

    const Array<uint8> bytes = SpillBytes(allocator, 64, 3);
    REQUIRE(folder.Put("0", "0/9.bulk", bytes.View()));
    REQUIRE(folder.Put("5", "5/1.bulk", bytes.View()));
    {
        UnsavedBulkSpill live(allocator, files);
        REQUIRE(live.SetDirectory(folder.path.View()));
        REQUIRE(live.Write(bytes.View()));
        CHECK(!folder.HasFile("0/9.bulk") && folder.HasFile("0/1.bulk"));
        auto removed = UnsavedBulkSpill::RemoveLeftovers(allocator, files, folder.path.View());
        CHECK(removed && removed.Value() == 1);
        CHECK(folder.HasFile("0/1.bulk") && !folder.HasFolder("5"));
    }

    platform::FileLock locks[MaxUnsavedBulkSessions];
    for (uint32 slot = 0; slot < MaxUnsavedBulkSessions; ++slot) {
        auto name = TryFormat(allocator, "{}/{}.lock", folder.path.View(), slot);
        REQUIRE(name);
        REQUIRE(locks[slot].Acquire(name.Value().Data(), name.Value().ByteCount(), 0));
    }

    UnsavedBulkSpill blocked(allocator, files);
    REQUIRE(blocked.SetDirectory(folder.path.View()));
    CHECK(blocked.Write(bytes.View()).Error() == ErrorCode::Busy);
    locks[MaxUnsavedBulkSessions - 1].Release();
    REQUIRE(blocked.Write(bytes.View()));
    CHECK(folder.HasFile("63/1.bulk"));
}

// 상한: 합이 상한까지는 메모리에, 넘게 만든 bulk는 임시 파일에 간다. ReadTransientBulk는 파일에서
// scratch로 읽고 남기지 않으며 메모리에 있는 것은 그 raw를 준다. Read는 읽어 남기고 같은 span을
// 준다. RemoveUnsaved·저장소 소멸은 센 합과 파일을 놓는다. 상한보다 큰 하나도 파일로 간다. 빈
// bulk는 언제나 메모리다.
TEST(FilePackageBulkStore_SpillsOverLimit) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SpillFolder folder(env.allocator);
    REQUIRE(folder.ready);
    MemoryPackageFiles files(env.allocator);
    PackageFileCache cache(env.allocator, files);
    UnsavedBulkSpill spill(env.allocator, platform::PhysicalFileSystem(), 1000);
    REQUIRE(spill.SetDirectory(folder.path.View()));
    const Array<uint8> small = SpillBytes(env.allocator, 600, 4);
    const Array<uint8> over = SpillBytes(env.allocator, 401, 5);
    const Array<uint8> fits = SpillBytes(env.allocator, 400, 6);
    {
        FilePackageBulkStore store(env.allocator, cache, &spill);
        FilePackageBulkStore other(env.allocator, cache, &spill);
        auto a = store.AddUnsaved(Copy(env.allocator, small.View()));
        REQUIRE(a);
        CHECK(spill.ResidentBytes() == 600 && spill.FileCount() == 0);
        // 다른 저장소의 것도 합에 든다.
        auto b = other.AddUnsaved(Copy(env.allocator, over.View()));
        REQUIRE(b);
        CHECK(spill.ResidentBytes() == 600 && spill.FileCount() == 1);
        auto c = other.AddUnsaved(Copy(env.allocator, fits.View()));
        REQUIRE(c);
        CHECK(spill.ResidentBytes() == 1000 && spill.FileCount() == 1);
        auto empty = other.AddUnsaved(Array<uint8>(env.allocator));
        REQUIRE(empty);
        CHECK(spill.FileCount() == 1);

        Array<uint8> scratch(env.allocator);
        auto transient = other.ReadTransientBulk(b.Value(), scratch);
        REQUIRE(transient);
        CHECK(transient.Value().Data() == scratch.Data() &&
              SameBytes(transient.Value(), over.View()));
        Array<uint8> second(env.allocator);
        auto again = other.ReadTransientBulk(b.Value(), second);
        CHECK(again && again.Value().Data() == second.Data());
        auto resident = other.ReadTransientBulk(c.Value(), second);
        CHECK(resident && resident.Value().Data() != second.Data() &&
              SameBytes(resident.Value(), fits.View()));

        auto kept = other.Read(b.Value());
        REQUIRE(kept);
        CHECK(SameBytes(kept.Value(), over.View()));
        // 저장소에 남는 읽기는 임시 파일에서 메모리로 옮기고, 상한을 넘어도 센다.
        CHECK(spill.FileCount() == 0 && !folder.HasFile("0/1.bulk") &&
              spill.ResidentBytes() == 1401);
        auto same = other.ReadTransientBulk(b.Value(), second);
        CHECK(same && same.Value().Data() == kept.Value().Data());

        REQUIRE(other.RemoveUnsaved(b.Value()));
        CHECK(spill.FileCount() == 0 && spill.ResidentBytes() == 1000);
        REQUIRE(store.RemoveUnsaved(a.Value()));
        CHECK(spill.ResidentBytes() == 400);
        auto d = store.AddUnsaved(SpillBytes(env.allocator, 1001, 7));
        REQUIRE(d);
        CHECK(spill.ResidentBytes() == 400 && spill.FileCount() == 1);
        CHECK(folder.HasFile("0/2.bulk"));
    }

    CHECK(spill.ResidentBytes() == 0 && spill.FileCount() == 0);
    CHECK(!folder.HasFile("0/2.bulk"));
}

// DropSpilled: 임시 파일이 모두 사라지고 메모리에 없던 bulk는 NotFound(패키지 파일로 넘어가지
// 않는다), 메모리에 있던 것과 읽어 둔 것은 그대로 읽히며 이미 준 span도 유효하다. 두 번 불러도
// 같고 센 메모리 합은 저장소가 사라질 때 준다.
TEST(FilePackageBulkStore_DropSpilled) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SpillFolder folder(env.allocator);
    REQUIRE(folder.ready);
    MemoryPackageFiles files(env.allocator);
    PackageFileCache cache(env.allocator, files);
    UnsavedBulkSpill spill(env.allocator, platform::PhysicalFileSystem(), 500);
    REQUIRE(spill.SetDirectory(folder.path.View()));
    const Array<uint8> held = SpillBytes(env.allocator, 500, 21);
    const Array<uint8> readBefore = SpillBytes(env.allocator, 700, 22);
    const Array<uint8> unread = SpillBytes(env.allocator, 800, 23);
    {
        FilePackageBulkStore store(env.allocator, cache, &spill);
        auto a = store.AddUnsaved(Copy(env.allocator, held.View()));
        auto b = store.AddUnsaved(Copy(env.allocator, readBefore.View()));
        auto c = store.AddUnsaved(Copy(env.allocator, unread.View()));
        REQUIRE(a && b && c);
        auto span = store.Read(b.Value());
        REQUIRE(span);
        for (uint32 pass = 0; pass < 2; ++pass) {
            store.DropSpilled();
            CHECK(spill.FileCount() == 0 && spill.ResidentBytes() == 1200);
            CHECK(!folder.HasFile("0/1.bulk") && !folder.HasFile("0/2.bulk"));
            auto first = store.Read(a.Value());
            CHECK(first && SameBytes(first.Value(), held.View()));
            auto second = store.Read(b.Value());
            CHECK(second && second.Value().Data() == span.Value().Data() &&
                  SameBytes(second.Value(), readBefore.View()));
            AssetDiagnostic failure;
            CHECK(store.Read(c.Value(), &failure).Error() == ErrorCode::NotFound);
            CHECK(failure.error == ErrorCode::NotFound);
            Array<uint8> scratch(env.allocator);
            CHECK(store.ReadTransientBulk(c.Value(), scratch).Error() == ErrorCode::NotFound);
        }
    }

    CHECK(spill.ResidentBytes() == 0);
}

// 임시 파일 실패: 쓰다 실패하면 그 IO 오류로 더하기가 실패하고 표·합·파일이 그대로다(메모리에 두지
// 않는다). 내용이 바뀐 파일은 CorruptData, 크기가 바뀐 파일도 CorruptData, 사라진 파일은
// NotFound다. 더하기의 모든 할당 실패는 파일도 센 합도 남기지 않는다.
TEST(FilePackageBulkStore_SpillFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SpillFolder folder(env.allocator);
    REQUIRE(folder.ready);
    MemoryPackageFiles files(env.allocator);
    PackageFileCache cache(env.allocator, files);
    FullDisk disk;
    UnsavedBulkSpill spill(env.allocator, disk, 100);
    REQUIRE(spill.SetDirectory(folder.path.View()));
    const Array<uint8> large = SpillBytes(env.allocator, 500, 8);
    {
        FilePackageBulkStore store(env.allocator, cache, &spill);
        disk.full = true;
        CHECK(store.AddUnsaved(Copy(env.allocator, large.View())).Error() ==
              FileErrorCode(FakeFileError));
        CHECK(store.Count() == 0 && spill.FileCount() == 0 && spill.ResidentBytes() == 0);
        CHECK(!folder.HasFile("0/1.bulk"));
        disk.full = false;
        auto added = store.AddUnsaved(Copy(env.allocator, large.View()));
        REQUIRE(added);
        REQUIRE(folder.HasFile("0/2.bulk"));

        Array<uint8> scratch(env.allocator);
        Array<uint8> changed = Copy(env.allocator, large.View());
        changed[250] = static_cast<uint8>(changed[250] ^ 1);
        REQUIRE(folder.Put("0", "0/2.bulk", changed.View()));
        CHECK(store.ReadTransientBulk(added.Value(), scratch).Error() == ErrorCode::CorruptData);
        AssetDiagnostic failure;
        CHECK(store.Read(added.Value(), &failure).Error() == ErrorCode::CorruptData);
        CHECK(failure.error == ErrorCode::CorruptData);
        REQUIRE(folder.Put("0", "0/2.bulk", large.View().Slice(0, 499)));
        CHECK(store.Read(added.Value()).Error() == ErrorCode::CorruptData);
        REQUIRE(folder.Put("0", "0/2.bulk", large.View()));
        CHECK(store.Read(added.Value()));
        auto lost = store.AddUnsaved(Copy(env.allocator, large.View()));
        REQUIRE(lost);
        const String third = folder.At("0/3.bulk");
        REQUIRE(disk.Delete(third.Data(), third.ByteCount()));
        CHECK(store.Read(lost.Value()).Error() == ErrorCode::NotFound);
    }

    CHECK(spill.FileCount() == 0);
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        UnsavedBulkSpill probe(failing, platform::PhysicalFileSystem(), 100);
        REQUIRE(probe.SetDirectory(folder.path.View()));
        FilePackageBulkStore store(failing, cache, &probe);
        failing.FailOnAttempt(attempt);
        auto added = store.AddUnsaved(Copy(env.allocator, large.View()));
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!failed) {
            CHECK(added && probe.FileCount() == 1);
            break;
        }

        CHECK(added.Error() == ErrorCode::OutOfMemory);
        CHECK(store.Count() == 0 && probe.FileCount() == 0 && probe.ResidentBytes() == 0);
        ++failures;
    }

    CHECK(failures > 0);
}

// 저장: 임시 파일에 있는 bulk를 쓴 패키지는 메모리에 둔 것과 byte가 같고, 다시 이으면 임시 파일이
// 지워지고 새 파일에서 읽는다. 저장에서 빠졌지만 실행 취소가 되찾을 수 있는 것은 임시 파일을 그대로
// 두고 읽히며, 꼬리표가 지난 다음 저장에서 지운다.
TEST(FilePackageBulkStore_SpillSaveAndRetain) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SpillFolder folder(env.allocator);
    REQUIRE(folder.ready);
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2520));
    AttachedStore attached(env, scene.zstd.View());
    REQUIRE(attached.ready);
    UnsavedBulkSpill spill(env.allocator, platform::PhysicalFileSystem(), 0);
    REQUIRE(spill.SetDirectory(folder.path.View()));
    ObjectRegistry& registry = *env.source;
    TestAsset* asset = Pointer<TestAsset>(registry, scene.asset);
    auto part = registry.FindChild(registry.OwnerAccess(), scene.asset, "Part");
    REQUIRE(asset != nullptr && part);
    Pointer<TestPart>(registry, part.Value())->data = BulkDataRef{};
    const Array<uint8> body = SpillBytes(env.allocator, 9000, 9);
    const Array<uint8> dropped = SpillBytes(env.allocator, 800, 10);

    Array<uint8> saved[2] = {Array<uint8>(env.allocator), Array<uint8>(env.allocator)};
    for (uint32 variant = 0; variant < 2; ++variant) {
        FilePackageBulkStore store(env.allocator, attached.cache, variant == 0 ? &spill : nullptr);
        auto pixels = store.AddUnsaved(Copy(env.allocator, body.View()));
        auto unused = store.AddUnsaved(Copy(env.allocator, dropped.View()));
        REQUIRE(pixels && unused);
        CHECK(spill.FileCount() == (variant == 0 ? 2u : 0u));
        asset->pixels = pixels.Value();
        asset->source = BulkDataRef{};
        PackageWriteOptions options = EditorOptions();
        options.bulkSource = &store;
        options.bulkCodec = BulkCodec::Zstd;
        MemoryPackageSink sink(env.allocator);
        auto written = WritePackage(env.allocator, registry, registry.OwnerAccess(),
                                    scene.package.Handle(), options, sink);
        REQUIRE(written);
        saved[variant] = sink.Take();
        FileBulk bulk(env.allocator);
        REQUIRE(ReadFileBulk(env.allocator, saved[variant].View(), bulk));
        REQUIRE(attached.files.Set("Content/Saved.rasset", saved[variant].View()));
        const BulkRetention kept{.newest = 5, .oldest = 5};
        REQUIRE(store.Rebind("Content/Saved.rasset", bulk.fingerprint, bulk.bulkOffset,
                             bulk.entries.View(), written.Value().bulkRemap.View(), &kept));
        if (variant == 0) {
            // 저장한 것의 임시 파일만 지워졌다.
            CHECK(spill.FileCount() == 1);
            CHECK(store.UnloadedCount() == 1);
            Array<uint8> scratch(env.allocator);
            auto left = store.ReadTransientBulk(unused.Value(), scratch);
            CHECK(left && left.Value().Data() == scratch.Data() &&
                  SameBytes(left.Value(), dropped.View()));
        }

        // 한 번은 임시 파일을 둔 채 다음 저장을 맞고, 한 번은 메모리로 옮긴 채 맞는다.
        const bool readBack = variant != 0;
        auto undone = readBack ? store.Read(unused.Value())
                               : Result<Span<const uint8>>::Success(Span<const uint8>());
        CHECK(undone && (!readBack || SameBytes(undone.Value(), dropped.View())));

        auto read = store.Read(pixels.Value());
        CHECK(read && SameBytes(read.Value(), body.View()));

        const BulkRetention later{.newest = 9, .oldest = 6};
        const BulkRemapEntry remap[] = {{pixels.Value().bulkId, 1}};
        REQUIRE(store.Rebind("Content/Saved.rasset", bulk.fingerprint, bulk.bulkOffset,
                             bulk.entries.View(), remap, &later));
        CHECK(store.Read(unused.Value()).Error() == ErrorCode::NotFound);
        CHECK(spill.FileCount() == 0);
        // 이미 준 span은 남는다.
        CHECK(!readBack || SameBytes(undone.Value(), dropped.View()));
    }

    CHECK(SameBytes(saved[0].View(), saved[1].View()));
}

// 쥐지 않는 읽기와 연결 끊기: 파일 entry의 ReadTransientBulk는 저장소에 남기지 않고(읽지 않은 수가
// 그대로) 판정·손상 오류가 Read와 같다. 저장 byte를 옮길 수 없는 쓰기(codec이 다름)도 저장소에
// 남기지 않는다. Detach는 상한을 넘는 것을 임시 파일로 옮기고 파일이 사라진 뒤에도 읽힌다.
TEST(FilePackageBulkStore_TransientReadAndDetach) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SpillFolder folder(env.allocator);
    REQUIRE(folder.ready);
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2521));
    AttachedStore attached(env, scene.zstd.View());
    REQUIRE(attached.ready);
    UnsavedBulkSpill spill(env.allocator, platform::PhysicalFileSystem(), 100);
    REQUIRE(spill.SetDirectory(folder.path.View()));
    FilePackageBulkStore store(env.allocator, attached.cache, &spill);
    REQUIRE(store.Attach(ScenePath, attached.bulk.fingerprint, attached.bulk.asset,
                         attached.bulk.bulkOffset, attached.bulk.entries.View()));
    const BulkDataRef pixels = RefOf(attached.bulk.entries[0]);
    const BulkDataRef source = RefOf(attached.bulk.entries[1]);
    Array<uint8> scratch(env.allocator);
    auto transient = store.ReadTransientBulk(pixels, scratch);
    REQUIRE(transient);
    CHECK(transient.Value().Data() == scratch.Data() &&
          SameBytes(transient.Value(), scene.pixels.View()));
    CHECK(store.UnloadedCount() == 3);
    BulkDataRef wrong = pixels;
    wrong.bulkId = 9;
    CHECK(store.ReadTransientBulk(wrong, scratch).Error() == ErrorCode::NotFound);
    wrong = pixels;
    wrong.rawBytes += 1;
    CHECK(store.ReadTransientBulk(wrong, scratch).Error() == ErrorCode::TypeMismatch);
    CHECK(store.ReadTransientBulk(BulkDataRef{}, scratch).Error() == ErrorCode::InvalidArgument);

    ObjectRegistry& registry = *env.source;
    TestAsset* asset = Pointer<TestAsset>(registry, scene.asset);
    auto part = registry.FindChild(registry.OwnerAccess(), scene.asset, "Part");
    REQUIRE(asset != nullptr && part);
    asset->pixels = pixels;
    asset->source = source;
    Pointer<TestPart>(registry, part.Value())->data = RefOf(attached.bulk.entries[2]);
    PackageWriteOptions options = EditorOptions();
    options.bulkSource = &store;
    options.bulkCodec = BulkCodec::None;
    const Array<uint8> recoded = Write(env.allocator, registry, scene.package.Handle(), options);
    CHECK(SameBytes(recoded.View(), scene.raw.View()));
    CHECK(store.UnloadedCount() == 3);

    // 3000 byte는 상한 100을 넘어 파일로, 64 byte 하나는 메모리에, 두 번째 64 byte는 파일로 간다.
    REQUIRE(store.Detach());
    CHECK(!store.IsAttached() && spill.FileCount() == 2 && spill.ResidentBytes() == 64);
    REQUIRE(attached.files.Delete(ScenePath.Data(), ScenePath.ByteCount()));
    auto afterPixels = store.Read(pixels);
    auto afterSource = store.Read(source);
    CHECK(afterPixels && SameBytes(afterPixels.Value(), scene.pixels.View()));
    CHECK(afterSource && SameBytes(afterSource.Value(), scene.data.View()));
    // 읽은 3000 byte만 메모리로 옮겨졌다(source는 처음부터 메모리에 있다). 다시 끊어도 바뀌지
    // 않는다.
    CHECK(spill.FileCount() == 1 && spill.ResidentBytes() == 3064);
    REQUIRE(store.Detach());
    CHECK(spill.FileCount() == 1);
}

// 도중에 임시 파일을 쓰지 못한 Detach는 연결을 두고 실패한다. 이미 옮긴 것은 패키지 파일 없이도
// 읽히므로 읽지 않은 수에 들지 않고, 디스크가 돌아오면 다시 끊을 수 있다.
TEST(FilePackageBulkStore_DetachFailure) {
    AssetEnv env;
    REQUIRE(env.Ready());
    SpillFolder folder(env.allocator);
    REQUIRE(folder.ready);
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2522));
    AttachedStore attached(env, scene.zstd.View());
    REQUIRE(attached.ready);
    FullDisk disk;
    UnsavedBulkSpill spill(env.allocator, disk, 0);
    REQUIRE(spill.SetDirectory(folder.path.View()));
    FilePackageBulkStore store(env.allocator, attached.cache, &spill);
    REQUIRE(store.Attach(ScenePath, attached.bulk.fingerprint, attached.bulk.asset,
                         attached.bulk.bulkOffset, attached.bulk.entries.View()));
    disk.writesLeft = 1;
    disk.full = true;
    AssetDiagnostic failure;
    CHECK(store.Detach(&failure).Error() == FileErrorCode(FakeFileError));
    CHECK(failure.error == FileErrorCode(FakeFileError));
    CHECK(store.IsAttached() && spill.FileCount() == 1 && store.UnloadedCount() == 2);
    disk.full = false;
    REQUIRE(store.Detach());
    CHECK(!store.IsAttached() && spill.FileCount() == 3 && store.UnloadedCount() == 0);
    REQUIRE(attached.files.Delete(ScenePath.Data(), ScenePath.ByteCount()));
    auto pixels = store.Read(RefOf(attached.bulk.entries[0]));
    CHECK(pixels && SameBytes(pixels.Value(), scene.pixels.View()));
}

} // namespace unsaved_bulk_spill_tests_file
