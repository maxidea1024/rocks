#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Vector3.h>
#include <GraphicsTypes/IndexFormat.h>
#include <GraphicsTypes/VertexFormat.h>
#include <RenderData/RenderIds.h>

// 렌더 메시 기술이다(Docs/Design/Renderer 22.5절). 게임 lane이 버퍼를 렌더 lane에 올린
// 뒤(PostResource) 메시 추가 명령으로 넘긴다. 정점 stream의 location은 21.5절 표다(0 위치 필수, 1
// tangent, 2 법선, 3–6 UV 쌍, 7 색).
//
// 사용 예:
//   const render::RenderVertexStreamDesc streams[] = {{buffer, 0, 12,
//   graphics::VertexFormat::Float3, 0}}; render::RenderMeshDesc mesh; mesh.streams = streams;
namespace rocks::render {

// 정점 stream 하나다(버퍼 안 시작 byte·stride·형식·셰이더 location).
struct RenderVertexStreamDesc {
    RenderBufferRef buffer;
    uint64 offset = 0;
    uint32 stride = 0;
    graphics::VertexFormat format = graphics::VertexFormat::Float3;
    uint32 location = 0;
};

// index 버퍼다.
struct RenderIndexBufferDesc {
    RenderBufferRef buffer;
    uint64 offset = 0;
    graphics::IndexFormat format = graphics::IndexFormat::UInt16;
};

// section 하나다(같은 인스턴스 목록으로 그린다 — 22.7절).
struct RenderMeshSection {
    uint32 firstIndex = 0;
    uint32 indexCount = 0;
};

// local bounds다(상자 중심·반 크기와 구 반지름 — 메시 에셋 bounds, cm).
struct RenderLocalBounds {
    Vec3d center;
    Vec3d extent;
    double sphereRadius = 0.0;
};

struct RenderMeshDesc {
    Span<const RenderVertexStreamDesc> streams;
    RenderIndexBufferDesc indices;
    Span<const RenderMeshSection> sections;
    RenderLocalBounds bounds;
    // UV 채널 수(0–8 — MeshDrawConstants.texCoordCount)다.
    uint32 texCoordCount = 0;
    // 정점 수다(Renderer 21.5절 공용 기본 stream의 크기 — 색·UV stream이 없는 메시를 머티리얼
    // pass로 그릴 때 쓴다). 0이면 그런 메시의 머티리얼 pass를 그리지 않는다(Warning 한 번).
    uint32 vertexCount = 0;
    // skin 메시면 LOD bone map 크기(본 수 — 1 이상)와 정점당 영향 수(4·8)다(Renderer 38.5a절 RS12a
    // — 영향 번호 location 8·가중치 9, 영향 8개면 + 10·11). 정적 메시는 둘 다 0이다.
    uint32 boneCount = 0;
    uint32 influencesPerVertex = 0;
};

} // namespace rocks::render
