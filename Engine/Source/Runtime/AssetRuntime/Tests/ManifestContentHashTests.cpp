#include "AssetTestSupport.h"
#include "ManifestTestSupport.h"

#include <AssetRuntime/CookedManifest.h>
#include <Core/Memory/SystemAllocator.h>
#include <TestSupport/Test.h>

// 매니페스트의 콘텐츠 해시 시험이다(Docs/Design/GameNetworking 6.69·6.70절). 게임 서버와
// 클라이언트가 이 값 하나로 같은 콘텐츠인지 가린다.
namespace rocks::manifest_content_hash_tests_file {

using namespace asset_test;

namespace {

constexpr uint64 LevelId = 20;
constexpr uint64 PrefabId = 30;

// 해시가 있는 항목 둘과 없는 항목 하나다.
struct Sample {
    explicit Sample(Allocator& allocator) noexcept : manifest(allocator) {
        FillManifestHeader(manifest);
        REQUIRE(AddEntry(manifest, 10, "Texture") != nullptr);
        REQUIRE(AddEntry(manifest, LevelId, "Level") != nullptr);
        REQUIRE(AddEntry(manifest, PrefabId, "Prefab") != nullptr);
        manifest.entries[1].contentHash = ManifestDigestOf(1);
        manifest.entries[2].contentHash = ManifestDigestOf(2);
        Seal();
    }

    void Seal() noexcept {
        manifest.contentHash = ComputeCookedContentHash(manifest);
    }

    CookedManifest manifest;
};

bool IsRefused(const CookedManifest& manifest, Allocator& allocator) noexcept {
    AssetDiagnostic failure;
    auto checked = ValidateCookedManifest(manifest, allocator, &failure);
    if (checked || failure.section != static_cast<uint32>(CookedManifestField::TotalContentHash)) {
        return false;
    }

    // 파일로 읽어도 같은 까닭으로 거절한다.
    AssetDiagnostic read;
    const Array<uint8> bytes = EncodeManifest(allocator, manifest);
    auto loaded = ReadCookedManifest(allocator, bytes.View(), &read);
    return !loaded && loaded.Error() == ErrorCode::CorruptData &&
           read.section == static_cast<uint32>(CookedManifestField::TotalContentHash);
}

} // namespace

TEST(ManifestContentHash_SurvivesTheFile) {
    SystemAllocator allocator;
    Sample sample(allocator);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteCookedManifest(allocator, sample.manifest, bytes));
    auto read = ReadCookedManifest(allocator, bytes.View());
    REQUIRE(read);
    CHECK(read.Value().contentHash == sample.manifest.contentHash);
    CHECK(read.Value().entries[0].contentHash == ContentHash{});
    CHECK(read.Value().entries[1].contentHash == ManifestDigestOf(1));
    CHECK(read.Value().entries[2].contentHash == ManifestDigestOf(2));
}

// 레벨이나 prefab 하나가 바뀌거나 더해지거나 빠지면 다르다. 나머지 칸은 넣지 않는다.
TEST(ManifestContentHash_FollowsLevelsAndPrefabs) {
    SystemAllocator allocator;
    Sample base(allocator);
    const ContentHash hash = base.manifest.contentHash;
    const auto differs = [&](auto&& change) noexcept {
        Sample other(allocator);
        change(other.manifest);
        return ComputeCookedContentHash(other.manifest) != hash;
    };
    CHECK(differs(
        [](CookedManifest& value) noexcept { value.entries[2].contentHash.bytes[31] ^= 1; }));
    CHECK(differs([](CookedManifest& value) noexcept { REQUIRE(value.entries.TryPopBack()); }));
    CHECK(differs([](CookedManifest& value) noexcept {
        REQUIRE(AddEntry(value, 40, "Added") != nullptr);
        value.entries[3].contentHash = ManifestDigestOf(3);
    }));
    // 두 에셋이 내용을 맞바꿨다.
    CHECK(differs([](CookedManifest& value) noexcept {
        value.entries[1].contentHash = ManifestDigestOf(2);
        value.entries[2].contentHash = ManifestDigestOf(1);
    }));
    CHECK(!differs([](CookedManifest& value) noexcept {
        value.entries[1].packageHash = ManifestDigestOf(9);
        value.entries[1].packageBytes += 1;
        value.entries[1].cookKey = ManifestDigestOf(9);
        REQUIRE(AddEntry(value, 40, "Sound") != nullptr);
        REQUIRE(value.profileId.TryAssign("WindowsServer"));
    }));
}

// 견줄 것이 없는 콘텐츠도 0과는 다르다. 0은 쿠킹하지 않은 쪽이다.
TEST(ManifestContentHash_EmptyContentStillHasOne) {
    SystemAllocator allocator;
    CookedManifest manifest(allocator);
    FillManifestHeader(manifest);
    CHECK(!(ComputeCookedContentHash(manifest) == ContentHash{}));
    CHECK(ValidateCookedManifest(manifest, allocator));
    manifest.contentHash = ComputeCookedContentHash(manifest);
    CHECK(ValidateCookedManifest(manifest, allocator));
}

// 항목을 옮기다가 해시를 빠뜨리면 두 쪽이 다른 것을 모르게 된다. 읽을 때 드러낸다.
TEST(ManifestContentHash_RefusesAWrongTotal) {
    SystemAllocator allocator;
    Sample sample(allocator);
    CHECK(ValidateCookedManifest(sample.manifest, allocator));
    sample.manifest.entries[1].contentHash = {};
    CHECK(IsRefused(sample.manifest, allocator));
    sample.Seal();
    CHECK(ValidateCookedManifest(sample.manifest, allocator));
    sample.manifest.contentHash.bytes[0] ^= 1;
    CHECK(IsRefused(sample.manifest, allocator));
    sample.manifest.contentHash = {};
    CHECK(IsRefused(sample.manifest, allocator));
}

} // namespace rocks::manifest_content_hash_tests_file
