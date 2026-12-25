#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMeshCards.h>
#include <RenderData/RenderMeshCards.h>

namespace rocks {

// MakeMeshCardsRenderDesc의 결과다. desc가 cards를 가리키므로 옮기거나 복사하지 않는다.
struct MeshCardsRenderStorage {
    explicit MeshCardsRenderStorage(Allocator& allocator) noexcept : cards(allocator) {
    }

    MeshCardsRenderStorage(const MeshCardsRenderStorage&) = delete;
    MeshCardsRenderStorage& operator=(const MeshCardsRenderStorage&) = delete;

    Array<render::RenderMeshCard> cards;
    render::RenderMeshCardsDesc desc;
};

// 쿠킹한 카드를 렌더 기술로 바꾼다(Docs/Design/Renderer 37.5f절 3.1). 오류: 비어 있으면
// InvalidArgument, 카드 수·방향·크기가 맞지 않으면 CorruptData, 할당 실패.
//
// 사용 예(게임 lane):
//   MeshCardsRenderStorage storage(allocator);
//   if (MakeMeshCardsRenderDesc(mesh.cards, storage)) {
//       desc.cards = &storage.desc;
//   }
ROCKS_WORLDINTEGRATION_API Result<void>
MakeMeshCardsRenderDesc(const StaticMeshCards& source, MeshCardsRenderStorage& out) noexcept;

} // namespace rocks
