// 메시를 byte로 쓰고 읽는 시험이다(Docs/Design/DynamicMesh 6.2절).
#include "../Private/DynamicMeshAccess.h"
#include "DynamicMeshRandomEdits.h"
#include "DynamicMeshTestSupport.h"

#include <Base/Endian.h>
#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <DynamicMesh/DynamicMeshBytes.h>
#include <DynamicMesh/MeshChange.h>
#include <Platform/Memory.h>
#include <Platform/PlatformMath.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

using namespace rocks;

namespace dynamic_mesh_bytes_tests_file {

using namespace rocks::dynamic_mesh_test;

using BytesAccess = rocks::detail::DynamicMeshAccess;

constexpr usize HeaderBytes = 20;

ErrorCode ReadError(Span<const uint8> bytes, DynamicMesh& mesh) noexcept {
    const auto read = ReadDynamicMesh(bytes, mesh);
    return read ? ErrorCode::None : read.Error();
}

bool IsSameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
    return left.Size() == right.Size() &&
           platform::MemoryEquals(left.Data(), right.Data(), left.Size());
}

// 쓰고 읽은 메시가 원본과 같고, 다시 쓴 byte도 같은지다.
bool Survives(const DynamicMesh& mesh) noexcept {
    Array<uint8> bytes(mesh.GetAllocator());
    DynamicMesh copy(mesh.GetAllocator());
    const auto written = WriteDynamicMesh(mesh, bytes);
    CHECK(written);
    const ErrorCode error = ReadError(bytes.View(), copy);
    CHECK(error == ErrorCode::None);
    Array<uint8> again(mesh.GetAllocator());
    const auto rewritten = WriteDynamicMesh(copy, again);
    CHECK(rewritten);
    return IsSound(copy) && IsExactlySame(mesh, copy) && IsSameBytes(bytes, again);
}

// 삼각형 하나의 배치를 못 박는다. 이 시험이 바뀌면 저장한 메시를 읽지 못한다. 버전을 올린다.
TEST(DynamicMeshBytes_LayoutIsFixed) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    (void)AddPoint(mesh, 1.5, 0, 0);
    (void)AddPoint(mesh, 0, 10, 0);
    (void)AddPoint(mesh, 0, 0, -10);
    (void)AddFace(mesh, 0, 1, 2);
    MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.SetUvLayerCount(1) && attributes.UvLayer(0)->CreatePerVertex());
    REQUIRE(attributes.UvLayer(0)->SetValue(1, Vec2(0.25f, -2.0f)) == MeshEditStatus::Ok);
    REQUIRE(attributes.EnableMaterialIds() && attributes.SetWeightLayerCount(1));
    REQUIRE(attributes.MaterialIds()->Set(0, 7) == MeshEditStatus::Ok);
    REQUIRE(attributes.WeightLayer(0)->Set(2, 0.5f) == MeshEditStatus::Ok);

    Array<uint8> bytes(allocator);
    REQUIRE(bytes.TryPushBack(uint8{9}) && WriteDynamicMesh(mesh, bytes));
    constexpr usize PositionsAt = HeaderBytes + 3 * 8;
    constexpr usize LinksAt = PositionsAt + 3 * 24;
    constexpr usize EdgesAt = LinksAt + 3 * 12;
    constexpr usize TrianglesAt = EdgesAt + 3 * 32;
    constexpr usize ElementsAt = TrianglesAt + 24;
    constexpr usize UvValuesAt = ElementsAt + 8 + 3 * 8;
    constexpr usize CornersAt = UvValuesAt + 3 * 8;
    constexpr usize MaterialsAt = CornersAt + 12;
    constexpr usize WeightsAt = MaterialsAt + 4 + 4;
    REQUIRE(bytes.Size() == WeightsAt + 4 + 3 * 4);
    const auto word = [&](usize offset) noexcept {
        return LoadLittleEndian<uint32>(bytes.Data() + offset);
    };
    CHECK(bytes[0] == 'R' && bytes[1] == 'D' && bytes[2] == 'M' && bytes[3] == 'H');
    CHECK(word(4) == 1 && bytes[8] == 1 && bytes[9] == 8 && word(12) == 0 && word(16) == 1);
    CHECK(word(20) == 3 && word(24) == 3 && word(28) == 3 && word(36) == 1 && word(40) == 1);
    CHECK(LoadLittleEndian<uint64>(bytes.Data() + PositionsAt) == 0x3FF8'0000'0000'0000ull);
    CHECK(word(LinksAt + 4) == 2 && word(LinksAt + 8) == 1);
    CHECK(word(EdgesAt) == 0 && word(EdgesAt + 4) == 1 && word(EdgesAt + 8) == 0);
    CHECK(word(EdgesAt + 12) == InvalidMeshId);
    for (uint32 corner = 0; corner < 3; ++corner) {
        CHECK(word(TrianglesAt + corner * 4) == corner);
        CHECK(word(TrianglesAt + 12 + corner * 4) == mesh.TriangleEdges(0)[corner]);
        CHECK(word(CornersAt + corner * 4) == corner);
    }

    CHECK(word(ElementsAt) == 3 && word(ElementsAt + 8 + 8) == 1 && word(ElementsAt + 8 + 12) == 1);
    CHECK(word(UvValuesAt + 8) == 0x3E80'0000u && word(UvValuesAt + 12) == 0xC000'0000u);
    CHECK(word(MaterialsAt) == 1 && word(MaterialsAt + 4) == 7);
    CHECK(word(WeightsAt) == 3 && word(WeightsAt + 12) == 0x3F00'0000u);
    CHECK(Survives(mesh));
}

// 스펙의 배치를 쓰는 쪽과 따로 적은 것이다.
class ExpectedBytes {
public:
    explicit ExpectedBytes(Allocator& allocator) noexcept : bytes(allocator) {
    }

    void Byte(uint32 value) noexcept {
        CHECK(bytes.TryPushBack(static_cast<uint8>(value)));
    }

    void Word(uint32 value) noexcept {
        for (uint32 shift = 0; shift < 32; shift += 8) {
            Byte(value >> shift & 0xFF);
        }
    }

    void Float(float value) noexcept {
        Word(platform::BitCast<uint32>(value));
    }

    void Double(double value) noexcept {
        const auto bits = platform::BitCast<uint64>(value);
        Word(static_cast<uint32>(bits));
        Word(static_cast<uint32>(bits >> 32));
    }

    // 끝 번호, 수, 쓰는 번호의 비트다.
    template <typename IsUsed>
    void IdTable(uint32 limit, uint32 count, IsUsed&& isUsed) noexcept {
        Word(limit);
        Word(count);
        for (uint32 first = 0; count != limit && first < limit; first += 8) {
            uint32 mask = 0;
            for (uint32 id = first; id < limit && id < first + 8; ++id) {
                mask |= isUsed(id) ? 1u << (id - first) : 0;
            }

            Byte(mask);
        }
    }

    template <typename Overlay>
    void Layer(const DynamicMesh& mesh, const Overlay& overlay) noexcept {
        IdTable(overlay.ElementIdLimit(), overlay.ElementCount(),
                [&](uint32 id) noexcept { return overlay.IsElement(id); });
        for (const uint32 element : overlay.Elements()) {
            Word(overlay.ElementVertex(element));
            Word(overlay.ElementUseCount(element));
        }

        for (const uint32 element : overlay.Elements()) {
            const float* const values = BytesAccess::Components(overlay, element);
            for (uint32 index = 0; index < BytesAccess::ComponentCount(overlay); ++index) {
                Float(values[index]);
            }
        }

        for (const uint32 triangle : mesh.Triangles()) {
            for (const uint32 element : overlay.TriangleElements(triangle).ids) {
                Word(element);
            }
        }
    }

    Array<uint8> bytes;
};

// 모든 층과 모든 번호 표의 빈 자리를 함께 못 박는다. 쓰기와 읽기를 함께 바꿔도 걸린다.
TEST(DynamicMeshBytes_EveryLayerHasItsPlace) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 2, 2);
    MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.SetUvLayerCount(2) && attributes.EnableNormals());
    REQUIRE(attributes.EnableTangents() && attributes.EnableColors());
    REQUIRE(attributes.EnableMaterialIds() && attributes.SetGroupLayerCount(2));
    REQUIRE(attributes.SetWeightLayerCount(2));
    REQUIRE(attributes.UvLayer(0)->CreatePerVertex() && attributes.UvLayer(1)->CreatePerVertex());
    REQUIRE(attributes.Normals()->CreatePerVertex() && attributes.Tangents()->CreatePerVertex());
    REQUIRE(attributes.Colors()->CreatePerVertex());
    // 층마다 다른 값을 넣어 차례가 바뀌면 드러나게 한다.
    float next = 1.0f;
    for (uint32 slot = 0; slot < BytesAccess::OverlaySlots; ++slot) {
        MeshOverlayBase* const overlay = BytesAccess::OverlayAt(attributes, slot);
        for (uint32 id = 0; overlay != nullptr && id < overlay->ElementIdLimit(); ++id) {
            for (uint32 index = 0; index < BytesAccess::ComponentCount(*overlay); ++index) {
                BytesAccess::Components(*overlay, id)[index] = next;
                next += 1.0f;
            }
        }
    }

    for (const uint32 triangle : mesh.Triangles()) {
        REQUIRE(attributes.MaterialIds()->Set(triangle, 100 + triangle) == MeshEditStatus::Ok);
        REQUIRE(attributes.GroupLayer(0)->Set(triangle, 200 + triangle) == MeshEditStatus::Ok);
        REQUIRE(attributes.GroupLayer(1)->Set(triangle, 300 + triangle) == MeshEditStatus::Ok);
    }

    for (const uint32 vertex : mesh.Vertices()) {
        const auto value = static_cast<float>(vertex);
        REQUIRE(attributes.WeightLayer(0)->Set(vertex, value) == MeshEditStatus::Ok);
        REQUIRE(attributes.WeightLayer(1)->Set(vertex, value + 0.5f) == MeshEditStatus::Ok);
    }

    // 네 번호 표의 가운데에 빈 번호를 만든다.
    REQUIRE(mesh.RemoveTriangle(0) == MeshEditStatus::Ok);
    REQUIRE(mesh.RemoveTriangle(1) == MeshEditStatus::Ok);
    REQUIRE(mesh.VertexCount() < mesh.VertexIdLimit() && mesh.EdgeCount() < mesh.EdgeIdLimit());
    REQUIRE(mesh.TriangleCount() < mesh.TriangleIdLimit());
    REQUIRE(attributes.Colors()->ElementCount() < attributes.Colors()->ElementIdLimit());

    ExpectedBytes expected(allocator);
    expected.Word(0x484D'4452u);
    expected.Word(1);
    expected.Byte(2);
    expected.Byte(0b1111);
    expected.Byte(0);
    expected.Byte(0);
    expected.Word(2);
    expected.Word(2);
    expected.IdTable(mesh.VertexIdLimit(), mesh.VertexCount(),
                     [&](uint32 id) noexcept { return mesh.IsVertex(id); });
    expected.IdTable(mesh.EdgeIdLimit(), mesh.EdgeCount(),
                     [&](uint32 id) noexcept { return mesh.IsEdge(id); });
    expected.IdTable(mesh.TriangleIdLimit(), mesh.TriangleCount(),
                     [&](uint32 id) noexcept { return mesh.IsTriangle(id); });
    for (const uint32 vertex : mesh.Vertices()) {
        const Vec3d& position = mesh.Position(vertex);
        expected.Double(position.x);
        expected.Double(position.y);
        expected.Double(position.z);
    }

    for (const uint32 vertex : mesh.Vertices()) {
        expected.Word(BytesAccess::Vertices(mesh)[vertex].firstEdge);
        expected.Word(mesh.VertexEdgeCount(vertex));
        expected.Word(mesh.VertexTriangleCount(vertex));
    }

    for (const uint32 edge : mesh.Edges()) {
        const auto& item = BytesAccess::Edges(mesh)[edge];
        const uint32 words[] = {item.vertices[0],  item.vertices[1], item.triangles[0],
                                item.triangles[1], item.next[0],     item.next[1],
                                item.previous[0],  item.previous[1]};
        for (const uint32 word : words) {
            expected.Word(word);
        }
    }

    for (const uint32 triangle : mesh.Triangles()) {
        for (const uint32 vertex : mesh.TriangleVertices(triangle).ids) {
            expected.Word(vertex);
        }

        for (const uint32 edge : mesh.TriangleEdges(triangle).ids) {
            expected.Word(edge);
        }
    }

    expected.Layer(mesh, *attributes.UvLayer(0));
    expected.Layer(mesh, *attributes.UvLayer(1));
    expected.Layer(mesh, *attributes.Normals());
    expected.Layer(mesh, *attributes.Tangents());
    expected.Layer(mesh, *attributes.Colors());
    for (const uint32 base : {100u, 200u, 300u}) {
        expected.Word(mesh.TriangleCount());
        for (const uint32 triangle : mesh.Triangles()) {
            expected.Word(base + triangle);
        }
    }

    for (const float add : {0.0f, 0.5f}) {
        expected.Word(mesh.VertexCount());
        for (const uint32 vertex : mesh.Vertices()) {
            expected.Float(static_cast<float>(vertex) + add);
        }
    }

    Array<uint8> bytes(allocator);
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    CHECK(IsSameBytes(bytes, expected.bytes));
    CHECK(Survives(mesh));
}

TEST(DynamicMeshBytes_EmptyMeshesKeepTheirLayers) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    CHECK(Survives(mesh));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    CHECK(bytes.Size() == HeaderBytes + 3 * 8);

    // 요소가 없어도 켠 층, 쓰지 않는 원소는 남는다.
    MeshAttributes& attributes = mesh.Attributes();
    REQUIRE(attributes.EnableNormals() && attributes.EnableTangents() && attributes.EnableColors());
    REQUIRE(attributes.SetGroupLayerCount(3) && attributes.SetWeightLayerCount(2));
    REQUIRE(attributes.SetUvLayerCount(MeshAttributes::MaxUvLayers));
    REQUIRE(attributes.Normals()->AddElement(Vec3(0, 0, 1)));
    CHECK(Survives(mesh));
    REQUIRE(WriteDynamicMesh(mesh, bytes));

    // 읽으면 앞의 메시를 통째로 바꾼다. 앞 메시의 층도 남지 않는다.
    DynamicMesh target(allocator);
    BuildGrid(target, 2, 2);
    REQUIRE(target.Attributes().EnableMaterialIds());
    const uint64 topology = target.TopologyVersion();
    const uint64 shape = target.ShapeVersion();
    const uint64 values = target.AttributeVersion();
    REQUIRE(ReadDynamicMesh(bytes.View(), target));
    CHECK(target.VertexCount() == 0 && target.Attributes().MaterialIds() == nullptr);
    CHECK(target.Attributes().Normals()->ElementCount() == 1);
    CHECK(target.Attributes().GroupLayerCount() == 3 &&
          target.Attributes().WeightLayerCount() == 2);
    CHECK(target.TopologyVersion() > topology && target.ShapeVersion() > shape);
    CHECK(target.AttributeVersion() != values);
}

TEST(DynamicMeshBytes_RandomMeshesSurvive) {
    for (uint64 seed = 1; seed <= 8; ++seed) {
        SystemAllocator allocator;
        RandomStream random(seed);
        DynamicMesh mesh(allocator);
        BuildGrid(mesh, 5, 4);
        FillLayers(mesh);
        for (uint32 round = 0; round < 60; ++round) {
            for (uint32 edit = 0; edit < 5; ++edit) {
                EditRandomly(mesh, random);
            }

            REQUIRE(Survives(mesh));
        }
    }
}

// 번호가 그대로이므로 앞서 만든 변경 기록을 읽은 메시에 적용하고, 되돌린다.
TEST(DynamicMeshBytes_OlderChangesStillApply) {
    SystemAllocator allocator;
    RandomStream random(77);
    DynamicMesh before(allocator);
    BuildGrid(before, 4, 4);
    FillLayers(before);
    REQUIRE(before.RemoveTriangle(3) == MeshEditStatus::Ok);
    REQUIRE(before.RemoveTriangle(20) == MeshEditStatus::Ok);
    DynamicMesh after(allocator);
    REQUIRE(after.CopyFrom(before));
    for (uint32 edit = 0; edit < 40; ++edit) {
        EditRandomly(after, random);
    }

    MeshChange change(allocator);
    REQUIRE(change.Capture(before, after) && !change.IsEmpty());
    Array<uint8> bytes(allocator);
    DynamicMesh mesh(allocator);
    REQUIRE(WriteDynamicMesh(before, bytes) && ReadDynamicMesh(bytes.View(), mesh));
    REQUIRE(change.Apply(mesh));
    CHECK(IsSound(mesh) && IsExactlySame(mesh, after));
    REQUIRE(WriteDynamicMesh(mesh, bytes) && ReadDynamicMesh(bytes.View(), mesh));
    REQUIRE(change.Revert(mesh));
    CHECK(IsSound(mesh) && IsExactlySame(mesh, before));

    // 읽은 메시는 계속 고칠 수 있다.
    for (uint32 edit = 0; edit < 200; ++edit) {
        EditRandomly(mesh, random);
    }

    CHECK(IsSound(mesh));
}

// 끝에 남은 빈 번호와 잡아 둔 용량은 byte에 나타나지 않는다.
TEST(DynamicMeshBytes_SameMeshesGiveSameBytes) {
    SystemAllocator allocator;
    DynamicMesh plain(allocator);
    BuildGrid(plain, 2, 2);
    DynamicMesh trimmed(allocator);
    BuildGrid(trimmed, 2, 2);
    const uint32 extra = AddPoint(trimmed, 9, 9, 9);
    const uint32 face = AddFace(trimmed, 0, extra, 8);
    if (face != InvalidMeshId) {
        REQUIRE(trimmed.RemoveTriangle(face) == MeshEditStatus::Ok);
    }

    REQUIRE(!trimmed.IsVertex(extra) || trimmed.RemoveVertex(extra) == MeshEditStatus::Ok);
    REQUIRE(IsSameMesh(plain, trimmed) && trimmed.VertexIdLimit() > plain.VertexIdLimit());
    Array<uint8> left(allocator);
    Array<uint8> right(allocator);
    REQUIRE(WriteDynamicMesh(plain, left) && WriteDynamicMesh(trimmed, right));
    CHECK(IsSameBytes(left, right));
}

// 어디서 잘라도, 뒤에 하나가 남아도 거부하고 대상은 그대로다.
TEST(DynamicMeshBytes_CutBytesAreRefused) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildTetrahedron(mesh);
    FillLayers(mesh);
    REQUIRE(mesh.RemoveTriangle(1) == MeshEditStatus::Ok);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    DynamicMesh target(allocator);
    BuildGrid(target, 1, 1);
    DynamicMesh kept(allocator);
    REQUIRE(kept.CopyFrom(target));
    const uint64 version = target.ShapeVersion();
    const uint64 topology = target.TopologyVersion();
    const uint64 values = target.AttributeVersion();
    for (usize size = 0; size < bytes.Size(); ++size) {
        CHECK(ReadError(bytes.View().Left(size), target) == ErrorCode::CorruptData);
    }

    REQUIRE(bytes.TryPushBack(uint8{0}));
    CHECK(ReadError(bytes.View(), target) == ErrorCode::CorruptData);
    CHECK(IsExactlySame(target, kept) && target.ShapeVersion() == version);
    CHECK(target.TopologyVersion() == topology && target.AttributeVersion() == values);
}

// 비트 하나가 바뀐 byte는 거부하거나, 값만 다른 온전한 메시가 된다.
TEST(DynamicMeshBytes_FlippedBitsNeverBreakTheMesh) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildTetrahedron(mesh);
    FillLayers(mesh);
    REQUIRE(mesh.RemoveTriangle(1) == MeshEditStatus::Ok);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    uint32 refused = 0;
    uint32 accepted = 0;
    for (usize bit = 0; bit < bytes.Size() * 8; ++bit) {
        const auto flip = static_cast<uint8>(1u << (bit % 8));
        bytes[bit / 8] = static_cast<uint8>(bytes[bit / 8] ^ flip);
        DynamicMesh read(allocator);
        const ErrorCode error = ReadError(bytes.View(), read);
        bytes[bit / 8] = static_cast<uint8>(bytes[bit / 8] ^ flip);
        // 층이나 번호의 수가 커져도 자리를 잡기 전에 걸러야 한다. 걸러지지 않으면 OutOfMemory다.
        const bool isVersion = bit / 8 >= 4 && bit / 8 < 8;
        if (error == ErrorCode::None) {
            ++accepted;
            CHECK(IsSound(read) && read.VertexCount() == mesh.VertexCount());
            CHECK(read.TriangleCount() == mesh.TriangleCount());
        } else {
            ++refused;
            CHECK(error == (isVersion ? ErrorCode::Unsupported : ErrorCode::CorruptData));
        }
    }

    CHECK(refused > 1000 && accepted > 1000);
}

// 정수 하나를 아무 값으로 바꿔도 멈추거나 넘치지 않는다.
TEST(DynamicMeshBytes_RandomWordsNeverBreakTheMesh) {
    SystemAllocator allocator;
    RandomStream random(5);
    DynamicMesh mesh(allocator);
    BuildGrid(mesh, 3, 3);
    FillLayers(mesh);
    REQUIRE(mesh.RemoveTriangle(7) == MeshEditStatus::Ok);
    Array<uint8> bytes(allocator);
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    Array<uint8> broken(allocator);
    for (uint32 attempt = 0; attempt < 20000; ++attempt) {
        broken.Clear();
        REQUIRE(broken.TryAppend(bytes.View()));
        const uint32 words = random.NextUInt32Below(3) + 1;
        for (uint32 word = 0; word < words; ++word) {
            const uint32 count = static_cast<uint32>(bytes.Size() / 4);
            const usize at = usize{random.NextUInt32Below(count)} * 4;
            // 작은 번호가 있는 번호일 가능성이 크다.
            const uint32 value = random.NextBool() ? random.NextUInt32Below(24) : InvalidMeshId;
            StoreLittleEndian<uint32>(broken.Data() + at, value);
        }

        DynamicMesh read(allocator);
        const ErrorCode error = ReadError(broken.View(), read);
        CHECK(error == ErrorCode::None || error == ErrorCode::CorruptData ||
              error == ErrorCode::Unsupported);
        CHECK(error != ErrorCode::None || IsSound(read));
        // 받아들인 byte는 그 메시를 쓴 byte와 같다.
        Array<uint8> again(allocator);
        CHECK(error != ErrorCode::None ||
              (WriteDynamicMesh(read, again) && IsSameBytes(broken, again)));
    }
}

// 한 메시의 byte는 하나뿐이다. 읽어도 메시가 온전하지만 쓰는 쪽이 만들지 않는 표기는 거부한다.
TEST(DynamicMeshBytes_OtherSpellingsAreRefused) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    for (uint32 point = 0; point < 6; ++point) {
        (void)AddPoint(mesh, point, point * point, 0);
    }

    (void)AddFace(mesh, 0, 1, 2);
    // 번호 3과 4는 비고, 마지막 정점 5는 어느 삼각형도 쓰지 않는다.
    REQUIRE(mesh.RemoveVertex(3) == MeshEditStatus::Ok);
    REQUIRE(mesh.RemoveVertex(4) == MeshEditStatus::Ok && mesh.VertexCount() == 4);
    REQUIRE(mesh.Attributes().SetGroupLayerCount(1) && mesh.Attributes().SetWeightLayerCount(1));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    const auto refuses = [&](usize offset, uint8 value) noexcept {
        const uint8 kept = bytes[offset];
        bytes[offset] = value;
        DynamicMesh read(allocator);
        const ErrorCode error = ReadError(bytes.View(), read);
        bytes[offset] = kept;
        return error == ErrorCode::CorruptData;
    };
    // 끝 번호는 마지막으로 쓰는 번호의 다음이다. 크면 끝에 빈 번호가 남고, 작으면 정점을 빠뜨린다.
    REQUIRE(bytes[HeaderBytes] == 6 && bytes[HeaderBytes + 8] == 0b10'0111);
    CHECK(refuses(HeaderBytes, 7) && refuses(HeaderBytes, 8));
    CHECK(refuses(HeaderBytes, 5) && refuses(HeaderBytes, 4) && !refuses(HeaderBytes, 6));

    // 모르는 층과 0이어야 하는 자리다.
    for (uint32 bit = 4; bit < 8; ++bit) {
        CHECK(refuses(9, static_cast<uint8>(1u << bit)));
    }

    CHECK(refuses(10, 1) && refuses(11, 1));

    // 층은 제 값의 수로 시작한다.
    const usize weights = bytes.Size() - 4 * 4 - 4;
    const usize groups = weights - 4 - 4;
    REQUIRE(bytes[weights] == 4 && bytes[groups] == 1);
    CHECK(refuses(weights, 3) && refuses(weights, 5) && refuses(groups, 0) && refuses(groups, 2));
}

// 삼각형 하나와 끝 번호 limit인 정점 표, 가중치 층 weights개의 byte다. 빈 번호가 자리의 대부분이다.
void MakeSparseBytes(DynamicMesh& mesh, uint32 limit, uint32 weights,
                     Array<uint8>& bytes) noexcept {
    (void)AddPoint(mesh, 0, 0, 0);
    (void)AddPoint(mesh, 10, 0, 0);
    (void)AddPoint(mesh, 0, 10, 0);
    (void)AddFace(mesh, 0, 1, 2);
    REQUIRE(BytesAccess::Vertices(mesh).TryEmplaceAt(limit - 1, BytesAccess::Vertex{}));
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    StoreLittleEndian<uint32>(bytes.Data() + 16, weights);
    for (uint32 layer = 0; layer < weights; ++layer) {
        const uint8 values[4 + 4 * 4] = {4};
        REQUIRE(bytes.TryAppend(Span<const uint8>(values)));
    }
}

// 작은 byte가 메모리를 크게 잡지 못한다. 층의 빈 자리는 256 MiB까지다.
TEST(DynamicMeshBytes_EmptySlotsOfLayersAreLimited) {
    constexpr uint32 Limit = 1u << 20;
    // 층 하나의 빈 자리가 4 MiB보다 16 byte 작다. 층 64개까지 들어간다.
    constexpr uint32 MostLayers = 64;
    SystemAllocator system;
    Array<uint8> bytes(system);
    DynamicMesh source(system);
    MakeSparseBytes(source, Limit, MostLayers + 1, bytes);
    test::NFailAllocator counted(system);
    DynamicMesh refused(counted);
    CHECK(ReadError(bytes.View(), refused) == ErrorCode::CorruptData);
    // 요소의 표만 잡고 층은 하나도 만들지 않았다.
    CHECK(counted.Attempts() < MostLayers);

    // 쓰는 쪽도 같은 자리에서 거부하므로, 쓴 것은 늘 읽는다.
    REQUIRE(source.Attributes().SetWeightLayerCount(MostLayers + 1));
    bytes.Clear();
    REQUIRE(bytes.TryPushBack(uint8{42}));
    const auto written = WriteDynamicMesh(source, bytes);
    CHECK(!written && written.Error() == ErrorCode::CapacityExceeded);
    CHECK(bytes.Size() == 1 && bytes[0] == 42);
    REQUIRE(source.Attributes().SetWeightLayerCount(MostLayers));
    REQUIRE(WriteDynamicMesh(source, bytes));
    DynamicMesh read(system);
    CHECK(ReadError(bytes.View(), read) == ErrorCode::None);
    CHECK(read.VertexCount() == 4 && read.Attributes().WeightLayerCount() == MostLayers);

    // 번호를 당기면 다시 쓸 수 있다.
    REQUIRE(source.Attributes().SetWeightLayerCount(MostLayers + 1) && source.Compact());
    CHECK(Survives(source));
}

// 층의 값이 모자란 byte는 층을 만들기 전에 거부한다.
TEST(DynamicMeshBytes_MissingLayerValuesAreFoundFirst) {
    SystemAllocator system;
    DynamicMesh mesh(system);
    BuildGrid(mesh, 20, 20);
    Array<uint8> bytes(system);
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    constexpr uint32 Layers = 1000;
    // 층의 헤더만큼만 있다. 값까지 세지 않으면 층 1000개를 만들고 나서야 모자란 것을 안다.
    for (uint32 layer = 0; layer < Layers; ++layer) {
        REQUIRE(bytes.TryAppendUninitialized(4));
    }

    for (const usize countAt : {usize{12}, usize{16}}) {
        StoreLittleEndian<uint32>(bytes.Data() + countAt, Layers);
        test::NFailAllocator counted(system);
        DynamicMesh read(counted);
        CHECK(ReadError(bytes.View(), read) == ErrorCode::CorruptData);
        CHECK(counted.Attempts() < 100);
        StoreLittleEndian<uint32>(bytes.Data() + countAt, 0);
    }
}

// 메시가 받지 않는 값은 읽을 때도 받지 않는다.
TEST(DynamicMeshBytes_NonFiniteValuesAreRefused) {
    SystemAllocator allocator;
    DynamicMesh mesh(allocator);
    BuildTetrahedron(mesh);
    REQUIRE(mesh.Attributes().EnableNormals() && mesh.Attributes().Normals()->CreatePerVertex());
    REQUIRE(mesh.Attributes().SetWeightLayerCount(1));
    Array<uint8> bytes(allocator);
    REQUIRE(WriteDynamicMesh(mesh, bytes));
    const usize position = HeaderBytes + 3 * 8;
    const usize weight = bytes.Size() - 4;
    const usize normal = weight - 3 * 4 - 4 - 4 * 12 - 4;
    const auto refuses = [&](usize offset, uint32 value) noexcept {
        const uint32 kept = LoadLittleEndian<uint32>(bytes.Data() + offset);
        StoreLittleEndian<uint32>(bytes.Data() + offset, value);
        DynamicMesh read(allocator);
        const ErrorCode error = ReadError(bytes.View(), read);
        StoreLittleEndian<uint32>(bytes.Data() + offset, kept);
        return error == ErrorCode::CorruptData;
    };
    constexpr uint32 QuietNaN = 0x7FC0'0000u;
    constexpr uint32 Infinity = 0xFF80'0000u;
    CHECK(refuses(position + 4, 0x7FF8'0000u) && refuses(position + 4, 0xFFF0'0000u));
    CHECK(refuses(normal, QuietNaN) && refuses(normal, Infinity) && !refuses(normal, 0));
    CHECK(refuses(weight, QuietNaN) && refuses(weight, Infinity) && !refuses(weight, 0x3F80'0000u));
}

// 할당이 몇 번째에서 실패해도 받는 쪽은 그대로다.
TEST(DynamicMeshBytes_OutOfMemoryChangesNothing) {
    SystemAllocator system;
    DynamicMesh mesh(system);
    BuildGrid(mesh, 3, 3);
    FillLayers(mesh);
    REQUIRE(mesh.RemoveTriangle(4) == MeshEditStatus::Ok);
    Array<uint8> source(system);
    REQUIRE(WriteDynamicMesh(mesh, source));

    test::NFailAllocator writeAllocator(system);
    Array<uint8> bytes(writeAllocator);
    REQUIRE(bytes.TryPushBack(uint8{42}));
    writeAllocator.FailOnAttempt(1);
    CHECK(WriteDynamicMesh(mesh, bytes).Error() == ErrorCode::OutOfMemory);
    writeAllocator.DisableFailure();
    CHECK(bytes.Size() == 1 && bytes[0] == 42);

    bool finished = false;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= 200 && !finished; ++attempt) {
        test::NFailAllocator allocator(system);
        DynamicMesh target(allocator);
        BuildTetrahedron(target);
        DynamicMesh kept(system);
        REQUIRE(kept.CopyFrom(target));
        allocator.FailOnAttempt(attempt);
        const ErrorCode error = ReadError(source.View(), target);
        allocator.DisableFailure();
        finished = error == ErrorCode::None;
        failures += finished ? 0 : 1;
        CHECK(finished || error == ErrorCode::OutOfMemory);
        CHECK(IsExactlySame(target, finished ? mesh : kept));
    }

    CHECK(finished && failures > 40);
}

} // namespace dynamic_mesh_bytes_tests_file
