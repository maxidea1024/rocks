// 이름이 있는 층(스킨 가중치, morph)을 byte로 쓰고 읽는 시험이다(Docs/Design/DynamicMesh 6.2절).
#include "DynamicMeshRandomEdits.h"
#include "DynamicMeshTestSupport.h"

#include <Base/Endian.h>
#include <DynamicMesh/DynamicMeshBytes.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_named_layer_bytes_tests_file {

using namespace rocks::dynamic_mesh_test;

constexpr usize VersionAt = 4;
constexpr usize CountsAt = 20;
constexpr usize SkinBytes = 48;
constexpr usize MorphBytes = 12;

uint32 WordAt(const Array<uint8>& bytes, usize offset) noexcept {
    return LoadLittleEndian<uint32>(bytes.Data() + offset);
}

// 삼각형 하나에 스킨 층 둘과 morph 하나가 있다.
void BuildNamed(DynamicMesh& mesh) noexcept {
    (void)AddPoint(mesh, 0, 0, 0);
    (void)AddPoint(mesh, 1, 0, 0);
    (void)AddPoint(mesh, 0, 1, 0);
    (void)AddFace(mesh, 0, 1, 2);
    MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.AddSkinLayer("") && attributes.AddSkinLayer("Low"));
    REQUIRE(attributes.AddMorphLayer("Smile"));
    const MeshBoneWeight items[] = {{5, 1}, {258, 3}};
    (void)attributes.SkinLayer(0)->Set(1, MeshBoneWeights::From(items));
    (void)attributes.MorphLayer(0)->Set(2, Vec3(0, 0, 2.5f));
}

// 층 셋의 자리다. 맨 끝에 차례로 온다.
constexpr usize MorphTail = 4 + 5 + 4 + 3 * MorphBytes;
constexpr usize LowTail = MorphTail + 4 + 3 + 4 + 3 * SkinBytes;
constexpr usize DefaultTail = LowTail + 4 + 4 + 3 * SkinBytes;

TEST(DynamicMeshNamedLayerBytes_LayoutIsFixed) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildNamed(mesh);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    CHECK(WordAt(bytes, VersionAt) == 2);
    CHECK(WordAt(bytes, CountsAt) == 2 && WordAt(bytes, CountsAt + 4) == 1);

    const usize first = bytes.Size() - DefaultTail;
    CHECK(WordAt(bytes, first) == 0 && WordAt(bytes, first + 4) == 3);
    const usize weights = first + 8 + SkinBytes;
    CHECK(WordAt(bytes, first + 8) == 0);
    // 본 번호가 아래 16비트, 가중치가 위 16비트다. 큰 가중치가 앞이다.
    CHECK(WordAt(bytes, weights) == (258u | 49151u << 16));
    CHECK(WordAt(bytes, weights + 4) == (5u | 16384u << 16) && WordAt(bytes, weights + 8) == 0);

    const usize low = bytes.Size() - LowTail;
    CHECK(WordAt(bytes, low) == 3 && bytes[low + 4] == 'L' && WordAt(bytes, low + 7) == 3);
    const usize smile = bytes.Size() - MorphTail;
    CHECK(WordAt(bytes, smile) == 5 && bytes[smile + 4] == 'S' && WordAt(bytes, smile + 9) == 3);
    CHECK(WordAt(bytes, bytes.Size() - 4) == 0x4020'0000u);

    DynamicMesh read(allocator);
    REQUIRE(ReadDynamicMesh(bytes.View(), read));
    CHECK(IsSound(read) && IsExactlySame(mesh, read));
}

// 이름이 있는 층이 없으면 앞의 판 그대로 쓴다. 저장한 레벨의 byte가 달라지지 않는다.
TEST(DynamicMeshNamedLayerBytes_OlderVersionWithoutNamedLayers) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildNamed(mesh);
    REQUIRE(mesh.Attributes().RemoveSkinLayer(1) && mesh.Attributes().RemoveSkinLayer(0));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    CHECK(WordAt(bytes, VersionAt) == 2);
    REQUIRE(mesh.Attributes().RemoveMorphLayer(0));
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    CHECK(WordAt(bytes, VersionAt) == 1);
    DynamicMesh read(allocator);
    REQUIRE(ReadDynamicMesh(bytes.View(), read));
    CHECK(read.Attributes().SkinLayerCount() == 0 && IsExactlySame(mesh, read));
}

TEST(DynamicMeshNamedLayerBytes_OtherSpellingsAreRefused) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildNamed(mesh);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    const auto refuses = [&](usize offset, uint32 value) noexcept {
        const uint32 kept = WordAt(bytes, offset);
        StoreLittleEndian<uint32>(bytes.Data() + offset, value);
        DynamicMesh read(allocator);
        const auto result = ReadDynamicMesh(bytes.View(), read);
        StoreLittleEndian<uint32>(bytes.Data() + offset, kept);
        return !result && result.Error() == ErrorCode::CorruptData;
    };
    const usize first = bytes.Size() - DefaultTail;
    const usize weights = first + 8 + SkinBytes;
    CHECK(!refuses(weights, WordAt(bytes, weights)));
    // 합이 다르다. 차례가 다르다. 쓰지 않는 칸에 본 번호가 있다. 같은 본이 두 번이다.
    CHECK(refuses(weights, 258u | 49150u << 16) && refuses(weights + 4, 5u | 50000u << 16));
    CHECK(refuses(weights + 8, 7) && refuses(weights + 4, 258u | 16384u << 16));
    // 값의 수, 이름의 길이, 층의 수다.
    CHECK(refuses(first + 4, 2) && refuses(first, 1) && refuses(first, InvalidMeshId));
    CHECK(refuses(CountsAt, 1) && refuses(CountsAt, 3) && refuses(CountsAt, InvalidMeshId));
    CHECK(refuses(CountsAt + 4, 0) && refuses(CountsAt + 4, InvalidMeshId));
    // 유한하지 않은 morph다.
    CHECK(refuses(bytes.Size() - 4, 0x7FC0'0000u) && refuses(bytes.Size() - 4, 0x7F80'0000u));
    // 이름이 UTF-8이 아니다.
    CHECK(refuses(bytes.Size() - MorphTail + 4, InvalidMeshId));
}

// 같은 이름의 층이 둘이면 거부한다. 대소문자만 달라도 같다.
TEST(DynamicMeshNamedLayerBytes_RepeatedNamesAreRefused) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildNamed(mesh);
    REQUIRE(mesh.Attributes().AddMorphLayer("Smirk"));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    const usize name = bytes.Size() - MorphTail + 4;
    REQUIRE(bytes[name] == 'S' && bytes[name + 4] == 'k');
    bytes[name] = 's';
    DynamicMesh read(allocator);
    REQUIRE(ReadDynamicMesh(bytes.View(), read));
    bytes[name + 3] = 'L';
    bytes[name + 4] = 'e';
    const auto refused = ReadDynamicMesh(bytes.View(), read);
    CHECK(!refused && refused.Error() == ErrorCode::CorruptData);
    CHECK(read.Attributes().FindMorphLayer("smirk") == 1);
}

} // namespace dynamic_mesh_named_layer_bytes_tests_file
