#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>

namespace rocks {

namespace image {

struct DecodedImage;

} // namespace image

// 그림에서 만든 물리 재질 마스크다(Docs/Design/PhysicsModule 14.5절). cells는
// PhysicalMaterialMask::cells의 byte다.
struct ImportedMaterialMask {
    explicit ImportedMaterialMask(Allocator& allocator) noexcept : cells(allocator) {
    }

    uint32 width = 0;
    uint32 height = 0;
    Array<uint8> cells;
    // 여덟 색이 아닌 텍셀의 수다. 이 텍셀에 맞으면 머티리얼의 물리 재질을 쓴다.
    uint64 unknownTexels = 0;
};

// 그림을 색 번호로 바꿔 out에 쓴다. 채널마다 차이가 10보다 작으면 그 색이다(UE와 같다). 16 bit
// 채널은 8 bit로 줄여 견준다. 회색 그림은 흰색과 검정만 나온다. 알파는 보지 않는다. 폭이 8의
// 배수가 아니어도 된다.
//
// 사용 예:
//   ImportedMaterialMask mask(allocator);
//   if (auto built = BuildMaterialMask(decoded.image, mask); !built) { return built; }
//   if (mask.unknownTexels != 0) { /* Warning */ }
//
// 오류: 2차원이 아니거나 8·16 bit 정수가 아닌 그림이면 Unsupported, 한 변이 0이거나
// MaxMaterialMaskSize를 넘으면 CapacityExceeded, 픽셀 길이가 크기와 다르면 InvalidArgument, 할당
// 실패. 실패하면 out은 그대로다.
ROCKS_MESHTOOLS_API Result<void> BuildMaterialMask(const image::DecodedImage& image,
                                                   ImportedMaterialMask& out) noexcept;

} // namespace rocks
