#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <RenderData/RenderIds.h>

namespace rocks::render {

// 인스턴스 하나의 LOD 수 상한이다(StaticMeshMaxLods와 같다).
inline constexpr usize RenderMaxInstanceLods = 8;

// 고를 수 있는 LOD 하나다.
struct RenderInstanceLod {
    // 원본 메시의 LOD 번호다. RenderMaxInstanceLods보다 작다.
    uint32 lod = 0;
    RenderMeshId mesh;
    // 메시의 섹션 수와 같다. null이면 엔진 기본 머티리얼로 그린다.
    Span<const RenderMaterialId> sectionMaterials;
    // 이 LOD를 쓰기 시작하는 화면 크기(경계 구의 지름 ÷ 화면의 짧은 변)다. 0 이상의 유한한
    // 값이다. 가상 텍스처의 페이지는 보지 않는다.
    float screenSize = 0.0f;
};

// 렌더러가 LOD를 고르는 인스턴스의 LOD 목록이다. 쓰는 곳은 둘이다.
// - 인스턴스 묶음(InstancedStaticMesh)은 카메라마다 인스턴스마다 LOD를 고른다(Docs/Design/Renderer
//   55.6절). 첫 LOD가 인스턴스의 메시(RenderInstanceDesc::mesh)일 때만 고른다.
// - 런타임 가상 텍스처에 그리는 인스턴스는 페이지의 해상도로 LOD를
// 고른다(Docs/Design/VirtualTexture
//   6.2.1절). 인스턴스의 메시는 카메라로 고른 LOD라 페이지에 쓰면 카메라가 움직일 때마다 그림이
//   달라진다.
//
// 목록이 없는 인스턴스는 자기 메시로 그린다. 인스턴스가 살아 있는 동안 남고, 다시 보내면 통째로
// 바뀐다. lods가 비면 목록을 지운다.
//
// 사용 예:
//   const render::RenderInstanceLod lods[] = {{0, fine, fineMaterials, 1.0f},
//                                             {1, coarse, coarseMaterials, 0.3f}};
//   const render::RenderInstanceLods list{instance, lods};
//   changes.instanceLods = Span<const render::RenderInstanceLods>(&list, 1);
struct RenderInstanceLods {
    // 인스턴스 묶음이거나, 가상 텍스처 목록(RenderInstanceDesc::virtualTexture)이 있는 정적 메시나
    // 스플라인 메시여야 한다.
    RenderInstanceId id;
    // LOD 번호가 작은 것부터다. 같은 번호가 둘이면 안 된다.
    Span<const RenderInstanceLod> lods;
};

} // namespace rocks::render
