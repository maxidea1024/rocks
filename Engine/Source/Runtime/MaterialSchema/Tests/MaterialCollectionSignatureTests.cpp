#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialArtifact.h>
#include <MaterialSchema/MaterialArtifactValidation.h>
#include <MaterialSchema/MaterialCollectionEntry.h>
#include <MaterialSchema/MaterialCollectionSignature.h>
#include <TestSupport/Test.h>

// 파라미터 컬렉션 layout의 서명과, 그것을 가진 artifact의 구조 검사다(Docs/Design/MaterialSystem
// 9.9절).
namespace rocks::material {

namespace material_collection_signature_tests_file {

namespace {

constexpr Guid Fog{0x5043563253494700ull, 1};
constexpr Guid Tint{0x5043563253494700ull, 2};

} // namespace

// 셰이더가 읽는 자리를 바꾸는 것은 모두 서명을 바꾼다.
TEST(MaterialCollection_SignatureFollowsThePlaces) {
    const MaterialCollectionEntry entries[] = {{Fog, 0, 1},
                                               {Tint, 1, MaterialCollectionWholeVector}};
    constexpr usize Vectors = 2;
    const ContentHash base = MaterialCollectionSignature(entries, Vectors);
    CHECK(base == MaterialCollectionSignature(entries, Vectors));
    CHECK(!(base == ContentHash{}));
    CHECK(!(base == MaterialCollectionSignature(entries, Vectors + 1)));
    CHECK(!(base ==
            MaterialCollectionSignature(Span<const MaterialCollectionEntry>(entries, 1), Vectors)));

    MaterialCollectionEntry changed[] = {entries[0], entries[1]};
    const auto differs = [&]() noexcept {
        const bool isDifferent = !(MaterialCollectionSignature(changed, Vectors) == base);
        changed[0] = entries[0];
        changed[1] = entries[1];
        return isDifferent;
    };
    changed[0].parameterId = Tint;
    CHECK(differs());
    changed[0].vector = 1;
    CHECK(differs());
    changed[0].component = 2;
    CHECK(differs());
    // 같은 항목의 순서가 바뀌어도 다르다.
    changed[0] = entries[1];
    changed[1] = entries[0];
    CHECK(differs());
}

// 컬렉션마다 서명이 하나씩이고, 셰이더가 묶는 수를 넘지 않는다.
TEST(MaterialCollection_ArtifactKeepsOneLayoutPerCollection) {
    SystemAllocator allocator;
    MaterialArtifact artifact(allocator);
    MaterialArtifactTables tables{};
    tables.collections = MaxMaterialCollections + 1;
    REQUIRE(ValidateMaterialArtifact(artifact, tables));
    REQUIRE(artifact.collections.TryPushBack(0));
    CHECK(ValidateMaterialArtifact(artifact, tables).Error() == ErrorCode::CorruptData);
    REQUIRE(artifact.collectionLayouts.TryPushBack(ContentHash{}));
    CHECK(ValidateMaterialArtifact(artifact, tables));
    while (artifact.collections.Size() < MaxMaterialCollections) {
        REQUIRE(artifact.collections.TryPushBack(1));
        REQUIRE(artifact.collectionLayouts.TryPushBack(ContentHash{}));
    }

    CHECK(ValidateMaterialArtifact(artifact, tables));
    REQUIRE(artifact.collections.TryPushBack(2));
    REQUIRE(artifact.collectionLayouts.TryPushBack(ContentHash{}));
    CHECK(ValidateMaterialArtifact(artifact, tables).Error() == ErrorCode::CorruptData);
}

} // namespace material_collection_signature_tests_file

} // namespace rocks::material
