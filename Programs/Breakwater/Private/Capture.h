#pragma once

#include <Core/Containers/Array.h>
#include <Graphics/Device.h>
#include <Platform/File.h>
#include <RenderGraph/RenderGraph.h>

namespace breakwater {

// 셔터를 여는 58~68초 전후 1초씩을 포함한다. 24Hz 고정 틱 두 번마다 한 장을 읽는다.
// GPU 동기화와 디스크 쓰기는 촬영 모드에만 있다. RGBA8 행은 위에서 아래 순서다.
class Capture {
public:
    static constexpr rocks::uint32 Width = 960;
    static constexpr rocks::uint32 Height = 540;
    static constexpr rocks::uint32 TickRate = 24;
    // 실내에서 바로 시작하는 촬영도 4단계 × 8³ 페이지와 직접광을 채울 시간을 둔다.
    static constexpr rocks::uint32 Warmup = 48 * TickRate;
    static constexpr rocks::uint32 End = Warmup + 12 * TickRate;

    explicit Capture(rocks::Allocator& allocator) noexcept : pixels_(allocator) {
    }

    // 렌더 스레드에서만 호출한다. 톤 매핑이 끝난 스왑체인을 Present 직전에 복사한다.
    bool Record(rocks::graphics::Device& device, rocks::render::RenderGraph& graph,
                rocks::graphics::SwapChainHandle swapChain, rocks::uint32 width = Width,
                rocks::uint32 height = Height) noexcept;
    bool WritePng(rocks::graphics::Device& device, rocks::Allocator& allocator, rocks::uint32 width,
                  rocks::uint32 height, rocks::uint64 frame) noexcept;

    // 그래프 실행 직후에만 호출한다. 첫 프레임에서 새 파일을 열고 기존 파일은 덮어쓰지 않는다.
    bool Write(rocks::graphics::Device& device) noexcept;
    void Close(rocks::graphics::Device& device) noexcept;

private:
    rocks::graphics::TextureHandle texture_;
    rocks::Array<rocks::uint8> pixels_;
    rocks::platform::File file_;
    bool copied_ = false;
    rocks::uint32 written_ = 0;
};

} // namespace breakwater
