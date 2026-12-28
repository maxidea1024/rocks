// worker가 남기는 파일의 시험(Docs/Design/Ignis 14.10.12절): 단위 파일·결과 파일·진단 파일을 쓰고
// 읽은 값이 같은지, 손상과 다른 조건을 가려내는지 본다.
#include <Core/Memory/SystemAllocator.h>
#include <IgnisCore/Backend/BakeResultFile.h>
#include <IgnisCore/Backend/BakeUnitFile.h>
#include <IgnisCore/Worker/BakeDiagnosticFile.h>
#include <IgnisCore/Worker/BakeWorkerFiles.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>

#include "BakeFileTestScene.h"

namespace rocks::ignis::test::bake_worker_file_tests_file {

namespace {

constexpr uint32 Samples = 3;

// 양면 판(할당 0)의 단위에 정한 값을 쌓은 자료다.
class UnitFixture {
public:
    explicit UnitFixture(Allocator& allocator) noexcept
        : scene_(1, Samples, allocator), data_(allocator) {
        auto units = ListBakeWorkUnits(scene_.Scene(), 0, allocator);
        CHECK(units);
        auto data = MakeBakeUnitData(scene_.Scene(), units.Value()[0], allocator);
        CHECK(data);
        data_ = static_cast<BakeUnitData&&>(data.Value());
        for (usize texel = 0; texel < data_.unit.rect.TexelCount(); ++texel) {
            for (uint32 hemisphere = 0; hemisphere < data_.hemispheres; ++hemisphere) {
                Accumulate(texel, hemisphere);
            }
        }

        data_.overflowRays[1] = 4;
        header_.sceneRevision.bytes[3] = 9;
        header_.backendVersion = 2;
        header_.unit = data_.unit;
        header_.hemispheres = data_.hemispheres;
        header_.targetSamples = Samples;
    }

    BakeUnitData& Data() noexcept {
        return data_;
    }

    const BakeUnitFileHeader& Header() const noexcept {
        return header_;
    }

private:
    void Accumulate(usize texel, uint32 hemisphere) noexcept {
        if (data_.points.PointsOf(static_cast<uint32>(texel)).IsEmpty()) {
            return;
        }

        for (uint32 sample = 0; sample < Samples; ++sample) {
            data_.At(texel, hemisphere).Add(BakePathSample{});
        }
    }

    BakeFileTestScene scene_;
    BakeUnitData data_;
    BakeUnitFileHeader header_;
};

} // namespace

TEST(BakeUnitFile_RoundTripIsExact) {
    SystemAllocator allocator;
    UnitFixture fixture(allocator);
    REQUIRE(fixture.Header().hemispheres == BakeTwoSidedHemispheres);
    Array<uint8> bytes(allocator);
    auto written = WriteBakeUnitFile(fixture.Header(), fixture.Data(), bytes);
    REQUIRE(written);

    auto header = ReadBakeUnitFileHeader(bytes.View());
    REQUIRE(header);
    CHECK(header.Value().FindMismatch(fixture.Header()) == BakeUnitFileField::None);
    auto hash = ReadBakeUnitFileHash(bytes.View());
    REQUIRE(hash);
    CHECK(hash.Value() == written.Value());

    auto file = ReadBakeUnitFile(bytes.View(), allocator);
    REQUIRE(file);
    CHECK(file.Value().hash == written.Value());
    CHECK(file.Value().totals == SumBakeSamples(fixture.Data()));
    CHECK(file.Value().totals.overflowRays == 4);
    REQUIRE(file.Value().texels.Size() == fixture.Data().texels.Size());
    CHECK(platform::MemoryCompare(file.Value().texels.Data(), fixture.Data().texels.Data(),
                                  file.Value().texels.Size() * sizeof(BakeTexelAccumulator)) == 0);

    // 같은 자료는 늘 같은 byte다.
    Array<uint8> again(allocator);
    REQUIRE(WriteBakeUnitFile(fixture.Header(), fixture.Data(), again));
    REQUIRE(again.Size() == bytes.Size());
    CHECK(platform::MemoryCompare(again.Data(), bytes.Data(), bytes.Size()) == 0);
}

TEST(BakeUnitFile_HeaderNamesTheMismatch) {
    BakeUnitFileHeader expected;
    expected.targetSamples = Samples;
    BakeUnitFileHeader other = expected;
    other.sceneRevision.bytes[0] = 1;
    CHECK(other.FindMismatch(expected) == BakeUnitFileField::SceneRevision);
    other = expected;
    other.backend = BakeBackendKind::Gpu;
    CHECK(other.FindMismatch(expected) == BakeUnitFileField::Backend);
    other = expected;
    other.backendVersion = 7;
    CHECK(other.FindMismatch(expected) == BakeUnitFileField::BackendVersion);
    other = expected;
    other.unit.rect.width = 3;
    CHECK(other.FindMismatch(expected) == BakeUnitFileField::Unit);
    other = expected;
    other.hemispheres = BakeTwoSidedHemispheres;
    CHECK(other.FindMismatch(expected) == BakeUnitFileField::Unit);
    other = expected;
    other.targetSamples = Samples + 1;
    CHECK(other.FindMismatch(expected) == BakeUnitFileField::TargetSamples);

    // 나무가 다르면 단위의 벽돌이 달라도 나무를 말한다.
    expected.unit.kind = BakeWorkUnitKind::VolumeBricks;
    expected.unit.brickCount = 4;
    other = expected;
    other.volumeTree.bytes[31] = 1;
    other.unit.brickCount = 5;
    CHECK(other.FindMismatch(expected) == BakeUnitFileField::VolumeTree);
    other.volumeTree = expected.volumeTree;
    CHECK(other.FindMismatch(expected) == BakeUnitFileField::Unit);
    // 종류가 다른 단위는 나무를 견주지 않는다.
    other = BakeUnitFileHeader{};
    expected.volumeTree.bytes[0] = 1;
    CHECK(other.FindMismatch(expected) == BakeUnitFileField::Unit);
}

TEST(BakeUnitFile_EveryDamagedByteIsFound) {
    SystemAllocator allocator;
    UnitFixture fixture(allocator);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBakeUnitFile(fixture.Header(), fixture.Data(), bytes));
    for (usize index = 0; index < bytes.Size(); ++index) {
        bytes[index] ^= 0x10;
        auto read = ReadBakeUnitFile(bytes.View(), allocator);
        // zstd frame에는 뜻이 없는 bit가 있어 읽힐 수 있다. 그때도 내용의 해시는 맞아야 한다.
        const bool isHarmless =
            read && read.Value().totals == SumBakeSamples(fixture.Data()) &&
            read.Value().header.FindMismatch(fixture.Header()) == BakeUnitFileField::None;
        CHECK((!read || isHarmless));
        bytes[index] ^= 0x10;
    }

    for (usize size = 0; size < bytes.Size(); ++size) {
        CHECK(!ReadBakeUnitFile(bytes.View().Slice(0, size), allocator));
    }

    // 다른 형식 판은 손상과 구별한다.
    bytes[sizeof(BakeUnitFileMagic)] = BakeUnitFileFormatVersion + 1;
    CHECK(ReadBakeUnitFile(bytes.View(), allocator).Error() == ErrorCode::Unsupported);
    CHECK(ReadBakeUnitFileHeader(bytes.View()).Error() == ErrorCode::Unsupported);
}

TEST(BakeUnitFile_WriteRejectsUnfinishedData) {
    SystemAllocator allocator;
    UnitFixture fixture(allocator);
    Array<uint8> bytes(allocator);
    BakeUnitFileHeader header = fixture.Header();
    header.targetSamples = Samples + 1;
    CHECK(WriteBakeUnitFile(header, fixture.Data(), bytes).Error() == ErrorCode::InvalidArgument);
    header = fixture.Header();
    header.unit.index = 5;
    CHECK(WriteBakeUnitFile(header, fixture.Data(), bytes).Error() == ErrorCode::InvalidArgument);
    CHECK(bytes.IsEmpty());
}

TEST(BakeResultFile_RoundTripAndDamage) {
    SystemAllocator allocator;
    BakeResultFile result(allocator);
    result.sceneRevision.bytes[1] = 7;
    result.unitCount = 12;
    ContentHash hashes[2];
    hashes[1].bytes[0] = 1;
    result.volume = hashes[1];
    const Span<const ContentHash> all(hashes, 2);
    result.checksum = HashBakeResult(all.Slice(0, 1), all.Slice(1, 1), result.volume);
    result.backend = BakeBackendKind::Gpu;
    result.backendVersion = 41;
    REQUIRE(result.denoiser.TryAssign("firefly 1"));
    const BakeAllocationResult allocation{BakeSampleTotals{100, 3, 8}, 25, 2};
    REQUIRE(result.allocations.TryPushBack(allocation));
    result.volumeSamples = BakeSampleTotals{50, 2, 1};
    Array<uint8> bytes(allocator);
    REQUIRE(WriteBakeResultFile(result, bytes));

    auto read = ReadBakeResultFile(bytes.View(), allocator);
    REQUIRE(read);
    CHECK(read.Value().sceneRevision == result.sceneRevision);
    CHECK(read.Value().unitCount == result.unitCount);
    CHECK(read.Value().checksum == result.checksum);
    REQUIRE(read.Value().allocations.Size() == 1);
    CHECK(read.Value().allocations[0] == allocation);
    CHECK(read.Value().volumeSamples == result.volumeSamples);
    CHECK(read.Value().volume == result.volume);
    CHECK(read.Value().backend == BakeBackendKind::Gpu);
    CHECK(read.Value().backendVersion == 41);
    CHECK(read.Value().denoiser.View() == "firefly 1");

    for (usize index = 0; index < bytes.Size(); ++index) {
        bytes[index] ^= 0x01;
        CHECK(!ReadBakeResultFile(bytes.View(), allocator));
        bytes[index] ^= 0x01;
    }

    // 순서가 바뀌거나 단위와 할당의 경계가 다르면 checksum이 다르다.
    const ContentHash swapped[] = {hashes[1], hashes[0]};
    CHECK(HashBakeResult(Span<const ContentHash>(swapped, 1),
                         Span<const ContentHash>(swapped + 1, 1),
                         result.volume) != result.checksum);
    CHECK(HashBakeResult(all, {}, result.volume) != result.checksum);
    CHECK(HashBakeResult({}, all, result.volume) != result.checksum);
    // 볼륨의 유무와, 할당이 하나 더 있는 것도 구별한다.
    CHECK(HashBakeResult(all.Slice(0, 1), all.Slice(1, 1), {}) != result.checksum);
    const ContentHash more[] = {hashes[1], hashes[1]};
    CHECK(HashBakeResult(all.Slice(0, 1), more, {}) != result.checksum);
    CHECK(HashBakeUnits(Span<const ContentHash>(swapped, 2)) != HashBakeUnits(all));

    // 볼륨이 없어도 왕복한다.
    result.volume.Reset();
    REQUIRE(WriteBakeResultFile(result, bytes));
    read = ReadBakeResultFile(bytes.View(), allocator);
    REQUIRE(read);
    CHECK(!read.Value().volume.HasValue());

    // 신원이 너무 길면 쓰지 않는다.
    char longName[BakeMaxDenoiserIdentityBytes + 1];
    platform::MemorySet(longName, 'x', sizeof(longName));
    REQUIRE(result.denoiser.TryAssign(StringView(longName, sizeof(longName))));
    CHECK(WriteBakeResultFile(result, bytes).Error() == ErrorCode::CapacityExceeded);
}

TEST(BakeDiagnosticFile_RoundTrip) {
    SystemAllocator allocator;
    BakeRunDiagnostic items[2];
    items[0].code = IgnisDiagnosticCode::SamplesDiscarded;
    items[0].severity = IgnisDiagnosticSeverity::Warning;
    items[0].allocation = 3;
    items[0].detail = 5;
    items[0].values[0] = NumericLimits<uint64>::Max();
    items[1].code = IgnisDiagnosticCode::CpuMemoryBudgetExceeded;
    items[1].severity = IgnisDiagnosticSeverity::Error;
    items[1].values[1] = 77;
    auto text = WriteBakeDiagnosticFile(Span<const BakeRunDiagnostic>(items, 2), allocator);
    REQUIRE(text);
    auto read = ReadBakeDiagnosticFile(text.Value().View(), allocator);
    REQUIRE(read);
    REQUIRE(read.Value().Size() == 2);
    CHECK(read.Value()[0] == items[0]);
    CHECK(read.Value()[1] == items[1]);
    CHECK(read.Value()[1].allocation == NoBakeAllocation);
}

TEST(BakeDiagnosticFile_RejectsWrongContent) {
    SystemAllocator allocator;
    const auto errorOf = [&](StringView text) noexcept {
        auto read = ReadBakeDiagnosticFile(text, allocator);
        return read ? ErrorCode::None : read.Error();
    };
    CHECK(errorOf(R"({"format":1,"diagnostics":[]})") == ErrorCode::None);
    CHECK(errorOf(R"({"format":2,"diagnostics":[]})") == ErrorCode::Unsupported);
    const StringView damaged[] = {
        "",
        "[]",
        R"({"format":1})",
        R"({"format":1,"diagnostics":[1]})",
        R"({"format":1,"diagnostics":[{"code":0,"severity":0,"detail":0,"values":[0,0]}]})",
        R"({"format":1,"diagnostics":[{"code":999,"severity":0,"detail":0,"values":[0,0]}]})",
        R"({"format":1,"diagnostics":[{"code":17,"severity":9,"detail":0,"values":[0,0]}]})",
        R"({"format":1,"diagnostics":[{"code":17,"severity":2,"values":[0,0]}]})",
        R"({"format":1,"diagnostics":[{"code":17,"severity":2,"detail":0,"values":[0]}]})",
        R"({"format":1,"diagnostics":[{"code":17,"severity":2,"detail":-1,"values":[0,0]}]})",
    };
    for (const StringView text : damaged) {
        CHECK(errorOf(text) == ErrorCode::CorruptData);
    }
}

TEST(BakeWorkerFiles_UnitNames) {
    SystemAllocator allocator;
    auto name = BakeUnitFileName(0x12ab, allocator);
    REQUIRE(name);
    CHECK(name.Value().View() == "000012ab.rigu");
    const BakeNumberedFileMatch match = MatchBakeUnitFileName(name.Value().View());
    CHECK(match.isMatch);
    CHECK(!match.isTemporary);
    CHECK(match.number == 0x12ab);

    const BakeNumberedFileMatch temporary = MatchBakeUnitFileName("ffffffff.rigu.1234.tmp");
    CHECK(temporary.isMatch);
    CHECK(temporary.isTemporary);
    const StringView others[] = {
        "", "notes.txt", "12ab.rigu", "000012AB.rigu", "000012ab.rigu2", "000012ab.rigu.bak"};
    for (const StringView other : others) {
        CHECK(!MatchBakeUnitFileName(other).isMatch);
    }

    CHECK(IsBakeOutputTemporary("result.rigr.1234.tmp"));
    CHECK(IsBakeOutputTemporary("volume.rigv.1234.tmp"));
    CHECK(IsBakeOutputTemporary("diagnostics.json.1234.tmp"));
    const StringView kept[] = {"result.rigr", "result.rigr.tmp", "result.rigr2.1.tmp",
                               "my.result.rigr.1.tmp", "notes.tmp"};
    for (const StringView keptName : kept) {
        CHECK(!IsBakeOutputTemporary(keptName));
    }
}

} // namespace rocks::ignis::test::bake_worker_file_tests_file
