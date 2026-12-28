#include <WorldIntegration/Meshes/SceneMesh.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/VertexPacking.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Platform/Memory.h>

#include "../WorldIntegrationAllocator.h"

// 버퍼 배치다: 위치(Float3), tangent·법선(Short4Snorm 둘), UV(Float2), 색(UByte4Unorm),
// index(UInt32) 구간이 차례로 온다. 모두 4 byte 배수라 구간 시작도 4 byte 정렬이다.
namespace rocks {

namespace {

constexpr uint32 PositionBytes = 12;
constexpr uint32 BasisElementBytes = 8;
constexpr uint32 BasisBytes = BasisElementBytes * 2;
constexpr uint32 TexCoordBytes = 8;
constexpr uint32 ColorBytes = 4;
constexpr uint32 VertexBytes = PositionBytes + BasisBytes + TexCoordBytes + ColorBytes;
constexpr uint32 IndexBytes = 4;
constexpr uint32 TriangleIndices = 3;

static_assert(sizeof(Vec3) == PositionBytes && sizeof(Vec2) == TexCoordBytes &&
              sizeof(Color) == ColorBytes);

Result<void> Invalid() noexcept {
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

void WriteBasis(uint8* out, const Vec3& direction, float sign) noexcept {
    const int16 packed[] = {math::PackSnorm16(direction.x), math::PackSnorm16(direction.y),
                            math::PackSnorm16(direction.z), math::PackSnorm16(sign)};
    static_assert(sizeof(packed) == BasisElementBytes);
    platform::MemoryCopy(out, packed, sizeof(packed));
}

} // namespace

SceneMesh::SceneMesh(ConstructionKey, Allocator& allocator) noexcept
    : bytes_(allocator), sections_(allocator) {
}

Result<SharedPtr<SceneMesh>> SceneMesh::TryCreate(const SceneMeshDesc& desc) noexcept {
    Allocator& allocator = detail::WorldIntegrationAllocator();
    auto made = SharedPtr<SceneMesh>::TryMake(allocator, ConstructionKey(), allocator);
    if (!made) {
        return made;
    }

    if (auto built = made.Value()->Build(desc); !built) {
        return Result<SharedPtr<SceneMesh>>::Failure(built.Error());
    }

    return made;
}

Result<void> SceneMesh::Build(const SceneMeshDesc& desc) noexcept {
    if (desc.vertices.IsEmpty() || desc.indices.IsEmpty() ||
        desc.indices.Size() % TriangleIndices != 0) {
        return Invalid();
    }

    const uint64 total =
        uint64{desc.vertices.Size()} * VertexBytes + uint64{desc.indices.Size()} * IndexBytes;
    if (total > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    for (const uint32 index : desc.indices) {
        if (index >= desc.vertices.Size()) {
            return Invalid();
        }
    }

    if (auto reserved = sections_.TryReserve(math::Max(desc.sections.Size(), usize{1}));
        !reserved) {
        return reserved;
    }

    for (const SceneMeshSection& section : desc.sections) {
        const uint64 count = uint64{section.triangleCount} * TriangleIndices;
        if (count == 0 || uint64{section.firstIndex} + count > desc.indices.Size()) {
            return Invalid();
        }

        (void)sections_.TryPushBack({section.firstIndex, static_cast<uint32>(count)});
    }

    if (desc.sections.IsEmpty()) {
        (void)sections_.TryPushBack({0, static_cast<uint32>(desc.indices.Size())});
    }

    if (auto sized = bytes_.TryResize(static_cast<usize>(total)); !sized) {
        return sized;
    }

    vertexCount_ = static_cast<uint32>(desc.vertices.Size());
    uint8* const data = bytes_.Data();
    uint8* const basis = data + usize{vertexCount_} * PositionBytes;
    uint8* const texCoords = basis + usize{vertexCount_} * BasisBytes;
    uint8* const colors = texCoords + usize{vertexCount_} * TexCoordBytes;
    uint8* const indices = colors + usize{vertexCount_} * ColorBytes;
    Box<double> box = Box<double>::Empty();
    for (usize index = 0; index < vertexCount_; ++index) {
        const SceneMeshVertex& vertex = desc.vertices[index];
        auto tangent = vertex.tangent.TryNormalize();
        auto normal = vertex.normal.TryNormalize();
        if (!vertex.position.IsFinite() || !tangent || !normal || !math::IsFinite(vertex.uv.x) ||
            !math::IsFinite(vertex.uv.y) || !math::IsFinite(vertex.bitangentSign)) {
            return Invalid();
        }

        platform::MemoryCopy(data + index * PositionBytes, &vertex.position, PositionBytes);
        WriteBasis(basis + index * BasisBytes, tangent.Value(), 1.0f);
        WriteBasis(basis + index * BasisBytes + BasisElementBytes, normal.Value(),
                   vertex.bitangentSign < 0.0f ? -1.0f : 1.0f);
        platform::MemoryCopy(texCoords + index * TexCoordBytes, &vertex.uv, TexCoordBytes);
        platform::MemoryCopy(colors + index * ColorBytes, &vertex.color, ColorBytes);
        box = box.ExpandedToInclude(Vec3d(static_cast<double>(vertex.position.x),
                                          static_cast<double>(vertex.position.y),
                                          static_cast<double>(vertex.position.z)));
    }

    platform::MemoryCopy(indices, desc.indices.Data(), desc.indices.Size() * IndexBytes);
    bounds_.box = box;
    const Vec3d center = box.Center();
    for (const SceneMeshVertex& vertex : desc.vertices) {
        const Vec3d offset =
            Vec3d(static_cast<double>(vertex.position.x), static_cast<double>(vertex.position.y),
                  static_cast<double>(vertex.position.z)) -
            center;
        bounds_.sphereRadius = math::Max(bounds_.sphereRadius, offset.Length());
    }

    return Result<void>::Success();
}

render::RenderMeshDesc
SceneMesh::MakeRenderDesc(render::RenderBufferRef buffer,
                          render::RenderVertexStreamDesc (&streams)[StreamCount]) const noexcept {
    const uint64 vertices = vertexCount_;
    const uint64 basis = vertices * PositionBytes;
    const uint64 texCoords = basis + vertices * BasisBytes;
    const uint64 colors = texCoords + vertices * TexCoordBytes;
    streams[0] = {buffer, 0, PositionBytes, graphics::VertexFormat::Float3,
                  render::RenderMeshPositionLocation};
    streams[1] = {buffer, basis, BasisBytes, graphics::VertexFormat::Short4Snorm,
                  render::RenderMeshTangentLocation};
    streams[2] = {buffer, basis + BasisElementBytes, BasisBytes,
                  graphics::VertexFormat::Short4Snorm, render::RenderMeshNormalLocation};
    streams[3] = {buffer, texCoords, TexCoordBytes, graphics::VertexFormat::Float2,
                  render::RenderMeshFirstTexCoordLocation};
    streams[4] = {buffer, colors, ColorBytes, graphics::VertexFormat::UByte4Unorm,
                  render::RenderMeshColorLocation};
    render::RenderMeshDesc desc;
    desc.streams = Span<const render::RenderVertexStreamDesc>(streams, StreamCount);
    desc.indices = {buffer, colors + vertices * ColorBytes, graphics::IndexFormat::UInt32};
    desc.sections = sections_.View();
    desc.bounds.center = bounds_.box.Center();
    desc.bounds.extent = bounds_.box.HalfExtents();
    desc.bounds.sphereRadius = bounds_.sphereRadius;
    desc.texCoordCount = 1;
    desc.vertexCount = vertexCount_;
    return desc;
}

} // namespace rocks
