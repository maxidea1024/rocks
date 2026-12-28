#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/Common/MeshPolyte.h>
#include <RenderData/RenderMeshPolyte.h>
#include <WorldIntegration/Streaming/StreamedBulkRenderStreamSource.h>

namespace rocks {

// MakeMeshPolyteRenderDesc의 결과다. desc가 배열들을 가리키므로 옮기거나 복사하지 않는다.
struct MeshPolyteRenderStorage {
    explicit MeshPolyteRenderStorage(Allocator& allocator) noexcept
        : tables(allocator), pageBytes(allocator), rootPages(allocator), uvDensities(allocator) {
    }

    MeshPolyteRenderStorage(const MeshPolyteRenderStorage&) = delete;
    MeshPolyteRenderStorage& operator=(const MeshPolyteRenderStorage&) = delete;

    // 표의 byte 사본, page마다의 byte 수, 이어 붙인 루트 page다.
    Array<uint8> tables;
    Array<uint32> pageBytes;
    Array<uint8> rootPages;
    // 섹션마다의 UV 밀도다.
    Array<float> uvDensities;
    render::RenderMeshPolyteDesc desc;
};

// 쿠킹한 Polyte를 렌더 기술로 바꾼다(Docs/Design/Polyte 4.1절). tables는 polyte.tables의 byte,
// rootPages는 루트 page마다의 byte다. parts는 page 번호 순의 소스 조각이고 루트 page의 조각은
// 비운다(byte 수 0). 모두 루트 page면 parts도 비어 있다. desc.source는 null로 둔다(호출자가 parts로
// 소스를 열어 넣는다). 오류: 비어 있는 Polyte InvalidArgument, byte 수가 기술과 맞지 않으면
// CorruptData, 할당 실패.
//
// 사용 예(게임 lane):
//   MeshPolyteRenderStorage storage(allocator);
//   Array<StreamedBulkRenderStreamSource::Part> parts(allocator);
//   if (MakeMeshPolyteRenderDesc(mesh.polyte, tableBytes, rootBytes, storage, parts)) {
//       mesh.desc.polyte = &storage.desc;
//   }
ROCKS_WORLDINTEGRATION_API Result<void>
MakeMeshPolyteRenderDesc(const MeshPolyte& polyte, Span<const uint8> tables,
                         Span<const Span<const uint8>> rootPages, MeshPolyteRenderStorage& out,
                         Array<StreamedBulkRenderStreamSource::Part>& parts) noexcept;

} // namespace rocks
