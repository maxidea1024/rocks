#pragma once

#include <Core/Math/IntVector.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>

namespace rocks {

struct MaterialMaskData;

} // namespace rocks

namespace rocks::raster {

struct RasterImage;

} // namespace rocks::raster

// 물리 재질 마스크의 썸네일이다(Docs/Design/RocksStrata 52.4절 17, UE
// PhysicalMaterialMaskThumbnailRenderer).
namespace rocks::editor {

// 마스크 썸네일 그림의 판이다(AssetThumbnailExtension::version). 아래 그리는 법을 바꾸면 올린다.
inline constexpr uint32 MaterialMaskThumbnailVersion = 1;

// width × height 마스크를 그릴 크기다. 비율을 지키고 긴 변이 maxSize다. 짧은 변은 1 이상이다. 계약:
// 셋 다 1 이상.
IntVec2 MaterialMaskThumbnailSize(uint32 width, uint32 height, int32 maxSize) noexcept;

// 색 번호를 그 색으로 칠한다. 여덟 색이 아닌 텍셀은 어두운 회색이다. 한 픽셀이 여러 텍셀을 덮으면
// 고르게 고른 4×4까지의 텍셀을 평균한다. 계약: image는 크기가 정해진 RGBA8이고, mask는 비지 않았고
// ValidateMaterialMaskCells를 통과했다.
void PaintMaterialMask(const MaterialMaskData& mask, raster::RasterImage& image) noexcept;

// 마스크 썸네일 일감을 만든다(AssetThumbnailExtension::make). 그림을 임포트하지 않은 마스크면
// 일감의 Prepare가 Unsupported다. 오류: AssetManager가 없음 NotReady, 로드 요청의 오류, 할당 실패.
Result<UniquePtr<AssetThumbnailJob>>
MakeMaterialMaskThumbnail(const AssetThumbnailArgs& args) noexcept;

} // namespace rocks::editor
