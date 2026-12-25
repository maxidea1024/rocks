#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMeshDistanceField.h>
#include <RenderData/RenderMeshDistanceField.h>
#include <WorldIntegration/Streaming/StreamedBulkRenderStreamSource.h>

namespace rocks {

// MakeMeshDistanceFieldRenderDesc의 결과다. desc가 mips·coarsest를 가리키므로 옮기거나 복사하지
// 않는다.
struct MeshDistanceFieldRenderStorage {
    explicit MeshDistanceFieldRenderStorage(Allocator& allocator) noexcept
        : mips(allocator), coarsest(allocator) {
    }

    MeshDistanceFieldRenderStorage(const MeshDistanceFieldRenderStorage&) = delete;
    MeshDistanceFieldRenderStorage& operator=(const MeshDistanceFieldRenderStorage&) = delete;

    Array<render::RenderMeshDistanceFieldMip> mips;
    // 마지막 mip의 byte 사본이다.
    Array<uint8> coarsest;
    render::RenderMeshDistanceFieldDesc desc;
};

// 쿠킹한 거리장을 렌더 기술로 바꾼다(Docs/Design/Renderer 37.5b절 3.1). coarsest는 마지막 mip의
// bulk byte이고, 나머지 mip의 bulk를 mip 번호 순으로 parts에 넣는다. desc.source는 null로
// 둔다(호출자가 parts로 소스를 열어 넣거나, 열지 못하면 KeepCoarsestDistanceFieldMip을 부른다).
// 오류: 비어 있는 거리장 InvalidArgument, mip 수·칸 수·byte 수가 맞지 않으면 CorruptData, 할당
// 실패.
//
// 사용 예(게임 lane):
//   MeshDistanceFieldRenderStorage storage(allocator);
//   Array<StreamedBulkRenderStreamSource::Part> parts(allocator);
//   if (MakeMeshDistanceFieldRenderDesc(mesh.distanceField, bytes, storage, parts)) {
//       mesh.desc.distanceField = &storage.desc;
//   }
ROCKS_WORLDINTEGRATION_API Result<void>
MakeMeshDistanceFieldRenderDesc(const StaticMeshDistanceField& field, Span<const uint8> coarsest,
                                MeshDistanceFieldRenderStorage& out,
                                Array<StreamedBulkRenderStreamSource::Part>& parts) noexcept;

// 고운 mip을 스트리밍할 수 없을 때 가장 거친 mip만 남긴다.
ROCKS_WORLDINTEGRATION_API void
KeepCoarsestDistanceFieldMip(MeshDistanceFieldRenderStorage& storage) noexcept;

} // namespace rocks
