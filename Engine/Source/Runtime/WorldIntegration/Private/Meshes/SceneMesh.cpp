#include <WorldIntegration/Meshes/SceneMesh.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/VertexPacking.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <Platform/Memory.h>

#include "../WorldIntegrationAllocator.h"

// 버퍼 배치다: 위치(Float3), tangent·법선(Short4Snorm 둘), UV 0·1(Float2나 Float4),
// 색(UByte4Unorm), UV 2·3(있으면 Float2나 Float4), index(UInt32) 구간이 차례로 온다. 모두 4 byte
// 배수라 구간 시작도 4 byte 정렬이다.
namespace rocks {

namespace {

constexpr uint32 PositionBytes = 12;
constexpr uint32 BasisElementBytes = 8;
constexpr uint32 BasisBytes = BasisElementBytes * 2;
constexpr uint32 TexCoordBytes = 8;
constexpr uint32 ColorBytes = 4;
constexpr uint32 IndexBytes = 4;
constexpr uint32 TriangleIndices = 3;
// 정점 입력 하나에 묶는 UV 채널 수다.
constexpr uint32 UvsPerStream = 2;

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

bool IsFiniteUv(const Vec2& uv) noexcept {
    return math::IsFinite(uv.x) && math::IsFinite(uv.y);
}

// 앞에서부터 이어진 추가 채널의 수다. 규칙에 어긋나면 InvalidArgument다.
Result<uint32> CountExtraUvs(const Span<const Vec2> (&extraUvs)[SceneMeshDesc::MaxExtraUvs],
                             usize vertexCount) noexcept {
    uint32 count = 0;
    for (uint32 channel = 0; channel < SceneMeshDesc::MaxExtraUvs; ++channel) {
        const Span<const Vec2> uvs = extraUvs[channel];
        if (uvs.IsEmpty()) {
            continue;
        }

        if (count != channel || uvs.Size() != vertexCount) {
            return Result<uint32>::Failure(ErrorCode::InvalidArgument);
        }

        ++count;
    }

    return Result<uint32>::Success(count);
}

bool AreVerticesValid(Span<const SceneMeshVertex> vertices,
                      const Span<const Vec2> (&extraUvs)[SceneMeshDesc::MaxExtraUvs]) noexcept {
    for (const SceneMeshVertex& vertex : vertices) {
        if (!vertex.position.IsFinite() || !vertex.tangent.TryNormalize() ||
            !vertex.normal.TryNormalize() || !IsFiniteUv(vertex.uv) ||
            !math::IsFinite(vertex.bitangentSign)) {
            return false;
        }
    }

    for (const Span<const Vec2>& uvs : extraUvs) {
        for (const Vec2& uv : uvs) {
            if (!IsFiniteUv(uv)) {
                return false;
            }
        }
    }

    return true;
}

graphics::VertexFormat UvFormat(uint32 stride) noexcept {
    return stride == TexCoordBytes ? graphics::VertexFormat::Float2
                                   : graphics::VertexFormat::Float4;
}

} // namespace

SceneMesh::SceneMesh(ConstructionKey, Allocator& allocator) noexcept
    : bytes_(allocator), sections_(allocator), hidden_(allocator) {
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
    const auto extraUvs = CountExtraUvs(desc.extraUvs, desc.vertices.Size());
    if (!extraUvs || desc.vertices.IsEmpty() || desc.indices.IsEmpty() ||
        desc.indices.Size() % TriangleIndices != 0) {
        return Invalid();
    }

    uvCount_ = 1 + extraUvs.Value();
    const uint64 total = BufferSize(desc.vertices.Size(), uvCount_, desc.indices.Size());
    if (total > NumericLimits<uint32>::Max()) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    LayOutPlanes(static_cast<uint32>(desc.vertices.Size()));
    for (const uint32 index : desc.indices) {
        if (index >= desc.vertices.Size()) {
            return Invalid();
        }
    }

    if (!AreVerticesValid(desc.vertices, desc.extraUvs)) {
        return Invalid();
    }

    if (auto built = BuildSections(desc); !built) {
        return built;
    }

    if (auto sized = bytes_.TryResize(static_cast<usize>(total)); !sized) {
        return sized;
    }

    vertexCount_ = static_cast<uint32>(desc.vertices.Size());
    WriteVertices(0, desc.vertices, desc.extraUvs);
    platform::MemoryCopy(bytes_.Data() + indexOffset_, desc.indices.Data(),
                         desc.indices.Size() * IndexBytes);
    return Result<void>::Success();
}

Result<void> SceneMesh::BuildSections(const SceneMeshDesc& desc) noexcept {
    const usize count = math::Max(desc.sections.Size(), usize{1});
    if (auto reserved = sections_.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto sized = hidden_.TryResize(count); !sized) {
        return sized;
    }

    bool hasTriangles = desc.sections.IsEmpty();
    for (const SceneMeshSection& section : desc.sections) {
        const uint64 indices = uint64{section.triangleCount} * TriangleIndices;
        if (uint64{section.firstIndex} + indices > desc.indices.Size()) {
            return Invalid();
        }

        hasTriangles = hasTriangles || indices != 0;
        // 판 번호 0은 모두 보인다는 뜻이라, 꺼져 있는 빈 section이 있으면 1에서 시작한다.
        visibilityRevision_ = indices == 0 ? 1 : visibilityRevision_;
        // 자리를 앞에서 잡았으므로 실패하지 않는다.
        (void)sections_.TryPushBack({section.firstIndex, static_cast<uint32>(indices)});
    }

    if (desc.sections.IsEmpty()) {
        (void)sections_.TryPushBack({0, static_cast<uint32>(desc.indices.Size())});
    }

    return hasTriangles ? Result<void>::Success() : Invalid();
}

uint64 SceneMesh::BufferSize(uint64 vertexCount, uint32 uvCount, uint64 indexCount) noexcept {
    const uint64 vertexBytes =
        PositionBytes + BasisBytes + uint64{uvCount} * TexCoordBytes + ColorBytes;
    return vertexCount * vertexBytes + indexCount * IndexBytes;
}

void SceneMesh::LayOutPlanes(uint32 vertexCount) noexcept {
    uint32 offset = 0;
    const auto place = [&](Plane& plane, uint32 stride) noexcept {
        plane = {offset, stride};
        offset += vertexCount * stride;
    };
    const uint32 firstUvs = math::Min(uvCount_, UvsPerStream);
    place(positions_, PositionBytes);
    place(basis_, BasisBytes);
    place(firstUvs_, firstUvs * TexCoordBytes);
    place(colors_, ColorBytes);
    place(secondUvs_, (uvCount_ - firstUvs) * TexCoordBytes);
    indexOffset_ = offset;
}

void SceneMesh::WriteVertices(
    uint32 firstVertex, Span<const SceneMeshVertex> vertices,
    const Span<const Vec2> (&extraUvs)[SceneMeshDesc::MaxExtraUvs]) noexcept {
    uint8* const data = bytes_.Data();
    const auto at = [&](const Plane& plane, usize vertex) noexcept {
        return data + plane.offset + (usize{firstVertex} + vertex) * plane.stride;
    };
    for (usize index = 0; index < vertices.Size(); ++index) {
        const SceneMeshVertex& vertex = vertices[index];
        platform::MemoryCopy(at(positions_, index), &vertex.position, PositionBytes);
        // AreVerticesValid가 길이를 확인했다.
        uint8* const basis = at(basis_, index);
        WriteBasis(basis, vertex.tangent.TryNormalize().Value(), 1.0f);
        WriteBasis(basis + BasisElementBytes, vertex.normal.TryNormalize().Value(),
                   vertex.bitangentSign < 0.0f ? -1.0f : 1.0f);
        platform::MemoryCopy(at(firstUvs_, index), &vertex.uv, TexCoordBytes);
        platform::MemoryCopy(at(colors_, index), &vertex.color, ColorBytes);
    }

    for (uint32 channel = 1; channel < uvCount_; ++channel) {
        const Plane& plane = channel < UvsPerStream ? firstUvs_ : secondUvs_;
        const uint32 place = (channel % UvsPerStream) * TexCoordBytes;
        const Span<const Vec2> uvs = extraUvs[channel - 1];
        for (usize index = 0; index < uvs.Size(); ++index) {
            platform::MemoryCopy(at(plane, index) + place, &uvs[index], TexCoordBytes);
        }
    }
}

Vec3d SceneMesh::PositionAt(uint32 vertex) const noexcept {
    Vec3 position;
    platform::MemoryCopy(&position,
                         bytes_.Data() + positions_.offset + usize{vertex} * positions_.stride,
                         PositionBytes);
    return Vec3d(position);
}

const MeshBounds& SceneMesh::Bounds() const noexcept {
    if (boundsStale_) {
        bounds_ = MeasureBounds();
        boundsStale_ = false;
    }

    return bounds_;
}

MeshBounds SceneMesh::MeasureBounds() const noexcept {
    Box<double> box = Box<double>::Empty();
    for (uint32 vertex = 0; vertex < vertexCount_; ++vertex) {
        box = box.ExpandedToInclude(PositionAt(vertex));
    }

    const Vec3d center = box.Center();
    double farthest = 0.0;
    for (uint32 vertex = 0; vertex < vertexCount_; ++vertex) {
        farthest = math::Max(farthest, (PositionAt(vertex) - center).LengthSquared());
    }

    MeshBounds bounds;
    bounds.box = box;
    bounds.sphereRadius = math::Sqrt(farthest);
    return bounds;
}

Result<void> SceneMesh::UpdateVertices(uint32 firstVertex,
                                       Span<const SceneMeshVertex> vertices) noexcept {
    const Span<const Vec2> none[SceneMeshDesc::MaxExtraUvs];
    return UpdateVertices(firstVertex, vertices, none);
}

Result<void>
SceneMesh::UpdateVertices(uint32 firstVertex, Span<const SceneMeshVertex> vertices,
                          const Span<const Vec2> (&extraUvs)[SceneMeshDesc::MaxExtraUvs]) noexcept {
    if (uint64{firstVertex} + vertices.Size() > vertexCount_) {
        return Invalid();
    }

    if (vertices.IsEmpty()) {
        return Result<void>::Success();
    }

    const auto channels = CountExtraUvs(extraUvs, vertices.Size());
    if (!channels || 1 + channels.Value() != uvCount_ || !AreVerticesValid(vertices, extraUvs)) {
        return Invalid();
    }

    WriteVertices(firstVertex, vertices, extraUvs);
    boundsStale_ = true;

    SceneMeshVertexRange range{firstVertex, static_cast<uint32>(vertices.Size())};
    if (changesAcknowledged_) {
        changesAcknowledged_ = false;
        changeBase_ = vertexRevision_;
    } else {
        const uint32 end = math::Max(range.first + range.count, changed_.first + changed_.count);
        range.first = math::Min(range.first, changed_.first);
        range.count = end - range.first;
    }

    changed_ = range;
    ++vertexRevision_;
    return Result<void>::Success();
}

SceneMeshVertexRange SceneMesh::VerticesChangedSince(uint64 since) const noexcept {
    if (since >= vertexRevision_) {
        return {};
    }

    return since >= changeBase_ ? changed_ : SceneMeshVertexRange{0, vertexCount_};
}

Result<void> SceneMesh::SetSectionVisible(uint32 section, bool visible) noexcept {
    if (section >= SectionCount()) {
        return Invalid();
    }

    const bool wasVisible = IsSectionVisible(section);
    hidden_[section] = !visible;
    if (IsSectionVisible(section) != wasVisible) {
        ++visibilityRevision_;
    }

    return Result<void>::Success();
}

bool SceneMesh::IsSectionVisible(uint32 section) const noexcept {
    return section < SectionCount() && !hidden_[section] && sections_[section].indexCount != 0;
}

uint32 SceneMesh::UpdateByteRanges(SceneMeshVertexRange vertices,
                                   ByteRange (&ranges)[MaxUpdateRanges]) const noexcept {
    if (vertices.count == 0) {
        return 0;
    }

    if (vertices.count == vertexCount_) {
        // 정점 구간이 버퍼 앞쪽에 모두 이어져 있다.
        ranges[0] = {0, indexOffset_};
        return 1;
    }

    const Plane* const planes[] = {&positions_, &basis_, &firstUvs_, &colors_, &secondUvs_};
    static_assert(sizeof(planes) / sizeof(planes[0]) == MaxUpdateRanges);
    uint32 count = 0;
    for (const Plane* plane : planes) {
        if (plane->stride != 0) {
            ranges[count++] = {plane->offset + vertices.first * plane->stride,
                               vertices.count * plane->stride};
        }
    }

    return count;
}

render::RenderLocalBounds SceneMesh::RenderBounds() const noexcept {
    const MeshBounds& measured = Bounds();
    render::RenderLocalBounds bounds;
    bounds.center = measured.box.Center();
    bounds.extent = measured.box.HalfExtents();
    bounds.sphereRadius = measured.sphereRadius;
    return bounds;
}

render::RenderMeshDesc
SceneMesh::MakeRenderDesc(render::RenderBufferRef buffer,
                          render::RenderVertexStreamDesc (&streams)[MaxStreams]) const noexcept {
    streams[0] = {buffer, positions_.offset, positions_.stride, graphics::VertexFormat::Float3,
                  render::RenderMeshPositionLocation};
    streams[1] = {buffer, basis_.offset, basis_.stride, graphics::VertexFormat::Short4Snorm,
                  render::RenderMeshTangentLocation};
    streams[2] = {buffer, uint64{basis_.offset} + BasisElementBytes, basis_.stride,
                  graphics::VertexFormat::Short4Snorm, render::RenderMeshNormalLocation};
    streams[3] = {buffer, firstUvs_.offset, firstUvs_.stride, UvFormat(firstUvs_.stride),
                  render::RenderMeshFirstTexCoordLocation};
    streams[4] = {buffer, colors_.offset, colors_.stride, graphics::VertexFormat::UByte4Unorm,
                  render::RenderMeshColorLocation};
    usize count = MaxStreams - 1;
    if (secondUvs_.stride != 0) {
        streams[count++] = {buffer, secondUvs_.offset, secondUvs_.stride,
                            UvFormat(secondUvs_.stride),
                            render::RenderMeshFirstTexCoordLocation + 1};
    }

    render::RenderMeshDesc desc;
    desc.streams = Span<const render::RenderVertexStreamDesc>(streams, count);
    desc.indices = {buffer, indexOffset_, graphics::IndexFormat::UInt32};
    desc.sections = sections_.View();
    desc.bounds = RenderBounds();
    desc.texCoordCount = uvCount_;
    desc.vertexCount = vertexCount_;
    desc.hasDynamicVertices = true;
    return desc;
}

} // namespace rocks
