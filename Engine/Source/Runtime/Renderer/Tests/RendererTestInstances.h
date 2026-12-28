#pragma once

#include "RendererTestMaterials.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Matrix4.h>
#include <Core/Math/Vector3.h>
#include <RenderData/RenderIds.h>
#include <RenderData/RenderMeshDesc.h>
#include <RenderData/SceneChangeList.h>

// 장면 표 시험의 메시와 인스턴스다(버퍼는 가짜 id라 그리지 않는다).
//
// 사용 예:
//   renderer_test::BoxMesh mesh(50.0);
//   REQUIRE(meshes.Add(MeshId(), mesh.desc));
//   const RenderInstanceAdd add = renderer_test::InstanceAddOf(0,
//   renderer_test::TranslationOf(300.0));
namespace rocks::renderer_test {

inline constexpr uint32 PlainInstanceFlags =
    render::RenderInstanceVisible | render::RenderInstanceCastShadow;

inline render::RenderInstanceId InstanceId(uint32 index, uint32 generation = 1) noexcept {
    return render::RenderInstanceId{SlotHandle{index, generation}};
}

inline render::RenderMeshId BoxMeshId(uint32 index = 0, uint32 generation = 1) noexcept {
    return render::RenderMeshId{SlotHandle{index, generation}};
}

// section 하나이고 원점 둘레 정육면체 경계를 가진 메시다. desc가 이 객체의 칸을 가리킨다(옮기지
// 않는다).
struct BoxMesh {
    explicit BoxMesh(double extent) noexcept {
        stream.buffer = render::RenderBufferRef{SlotHandle{0, 1}};
        stream.stride = 12;
        section = render::RenderMeshSection{0, 36};
        desc.streams = Span<const render::RenderVertexStreamDesc>(&stream, 1);
        desc.indices.buffer = render::RenderBufferRef{SlotHandle{1, 1}};
        desc.sections = Span<const render::RenderMeshSection>(&section, 1);
        desc.bounds.extent = Vec3d::Splat(extent);
        desc.bounds.sphereRadius = desc.bounds.extent.Length();
    }

    BoxMesh(const BoxMesh&) = delete;
    BoxMesh& operator=(const BoxMesh&) = delete;

    render::RenderVertexStreamDesc stream;
    render::RenderMeshSection section;
    render::RenderMeshDesc desc;
};

// BoxMesh에 본 영향 넷(번호와 가중치)을 더한 스킨 메시다.
struct SkinnedBoxMesh {
    SkinnedBoxMesh(double extent, uint32 boneCount) noexcept : base(extent) {
        streams[0] = base.stream;
        streams[1].buffer = render::RenderBufferRef{SlotHandle{2, 1}};
        streams[1].stride = 4;
        streams[1].format = graphics::VertexFormat::UByte4;
        streams[1].location = render::RenderMeshBoneIndicesLocation;
        streams[2].buffer = render::RenderBufferRef{SlotHandle{3, 1}};
        streams[2].stride = 4;
        streams[2].format = graphics::VertexFormat::UByte4Unorm;
        streams[2].location = render::RenderMeshBoneWeightsLocation;
        desc = base.desc;
        desc.streams = Span<const render::RenderVertexStreamDesc>(streams, 3);
        desc.boneCount = boneCount;
        desc.influencesPerVertex = render::RenderMeshInfluencesLow;
    }

    SkinnedBoxMesh(const SkinnedBoxMesh&) = delete;
    SkinnedBoxMesh& operator=(const SkinnedBoxMesh&) = delete;

    BoxMesh base;
    render::RenderVertexStreamDesc streams[3];
    render::RenderMeshDesc desc;
};

// DrawMaterialId를 쓰는 인스턴스다.
inline render::RenderInstanceAdd InstanceAddOf(uint32 index, const Mat4d& localToWorld,
                                               uint32 flags = PlainInstanceFlags,
                                               render::RenderMeshId mesh = BoxMeshId()) noexcept {
    render::RenderInstanceAdd add;
    add.id = InstanceId(index);
    add.desc.mesh = mesh;
    add.desc.localToWorld = localToWorld;
    add.desc.actorWorldPosition = localToWorld.GetTranslation();
    add.desc.flags = flags;
    add.desc.sectionMaterials = DrawSectionMaterials;
    return add;
}

// 같은 값의 인스턴스 묶음이다. 자리는 같은 변경 목록의 RenderInstanceGroupUpdate로 채운다.
inline render::RenderInstanceAdd GroupAddOf(uint32 index, const Mat4d& localToWorld,
                                            uint32 flags = PlainInstanceFlags,
                                            uint32 generation = 1) noexcept {
    render::RenderInstanceAdd add = InstanceAddOf(index, localToWorld, flags);
    add.id = InstanceId(index, generation);
    add.desc.kind = render::RenderInstanceKind::InstancedStaticMesh;
    return add;
}

inline Mat4d TranslationOf(double x, double y = 0.0, double z = 0.0) noexcept {
    return Mat4d::Translation(Vec3d(x, y, z));
}

} // namespace rocks::renderer_test
