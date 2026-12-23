#pragma once

#include <Core/Result.h>
#include <EditorFramework/Thumbnails/AssetThumbnailExtension.h>
#include <UiCore/Rendering/UiTexture.h>

namespace rocks::raster {

struct RasterImage;

} // namespace rocks::raster

namespace rocks::editor {

// GPU 없이 픽셀을 직접 채우는 썸네일 일감이다(Docs/Design/RocksStrata 52.4절 7 — 커브처럼 값만으로
// 그리는 종류). 파생은 Prepare와 Paint만 구현한다. 서비스가 Prepare가 참을 준 Tick에 Paint를 한 번
// 부른다. 렌더 타깃을 만들지 않으므로 Draw·IsDrawn은 불리지 않는다.
//
// 사용 예:
//   class CurveJob final : public AssetThumbnailPixelJob {
//   public:
//       Result<bool> Prepare(IntVec2& size) noexcept override;   // 에셋 로드를 기다린다
//       Result<void> Paint(raster::RasterImage& image) noexcept override;
//   };
class ROCKS_EDITORFRAMEWORK_API AssetThumbnailPixelJob : public AssetThumbnailJob {
public:
    // image를 채운다. Prepare가 준 크기의 RGBA8(sRGB, 위쪽 행부터)이고 모두 0(투명)으로 시작한다.
    // 크기와 형식은 바꾸지 않는다.
    virtual Result<void> Paint(raster::RasterImage& image) noexcept = 0;

    Result<void> Draw(ui::UiTextureId target) noexcept final {
        (void)target;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    Result<bool> IsDrawn() noexcept final {
        return Result<bool>::Failure(ErrorCode::Unsupported);
    }

    AssetThumbnailPixelJob* AsPixelJob() noexcept final {
        return this;
    }
};

} // namespace rocks::editor
