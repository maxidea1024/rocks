#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>

namespace rocks {

class ColorCurveAsset;
class CurveAsset;

} // namespace rocks

namespace rocks::raster {

struct RasterImage;

} // namespace rocks::raster

// 커브 에셋의 썸네일이다(Docs/Design/RocksStrata 52.4절 12, UE CurveThumbnailRenderer).
namespace rocks::editor {

// 커브 썸네일 그림의 판이다(AssetThumbnailExtension::version). 아래 그리는 법을 바꾸면 올린다.
inline constexpr uint32 CurveThumbnailVersion = 1;

// 채널마다 선 하나를 검은 바탕에 그린다: 채널이 하나면 회색, 여럿이면 빨강·초록·파랑이다. 가로는
// 모든 채널의 키 시간 범위, 세로는 값 범위다. 키가 없는 채널은 그리지 않고, 모든 채널에 키가 없으면
// 가운데 선 하나다. image는 크기가 정해진 RGBA8이다. 오류: 값 범위가 유한하지 않음
// InvalidArgument, 할당 실패.
Result<void> PaintCurveLines(const CurveAsset& curve, raster::RasterImage& image) noexcept;

// 시간 0–1의 색을 왼쪽에서 오른쪽으로 칠한다(조정값 적용, 알파는 버린다). image는 크기가 정해진
// RGBA8이다. 오류: 색이 유한하지 않음 InvalidArgument.
Result<void> PaintColorCurve(const ColorCurveAsset& curve, raster::RasterImage& image) noexcept;

// 커브 썸네일 일감을 만든다(AssetThumbnailExtension::make). 오류: AssetManager가 없음 NotReady,
// 로드 요청의 오류, 할당 실패.
Result<UniquePtr<AssetThumbnailJob>> MakeCurveThumbnail(const AssetThumbnailArgs& args) noexcept;

} // namespace rocks::editor
