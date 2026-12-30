#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <Mesh/StaticMesh/StaticMeshDistanceField.h>
#include <RenderData/RendererFramePacket.h>
#include <RenderGraph/RenderGraph.h>
#include <Renderer/MemoryRenderStreamSource.h>
#include <Renderer/MeshDistanceFieldSampling.h>
#include <WorldIntegration/Meshes/MeshDistanceFieldRenderDesc.h>

// 거리장 self-test들이 함께 쓰는 메시와 도구다(Docs/Design/Renderer 37.5b절·37.5c절 4).
namespace sandbox {

// 메시마다의 도형이다. Large는 atlas 한 층(16384 brick)을 넘긴다.
enum class FieldShape : rocks::uint8 {
    Sphere,
    Box,
    // 한 변이 100 cm다(장면 시험의 cube 메시와 같다).
    Cube,
    // 한 변이 100 cm이고 두께가 10 cm다(장면 시험의 plane 메시를 감싼다).
    Plate,
    Large
};

// 거리장을 가진 메시 하나다. 정점 버퍼가 없어 그릴 수 없으므로 view에 들어오지 않는 곳에 놓는다.
//
// 사용 예:
//   FieldMesh mesh(allocator);
//   ok = mesh.Build(FieldShape::Sphere);
//   add.id = FieldMeshId(0);
//   add.desc = mesh.desc;
struct FieldMesh {
    explicit FieldMesh(rocks::Allocator& allocator) noexcept
        : field(allocator),
          bytes{rocks::Array<rocks::uint8>(allocator), rocks::Array<rocks::uint8>(allocator),
                rocks::Array<rocks::uint8>(allocator)},
          storage(allocator), parts(allocator), source(allocator) {
    }

    // 도형의 거리장을 만들고 렌더러에 넘길 desc를 채운다. twoSided면 거의 양면인 메시로 적는다.
    bool Build(FieldShape shape, bool twoSided = false) noexcept;

    // CPU 표본에 넘길 mip들이다.
    rocks::Span<const rocks::render::MeshDistanceFieldMipBytes> Views() noexcept {
        for (rocks::usize mip = 0; mip < storage.mips.Size(); ++mip) {
            views[mip] =
                rocks::render::MeshDistanceFieldMipBytes{storage.mips[mip], bytes[mip].View()};
        }

        return rocks::Span<const rocks::render::MeshDistanceFieldMipBytes>(views,
                                                                           storage.mips.Size());
    }

    rocks::StaticMeshDistanceField field;
    rocks::Array<rocks::uint8> bytes[rocks::render::RenderMeshDistanceFieldMips];
    rocks::MeshDistanceFieldRenderStorage storage;
    rocks::Array<rocks::StreamedBulkRenderStreamSource::Part> parts;
    rocks::render::MemoryRenderStreamSource source;
    rocks::render::MeshDistanceFieldMipBytes views[rocks::render::RenderMeshDistanceFieldMips];
    rocks::render::RenderVertexStreamDesc stream;
    rocks::render::RenderMeshSection section;
    rocks::render::RenderMeshDesc desc;

private:
    bool BuildMip(FieldShape shape, rocks::uint32 mip, const rocks::uint32 (&cells)[3]) noexcept;
};

// 시험이 쓰는 메시 번호의 식별자다.
rocks::render::RenderMeshId FieldMeshId(rocks::uint32 mesh) noexcept;

// 메시를 그 자리에 놓는 인스턴스다. section 재질은 SelfTestMaterial의 것이다.
rocks::render::RenderInstanceAdd FieldInstance(rocks::uint32 index, rocks::uint32 mesh,
                                               const rocks::Mat4d& localToWorld) noexcept;

// 버퍼 전체를 덮는 raw view다.
rocks::Result<rocks::render::GraphBufferView>
CreateRawView(rocks::render::RenderGraph& graph, rocks::render::GraphBuffer buffer,
              rocks::graphics::ViewAccess access) noexcept;

} // namespace sandbox
