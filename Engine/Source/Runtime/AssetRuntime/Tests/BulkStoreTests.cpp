#include "StoreTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/DetachedBulk.h>
#include <AssetRuntime/PackageBulkFile.h>
#include <AssetRuntime/PackageLoad.h>
#include <Core/FileError.h>
#include <TestSupport/NFailAllocator.h>
#include <ContentHashing/ContentHasher.h>

// 파일 bulk 저장소·핸들 캐시 시험이다(Docs/Design/AssetSystem 6.1절, 7.1절 15 — A2c1): 지연
// 읽기(처음 읽을 때만 열기·같은 span), ref 판정, 지연 읽기의 손상·외부 변경·IO·할당 실패, 캐시
// 상한(LRU)·지문 대조, 저장하지 않은 bulk·복사, 저장 뒤 다시 잇기(옛 ref 유지·빠진 id·이미 준 span
// 유효·잘못된 표 거부), Detach, Package에 잇기.
using namespace rocks;
namespace bulk_store_tests_file {

using namespace rocks::asset_test;

// 지연 읽기(7.1절 15): 이은 뒤 처음 읽을 때만 파일을 열고(핸들은 캐시에 남는다) 같은 ref는 같은
// span이다. 내용은 장면 원본과 같다(Zstd·None). 판정: 빈 ref InvalidArgument, 없는 id NotFound,
// 크기·SHA-256 다른 ref TypeMismatch. 다시 Attach·빈 경로 Attach는 InvalidArgument. 메모리 id와
// 파일 id는 처음에 같다(FileBulkId).
TEST(FilePackageBulkStore_LazyRead) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2500));
    const Array<uint8>* const files[] = {&scene.zstd, &scene.raw};
    for (const Array<uint8>* file : files) {
        AttachedStore attached(env, file->View());
        REQUIRE(attached.ready);
        FilePackageBulkStore& store = attached.store;
        CHECK(store.IsAttached() && store.Count() == 3);
        CHECK(attached.files.opens == 0);
        const Span<const uint8> expected[] = {scene.pixels.View(), scene.data.View(),
                                              scene.data.View()};
        for (usize index = 0; index < 3; ++index) {
            const BulkDataRef ref = RefOf(attached.bulk.entries[index]);
            auto bytes = store.Read(ref);
            REQUIRE(bytes);
            CHECK(bytes.Value().Size() == expected[index].Size() &&
                  memcmp(bytes.Value().Data(), expected[index].Data(), expected[index].Size()) ==
                      0);
            auto again = store.ReadBulk(ref);
            CHECK(again && again.Value().Data() == bytes.Value().Data());
            auto fileId = store.FileBulkId(ref);
            CHECK(fileId && fileId.Value() == ref.bulkId);
        }

        CHECK(attached.files.opens == 1 && attached.cache.OpenCount() == 1);
        BulkDataRef wrong = RefOf(attached.bulk.entries[0]);
        CHECK(store.Read(BulkDataRef{}).Error() == ErrorCode::InvalidArgument);
        wrong.bulkId = 9;
        CHECK(store.Read(wrong).Error() == ErrorCode::NotFound);
        CHECK(store.FileBulkId(wrong).Error() == ErrorCode::NotFound);
        wrong.bulkId = 1;
        wrong.rawBytes += 1;
        CHECK(store.Read(wrong).Error() == ErrorCode::TypeMismatch);
        wrong = RefOf(attached.bulk.entries[0]);
        wrong.hash.bytes[3] = static_cast<uint8>(wrong.hash.bytes[3] ^ 1);
        CHECK(store.Read(wrong).Error() == ErrorCode::TypeMismatch);
        CHECK(store
                  .Attach(ScenePath, attached.bulk.fingerprint, attached.bulk.asset,
                          attached.bulk.bulkOffset, attached.bulk.entries.View())
                  .Error() == ErrorCode::InvalidArgument);
        FilePackageBulkStore empty(env.allocator, attached.cache);
        CHECK(empty.Attach("", attached.bulk.fingerprint, attached.bulk.asset, 0, {}).Error() ==
              ErrorCode::InvalidArgument);
    }
}

// 지연 읽기 실패(7.1절 15): 저장 byte 손상(CRC)·풀기 실패(Zstd)·SHA-256 불일치는 그 entry만
// CorruptPackage / InvalidArgument(칸 Bulk, detail = 파일 id, 에셋 id)이고 다른 entry는 읽힌다.
// 처음 열 때 파일 지문이 로드 때와 다르면 ExternalModification / StaleHandle이다. 이미 연 핸들은
// 교체 뒤에도 이전 내용을 읽는다(POSIX 의미 rename). 파일 없음 NotFound, 열기·크기·읽기 IO 실패는
// 진단 None과 그 오류다.
TEST(FilePackageBulkStore_LazyFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2501));
    const ErrorCode fileError = FileErrorCode(FakeFileError);
    // 저장 byte 손상: 첫 entry 첫 byte.
    const Array<uint8>* const files[] = {&scene.zstd, &scene.raw};
    for (const Array<uint8>* file : files) {
        AttachedStore attached(env, file->View());
        REQUIRE(attached.ready);
        Array<uint8> corrupt = Copy(env.allocator, file->View());
        const usize at = static_cast<usize>(attached.bulk.bulkOffset);
        corrupt[at] = static_cast<uint8>(corrupt[at] ^ 1);
        // 지문은 섹션 표 CRC만 보므로 Bulk 내용 손상은 지문을 바꾸지 않는다.
        REQUIRE(attached.files.Set(ScenePath, corrupt.View()));
        AssetDiagnostic failure;
        CHECK(attached.store.Read(RefOf(attached.bulk.entries[0]), &failure).Error() ==
              ErrorCode::CorruptData);
        CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
        CHECK(failure.section == static_cast<uint32>(PackageSectionKind::Bulk));
        CHECK(failure.detail == 1 && failure.asset == attached.bulk.asset);
        CHECK(attached.store.ReadBulk(RefOf(attached.bulk.entries[0])).Error() ==
              ErrorCode::CorruptData);
        CHECK(attached.store.Read(RefOf(attached.bulk.entries[1])));
    }

    // CRC는 맞고 SHA-256이 다른 entry 표(Attach에 준 표가 다르다): 풀기·SHA 확인에서 거부.
    {
        AttachedStore attached(env, scene.zstd.View());
        REQUIRE(attached.ready);
        FilePackageBulkStore other(env.allocator, attached.cache);
        Array<PackageBulkEntry> entries(env.allocator);
        REQUIRE(entries.TryAppend(attached.bulk.entries.View()));
        entries[0].hash.bytes[0] = static_cast<uint8>(entries[0].hash.bytes[0] ^ 1);
        REQUIRE(other.Attach(ScenePath, attached.bulk.fingerprint, attached.bulk.asset,
                             attached.bulk.bulkOffset, entries.View()));
        AssetDiagnostic failure;
        CHECK(other.Read(RefOf(entries[0]), &failure).Error() == ErrorCode::CorruptData);
        CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
    }

    // 외부 변경: 처음 열 때 지문이 다르다.
    {
        AttachedStore attached(env, scene.zstd.View());
        REQUIRE(attached.ready);
        REQUIRE(attached.files.Set(ScenePath, scene.raw.View()));
        AssetDiagnostic failure;
        CHECK(attached.store.Read(RefOf(attached.bulk.entries[0]), &failure).Error() ==
              ErrorCode::StaleHandle);
        CHECK(failure.code == AssetDiagnosticCode::ExternalModification);
        CHECK(failure.asset == attached.bulk.asset && failure.detail == 1);
        CHECK(attached.cache.OpenCount() == 0);
    }

    // 이미 연 핸들은 교체 뒤에도 이전 내용이다.
    {
        AttachedStore attached(env, scene.zstd.View());
        REQUIRE(attached.ready);
        REQUIRE(attached.store.Read(RefOf(attached.bulk.entries[0])));
        REQUIRE(attached.files.Set(ScenePath, scene.raw.View()));
        auto later = attached.store.Read(RefOf(attached.bulk.entries[1]));
        CHECK(later && later.Value().Size() == scene.data.Size());
    }

    // IO: 파일 없음, 열기·크기 실패, 지문 읽기·저장 byte 읽기 실패.
    {
        AttachedStore attached(env, scene.zstd.View());
        REQUIRE(attached.ready);
        REQUIRE(attached.files.Delete(ScenePath.Data(), ScenePath.ByteCount()));
        AssetDiagnostic failure;
        CHECK(attached.store.Read(RefOf(attached.bulk.entries[0]), &failure).Error() ==
              ErrorCode::NotFound);
        CHECK(failure.code == AssetDiagnosticCode::None);
        CHECK(attached.store.ReadBulk(RefOf(attached.bulk.entries[0])).Error() ==
              ErrorCode::NotFound);
    }

    const FileFault faults[] = {FileFault::Open, FileFault::Size, FileFault::Read};
    for (FileFault fault : faults) {
        AttachedStore attached(env, scene.zstd.View());
        REQUIRE(attached.ready);
        attached.files.fault = fault;
        AssetDiagnostic failure;
        CHECK(attached.store.Read(RefOf(attached.bulk.entries[0]), &failure).Error() == fileError);
        CHECK(failure.code == AssetDiagnosticCode::None);
    }

    // 지문은 읽고 저장 byte 읽기만 실패(셋째 읽기부터 — 헤더·표 다음).
    {
        AttachedStore attached(env, scene.zstd.View());
        REQUIRE(attached.ready);
        attached.files.reads = 0;
        attached.files.failReadAt = 3;
        AssetDiagnostic failure;
        CHECK(attached.store.Read(RefOf(attached.bulk.entries[0]), &failure).Error() == fileError);
        CHECK(failure.code == AssetDiagnosticCode::None && failure.detail == 1);
    }
}

// 지연 읽기의 할당 실패(7.1절 15): 캐시 항목·지문 표·저장 byte·raw·풀기의 모든 할당 지점에서 그
// 오류이고, 실패 뒤 다시 읽으면 같은 byte다.
TEST(FilePackageBulkStore_ReadAllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2502));
    MemoryPackageFiles files(env.allocator);
    REQUIRE(files.Set(ScenePath, scene.zstd.View()));
    FileBulk bulk(env.allocator);
    REQUIRE(ReadFileBulk(env.allocator, scene.zstd.View(), bulk));
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        PackageFileCache cache(failing, files);
        FilePackageBulkStore store(failing, cache);
        REQUIRE(store.Attach(ScenePath, bulk.fingerprint, bulk.asset, bulk.bulkOffset,
                             bulk.entries.View()));
        failing.FailOnAttempt(attempt);
        AssetDiagnostic failure;
        auto read = store.Read(RefOf(bulk.entries[0]), &failure);
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!failed) {
            REQUIRE(read);
            CHECK(read.Value().Size() == scene.pixels.Size());
            break;
        }

        CHECK(!read && read.Error() == ErrorCode::OutOfMemory);
        auto again = store.Read(RefOf(bulk.entries[0]));
        CHECK(again && again.Value().Size() == scene.pixels.Size());
        ++failures;
    }

    CHECK(failures > 0);
    // Attach의 할당 실패: 저장소는 비고 다시 Attach할 수 있다.
    failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        PackageFileCache cache(env.allocator, files);
        FilePackageBulkStore store(failing, cache);
        failing.FailOnAttempt(attempt);
        auto attached = store.Attach(ScenePath, bulk.fingerprint, bulk.asset, bulk.bulkOffset,
                                     bulk.entries.View());
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!failed) {
            REQUIRE(attached);
            break;
        }

        CHECK(attached.Error() == ErrorCode::OutOfMemory);
        CHECK(!store.IsAttached() && store.Count() == 0);
        CHECK(store.Attach(ScenePath, bulk.fingerprint, bulk.asset, bulk.bulkOffset,
                           bulk.entries.View()));
        ++failures;
    }

    CHECK(failures > 0);
}

// 핸들 캐시(7.1절 15): 상한 2에서 셋째 파일을 열면 가장 오래 쓰지 않은 핸들을 닫는다(다시 쓰면 다시
// 연다). 캐시된 핸들의 지문과 다른 지문으로 찾으면 ExternalModification이고 그 핸들을 닫는다. 상한
// 0은 InvalidArgument, 없는 경로 Close는 무동작이다.
TEST(PackageFileCache_LeastRecentlyUsed) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2503));
    MemoryPackageFiles files(env.allocator);
    const StringView paths[] = {"A.rasset", "B.rasset", "C.rasset"};
    for (StringView path : paths) {
        REQUIRE(files.Set(path, scene.zstd.View()));
    }

    FileBulk bulk(env.allocator);
    REQUIRE(ReadFileBulk(env.allocator, scene.zstd.View(), bulk));
    PackageFileCache cache(env.allocator, files, 2);
    REQUIRE(cache.Acquire(paths[0], bulk.fingerprint));
    REQUIRE(cache.Acquire(paths[1], bulk.fingerprint));
    REQUIRE(cache.Acquire(paths[0], bulk.fingerprint));
    CHECK(files.opens == 2 && cache.OpenCount() == 2);
    REQUIRE(cache.Acquire(paths[2], bulk.fingerprint));
    CHECK(files.opens == 3 && cache.OpenCount() == 2);
    // B가 닫혔다(A는 방금 썼다).
    REQUIRE(cache.Acquire(paths[0], bulk.fingerprint));
    CHECK(files.opens == 3);
    REQUIRE(cache.Acquire(paths[1], bulk.fingerprint));
    CHECK(files.opens == 4);
    // 첫 항목이 더 오래된 경우: A(앞)·B(뒤)에서 B를 쓰고 C를 열면 A가 닫힌다.
    {
        PackageFileCache ordered(env.allocator, files, 2);
        REQUIRE(ordered.Acquire(paths[0], bulk.fingerprint));
        REQUIRE(ordered.Acquire(paths[1], bulk.fingerprint));
        REQUIRE(ordered.Acquire(paths[1], bulk.fingerprint));
        const uint32 before = files.opens;
        REQUIRE(ordered.Acquire(paths[2], bulk.fingerprint));
        REQUIRE(ordered.Acquire(paths[1], bulk.fingerprint));
        CHECK(files.opens == before + 1);
        REQUIRE(ordered.Acquire(paths[0], bulk.fingerprint));
        CHECK(files.opens == before + 2);
    }
    PackageFingerprint other = bulk.fingerprint;
    other.digest.bytes[0] = static_cast<uint8>(other.digest.bytes[0] ^ 1);
    AssetDiagnostic failure;
    CHECK(cache.Acquire(paths[1], other, &failure).Error() == ErrorCode::StaleHandle);
    CHECK(failure.code == AssetDiagnosticCode::ExternalModification);
    CHECK(cache.OpenCount() == 1);
    cache.Close("Missing.rasset");
    CHECK(cache.OpenCount() == 1);
    PackageFileCache none(env.allocator, files, 0);
    CHECK(none.Acquire(paths[0], bulk.fingerprint).Error() == ErrorCode::InvalidArgument);
    // 손상된 헤더는 그 진단이다.
    Array<uint8> broken = Copy(env.allocator, scene.zstd.View());
    broken[0] = static_cast<uint8>(broken[0] ^ 1);
    REQUIRE(files.Set("Broken.rasset", broken.View()));
    AssetDiagnostic header;
    CHECK(!cache.Acquire("Broken.rasset", bulk.fingerprint, &header));
    CHECK(header.code == AssetDiagnosticCode::CorruptPackage);
}

// 저장하지 않은 bulk와 복사(7.1절 15): AddUnsaved는 최상위 bit id를 차례로 주고 SHA-256을 계산한다.
// 다른 저장소에서 CopyFrom한 bulk는 새 저장하지 않은 ref다(원본 오류는 그대로). 할당 실패는 그
// 오류다.
TEST(FilePackageBulkStore_UnsavedAndCopy) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2504));
    AttachedStore attached(env, scene.zstd.View());
    REQUIRE(attached.ready);
    FilePackageBulkStore fresh(env.allocator, attached.cache);
    auto first = fresh.AddUnsaved(Copy(env.allocator, scene.data.View()));
    auto second = fresh.AddUnsaved(Copy(env.allocator, scene.pixels.View()));
    REQUIRE(first && second);
    CHECK(first.Value().bulkId == (UnsavedBulkIdBit | 1u));
    CHECK(second.Value().bulkId == (UnsavedBulkIdBit | 2u));
    CHECK(first.Value().hash == ContentHasher::Hash(scene.data.View()));
    CHECK(first.Value().rawBytes == scene.data.Size());
    auto bytes = fresh.Read(second.Value());
    CHECK(bytes && bytes.Value().Size() == scene.pixels.Size());
    auto fileId = fresh.FileBulkId(first.Value());
    CHECK(fileId && fileId.Value() == 0);
    CHECK(!fresh.IsAttached());
    // 저장하지 않은 bulk가 있는 저장소는 다시 Attach할 수 없다(새 패키지는 저장 뒤 Rebind로
    // 잇는다).
    CHECK(fresh
              .Attach(ScenePath, attached.bulk.fingerprint, attached.bulk.asset,
                      attached.bulk.bulkOffset, attached.bulk.entries.View())
              .Error() == ErrorCode::InvalidArgument);
    auto copied = fresh.CopyFrom(attached.store, RefOf(attached.bulk.entries[0]));
    REQUIRE(copied);
    CHECK(copied.Value().bulkId == (UnsavedBulkIdBit | 3u));
    CHECK(copied.Value().SameContent(RefOf(attached.bulk.entries[0])));
    BulkDataRef missing = RefOf(attached.bulk.entries[0]);
    missing.bulkId = 99;
    CHECK(fresh.CopyFrom(attached.store, missing).Error() == ErrorCode::NotFound);
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        FilePackageBulkStore store(failing, attached.cache);
        failing.FailOnAttempt(attempt);
        auto added = store.AddUnsaved(Copy(env.allocator, scene.data.View()));
        auto copy = added ? store.CopyFrom(attached.store, RefOf(attached.bulk.entries[1]))
                          : Result<BulkDataRef>::Failure(added.Error());
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!failed) {
            REQUIRE(copy);
            break;
        }

        CHECK(copy.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures > 0);
}

// 저장하지 않은 bulk 떼기(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.9절 8): RemoveUnsaved는
// 저장하지 않은 ref를 표에서 빼고(Read NotFound, 다시 떼기 NotFound) 그 id를 다시 주지 않는다. 파일
// entry는 NotFound, 내용이 다른 ref는 TypeMismatch, 빈 ref는 InvalidArgument이고 저장소를 바꾸지
// 않는다.
TEST(FilePackageBulkStore_RemoveUnsaved) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2505));
    AttachedStore attached(env, scene.zstd.View());
    REQUIRE(attached.ready);
    FilePackageBulkStore& store = attached.store;
    const usize fileCount = store.Count();
    auto added = store.AddUnsaved(Copy(env.allocator, scene.data.View()));
    REQUIRE(added);
    CHECK(store.Count() == fileCount + 1);

    CHECK(store.RemoveUnsaved(RefOf(attached.bulk.entries[0])).Error() == ErrorCode::NotFound);
    BulkDataRef wrong = added.Value();
    wrong.rawBytes += 1;
    CHECK(store.RemoveUnsaved(wrong).Error() == ErrorCode::TypeMismatch);
    CHECK(store.RemoveUnsaved(BulkDataRef{}).Error() == ErrorCode::InvalidArgument);
    CHECK(store.Count() == fileCount + 1);

    REQUIRE(store.RemoveUnsaved(added.Value()));
    CHECK(store.Count() == fileCount);
    CHECK(store.Read(added.Value()).Error() == ErrorCode::NotFound);
    CHECK(store.RemoveUnsaved(added.Value()).Error() == ErrorCode::NotFound);
    // 파일 entry는 그대로 읽힌다.
    auto bytes = store.Read(RefOf(attached.bulk.entries[0]));
    CHECK(bytes && bytes.Value().Size() == attached.bulk.entries[0].rawBytes);
    auto next = store.AddUnsaved(Copy(env.allocator, scene.pixels.View()));
    REQUIRE(next);
    CHECK(next.Value().bulkId != added.Value().bulkId);
}

// 저장 뒤 다시 잇기(5.5절 7, 7.1절 15): 저장소를 bulk source로 새 파일을 쓰고 재매핑 표로
// Rebind하면 옛 ref(파일 id·저장하지 않은 id 모두)가 새 파일 entry를 읽고(FileBulkId가 새 id), 저장
// 결과에 없는 id는 표에서 빠지지만(NotFound) 이미 준 span은 유효하다. 잘못된 표(없는 옛 id·0·범위
// 밖 새 id· 내용 다른 entry)와 빈 경로는 InvalidArgument이고 저장소를 바꾸지 않는다. 할당 실패도
// 바꾸지 않는다.
TEST(FilePackageBulkStore_RebindAfterSave) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2505));
    AttachedStore attached(env, scene.zstd.View());
    REQUIRE(attached.ready);
    FilePackageBulkStore& store = attached.store;
    ObjectRegistry& registry = *env.source;
    TestAsset* asset = Pointer<TestAsset>(registry, scene.asset);
    REQUIRE(asset != nullptr);
    // 객체 필드를 저장소 id로: pixels는 파일 1, source는 새 저장하지 않은 bulk(파일 2는 빠진다),
    // Part data는 파일 3.
    const BulkDataRef oldSource = RefOf(attached.bulk.entries[1]);
    auto oldSpan = store.Read(oldSource);
    REQUIRE(oldSpan);
    Array<uint8> replacement(env.allocator);
    FillIncompressible(replacement, 80, 77);
    auto unsaved = store.AddUnsaved(Copy(env.allocator, replacement.View()));
    REQUIRE(unsaved);
    asset->pixels = RefOf(attached.bulk.entries[0]);
    asset->source = unsaved.Value();
    auto part = registry.FindChild(registry.OwnerAccess(), scene.asset, "Part");
    REQUIRE(part);
    Pointer<TestPart>(registry, part.Value())->data = BulkDataRef{};
    PackageWriteOptions options = EditorOptions();
    options.bulkSource = &store;
    options.bulkCodec = BulkCodec::Zstd;
    MemoryPackageSink sink(env.allocator);
    auto written = WritePackage(env.allocator, registry, registry.OwnerAccess(),
                                scene.package.Handle(), options, sink);
    REQUIRE(written);
    const Array<uint8> saved = sink.Take();
    REQUIRE(attached.files.Set("Content/Saved.rasset", saved.View()));
    FileBulk newBulk(env.allocator);
    REQUIRE(ReadFileBulk(env.allocator, saved.View(), newBulk));
    // 잘못된 표들.
    REQUIRE(written.Value().bulkRemap.Size() == 2);
    const BulkRemapEntry good[] = {written.Value().bulkRemap[0], written.Value().bulkRemap[1]};
    BulkRemapEntry missingOld[] = {{12345, 1}};
    BulkRemapEntry zeroNew[] = {{good[0].oldId, 0}};
    BulkRemapEntry outOfRange[] = {{good[0].oldId, 9}};
    BulkRemapEntry crossed[] = {{good[0].oldId, good[1].newId}};
    Span<const BulkRemapEntry> bad[] = {missingOld, zeroNew, outOfRange, crossed};
    for (Span<const BulkRemapEntry> remap : bad) {
        CHECK(store
                  .Rebind("Content/Saved.rasset", newBulk.fingerprint, newBulk.bulkOffset,
                          newBulk.entries.View(), remap)
                  .Error() == ErrorCode::InvalidArgument);
    }

    CHECK(store.Rebind("", newBulk.fingerprint, newBulk.bulkOffset, newBulk.entries.View(), good)
              .Error() == ErrorCode::InvalidArgument);
    // 손으로 만든 entry 표: id가 자리와 다름·크기 다름·SHA-256 다름.
    for (uint32 variant = 0; variant < 3; ++variant) {
        Array<PackageBulkEntry> crafted(env.allocator);
        REQUIRE(crafted.TryAppend(newBulk.entries.View()));
        const usize at = good[0].newId - 1;
        if (variant == 0) {
            crafted[at].bulkId += 5;
        } else if (variant == 1) {
            crafted[at].rawBytes += 1;
        } else {
            crafted[at].hash.bytes[0] = static_cast<uint8>(crafted[at].hash.bytes[0] ^ 1);
        }

        CHECK(store
                  .Rebind("Content/Saved.rasset", newBulk.fingerprint, newBulk.bulkOffset,
                          crafted.View(), good)
                  .Error() == ErrorCode::InvalidArgument);
    }
    auto stillOld = store.FileBulkId(oldSource);
    CHECK(stillOld && stillOld.Value() == 2);
    // 할당 실패는 바꾸지 않는다.
    test::NFailAllocator failing(env.allocator);
    {
        FilePackageBulkStore probe(failing, attached.cache);
        REQUIRE(probe.Attach(ScenePath, attached.bulk.fingerprint, attached.bulk.asset,
                             attached.bulk.bulkOffset, attached.bulk.entries.View()));
        const BulkRemapEntry identity[] = {{1, 1}, {2, 2}, {3, 3}};
        uint32 failures = 0;
        for (uint64 attempt = 1;; ++attempt) {
            failing.FailOnAttempt(attempt);
            auto rebound =
                probe.Rebind(ScenePath, attached.bulk.fingerprint, attached.bulk.bulkOffset,
                             attached.bulk.entries.View(), identity);
            const bool failed = failing.Attempts() >= attempt;
            failing.DisableFailure();
            if (!failed) {
                CHECK(rebound);
                break;
            }

            CHECK(rebound.Error() == ErrorCode::OutOfMemory);
            CHECK(probe.Count() == 3);
            ++failures;
        }

        CHECK(failures > 0);
    }

    REQUIRE(store.Rebind("Content/Saved.rasset", newBulk.fingerprint, newBulk.bulkOffset,
                         newBulk.entries.View(), good));
    CHECK(store.Count() == 2);
    const BulkDataRef refs[] = {asset->pixels, asset->source};
    for (const BulkDataRef& ref : refs) {
        auto bytes = store.Read(ref);
        REQUIRE(bytes);
        auto fileId = store.FileBulkId(ref);
        REQUIRE(fileId);
        CHECK(fileId.Value() >= 1 && fileId.Value() <= 2);
        CHECK(newBulk.entries[fileId.Value() - 1].hash == ref.hash);
    }

    CHECK(store.Read(oldSource).Error() == ErrorCode::NotFound);
    CHECK(store.Read(RefOf(attached.bulk.entries[2])).Error() == ErrorCode::NotFound);
    // 읽지 않은 채 빠진 entry(Part data)는 Detach가 건너뛴다.
    REQUIRE(store.Detach());
    CHECK(!store.IsAttached());
    CHECK(oldSpan.Value().Size() == scene.data.Size() &&
          memcmp(oldSpan.Value().Data(), scene.data.Data(), scene.data.Size()) == 0);
    // 파일에 이은 적 없는 저장소(새 패키지 — 저장하지 않은 bulk만)도 저장 뒤 Rebind로 잇는다.
    {
        FilePackageBulkStore newOnly(env.allocator, attached.cache);
        auto first = newOnly.AddUnsaved(Copy(env.allocator, replacement.View()));
        REQUIRE(first);
        const BulkRemapEntry remap[] = {{first.Value().bulkId, good[1].newId}};
        REQUIRE(newOnly.Rebind("Content/Saved.rasset", newBulk.fingerprint, newBulk.bulkOffset,
                               newBulk.entries.View(), remap));
        CHECK(newOnly.IsAttached());
        auto fileId = newOnly.FileBulkId(first.Value());
        CHECK(fileId && fileId.Value() == good[1].newId);
    }

    // 새 파일만 남아도 아직 읽지 않은 entry를 새 파일에서 읽는다.
    REQUIRE(attached.files.Delete(ScenePath.Data(), ScenePath.ByteCount()));
    FilePackageBulkStore reread(env.allocator, attached.cache);
    REQUIRE(reread.Attach("Content/Saved.rasset", newBulk.fingerprint, newBulk.asset,
                          newBulk.bulkOffset, newBulk.entries.View()));
    CHECK(reread.Read(RefOf(newBulk.entries[0])));
}

namespace {

// bulk source를 감싸 ReadBulk 호출을 세고, 원하면 저장 byte 한 byte를 뒤집는다(CRC 손상).
class CountingBulkSource final : public PackageBulkSource {
public:
    CountingBulkSource(Allocator& allocator, FilePackageBulkStore& store) noexcept
        : store_(&store), copy_(allocator) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        ++rawReads;
        return store_->ReadBulk(ref);
    }

    Result<PackageStoredBulk> ReadStoredBulk(const BulkDataRef& ref) noexcept override {
        auto stored = store_->ReadStoredBulk(ref);
        if (!stored || !corrupt) {
            return stored;
        }

        copy_.Clear();
        if (!copy_.TryAppend(stored.Value().stored)) {
            return Result<PackageStoredBulk>::Failure(ErrorCode::OutOfMemory);
        }

        copy_[0] = static_cast<uint8>(copy_[0] ^ 1);
        PackageStoredBulk changed = stored.Value();
        changed.stored = copy_.View();
        return Result<PackageStoredBulk>::Success(changed);
    }

    usize rawReads = 0;
    bool corrupt = false;

private:
    FilePackageBulkStore* store_;
    Array<uint8> copy_;
};

} // namespace

// 저장 byte 재사용(Docs/Design/AssetSystem 12.12절): 파일 entry는 ReadStoredBulk가 저장 byte·codec·
// crc를 준다(저장하지 않은 bulk·없는 id는 NotFound). 같은 codec(Zstd)으로 다시 쓰면 raw를 읽지 않고
// 저장 byte·crc를 그대로 옮기고(새 파일 entry의 stored byte = 옛 것), 다른 codec(None)이면 raw를
// 읽어 부호화한다. 저장 byte의 CRC가 틀리면 재사용하지 않고 raw(hash 검증)를 읽어 다시 부호화한다
// (Warning 로그 — 틀린 byte를 옮기지 않으므로 세탁되지 않고, 결과가 캐시 상태에 기대지 않는다).
// 기본 구현(MemoryBulkSource 등)은 NotFound다.
TEST(FilePackageBulkStore_StoredReuse) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2510));
    AttachedStore attached(env, scene.zstd.View());
    REQUIRE(attached.ready);
    FilePackageBulkStore& store = attached.store;
    const PackageBulkEntry& first = attached.bulk.entries[0];
    auto stored = store.ReadStoredBulk(RefOf(first));
    REQUIRE(stored);
    CHECK(stored.Value().codec == BulkCodec::Zstd && stored.Value().crc32 == first.crc32 &&
          stored.Value().stored.Size() == first.storedBytes &&
          stored.Value().rawBytes == first.rawBytes && stored.Value().hash == first.hash);
    BulkDataRef missing = RefOf(first);
    missing.bulkId = 9;
    CHECK(store.ReadStoredBulk(missing).Error() == ErrorCode::NotFound);
    Array<uint8> raw(env.allocator);
    FillIncompressible(raw, 16, 3);
    auto unsaved = store.AddUnsaved(Copy(env.allocator, raw.View()));
    REQUIRE(unsaved);
    CHECK(store.ReadStoredBulk(unsaved.Value()).Error() == ErrorCode::NotFound);
    CHECK(scene.bulk.ReadStoredBulk(RefOf(first)).Error() == ErrorCode::NotFound);

    ObjectRegistry& registry = *env.source;
    TestAsset* asset = Pointer<TestAsset>(registry, scene.asset);
    REQUIRE(asset != nullptr);
    asset->pixels = RefOf(attached.bulk.entries[0]);
    asset->source = RefOf(attached.bulk.entries[1]);
    auto part = registry.FindChild(registry.OwnerAccess(), scene.asset, "Part");
    REQUIRE(part);
    Pointer<TestPart>(registry, part.Value())->data = RefOf(attached.bulk.entries[2]);

    CountingBulkSource counting(env.allocator, store);
    PackageWriteOptions options = EditorOptions();
    options.bulkSource = &counting;
    options.bulkCodec = BulkCodec::Zstd;
    const Array<uint8> reused = Write(env.allocator, registry, scene.package.Handle(), options);
    REQUIRE(!reused.IsEmpty());
    CHECK(counting.rawReads == 0);
    FileBulk reusedBulk(env.allocator);
    REQUIRE(ReadFileBulk(env.allocator, reused.View(), reusedBulk));
    REQUIRE(reusedBulk.entries.Size() == attached.bulk.entries.Size());
    for (usize index = 0; index < reusedBulk.entries.Size(); ++index) {
        const PackageBulkEntry& before = attached.bulk.entries[index];
        const PackageBulkEntry& after = reusedBulk.entries[index];
        CHECK(after.codec == BulkCodec::Zstd && after.crc32 == before.crc32 &&
              after.storedBytes == before.storedBytes && after.hash == before.hash);
        CHECK(memcmp(reused.Data() + reusedBulk.bulkOffset + after.offset,
                     scene.zstd.Data() + attached.bulk.bulkOffset + before.offset,
                     static_cast<usize>(after.storedBytes)) == 0);
    }

    options.bulkCodec = BulkCodec::None;
    const Array<uint8> recoded = Write(env.allocator, registry, scene.package.Handle(), options);
    REQUIRE(!recoded.IsEmpty());
    CHECK(counting.rawReads == attached.bulk.entries.Size());
    CHECK(recoded.Size() == scene.raw.Size());

    counting.corrupt = true;
    counting.rawReads = 0;
    options.bulkCodec = BulkCodec::Zstd;
    const Array<uint8> rewritten = Write(env.allocator, registry, scene.package.Handle(), options);
    REQUIRE(!rewritten.IsEmpty());
    CHECK(counting.rawReads == attached.bulk.entries.Size());
    FileBulk rewrittenBulk(env.allocator);
    REQUIRE(ReadFileBulk(env.allocator, rewritten.View(), rewrittenBulk));
    REQUIRE(rewrittenBulk.entries.Size() == attached.bulk.entries.Size());
    for (usize index = 0; index < rewrittenBulk.entries.Size(); ++index) {
        CHECK(rewrittenBulk.entries[index].codec == BulkCodec::Zstd &&
              rewrittenBulk.entries[index].hash == attached.bulk.entries[index].hash);
    }
}

// Detach(7.1절 6·15): 아직 읽지 않은 entry를 모두 읽어 두고 파일과의 연결을 끊는다 — 뒤에 파일을
// 지워도 읽힌다. 손상 entry가 있으면 그 오류이고 연결은 그대로다. 두 번째 Detach는 무동작이다.
TEST(FilePackageBulkStore_Detach) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2506));
    {
        AttachedStore attached(env, scene.zstd.View());
        REQUIRE(attached.ready);
        REQUIRE(attached.store.Read(RefOf(attached.bulk.entries[0])));
        REQUIRE(attached.store.Detach());
        CHECK(!attached.store.IsAttached() && attached.cache.OpenCount() == 0);
        REQUIRE(attached.files.Delete(ScenePath.Data(), ScenePath.ByteCount()));
        for (const PackageBulkEntry& entry : attached.bulk.entries) {
            CHECK(attached.store.Read(RefOf(entry)));
        }

        CHECK(attached.store.Detach());
    }

    AttachedStore attached(env, scene.raw.View());
    REQUIRE(attached.ready);
    Array<uint8> corrupt = Copy(env.allocator, scene.raw.View());
    const usize at = static_cast<usize>(attached.bulk.bulkOffset + attached.bulk.entries[2].offset);
    corrupt[at] = static_cast<uint8>(corrupt[at] ^ 1);
    REQUIRE(attached.files.Set(ScenePath, corrupt.View()));
    AssetDiagnostic failure;
    CHECK(attached.store.Detach(&failure).Error() == ErrorCode::CorruptData);
    CHECK(failure.code == AssetDiagnosticCode::CorruptPackage && failure.detail == 3);
    CHECK(attached.store.IsAttached());
}

// 저장소 밖에서 읽기(7.1절 15): LocateFile의 자리로 ReadPackageBulkFile이 저장소와 같은 byte를
// 읽는다. 저장소가 사라져도 읽힌다. 메모리에만 있는 bulk·연결을 끊은 저장소는 거짓이고 out을 바꾸지
// 않는다. 저장 byte 손상 CorruptData, 바뀐 파일 StaleHandle, 없는 파일 NotFound다.
TEST(FilePackageBulkStore_LocateFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2519));
    const Array<uint8>* const files[] = {&scene.zstd, &scene.raw};
    for (const Array<uint8>* file : files) {
        MemoryPackageFiles read(env.allocator);
        REQUIRE(read.Set(ScenePath, file->View()));
        const Span<const uint8> expected[] = {scene.pixels.View(), scene.data.View(),
                                              scene.data.View()};
        for (usize index = 0; index < 3; ++index) {
            PackageBulkFile where(env.allocator);
            {
                AttachedStore attached(env, file->View());
                REQUIRE(attached.ready);
                auto located =
                    attached.store.LocateFile(RefOf(attached.bulk.entries[index]), where);
                REQUIRE(located);
                CHECK(located.Value());
                CHECK(attached.files.opens == 0);
            }

            Array<uint8> bytes(env.allocator);
            REQUIRE(ReadPackageBulkFile(env.allocator, read, where, bytes));
            CHECK(bytes.Size() == expected[index].Size() &&
                  memcmp(bytes.Data(), expected[index].Data(), expected[index].Size()) == 0);
        }
    }

    AttachedStore attached(env, scene.zstd.View());
    REQUIRE(attached.ready);
    FilePackageBulkStore& store = attached.store;
    PackageBulkFile where(env.allocator);
    CHECK(store.LocateFile(BulkDataRef{}, where).Error() == ErrorCode::InvalidArgument);
    BulkDataRef wrong = RefOf(attached.bulk.entries[0]);
    wrong.bulkId = 9;
    CHECK(store.LocateFile(wrong, where).Error() == ErrorCode::NotFound);
    wrong.bulkId = 1;
    wrong.rawBytes += 1;
    CHECK(store.LocateFile(wrong, where).Error() == ErrorCode::TypeMismatch);
    auto unsaved = store.AddUnsaved(Copy(env.allocator, scene.data.View()));
    REQUIRE(unsaved);
    auto inMemory = store.LocateFile(unsaved.Value(), where);
    REQUIRE(inMemory);
    CHECK(!inMemory.Value() && where.path.IsEmpty());

    REQUIRE(store.LocateFile(RefOf(attached.bulk.entries[0]), where));
    Array<uint8> bytes(env.allocator);
    Array<uint8> corrupt = Copy(env.allocator, scene.zstd.View());
    const usize at = static_cast<usize>(where.offset);
    corrupt[at] = static_cast<uint8>(corrupt[at] ^ 1);
    REQUIRE(attached.files.Set(ScenePath, corrupt.View()));
    CHECK(ReadPackageBulkFile(env.allocator, attached.files, where, bytes).Error() ==
          ErrorCode::CorruptData);
    REQUIRE(attached.files.Set(ScenePath, scene.raw.View()));
    CHECK(ReadPackageBulkFile(env.allocator, attached.files, where, bytes).Error() ==
          ErrorCode::StaleHandle);
    REQUIRE(attached.files.Delete(ScenePath.Data(), ScenePath.ByteCount()));
    CHECK(ReadPackageBulkFile(env.allocator, attached.files, where, bytes).Error() ==
          ErrorCode::NotFound);

    // 모두 메모리로 읽고 연결을 끊은 저장소다.
    REQUIRE(attached.files.Set(ScenePath, scene.zstd.View()));
    REQUIRE(store.Detach());
    auto detached = store.LocateFile(RefOf(attached.bulk.entries[0]), where);
    REQUIRE(detached);
    CHECK(!detached.Value());
}

// 떼어 낸 bulk(7.1절 15): 파일에 있던 것도 메모리에만 있던 것도 저장소가 사라진 뒤에 같은 byte를
// 준다. 쥔 것이 없으면 NotFound, 실패한 Take는 앞에 쥔 것도 놓는다.
TEST(DetachedBulk_ReadsWithoutTheStore) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2519));
    MemoryPackageFiles files(env.allocator);
    REQUIRE(files.Set(ScenePath, scene.zstd.View()));
    DetachedBulk saved(env.allocator);
    DetachedBulk unsaved(env.allocator);
    DetachedBulk failed(env.allocator);
    Array<uint8> scratch(env.allocator);
    CHECK(saved.Read(files, scratch).Error() == ErrorCode::NotFound);
    {
        AttachedStore attached(env, scene.zstd.View());
        REQUIRE(attached.ready);
        REQUIRE(saved.Take(attached.store, RefOf(attached.bulk.entries[0])));
        CHECK(attached.files.opens == 0);
        auto added = attached.store.AddUnsaved(Copy(env.allocator, scene.data.View()));
        REQUIRE(added && unsaved.Take(attached.store, added.Value()));
        REQUIRE(failed.Take(attached.store, added.Value()));
        CHECK(failed.Take(attached.store, BulkDataRef{}).Error() == ErrorCode::InvalidArgument);
    }

    const auto fromFile = saved.Read(files, scratch);
    REQUIRE(fromFile);
    CHECK(fromFile.Value().Size() == scene.pixels.Size() &&
          memcmp(fromFile.Value().Data(), scene.pixels.Data(), scene.pixels.Size()) == 0);
    const auto fromMemory = unsaved.Read(files, scratch);
    REQUIRE(fromMemory);
    CHECK(fromMemory.Value().Size() == scene.data.Size() &&
          memcmp(fromMemory.Value().Data(), scene.data.Data(), scene.data.Size()) == 0);
    CHECK(failed.Read(files, scratch).Error() == ErrorCode::NotFound);

    // 그 사이 바뀐 파일이다.
    REQUIRE(files.Set(ScenePath, scene.raw.View()));
    CHECK(saved.Read(files, scratch).Error() == ErrorCode::StaleHandle);
}

// Package에 잇기(7.1절 15): 새 패키지에 저장소를 이으면 BulkBytes가 저장소에 묻는다(진단 포함).
// null 저장소·이미 저장소가 있는 패키지·로드한 bulk가 있는 패키지는 InvalidArgument이고 저장소는
// 호출자에게 남는다.
TEST(Package_AttachBulkStore) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2507));
    MemoryPackageFiles files(env.allocator);
    PackageFileCache cache(env.allocator, files);
    ObjectRegistry& registry = *env.source;
    auto made = NewPackage(registry, registry.OwnerAccess(), FixedId(2508), PackageKind::Editor);
    REQUIRE(made);
    Package* package = Pointer<Package>(registry, made.Value().Handle());
    REQUIRE(package != nullptr);
    UniquePtr<PackageBulkStore> none;
    CHECK(AttachBulkStore(*package, none).Error() == ErrorCode::InvalidArgument);
    auto store = UniquePtr<FilePackageBulkStore>::TryMake(env.allocator, env.allocator, cache);
    REQUIRE(store);
    auto added = store.Value()->AddUnsaved(Copy(env.allocator, scene.data.View()));
    REQUIRE(added);
    UniquePtr<PackageBulkStore> owned(Move(store.Value()));
    REQUIRE(AttachBulkStore(*package, owned));
    CHECK(owned.Get() == nullptr && package->BulkStore() != nullptr);
    auto bytes = package->BulkBytes(added.Value());
    CHECK(bytes && bytes.Value().Size() == scene.data.Size());
    AssetDiagnostic failure;
    CHECK(package->BulkBytes(BulkDataRef{}, &failure).Error() == ErrorCode::InvalidArgument);
    auto second = UniquePtr<FilePackageBulkStore>::TryMake(env.allocator, env.allocator, cache);
    REQUIRE(second);
    UniquePtr<PackageBulkStore> another(Move(second.Value()));
    CHECK(AttachBulkStore(*package, another).Error() == ErrorCode::InvalidArgument);
    CHECK(another.Get() != nullptr);
    // 로드한 bulk가 있는 패키지(Decode).
    Array<uint8> file = Copy(env.allocator, scene.zstd.View());
    Array<uint8> files2[] = {Move(file)};
    RootRef<Object> roots[1];
    ObjectHandle handles[1];
    REQUIRE(LoadAll(env, *env.target, files2, PackageKind::Editor, nullptr, roots, handles));
    Package* loaded = Pointer<Package>(*env.target, handles[0]);
    REQUIRE(loaded != nullptr && loaded->BulkCount() == 3);
    CHECK(AttachBulkStore(*loaded, another).Error() == ErrorCode::InvalidArgument);
}

// 다시 Attach(A2c1 리뷰 권장): 모든 bulk를 뺀 저장(빈 재매핑) → Detach 뒤 다시 Attach하면 이미 준
// span의 raw는 남는다 — Attach의 모든 할당 실패에서도 그 span이 유효하고 저장소는 비어 있다.
TEST(FilePackageBulkStore_ReattachKeepsSpans) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2509));
    MemoryPackageFiles files(env.allocator);
    REQUIRE(files.Set(ScenePath, scene.zstd.View()));
    FileBulk bulk(env.allocator);
    REQUIRE(ReadFileBulk(env.allocator, scene.zstd.View(), bulk));
    test::NFailAllocator failing(env.allocator);
    PackageFileCache cache(env.allocator, files);
    FilePackageBulkStore store(failing, cache);
    REQUIRE(store.Attach(ScenePath, bulk.fingerprint, bulk.asset, bulk.bulkOffset,
                         bulk.entries.View()));
    auto held = store.Read(RefOf(bulk.entries[0]));
    REQUIRE(held);
    REQUIRE(store.Rebind(ScenePath, bulk.fingerprint, bulk.bulkOffset, bulk.entries.View(), {}));
    CHECK(store.Count() == 0);
    REQUIRE(store.Detach());
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        failing.FailOnAttempt(attempt);
        auto attached = store.Attach(ScenePath, bulk.fingerprint, bulk.asset, bulk.bulkOffset,
                                     bulk.entries.View());
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        CHECK(memcmp(held.Value().Data(), scene.pixels.Data(), scene.pixels.Size()) == 0);
        if (!failed) {
            REQUIRE(attached);
            break;
        }

        CHECK(attached.Error() == ErrorCode::OutOfMemory);
        CHECK(!store.IsAttached() && store.Count() == 0);
        ++failures;
    }

    CHECK(failures > 0);
    auto again = store.Read(RefOf(bulk.entries[0]));
    CHECK(again && again.Value().Size() == scene.pixels.Size());
}

// 핸들 정리(A2c1 리뷰 권장): 저장소가 소멸하면 자기 경로의 캐시 핸들을 닫는다. CloseUnder는 그
// 디렉터리 아래(구성 요소 경계) 핸들만 닫는다.
TEST(PackageFileCache_CloseOnStoreDestructionAndUnder) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2510));
    MemoryPackageFiles files(env.allocator);
    const StringView paths[] = {"Content/A/One.rasset", "Content/A/Sub/Two.rasset",
                                "Content/AB/Three.rasset"};
    for (StringView path : paths) {
        REQUIRE(files.Set(path, scene.zstd.View()));
    }

    FileBulk bulk(env.allocator);
    REQUIRE(ReadFileBulk(env.allocator, scene.zstd.View(), bulk));
    PackageFileCache cache(env.allocator, files);
    {
        FilePackageBulkStore store(env.allocator, cache);
        REQUIRE(store.Attach(paths[0], bulk.fingerprint, bulk.asset, bulk.bulkOffset,
                             bulk.entries.View()));
        REQUIRE(store.Read(RefOf(bulk.entries[0])));
        CHECK(cache.OpenCount() == 1);
    }

    CHECK(cache.OpenCount() == 0);
    for (StringView path : paths) {
        REQUIRE(cache.Acquire(path, bulk.fingerprint));
    }

    cache.CloseUnder("Content/A");
    CHECK(cache.OpenCount() == 1);
    cache.CloseUnder("Content/AB/Three.rasset");
    CHECK(cache.OpenCount() == 1);
    cache.CloseUnder("Other");
    CHECK(cache.OpenCount() == 1);
    cache.CloseUnder("Content");
    CHECK(cache.OpenCount() == 0);
}

// 파일 놓기(AssetSystem 7.1절 30): 놓은 저장소는 뒤에 부서져도 같은 파일을 다시 연 저장소의 핸들을
// 닫지 않는다. 읽어 둔 span은 그대로이고 읽지 않은 bulk는 읽지 못한다.
TEST(FilePackageBulkStore_ReleaseFile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2511));
    MemoryPackageFiles files(env.allocator);
    constexpr StringView path = "Content/Released.rasset";
    REQUIRE(files.Set(path, scene.zstd.View()));
    FileBulk bulk(env.allocator);
    REQUIRE(ReadFileBulk(env.allocator, scene.zstd.View(), bulk));
    REQUIRE(bulk.entries.Size() > 1);
    PackageFileCache cache(env.allocator, files);
    auto closed = UniquePtr<FilePackageBulkStore>::TryMake(env.allocator, env.allocator, cache);
    REQUIRE(closed);
    FilePackageBulkStore& old = *closed.Value();
    REQUIRE(old.Attach(path, bulk.fingerprint, bulk.asset, bulk.bulkOffset, bulk.entries.View()));
    auto kept = old.Read(RefOf(bulk.entries[0]));
    REQUIRE(kept);
    old.ReleaseFile();
    CHECK(cache.OpenCount() == 0);
    CHECK(!old.IsAttached());
    CHECK(!old.Read(RefOf(bulk.entries[1])));
    auto again = old.Read(RefOf(bulk.entries[0]));
    REQUIRE(again);
    CHECK(again.Value().Data() == kept.Value().Data());
    old.ReleaseFile();

    FilePackageBulkStore reopened(env.allocator, cache);
    REQUIRE(
        reopened.Attach(path, bulk.fingerprint, bulk.asset, bulk.bulkOffset, bulk.entries.View()));
    REQUIRE(reopened.Read(RefOf(bulk.entries[0])));
    CHECK(cache.OpenCount() == 1);
    closed.Value().Reset();
    CHECK(cache.OpenCount() == 1);
}

// 손상된 표의 큰 할당(A2c1 리뷰 권장): Zstd entry의 rawBytes가 컨테이너와 다르면(아주 큼) raw를
// 잡기 전에 CorruptPackage다(할당 실패가 아니다).
TEST(FilePackageBulkStore_HugeRawBytesRejectedBeforeAllocation) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2511));
    AttachedStore attached(env, scene.zstd.View());
    REQUIRE(attached.ready);
    Array<PackageBulkEntry> entries(env.allocator);
    REQUIRE(entries.TryAppend(attached.bulk.entries.View()));
    REQUIRE(entries[0].codec == BulkCodec::Zstd);
    entries[0].rawBytes = uint64{1} << 44;
    FilePackageBulkStore store(env.allocator, attached.cache);
    REQUIRE(store.Attach(ScenePath, attached.bulk.fingerprint, attached.bulk.asset,
                         attached.bulk.bulkOffset, entries.View()));
    AssetDiagnostic failure;
    CHECK(store.Read(RefOf(entries[0]), &failure).Error() == ErrorCode::CorruptData);
    CHECK(failure.code == AssetDiagnosticCode::CorruptPackage);
}

// 2단계 다시 잇기(7.1절 15 A2c2b): PrepareRebind는 Rebind와 같은 검사(잘못된 표·빈 경로
// InvalidArgument)를 하고 저장소를 바꾸지 않으며(실패한 plan은 준비되지 않음), 모든 할당 실패도
// 저장소를 바꾸지 않는다. CommitRebind 뒤 옛 ref는 새 파일 entry를 읽고 재매핑에 없는 id(빠진 파일
// entry·저장하지 않은 bulk)는 NotFound이며(이미 준 span은 유효) plan은 준비되지 않은 상태다. 실패한
// 준비 뒤 같은 plan을 다시 준비할 수 있다.
TEST(FilePackageBulkStore_TwoPhaseRebind) {
    AssetEnv env;
    REQUIRE(env.Ready());
    StoreScene scene(env.allocator);
    REQUIRE(MakeStoreScene(env, scene, 2506));
    AttachedStore attached(env, scene.zstd.View());
    REQUIRE(attached.ready);
    FilePackageBulkStore& store = attached.store;
    ObjectRegistry& registry = *env.source;
    TestAsset* asset = Pointer<TestAsset>(registry, scene.asset);
    REQUIRE(asset != nullptr);
    asset->pixels = RefOf(attached.bulk.entries[0]);
    asset->source = RefOf(attached.bulk.entries[1]);
    auto part = registry.FindChild(registry.OwnerAccess(), scene.asset, "Part");
    REQUIRE(part);
    Pointer<TestPart>(registry, part.Value())->data = BulkDataRef{};
    PackageWriteOptions options = EditorOptions();
    options.bulkSource = &store;
    MemoryPackageSink sink(env.allocator);
    auto written = WritePackage(env.allocator, registry, registry.OwnerAccess(),
                                scene.package.Handle(), options, sink);
    REQUIRE(written);
    const Array<uint8> saved = sink.Take();
    REQUIRE(attached.files.Set("Content/Saved.rasset", saved.View()));
    FileBulk newBulk(env.allocator);
    REQUIRE(ReadFileBulk(env.allocator, saved.View(), newBulk));
    const Span<const BulkRemapEntry> remap = written.Value().bulkRemap.View();

    // 잘못된 준비는 저장소를 바꾸지 않고 plan은 준비되지 않는다.
    BulkRebindPlan plan(env.allocator);
    const BulkRemapEntry missing[] = {{12345, 1}};
    CHECK(store
              .PrepareRebind(plan, "Content/Saved.rasset", newBulk.fingerprint, newBulk.bulkOffset,
                             newBulk.entries.View(), missing)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(!plan.IsReady());
    CHECK(store
              .PrepareRebind(plan, "", newBulk.fingerprint, newBulk.bulkOffset,
                             newBulk.entries.View(), remap)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(!plan.IsReady());
    auto before = store.FileBulkId(RefOf(attached.bulk.entries[2]));
    CHECK(before && before.Value() == 3);

    // 준비의 모든 할당 실패도 바꾸지 않는다.
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        BulkRebindPlan probe(failing);
        failing.FailOnAttempt(attempt);
        auto prepared = store.PrepareRebind(probe, "Content/Saved.rasset", newBulk.fingerprint,
                                            newBulk.bulkOffset, newBulk.entries.View(), remap);
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (!failed) {
            CHECK(prepared && probe.IsReady());
            break;
        }

        CHECK(prepared.Error() == ErrorCode::OutOfMemory && !probe.IsReady());
        CHECK(store.Count() == 3);
        ++failures;
    }

    CHECK(failures > 0);

    // 준비 → 확정(그 사이 저장소를 바꾸지 않는다 — 계약). 준비 전에 더한 저장하지 않은 bulk는
    // 재매핑에 없으니 표에서 빠진다(저장 결과에 없는 id와 같다 — 이미 준 span은 유효).
    Array<uint8> extra(env.allocator);
    FillIncompressible(extra, 40, 9);
    auto added = store.AddUnsaved(Copy(env.allocator, extra.View()));
    REQUIRE(added);
    auto addedBytes = store.Read(added.Value());
    REQUIRE(addedBytes);
    REQUIRE(store.PrepareRebind(plan, "Content/Saved.rasset", newBulk.fingerprint,
                                newBulk.bulkOffset, newBulk.entries.View(), remap));
    CHECK(plan.IsReady() && store.Count() == 4);
    store.CommitRebind(plan);
    CHECK(!plan.IsReady());
    CHECK(store.Count() == 2);
    auto pixels = store.Read(asset->pixels);
    REQUIRE(pixels);
    CHECK(pixels.Value().Size() == scene.pixels.Size() &&
          memcmp(pixels.Value().Data(), scene.pixels.Data(), scene.pixels.Size()) == 0);
    CHECK(store.Read(RefOf(attached.bulk.entries[2])).Error() == ErrorCode::NotFound);
    CHECK(store.Read(added.Value()).Error() == ErrorCode::NotFound);
    CHECK(addedBytes.Value().Size() == extra.Size());
    auto fileId = store.FileBulkId(asset->source);
    CHECK(fileId && fileId.Value() >= 1);
}

namespace {

// 저장소에 이은 장면을 되풀이 저장한다: 객체의 pixels·source·Part data ref를 바꾸고 Save하면 새
// 파일을 쓰고 retention으로 다시 잇는다(실행 취소 뒤 저장까지 흉내 — 23장).
struct RetainScene {
    explicit RetainScene(AssetEnv& env) noexcept : env(env), scene(env.allocator) {
    }

    bool Start(uint64 id) noexcept {
        if (!MakeStoreScene(env, scene, id)) {
            return false;
        }

        auto made = UniquePtr<AttachedStore>::TryMake(env.allocator, env, scene.zstd.View());
        if (!made || !made.Value()->ready) {
            return false;
        }

        attached = Move(made.Value());
        auto part = env.source->FindChild(env.source->OwnerAccess(), scene.asset, "Part");
        if (!part) {
            return false;
        }

        partHandle = part.Value();
        for (usize index = 0; index < 3; ++index) {
            refs[index] = RefOf(attached->bulk.entries[index]);
        }

        Use(refs[0], refs[1], refs[2]);
        return true;
    }

    void Use(const BulkDataRef& pixels, const BulkDataRef& source,
             const BulkDataRef& data) noexcept {
        TestAsset* asset = Pointer<TestAsset>(*env.source, scene.asset);
        asset->pixels = pixels;
        asset->source = source;
        Pointer<TestPart>(*env.source, partHandle)->data = data;
    }

    // 지금 참조로 path에 쓰고 plan까지 준비한다(확정은 부르는 쪽).
    bool Prepare(StringView path, BulkRebindPlan& plan, const BulkRetention& retention) noexcept {
        PackageWriteOptions options = EditorOptions();
        options.bulkSource = &attached->store;
        options.bulkCodec = BulkCodec::Zstd;
        MemoryPackageSink sink(env.allocator);
        auto written = WritePackage(env.allocator, *env.source, env.source->OwnerAccess(),
                                    scene.package.Handle(), options, sink);
        if (!written) {
            return false;
        }

        const Array<uint8> saved = sink.Take();
        FileBulk bulk(env.allocator);
        return attached->files.Set(path, saved.View()) &&
               ReadFileBulk(env.allocator, saved.View(), bulk) &&
               attached->store.PrepareRebind(plan, path, bulk.fingerprint, bulk.bulkOffset,
                                             bulk.entries.View(), written.Value().bulkRemap.View(),
                                             &retention);
    }

    bool Save(StringView path, const BulkRetention& retention) noexcept {
        BulkRebindPlan plan(env.allocator);
        if (!Prepare(path, plan, retention)) {
            return false;
        }

        lost = plan.LostCount();
        lostError = plan.LostError();
        attached->store.CommitRebind(plan);
        return true;
    }

    // ref를 읽은 내용이 bytes와 같은지다.
    bool Reads(const BulkDataRef& ref, const Array<uint8>& bytes) noexcept {
        auto read = attached->store.Read(ref);
        return read && read.Value().Size() == bytes.Size() &&
               memcmp(read.Value().Data(), bytes.Data(), bytes.Size()) == 0;
    }

    FilePackageBulkStore& Store() noexcept {
        return attached->store;
    }

    AssetEnv& env;
    StoreScene scene;
    UniquePtr<AttachedStore> attached;
    ObjectHandle partHandle{};
    BulkDataRef refs[3];
    usize lost = 0;
    ErrorCode lostError = ErrorCode::None;
};

} // namespace

// 저장 뒤 실행 취소가 되찾는 bulk(23.3절): 기록이 있으면 저장에 들지 않은 id가 남는다 — 아직 읽지
// 않은 파일 entry는 저장 byte를 쥐고(옛 파일이 없어져도 읽힌다), 이미 푼 것과 저장하지 않은 것은
// 세지 않는다. 되살아난 id는 다음 저장에서 새 파일에 이어지고 쥔 byte를 놓는다. 기록이 없으면
// 지금처럼 빠진다.
TEST(FilePackageBulkStore_RetainForUndo) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RetainScene retained(env);
    REQUIRE(retained.Start(2511));
    FilePackageBulkStore& store = retained.Store();
    const PackageBulkEntry pixelsEntry = retained.attached->bulk.entries[0];
    Array<uint8> extra(env.allocator);
    FillIncompressible(extra, 40, 11);
    auto unsaved = store.AddUnsaved(Copy(env.allocator, extra.View()));
    REQUIRE(unsaved);
    REQUIRE(store.Read(retained.refs[2]));

    // pixels(읽지 않음)·Part data(읽음)·저장하지 않은 것이 빠지는 저장이다.
    retained.Use(BulkDataRef{}, retained.refs[1], BulkDataRef{});
    REQUIRE(retained.Save("Content/One.rasset", {.newest = 5, .oldest = 3}));
    CHECK(retained.lost == 0 && store.Count() == 4);
    CHECK(store.RetainedBytes(0) == pixelsEntry.storedBytes);
    CHECK(store.RetainedBytes(5) == pixelsEntry.storedBytes && store.RetainedBytes(6) == 0);
    CHECK(store.UnloadedCount() == 1);
    REQUIRE(retained.attached->files.Delete(ScenePath.Data(), ScenePath.ByteCount()));
    auto stored = store.ReadStoredBulk(retained.refs[0]);
    REQUIRE(stored);
    CHECK(stored.Value().crc32 == pixelsEntry.crc32 && stored.Value().codec == pixelsEntry.codec &&
          stored.Value().stored.Size() == pixelsEntry.storedBytes);
    CHECK(retained.Reads(retained.refs[0], retained.scene.pixels));
    CHECK(retained.Reads(retained.refs[2], retained.scene.data));
    CHECK(retained.Reads(unsaved.Value(), extra));
    // 파일에서 온 id는 저장하지 않은 bulk처럼 뗄 수 없다.
    CHECK(store.RemoveUnsaved(retained.refs[0]).Error() == ErrorCode::NotFound);

    // 실행 취소로 되살아나면 새 파일에 이어진다.
    retained.Use(retained.refs[0], retained.refs[1], unsaved.Value());
    REQUIRE(retained.Save("Content/Two.rasset", {.newest = 5, .oldest = 3}));
    CHECK(store.RetainedBytes(0) == 0);
    auto fileId = store.FileBulkId(retained.refs[0]);
    CHECK(fileId && fileId.Value() != 0);
    CHECK(retained.Reads(retained.refs[0], retained.scene.pixels));

    // 기록이 없는 저장은 빼기만 한다.
    retained.Use(retained.refs[0], BulkDataRef{}, BulkDataRef{});
    REQUIRE(retained.Save("Content/Three.rasset", {}));
    CHECK(store.Count() == 1 && store.RetainedBytes(0) == 0);
    CHECK(store.Read(retained.refs[1]).Error() == ErrorCode::NotFound);
    CHECK(store.Read(unsaved.Value()).Error() == ErrorCode::NotFound);
}

// 꼬리표(23.2절 3·4): 두 번째 저장은 꼬리표를 그대로 둔다. 가장 오래된 기록이 꼬리표와 같으면 남고
// 더 새것뿐이면 빠진다. 사이에 실행 취소를 적용했으면(applied) 빼지 않고 가장 새 기록으로 새로
// 적는다. 준비한 plan을 버리면 저장소는 그대로다.
TEST(FilePackageBulkStore_RetainTags) {
    AssetEnv env;
    REQUIRE(env.Ready());
    RetainScene retained(env);
    REQUIRE(retained.Start(2512));
    FilePackageBulkStore& store = retained.Store();
    const uint64 storedBytes = retained.attached->bulk.entries[0].storedBytes;
    retained.Use(BulkDataRef{}, retained.refs[1], retained.refs[2]);
    {
        BulkRebindPlan dropped(env.allocator);
        REQUIRE(retained.Prepare("Content/Dropped.rasset", dropped, {.newest = 4, .oldest = 4}));
        CHECK(dropped.IsReady() && dropped.LostCount() == 0);
    }

    CHECK(store.RetainedBytes(0) == 0);
    auto fileId = store.FileBulkId(retained.refs[0]);
    CHECK(fileId && fileId.Value() == 1);

    REQUIRE(retained.Save("Content/One.rasset", {.newest = 4, .oldest = 4}));
    CHECK(store.RetainedBytes(4) == storedBytes);
    // 같은 기록이 아직 있다: 남고 꼬리표는 그대로다(더 새 기록은 이 bulk를 되살리지 못한다).
    REQUIRE(retained.Save("Content/Two.rasset", {.newest = 7, .oldest = 4}));
    CHECK(store.RetainedBytes(4) == storedBytes && store.RetainedBytes(5) == 0);
    // 실행 취소가 되살렸다가 기록 7–9 가운데 하나가 다시 지웠을 수 있다.
    REQUIRE(retained.Save("Content/Three.rasset", {.newest = 9, .oldest = 7, .applied = 1}));
    CHECK(store.RetainedBytes(9) == storedBytes && store.RetainedBytes(10) == 0);
    // 꼬리표 9보다 새 기록뿐이다.
    REQUIRE(retained.Save("Content/Four.rasset", {.newest = 12, .oldest = 10, .applied = 1}));
    CHECK(store.RetainedBytes(0) == 0 && store.Count() == 2);
    CHECK(store.Read(retained.refs[0]).Error() == ErrorCode::NotFound);
}

// 옛 파일이 밖에서 바뀌었거나 손상됐으면 남기지 못한다: 저장은 되고 그 id만 빠지며 plan이 수와
// 오류를 준다. 준비 중 할당 실패는 저장 실패(저장소 그대로)거나 그 id만 잃는다.
TEST(FilePackageBulkStore_RetainFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    {
        RetainScene retained(env);
        REQUIRE(retained.Start(2513));
        // 저장에 드는 bulk는 미리 읽어 둔다(writer는 옛 파일 없이 쓴다).
        REQUIRE(retained.Store().Read(retained.refs[1]) && retained.Store().Read(retained.refs[2]));
        retained.attached->cache.Close(ScenePath);
        REQUIRE(retained.attached->files.Set(ScenePath, retained.scene.raw.View()));
        retained.Use(BulkDataRef{}, retained.refs[1], retained.refs[2]);
        REQUIRE(retained.Save("Content/One.rasset", {.newest = 2, .oldest = 2}));
        CHECK(retained.lost == 1 && retained.lostError == ErrorCode::StaleHandle);
        CHECK(retained.Store().Count() == 2);
        CHECK(retained.Store().Read(retained.refs[0]).Error() == ErrorCode::NotFound);
    }

    RetainScene retained(env);
    REQUIRE(retained.Start(2514));
    retained.Use(BulkDataRef{}, retained.refs[1], retained.refs[2]);
    PackageWriteOptions options = EditorOptions();
    options.bulkSource = &retained.Store();
    options.bulkCodec = BulkCodec::Zstd;
    MemoryPackageSink sink(env.allocator);
    auto written = WritePackage(env.allocator, *env.source, env.source->OwnerAccess(),
                                retained.scene.package.Handle(), options, sink);
    REQUIRE(written);
    const Array<uint8> saved = sink.Take();
    REQUIRE(retained.attached->files.Set("Content/Alloc.rasset", saved.View()));
    FileBulk bulk(env.allocator);
    REQUIRE(ReadFileBulk(env.allocator, saved.View(), bulk));
    const BulkRetention retention{.newest = 2, .oldest = 2};
    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    uint32 losses = 0;
    for (uint64 attempt = 1;; ++attempt) {
        BulkRebindPlan plan(failing);
        failing.FailOnAttempt(attempt);
        auto prepared = retained.Store().PrepareRebind(
            plan, "Content/Alloc.rasset", bulk.fingerprint, bulk.bulkOffset, bulk.entries.View(),
            written.Value().bulkRemap.View(), &retention);
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        CHECK(retained.Store().Count() == 3 && retained.Store().RetainedBytes(0) == 0);
        if (!failed) {
            CHECK(prepared && plan.LostCount() == 0);
            break;
        }

        if (prepared) {
            CHECK(plan.LostCount() == 1 && plan.LostError() == ErrorCode::OutOfMemory);
            ++losses;
        } else {
            CHECK(prepared.Error() == ErrorCode::OutOfMemory && !plan.IsReady());
            ++failures;
        }
    }

    CHECK(failures > 0 && losses > 0);
}

} // namespace bulk_store_tests_file
