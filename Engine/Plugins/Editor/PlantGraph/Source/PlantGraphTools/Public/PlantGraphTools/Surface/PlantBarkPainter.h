#pragma once

#include <Base/Types.h>
#include <Core/CancelToken.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <PlantGraph/Surface/PlantBarkChannel.h>
#include <PlantGraph/Surface/PlantBarkStrip.h>
#include <PlantGraphTools/Surface/PlantBarkLayout.h>
#include <PlantGraphTools/Surface/PlantImageSize.h>
#include <Texture/TextureEnums.h>

namespace rocks {

class WorkerScheduler;

} // namespace rocks

// 나무껍질 시트의 그림을 그린다(Docs/Design/Foliage 20.6절). GPU를 쓰지 않아 어느 컴퓨터에서나, 몇
// 스레드로 그리거나 같은 그림이다.
namespace rocks::plant {

// 시트의 그림 한 장을 저장하는 꼴이다.
struct PlantBarkFormat {
    TextureSourceFormat format = TextureSourceFormat::RGBA8;
    TextureCompressionSettings compression = TextureCompressionSettings::Default;
    // Texture::srgb다. 8비트 그림에서만 값이 sRGB로 적힌다.
    bool isSrgb = false;
    // 벡터로 거르고 길이를 맞춘다.
    bool isNormal = false;
    // 띠가 없는 곳의 선형 값이다.
    LinearColor empty = LinearColor(0.0f, 0.0f, 0.0f, 1.0f);

    // 값 하나만 든 그림인지다.
    bool IsSingle() const noexcept {
        return format == TextureSourceFormat::G8 || format == TextureSourceFormat::G16;
    }
};

// isDeep은 원본 가운데 8비트를 넘는 것이 있는지다. isSrgb와 compression은 첫 원본의 것이고
// Custom만 본다. compression이 Normalmap이면 노멀과 같이 거른다.
ROCKS_PLANTGRAPHTOOLS_API PlantBarkFormat ChoosePlantBarkFormat(
    PlantBarkChannel channel, bool isDeep, bool isSrgb,
    TextureCompressionSettings compression = TextureCompressionSettings::Default) noexcept;

// 그림 한 장을 띠마다 그린다.
//
// 사용 예:
//   PlantBarkPainter painter(allocator);
//   auto done = painter.Begin(1024, ChoosePlantBarkFormat(channel, false, false));
//   if (done) { done = painter.Paint(areas[0], strips[0], size, colors, &scheduler, cancel); }
//   if (done) { Array<uint8> texels = painter.Take(); }
//
// 스레드: 한 스레드에서 쓴다. allocator는 아무 스레드에서나 부를 수 있어야 한다.
class ROCKS_PLANTGRAPHTOOLS_API PlantBarkPainter {
public:
    explicit PlantBarkPainter(Allocator& allocator) noexcept
        : allocator_(allocator), texels_(allocator) {
    }

    // 기본값으로 채운다. 오류: 할당 실패.
    Result<void> Begin(uint32 resolution, const PlantBarkFormat& format) noexcept;

    // area에 그림을 되풀이해 그린다. 여유에도 이어 그린다. image는 행 우선이고 size와 수가 같다.
    // 값 하나만 든 꼴이면 float, 아니면 LinearColor를 준다. 노멀은 0–1로 접은 값이다.
    //
    // 오류: 꼴이나 수가 맞지 않으면 InvalidArgument, 취소하면 Cancelled, 할당 실패.
    Result<void> Paint(const PlantBarkArea& area, const PlantBarkStrip& strip,
                       const PlantImageSize& size, Span<const LinearColor> image,
                       WorkerScheduler* scheduler, const CancelToken& cancel) noexcept;
    Result<void> Paint(const PlantBarkArea& area, const PlantBarkStrip& strip,
                       const PlantImageSize& size, Span<const float> image,
                       WorkerScheduler* scheduler, const CancelToken& cancel) noexcept;

    // 그린 것을 넘긴다. TextureSource의 배치다.
    Array<uint8> Take() noexcept;

private:
    template <class Texel>
    Result<void> PaintImage(const PlantBarkArea& area, const PlantBarkStrip& strip,
                            const PlantImageSize& size, Span<const Texel> image,
                            WorkerScheduler* scheduler, const CancelToken& cancel) noexcept;

    Allocator& allocator_;
    PlantBarkFormat format_;
    uint32 resolution_ = 0;
    uint32 texelBytes_ = 0;
    Array<uint8> texels_;
};

} // namespace rocks::plant
