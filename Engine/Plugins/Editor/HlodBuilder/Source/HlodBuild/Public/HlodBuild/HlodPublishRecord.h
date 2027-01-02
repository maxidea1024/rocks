#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Meta/TypeSchema.h>

namespace rocks {

// 굽기가 만든 에셋 하나다.
struct HlodPublishedAsset {
    AssetId id;
    TypeId type{};
};

// 자료 data의 소유 기록이다(EditorPackageSet::SetImportRecord에 넣는다). 원본 파일이 없는 생성
// 기록이고 출력은 자료 자신과 assets다(Docs/Design/Hlod 3.6절, AssetSystem 5.4절). 굽지 않은 빈
// 자료면 assets가 비어 있다.
//
// 사용 예:
//   auto record = WriteHlodDataRecord(allocator, target.data, assets);
//   auto set = packages.SetImportRecord(target.data, record.Value().View(), AssetId{});
//
// 오류: CapacityExceeded(에셋이 너무 많다), InvalidArgument(같은 에셋이 둘이다), 할당 실패.
ROCKS_HLODBUILD_API Result<Array<uint8>>
WriteHlodDataRecord(Allocator& allocator, AssetId data,
                    Span<const HlodPublishedAsset> assets) noexcept;

// data가 소유한 에셋 asset의 참조 기록이다. 지우는 규칙이 이것으로 굽기가 만든 에셋을 알아본다.
//
// 사용 예:
//   auto record = WriteHlodAssetRecord(allocator, mesh, target.data);
//   auto set = packages.SetImportRecord(mesh, record.Value().View(), target.data);
//
// 오류: 할당 실패.
ROCKS_HLODBUILD_API Result<Array<uint8>> WriteHlodAssetRecord(Allocator& allocator, AssetId asset,
                                                              AssetId data) noexcept;

} // namespace rocks
