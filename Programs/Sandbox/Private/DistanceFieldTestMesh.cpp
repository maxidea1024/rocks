#include "DistanceFieldTestMesh.h"

#include "SelfTestMaterial.h"
#include <Base/Endian.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/StaticMesh/MeshDistanceFieldLayout.h>

namespace sandbox {

using namespace rocks;

namespace {

Vec3d ShapeHalfExtent(FieldShape shape) noexcept {
    switch (shape) {
    case FieldShape::Box:
        return Vec3d(50.0, 30.0, 10.0);
    case FieldShape::Cube:
        return Vec3d(50.0, 50.0, 50.0);
    case FieldShape::Plate:
        return Vec3d(50.0, 50.0, 5.0);
    case FieldShape::Sphere:
    case FieldShape::Large:
        break;
    }

    return Vec3d(40.0, 40.0, 40.0);
}

double ShapeDistance(FieldShape shape, const Vec3d& position) noexcept {
    if (shape == FieldShape::Sphere || shape == FieldShape::Large) {
        return position.Length() - 40.0;
    }

    const Vec3d half = ShapeHalfExtent(shape);
    const Vec3d outside(math::Abs(position.x) - half.x, math::Abs(position.y) - half.y,
                        math::Abs(position.z) - half.z);
    const Vec3d positive(math::Max(outside.x, 0.0), math::Max(outside.y, 0.0),
                         math::Max(outside.z, 0.0));
    return positive.Length() +
           math::Min(math::Max(outside.x, math::Max(outside.y, outside.z)), 0.0);
}

} // namespace

bool FieldMesh::BuildMip(FieldShape shape, uint32 mip, const uint32 (&cells)[3]) noexcept {
    const MeshDistanceFieldMipLayout layout =
        MeshDistanceFieldMipLayoutOf(field.bounds, cells[0], cells[1], cells[2]);
    StaticMeshDistanceFieldMip out;
    out.brickCountX = cells[0];
    out.brickCountY = cells[1];
    out.brickCountZ = cells[2];
    Array<uint8>& data = bytes[mip];
    const usize cellCount = static_cast<usize>(out.CellCount());
    if (!data.TryResize(cellCount * sizeof(uint32))) {
        return false;
    }

    constexpr uint32 Size = MeshDistanceFieldBrickSize;
    constexpr uint32 Unique = MeshDistanceFieldUniqueBrickSize;
    for (usize cell = 0; cell < cellCount; ++cell) {
        const uint32 cellX = static_cast<uint32>(cell % cells[0]);
        const uint32 cellY = static_cast<uint32>(cell / cells[0] % cells[1]);
        const uint32 cellZ = static_cast<uint32>(cell / cells[0] / cells[1]);
        uint8 brick[MeshDistanceFieldBrickBytes];
        bool used = false;
        for (uint32 index = 0; index < MeshDistanceFieldBrickBytes; ++index) {
            const Vec3d voxel(static_cast<double>(cellX * Unique + index % Size),
                              static_cast<double>(cellY * Unique + index / Size % Size),
                              static_cast<double>(cellZ * Unique + index / Size / Size));
            const Vec3d position = layout.volume.min + voxel * layout.voxelSize;
            const double distance = ShapeDistance(shape, position) * layout.meshToVolumeScale;
            const double encoded = math::Clamp(distance / layout.maxDistance * 0.5 + 0.5, 0.0, 1.0);
            brick[index] = static_cast<uint8>(encoded * 255.0 + 0.5);
            used = used || brick[index] != 255;
        }

        // 큰 메시는 자리를 채우려고 모든 칸을 쓴다.
        uint32 number = MeshDistanceFieldEmptyBrick;
        if (used || shape == FieldShape::Large) {
            number = out.brickCount++;
            if (!data.TryAppend(Span<const uint8>(brick, sizeof(brick)))) {
                return false;
            }
        }

        StoreLittleEndian<uint32>(data.Data() + cell * sizeof(uint32), number);
    }

    out.data.rawBytes = data.Size();
    return field.mips.TryPushBack(out).IsOk();
}

bool FieldMesh::Build(FieldShape shape, bool twoSided) noexcept {
    // 큰 메시는 26³ = 17576칸이고 mip이 하나다.
    constexpr uint32 LargeCells = 26;
    const Vec3d half = ShapeHalfExtent(shape);
    field.bounds.min = -half;
    field.bounds.max = half;
    if (shape == FieldShape::Large) {
        if (!BuildMip(shape, 0, {LargeCells, LargeCells, LargeCells})) {
            return false;
        }
    } else {
        const bool box = shape == FieldShape::Box;
        const uint32 thin = shape == FieldShape::Plate ? 1u : 5u;
        const uint32 finest[3] = {box ? 7u : 5u, 5u, box ? 2u : thin};
        for (uint32 mip = 0; mip < render::RenderMeshDistanceFieldMips; ++mip) {
            const auto halved = [mip](uint32 count) noexcept {
                return math::Max((count + (1u << mip) - 1) >> mip, 1u);
            };
            if (!BuildMip(shape, mip, {halved(finest[0]), halved(finest[1]), halved(finest[2])})) {
                return false;
            }
        }
    }

    if (!MakeMeshDistanceFieldRenderDesc(field, bytes[field.mips.Size() - 1].View(), storage,
                                         parts)) {
        return false;
    }

    Span<const uint8> streamed[render::RenderMeshDistanceFieldMips];
    for (usize mip = 0; mip < field.mips.Size(); ++mip) {
        streamed[mip] = bytes[mip].View();
    }

    if (!source.SetParts(Span<const Span<const uint8>>(streamed, field.mips.Size() - 1))) {
        return false;
    }

    storage.desc.source = &source;
    storage.desc.mostlyTwoSided = twoSided;
    // 그리지 않는 메시다(정점 버퍼는 없는 handle이고 view에 들어오지 않는다).
    stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
    stream.stride = 12;
    section = render::RenderMeshSection{0, 36};
    desc.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
    desc.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
    desc.sections = Span<const render::RenderMeshSection>(&section, 1);
    desc.bounds.extent = half;
    desc.bounds.sphereRadius = half.Length();
    desc.distanceField = &storage.desc;
    return true;
}

render::RenderMeshId FieldMeshId(uint32 mesh) noexcept {
    return render::RenderMeshId{SlotHandle{mesh, 1}};
}

render::RenderInstanceAdd FieldInstance(uint32 index, uint32 mesh,
                                        const Mat4d& localToWorld) noexcept {
    render::RenderInstanceAdd add;
    add.id = render::RenderInstanceId{SlotHandle{index, 1}};
    add.desc.mesh = FieldMeshId(mesh);
    add.desc.localToWorld = localToWorld;
    add.desc.actorWorldPosition = localToWorld.GetTranslation();
    // 거리장 장면에는 불투명 section이 있어야 들어간다(37.5b절 1).
    add.desc.sectionMaterials = SelfTestSectionMaterials;
    add.desc.flags = render::RenderInstanceVisible | render::RenderInstanceCastShadow;
    return add;
}

Result<render::GraphBufferView> CreateRawView(render::RenderGraph& graph,
                                              render::GraphBuffer buffer,
                                              graphics::ViewAccess access) noexcept {
    graphics::BufferViewDesc desc;
    desc.kind = graphics::BufferViewKind::Raw;
    desc.access = access;
    return graph.CreateBufferView(buffer, desc);
}

} // namespace sandbox
