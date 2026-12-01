#include "ManifestTestSupport.h"

#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageRangeReader.h>
#include <ContentHashing/ContentHasher.h>

// 선택 payload(선택 sidecar) 형식 시험이다(Docs/Design/AssetSystem 21.1 1–5, 21.4 형식·머리·
// 매니페스트·로드): Optional 항목만·Sidecar와 섞임, 세 공간의 정렬, RBSO 머리·종류 바꿔 끼움,
// VerifySidecarFile의 종류, 두 번 쓰면 같은 byte, 쓰기 거부(출력 없음·에디터 패키지), 읽기
// 거부(flag 둘 다·섹션 없음·Optional 없는 섹션), Prepare·DecodePackageBulk가 풀지 않음(slot의 파일
// 종류), Package의 선택 sidecar 정보·Unchecked 상태·BulkBytes Unsupported, 매니페스트 v5 칸(왕복·0
// byte 규칙)과 패키지 대조.
using namespace rocks;
namespace package_optional_tests_file {

using namespace rocks::asset_test;

namespace {

constexpr uint32 OptionalFlag = static_cast<uint32>(BulkEntryFlags::Optional);
constexpr uint32 SidecarFlag = static_cast<uint32>(BulkEntryFlags::Sidecar);
constexpr usize PixelBytes = 5000;
constexpr usize PartBytes = 300;
constexpr uint64 SceneId = 2100;

// 대표 에셋(pixels bulk)과 하위 객체 Body(data bulk) 하나의 패키지다.
struct Scene {
    explicit Scene(Allocator& allocator) noexcept : pixels(allocator), part(allocator) {
    }

    RootRef<Package> package;
    ObjectHandle asset{};
    ObjectHandle body{};
    Array<uint8> pixels;
    Array<uint8> part;
    TestBulkSource bulk;
};

bool BuildScene(ObjectRegistry& registry, Scene& scene, PackageBulkPlacement pixels,
                PackageBulkPlacement part, PackageKind kind = PackageKind::Cooked) noexcept {
    auto package = NewPackage(registry, registry.OwnerAccess(), FixedId(SceneId), kind);
    if (!package) {
        return false;
    }

    scene.package = Move(package.Value());
    scene.asset = Make<TestAsset>(registry, TestAssetType(), scene.package.Handle(), "");
    scene.body = Make<TestPart>(registry, TestPartType(), scene.asset, "Body");
    TestAsset* asset = Pointer<TestAsset>(registry, scene.asset);
    TestPart* body = Pointer<TestPart>(registry, scene.body);
    if (asset == nullptr || body == nullptr) {
        return false;
    }

    FillCompressible(scene.pixels, PixelBytes, 3);
    FillCompressible(scene.part, PartBytes, 9);
    asset->pixels = scene.bulk.Add(4, scene.pixels.View(), pixels);
    body->data = scene.bulk.Add(7, scene.part.View(), part);
    return true;
}

// 패키지·sidecar·선택 sidecar 출력이다.
struct Written {
    explicit Written(Allocator& allocator) noexcept
        : package(allocator), sidecar(allocator), optional(allocator), result(allocator) {
    }

    Array<uint8> package;
    Array<uint8> sidecar;
    Array<uint8> optional;
    PackageWriteResult result;
    ErrorCode error = ErrorCode::None;
};

Written WriteScene(AssetEnv& env, Scene& scene, PackageWriteOptions options,
                   bool withOptional = true) noexcept {
    Written out(env.allocator);
    MemoryPackageSink sink(env.allocator);
    MemoryPackageSink sidecar(env.allocator);
    MemoryPackageSink optional(env.allocator);
    options.bulkSource = &scene.bulk;
    options.sidecar = &sidecar;
    options.optionalSidecar = withOptional ? &optional : nullptr;
    auto written = WritePackage(env.allocator, *env.source, env.source->OwnerAccess(),
                                scene.package.Handle(), options, sink);
    if (!written) {
        out.error = written.Error();
        return out;
    }

    out.result = Move(written.Value());
    out.package = sink.Take();
    out.sidecar = sidecar.Take();
    out.optional = optional.Take();
    return out;
}

Result<PackageContents> Read(AssetEnv& env, Span<const uint8> file) noexcept {
    PackageReadOptions options;
    options.expectedKind = PackageKind::Cooked;
    options.types = &env.types;
    options.engineVersion = TestEngineVersion;
    return ReadPackage(env.allocator, file, options);
}

bool Rejected(AssetEnv& env, const Array<uint8>& file) noexcept {
    if (file.IsEmpty()) {
        return false;
    }

    AssetDiagnostic failure;
    PackageReadOptions options;
    options.expectedKind = PackageKind::Cooked;
    options.types = &env.types;
    options.engineVersion = TestEngineVersion;
    auto read = ReadPackage(env.allocator, file.View(), options, &failure);
    return !read && read.Error() == ErrorCode::CorruptData &&
           failure.code == AssetDiagnosticCode::CorruptPackage;
}

// BulkIndex 항목을 change로 고친 패키지다.
template <class Change>
Array<uint8> WithBulkIndex(AssetEnv& env, const Array<uint8>& file, Change change) noexcept {
    auto contents = Read(env, file.View());
    EditablePackage edit(env.allocator);
    if (!contents || !edit.Parse(file.View())) {
        return Array<uint8>(env.allocator);
    }

    Array<PackageBulkEntry> entries = CopyEntries(env.allocator, contents.Value().bulkEntries);
    change(entries);
    const Array<uint8> index =
        BulkIndexBytes(env.allocator, entries.View(), static_cast<uint32>(entries.Size()), 0);
    if (!edit.Replace(PackageSectionKind::BulkIndex, index.View())) {
        return Array<uint8>(env.allocator);
    }

    return edit.Build();
}

uint64 AlignTo(uint64 value, uint64 alignment) noexcept {
    return (value + alignment - 1) / alignment * alignment;
}

} // namespace

// 섞임(pixels Sidecar·part Optional)과 Optional만(pixels Optional·part 패키지 안): 두 섹션이 따로
// 있고 entry flag·offset(머리 뒤 정렬)·파일 끝 = 섹션 fileBytes, 선택 sidecar 머리 magic RBSO이고
// 쓰기 결과의 크기·SHA-256이 파일·섹션과 같다. 종류를 바꿔 끼운 머리는 CorruptData, 두 번 쓰면 같은
// byte다.
TEST(AssetOptional_LayoutAndHeaders) {
    AssetEnv env;
    REQUIRE(env.Ready());
    for (int variant = 0; variant < 2; ++variant) {
        Scene scene(env.allocator);
        const bool mixed = variant == 0;
        REQUIRE(BuildScene(*env.source, scene,
                           mixed ? PackageBulkPlacement::Sidecar : PackageBulkPlacement::Optional,
                           mixed ? PackageBulkPlacement::Optional : PackageBulkPlacement::Package));
        const PackageWriteOptions options = CookedOptions();
        Written written = WriteScene(env, scene, options);
        REQUIRE(written.error == ErrorCode::None);
        auto contents = Read(env, written.package.View());
        REQUIRE(contents);
        const PackageContents& c = contents.Value();
        CHECK(c.optionalSidecarPresent && c.sidecarPresent == mixed &&
              c.bulkSectionPresent == !mixed);
        REQUIRE(c.bulkEntries.Size() == 2);
        const PackageBulkEntry& optional = c.bulkEntries[mixed ? 1 : 0];
        const uint64 alignment = c.header.bulkAlignment;
        CHECK(optional.flags == OptionalFlag && optional.codec == BulkCodec::None &&
              optional.offset == AlignTo(SidecarHeaderBytes, alignment));
        CHECK(c.optionalSidecar.fileBytes == written.optional.Size() &&
              optional.offset + optional.rawBytes == c.optionalSidecar.fileBytes);
        CHECK(written.result.optionalSidecarBytes == written.optional.Size() &&
              written.result.optionalSidecarSha256 ==
                  ContentHasher::Hash(written.optional.View()) &&
              c.optionalSidecar.sha256 == written.result.optionalSidecarSha256);
        CHECK(written.optional[0] == 'R' && written.optional[1] == 'B' &&
              written.optional[2] == 'S' && written.optional[3] == 'O');
        const SidecarHeaderExpectation optionalHeader =
            ExpectedSidecarHeader(c, SidecarKind::Optional);
        CHECK(optionalHeader.kind == SidecarKind::Optional && optionalHeader.entryCount == 1);
        CHECK(ReadSidecarHeader(written.optional.View().Slice(0, SidecarHeaderBytes),
                                optionalHeader));
        SidecarHeaderExpectation swapped = optionalHeader;
        swapped.kind = SidecarKind::Streaming;
        CHECK(ReadSidecarHeader(written.optional.View().Slice(0, SidecarHeaderBytes), swapped)
                  .Error() == ErrorCode::CorruptData);

        Array<uint8> scratch(env.allocator);
        REQUIRE(scratch.TryResize(1024));
        MemoryPackageRangeReader optionalReader(written.optional.View());
        CHECK(VerifySidecarFile(optionalReader, c, scratch.View(), nullptr, SidecarKind::Optional));
        if (mixed) {
            CHECK(written.sidecar[3] == 'C' &&
                  ExpectedSidecarHeader(c, SidecarKind::Streaming).entryCount == 1);
            MemoryPackageRangeReader sidecarReader(written.sidecar.View());
            CHECK(VerifySidecarFile(sidecarReader, c, scratch.View()));
            // 다른 종류의 파일을 주면 크기·머리가 맞지 않는다.
            MemoryPackageRangeReader wrong(written.sidecar.View());
            CHECK(!VerifySidecarFile(wrong, c, scratch.View(), nullptr, SidecarKind::Optional));
            SidecarHeaderExpectation streaming = ExpectedSidecarHeader(c);
            streaming.kind = SidecarKind::Optional;
            CHECK(ReadSidecarHeader(written.sidecar.View().Slice(0, SidecarHeaderBytes), streaming)
                      .Error() == ErrorCode::CorruptData);
        } else {
            CHECK(written.sidecar.IsEmpty() && written.result.sidecarBytes == 0);
            CHECK(VerifySidecarFile(optionalReader, c, scratch.View()).Error() ==
                  ErrorCode::InvalidArgument);
        }

        Written again = WriteScene(env, scene, options);
        CHECK(SameBytes(again.package.View(), written.package.View()) &&
              SameBytes(again.optional.View(), written.optional.View()));
    }
}

// 쓰기 거부(AS 21.1 3·6): 선택 출력이 없는데 Optional 배치, 에디터 패키지의 Optional은
// InvalidArgument다. 0 byte bulk는 Optional을 골라도 패키지 안이다.
TEST(AssetOptional_WriterRejections) {
    AssetEnv env;
    REQUIRE(env.Ready());
    {
        Scene scene(env.allocator);
        REQUIRE(BuildScene(*env.source, scene, PackageBulkPlacement::Optional,
                           PackageBulkPlacement::Package));
        Written written = WriteScene(env, scene, CookedOptions(), false);
        CHECK(written.error == ErrorCode::InvalidArgument);
    }

    {
        Scene scene(env.allocator);
        REQUIRE(BuildScene(*env.source, scene, PackageBulkPlacement::Optional,
                           PackageBulkPlacement::Package, PackageKind::Editor));
        PackageWriteOptions options;
        options.kind = PackageKind::Editor;
        Written written = WriteScene(env, scene, options);
        CHECK(written.error == ErrorCode::InvalidArgument);
    }

    {
        Scene scene(env.allocator);
        REQUIRE(BuildScene(*env.source, scene, PackageBulkPlacement::Package,
                           PackageBulkPlacement::Package));
        TestAsset* asset = Pointer<TestAsset>(*env.source, scene.asset);
        REQUIRE(asset != nullptr);
        asset->pixels = scene.bulk.Add(5, Span<const uint8>(), PackageBulkPlacement::Optional);
        Written written = WriteScene(env, scene, CookedOptions());
        REQUIRE(written.error == ErrorCode::None);
        auto contents = Read(env, written.package.View());
        REQUIRE(contents);
        CHECK(!contents.Value().optionalSidecarPresent && written.optional.IsEmpty() &&
              contents.Value().bulkEntries[0].flags == 0);
    }
}

// 읽기 거부(AS 21.1 3): 한 entry에 Sidecar·Optional을 함께 켬, Optional entry를 Sidecar로 바꿈(맞는
// 섹션 없음·OptionalSidecar 섹션에 entry 없음), 알 수 없는 flag 비트는 CorruptPackage다.
TEST(AssetOptional_ReaderRejections) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env.allocator);
    REQUIRE(BuildScene(*env.source, scene, PackageBulkPlacement::Sidecar,
                       PackageBulkPlacement::Optional));
    Written written = WriteScene(env, scene, CookedOptions());
    REQUIRE(written.error == ErrorCode::None);
    REQUIRE(Read(env, written.package.View()));
    CHECK(Rejected(env, WithBulkIndex(env, written.package, [](Array<PackageBulkEntry>& e) {
                       e[1].flags = OptionalFlag | SidecarFlag;
                   })));
    CHECK(Rejected(env, WithBulkIndex(env, written.package, [](Array<PackageBulkEntry>& e) {
                       e[1].flags = SidecarFlag;
                   })));
    CHECK(Rejected(env, WithBulkIndex(env, written.package, [](Array<PackageBulkEntry>& e) {
                       e[0].flags = OptionalFlag;
                   })));
    CHECK(Rejected(env, WithBulkIndex(env, written.package,
                                      [](Array<PackageBulkEntry>& e) { e[1].flags = 8; })));
}

// 로드(AS 21.1 5): DecodePackageBulk는 Optional entry를 풀지 않고 예산에도 넣지 않으며 slot의 파일
// 종류가 Optional이다. 로드한 Package는 선택 sidecar 정보(머리 기대값 종류 Optional)와 Unchecked
// 상태(로더 밖 직접 로드)를 갖고 BulkBytes는 Unsupported다.
TEST(AssetOptional_LoadKeepsOutside) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env.allocator);
    REQUIRE(BuildScene(*env.source, scene, PackageBulkPlacement::Optional,
                       PackageBulkPlacement::Package));
    PackageWriteOptions zstd = CookedOptions();
    zstd.bulkCodec = BulkCodec::Zstd;
    Written written = WriteScene(env, scene, zstd);
    REQUIRE(written.error == ErrorCode::None);
    auto contents = Read(env, written.package.View());
    REQUIRE(contents);
    Array<uint8> raw(env.allocator);
    Array<PackageBulkSlot> slots(env.allocator);
    REQUIRE(DecodePackageBulk(contents.Value(), raw, slots, PartBytes));
    REQUIRE(slots.Size() == 2);
    CHECK(slots[0].streamed && slots[0].file == SidecarKind::Optional &&
          slots[0].rawBytes == PixelBytes);
    CHECK(!slots[1].streamed && raw.Size() == PartBytes);

    Array<uint8> files[1] = {Copy(env.allocator, written.package.View())};
    RootRef<Object> roots[1];
    ObjectHandle handles[1];
    REQUIRE(LoadAll(env, *env.target, files, PackageKind::Cooked, nullptr, roots, handles));
    Package* package = Pointer<Package>(*env.target, handles[0]);
    REQUIRE(package != nullptr);
    CHECK(package->Sidecar() == nullptr);
    const PackageSidecarState* optional = package->Sidecar(SidecarKind::Optional);
    REQUIRE(optional != nullptr);
    CHECK(optional->fileBytes == written.optional.Size() &&
          optional->header.kind == SidecarKind::Optional && optional->header.entryCount == 1);
    CHECK(package->OptionalPayload() == OptionalPayloadState::Unchecked);
    auto asset = env.target->FindObject(env.target->OwnerAccess(), handles[0], StringView());
    REQUIRE(asset);
    TestAsset* loaded = Pointer<TestAsset>(*env.target, asset.Value());
    REQUIRE(loaded != nullptr);
    CHECK(package->BulkBytes(loaded->pixels).Error() == ErrorCode::Unsupported);
}

// 매니페스트 v5(AS 21.1 4): 선택 sidecar 칸이 왕복하고, 0 byte인데 SHA가 0이 아니면
// OptionalSidecarSha256 손상이다. 패키지 대조는 섹션 크기·SHA와 매니페스트 칸이 다르면
// OptionalSidecarBytes·OptionalSidecarSha256 칸의 CorruptPackage다.
TEST(AssetOptional_ManifestFields) {
    AssetEnv env;
    REQUIRE(env.Ready());
    Scene scene(env.allocator);
    REQUIRE(BuildScene(*env.source, scene, PackageBulkPlacement::Optional,
                       PackageBulkPlacement::Package));
    Written written = WriteScene(env, scene, CookedOptions());
    REQUIRE(written.error == ErrorCode::None);
    auto contents = Read(env, written.package.View());
    REQUIRE(contents);

    CookedManifest manifest(env.allocator);
    FillManifestHeader(manifest);
    CookedManifestEntry* added = AddEntry(manifest, SceneId, "Optional");
    REQUIRE(added != nullptr);
    CookedManifestEntry& entry = *added;
    entry.packageBytes = written.package.Size();
    entry.optionalSidecarBytes = 1234;
    entry.optionalSidecarSha256 = ContentHasher::Hash(written.optional.View());
    Array<uint8> bytes(env.allocator);
    REQUIRE(WriteCookedManifest(env.allocator, manifest, bytes));
    auto read = ReadCookedManifest(env.allocator, bytes.View());
    REQUIRE(read);
    CHECK(read.Value().entries[0].optionalSidecarBytes == 1234 &&
          read.Value().entries[0].optionalSidecarSha256 == entry.optionalSidecarSha256);
    entry.optionalSidecarBytes = 0;
    AssetDiagnostic failure;
    CHECK(!ValidateCookedManifest(manifest, env.allocator, &failure) &&
          ModelCorruptAt(failure, CookedManifestField::OptionalSidecarSha256, 0));

    // 패키지 대조.
    CookedManifest owner(env.allocator);
    FillManifestHeader(owner);
    CookedManifestEntry* base = AddEntry(owner, SceneId, "Optional");
    REQUIRE(base != nullptr);
    base->packageBytes = written.package.Size();
    base->packageSha256 = ContentHasher::Hash(written.package.View());
    base->bulkRawBytes = PartBytes;
    base->optionalSidecarBytes = written.result.optionalSidecarBytes;
    base->optionalSidecarSha256 = written.result.optionalSidecarSha256;
    REQUIRE(ValidateCookedManifest(owner, env.allocator));
    CHECK(CheckCookedPackage(owner, *base, written.package.View(), contents.Value()));
    auto expect = [&](auto&& change, CookedManifestField field) {
        CookedManifest copy(env.allocator);
        FillManifestHeader(copy);
        CookedManifestEntry* e = AddEntry(copy, SceneId, "Optional");
        if (e == nullptr) {
            return false;
        }

        e->packageBytes = base->packageBytes;
        e->packageSha256 = base->packageSha256;
        e->bulkRawBytes = base->bulkRawBytes;
        e->optionalSidecarBytes = base->optionalSidecarBytes;
        e->optionalSidecarSha256 = base->optionalSidecarSha256;
        change(*e);
        AssetDiagnostic out;
        return CheckCookedPackageContents(copy, *e, contents.Value(), &out).Error() ==
                   ErrorCode::CorruptData &&
               CorruptAt(out, field, CookedManifestNoEntry);
    };
    using F = CookedManifestField;
    CHECK(expect([](CookedManifestEntry& e) { e.optionalSidecarBytes += 1; },
                 F::OptionalSidecarBytes));
    CHECK(expect(
        [](CookedManifestEntry& e) {
            e.optionalSidecarSha256 = ContentHasher::Hash(Span<const uint8>());
        },
        F::OptionalSidecarSha256));
    // 선택 payload는 bulkRawBytes에 들지 않는다.
    CHECK(expect([](CookedManifestEntry& e) { e.bulkRawBytes += PixelBytes; }, F::BulkRawBytes));
}

} // namespace package_optional_tests_file
