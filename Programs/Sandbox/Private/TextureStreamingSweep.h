#pragma once

#include <Core/Containers/Span.h>
#include <Graphics/Device.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

#include "ScreenHost.h"
#include "TextureStreamingTotal.h"

namespace sandbox {

// 카메라가 왕복하는 동안(screen::ScreenCameraPath::Sweep) 텍스처 스트리밍이 쓰는 장치 메모리와
// 올리는 양을 프레임마다 잰다(Docs/Design/TextureStreaming 5.10.7절). 판단은 하지 않고 세기만 한다.
//
//   TextureStreamingSweep sweep;
//   // 프레임마다, 텍스처 캐시를 갱신한 뒤에:
//   if (sweep.Measure(textures, device, updateNanoseconds)) { 다 쟀다. }
//   ...
//   sweep.CopyTotals(totals);  // 보고에 적을 값
//
// 게임 스레드 전용이다.
class TextureStreamingSweep {
public:
    // 프레임 하나를 잰다. updateNanoseconds는 이 프레임에 TextureRenderCache::Update가 쓴 시간이다.
    // ScreenPathSweepFrames만큼 쟀으면 참이고, 그 뒤로는 재지 않는다.
    bool Measure(rocks::TextureRenderCache& textures, const rocks::graphics::Device& device,
                 rocks::uint64 updateNanoseconds) noexcept;

    // 잰 값을 totals의 왕복 칸(TextureStreamingTotal::Sweep*)에 적는다. totals의 크기는
    // TextureStreamingTotalCount다. 재지 않았으면 모두 0이다.
    void CopyTotals(rocks::Span<rocks::uint64> totals) const noexcept;

private:
    static constexpr rocks::usize FrameCount =
        static_cast<rocks::usize>(screen::ScreenPathSweepFrames);

    rocks::usize frames_ = 0;
    // 프레임마다 새로 올린 바이트다.
    rocks::uint64 uploads_[FrameCount] = {};
    // 처음 잰 때와 마지막으로 잰 때의 전송 수다.
    rocks::streaming::MipTransferStats first_;
    rocks::streaming::MipTransferStats last_;
    rocks::uint64 framesOverCeiling_ = 0;
    rocks::uint64 framesOverLimit_ = 0;
    rocks::uint64 ceilingBytes_ = 0;
    rocks::uint64 peakBytes_ = 0;
    rocks::uint64 updateNanoseconds_ = 0;
    rocks::uint64 peakUpdateNanoseconds_ = 0;
};

} // namespace sandbox
