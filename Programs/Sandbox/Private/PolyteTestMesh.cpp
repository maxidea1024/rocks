#include "PolyteTestMesh.h"

#if SANDBOX_POLYTE_BUILD
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>
#include <PolyteBuild/PolyteDag.h>

namespace sandbox {

using namespace rocks;

namespace {

Span<const uint8> PolyteWordBytes(Span<const uint32> words) noexcept {
    return Span<const uint8>(reinterpret_cast<const uint8*>(words.Data()),
                             words.Size() * sizeof(uint32));
}

struct PolyteSphereShape {
    explicit PolyteSphereShape(Allocator& allocator) noexcept
        : positions(allocator), normals(allocator), indices(allocator), sections(allocator) {
    }

    bool Make(uint32 rings, uint32 slices) noexcept;

    Array<Vec3> positions;
    Array<Vec3> normals;
    Array<uint32> indices;
    Array<uint16> sections;
};

bool PolyteSphereShape::Make(uint32 rings, uint32 slices) noexcept {
    const uint32 stride = slices + 1;
    const usize triangles = usize{rings} * slices * 2;
    if (!positions.TryReserve(usize{rings + 1} * stride) ||
        !normals.TryReserve(usize{rings + 1} * stride) || !indices.TryReserve(triangles * 3) ||
        !sections.TryResize(triangles)) {
        return false;
    }

    for (uint32 ring = 0; ring <= rings; ++ring) {
        const float polar = math::Pi<float> * static_cast<float>(ring) / static_cast<float>(rings);
        for (uint32 slice = 0; slice <= slices; ++slice) {
            // 끝 정점이 첫 정점과 같은 자리에 놓인다.
            const float around = 2.0f * math::Pi<float> * static_cast<float>(slice % slices) /
                                 static_cast<float>(slices);
            const float width = math::Sin(polar);
            const Vec3 normal(math::Cos(around) * width, math::Sin(around) * width,
                              math::Cos(polar));
            (void)positions.TryPushBack(normal * 100.0f);
            (void)normals.TryPushBack(normal);
        }
    }

    for (uint32 ring = 0; ring < rings; ++ring) {
        for (uint32 slice = 0; slice < slices; ++slice) {
            const uint32 at = ring * stride + slice;
            // UE처럼 (c − a) × (b − a)가 바깥쪽이다.
            const uint32 corners[6] = {at,     at + 1,          at + stride,
                                       at + 1, at + stride + 1, at + stride};
            for (const uint32 corner : corners) {
                (void)indices.TryPushBack(corner);
            }
        }
    }

    return true;
}

} // namespace

bool PolyteTestMesh::Build(uint32 rings, uint32 slices) noexcept {
    PolyteSphereShape shape(*allocator_);
    if (!shape.Make(rings, slices)) {
        return false;
    }

    PolyteDagInput input;
    input.vertices.positions = shape.positions.View();
    input.vertices.normals = shape.normals.View();
    input.indices = shape.indices.View();
    input.triangleSections = shape.sections.View();
    PolyteDag dag(*allocator_);
    if (!BuildPolyteDag(input, dag) || !EncodePolyteDag(dag, PolyteEncodeSettings{}, encoded_) ||
        !AppendPolyteTables(encoded_, tables_)) {
        return false;
    }

    Array<Span<const uint8>> parts(*allocator_);
    for (uint32 page = 0; page < PageCount(); ++page) {
        const Span<const uint8> bytes = PolyteWordBytes(encoded_.PageWords(encoded_.pages[page]));
        if (!parts.TryPushBack(bytes) ||
            !pageBytes_.TryPushBack(static_cast<uint32>(bytes.Size())) ||
            (page < encoded_.rootPageCount && !rootPages_.TryAppend(bytes))) {
            return false;
        }
    }

    return source_.SetParts(parts.View()).IsOk();
}

render::RenderMeshPolyteDesc PolyteTestMesh::Desc() noexcept {
    render::RenderMeshPolyteDesc desc;
    desc.counts = PolyteTableCountsOf(encoded_);
    desc.sectionCount = 1;
    desc.positionPrecision = encoded_.positionPrecision;
    desc.normalBits = encoded_.normalBits;
    desc.tangentBits = encoded_.tangentBits;
    desc.texCoordChannels = encoded_.format.texCoordChannels;
    desc.colors = encoded_.format.colors;
    desc.tables = PolyteWordBytes(tables_.View());
    desc.pageBytes = pageBytes_.View();
    desc.rootPages = rootPages_.View();
    desc.source = &source_;
    return desc;
}

} // namespace sandbox
#endif
