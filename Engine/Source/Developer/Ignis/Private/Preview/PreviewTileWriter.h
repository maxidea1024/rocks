#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <IgnisCore/Atlas/LightmapAtlasPlacement.h>
#include <IgnisCore/Preview/BakePreviewTile.h>

namespace rocks {

class LightmapPreview;

} // namespace rocks

namespace rocks::bake_preview {

// tile 하나를 미리보기의 CPU 그림에 쓴다(Docs/Design/Ignis 14.20.7절). 최종 라이트맵처럼 할당의
// 테두리 1 texel은 바로 안쪽 값으로 채운다(PadLightmapBorder). 이웃 tile은 읽지 않는다. 그래서
// tile마다 자기에게 닿은 테두리를 쓰고, 테두리뿐인 tile은 쓰지 않는다.
//
// 진행 막대는 다 쌓지 않은 tile의 아래 두 줄이다. 다 쌓았거나 할당이 작으면 없앤다.
//
// 쓰는 것을 되풀이하므로 임시 배열을 간직한다.
class ROCKS_IGNIS_API PreviewTileWriter {
public:
    PreviewTileWriter() noexcept;

    // 인자:
    // - side: 할당 한 변의 texel 수다(테두리 포함).
    // - targetSamples: 다 쌓았을 때의 표본 수다.
    //
    // 실패: OutOfMemory, InvalidArgument(자리가 atlas 밖이거나 배열 크기가 rect와 다름).
    Result<void> Write(const ignis::BakePreviewTile& tile,
                       const ignis::LightmapAtlasPlacement& placement, uint32 side,
                       uint32 targetSamples, LightmapPreview& preview) noexcept;

private:
    Array<Float16> color_;
    Array<Float16> direction_;
    Array<Color> skyOcclusion_;
};

} // namespace rocks::bake_preview
