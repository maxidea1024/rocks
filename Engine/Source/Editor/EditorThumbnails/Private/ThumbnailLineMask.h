#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks::raster {

struct RasterImage;

} // namespace rocks::raster

namespace rocks::editor {

// 이어진 선분들을 가장자리가 부드러운 선 하나로 그린다. 선분마다 픽셀이 덮인 정도를 모은 뒤 한 번만
// 섞으므로 이음매가 진해지지 않는다. 좌표는 픽셀이고 픽셀 (x, y)의 가운데가 (x + 0.5, y + 0.5)다.
//
// 사용 예:
//   ThumbnailLineMask line(allocator);
//   if (auto started = line.Reset(256, 256); !started) { return started; }
//   line.AddSegment(Vec2d(10, 20), Vec2d(40, 60), 3.0);
//   line.AddSegment(Vec2d(40, 60), Vec2d(90, 60), 3.0);
//   line.Blend(Color(255, 0, 0), image);
class ThumbnailLineMask {
public:
    explicit ThumbnailLineMask(Allocator& allocator) noexcept : coverage_(allocator) {
    }

    // 빈 판으로 시작한다. 오류: 할당 실패.
    Result<void> Reset(uint32 width, uint32 height) noexcept;
    // 끝이 둥근 선분을 더한다. 판 밖은 자른다.
    void AddSegment(Vec2d from, Vec2d to, double thickness) noexcept;
    // 판과 크기가 같은 불투명 RGBA8 이미지에 선을 섞는다.
    void Blend(Color color, raster::RasterImage& image) const noexcept;

private:
    // 픽셀마다 덮인 정도(0–1)다.
    Array<float> coverage_;
    uint32 width_ = 0;
    uint32 height_ = 0;
};

} // namespace rocks::editor
