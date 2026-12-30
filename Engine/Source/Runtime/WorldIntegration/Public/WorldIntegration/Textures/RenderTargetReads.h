#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <GraphicsTypes/PixelFormat.h>
#include <RenderBase/RenderHandle.h>
#include <RenderBase/RenderLane.h>
#include <RenderBase/RenderNotices.h>

// render target의 픽셀을 CPU로 읽어 오는 요청 줄이다(Docs/Design/RenderTargetTexture 5.5절).
namespace rocks {

// 이 줄이 lane에 올린 readback의 표시다(ReadbackReady 통지의 value). 통지를 나누는 호스트가 다른
// 종류의 readback과 가린다.
inline constexpr uint64 RenderTargetReadbackTag = 0x44525452u;

// 읽어 온 이미지 한 장이다.
struct RenderTargetRead {
    // 읽은 mip의 크기다.
    uint32 width = 0;
    uint32 height = 0;
    graphics::PixelFormat format = graphics::PixelFormat::Unknown;
    // 행 하나의 byte다. 행 사이에 빈 곳이 없다.
    uint32 rowBytes = 0;
    // 위 행부터 height행이다.
    render::RenderBlob pixels;
};

// 읽기 요청을 쌓아 두고, 그 틱의 packet을 낸 뒤에 lane에 올린다. 먼저 올리면 같은 틱의 렌더
// 그래프가 쓴 내용을 보지 못한다(5.3절). TextureRenderCache가 하나 갖는다.
//
// 사용 예(render target을 갖는 캐시 — 게임 lane):
//   auto number = reads.Request(handle, desc, mipLevel, layer);
//   reads.AdvanceFrame();              // 프레임마다 한 번
//   reads.PostAll();                   // packet을 낸 뒤
//   reads.HandleNotices(notices);      // lane 통지
//   auto image = reads.Take(number.Value());
//
// 스레드: 게임 lane 전용이다. 수명: allocator와 lane은 이 객체보다 오래 산다.
class ROCKS_WORLDINTEGRATION_API RenderTargetReadQueue {
public:
    RenderTargetReadQueue(Allocator& allocator, render::RenderLane& lane) noexcept;
    // Shutdown을 부른다.
    ~RenderTargetReadQueue() noexcept;

    RenderTargetReadQueue(const RenderTargetReadQueue&) = delete;
    RenderTargetReadQueue& operator=(const RenderTargetReadQueue&) = delete;

    // texture(설정이 desc다)의 이미지 한 장을 읽는 요청을 쌓고 번호를 준다. 오류: 그 mip이나 층이
    // 없음 InvalidArgument, Shutdown 뒤 ShuttingDown, 할당 실패.
    Result<uint64> Request(render::RenderHandle texture, const graphics::TextureDesc& desc,
                           uint32 mipLevel, uint32 layer) noexcept;
    // Request와 같지만 PostHeld를 부를 때까지 lane에 올리지 않는다. 앞선 쓰기가 끝난 뒤에 읽어야
    // 하는 요청이다. 그 전에 texture를 놓으면 StaleHandle로 끝난다.
    Result<uint64> RequestHeld(render::RenderHandle texture, const graphics::TextureDesc& desc,
                               uint32 mipLevel, uint32 layer) noexcept;
    // RequestHeld의 요청을 지금 lane에 올린다. 오류: 모르는 번호 NotFound, 올리지 못했거나 이미
    // 실패한 요청은 그 오류.
    Result<void> PostHeld(uint64 number) noexcept;
    // 결과를 가져가지 않고 본다. 오류: 아직이면 NotReady, 그 밖은 Take와 같다.
    Result<void> Check(uint64 number) const noexcept;

    // 쌓인 요청을 모두 lane에 올린다. 올리지 못한 것은 Take가 그 오류를 준다.
    void PostAll() noexcept;
    // texture를 읽는 요청만 올린다. handle을 놓기 전에 부른다.
    void PostReadsOf(render::RenderHandle texture) noexcept;
    // 프레임을 하나 넘긴다. 지난 호출 전부터 쌓여 있던 요청을 올린다 — packet을 내지 않는
    // 프레임에서도 요청이 남지 않는다.
    void AdvanceFrame() noexcept;

    // 이 줄의 ReadbackReady 통지로 결과를 받는다. 다른 통지는 무시한다. lane이 통지를 버렸으면 온
    // 결과를 직접 가져오고, 결과가 없는 요청은 OutOfMemory로 끝낸다.
    void HandleNotices(Span<const render::RenderNotice> notices) noexcept;

    // 결과를 가져간다. 성공하거나 실패로 끝난 요청은 한 번 가져가면 지워진다. 오류: 아직 끝나지
    // 않음 NotReady(요청은 남는다), 모르는 번호 NotFound, Shutdown 뒤 ShuttingDown, 읽지 못했으면
    // 그 오류다.
    Result<RenderTargetRead> Take(uint64 number) noexcept;
    // 가져가지 않을 요청을 지운다. 모르는 번호는 무시한다.
    void Cancel(uint64 number) noexcept;

    // 모든 요청을 지운다. 이후 Request와 Take는 ShuttingDown이다. 두 번째 호출은 무동작이다.
    void Shutdown() noexcept;

    // 가져가지 않은 요청 수다(시험·진단).
    uint32 Count() const noexcept {
        return static_cast<uint32>(entries_.Size());
    }

private:
    enum class State : uint8 {
        // PostHeld를 기다린다.
        Held,
        Queued,
        Posted,
        Done,
        Failed
    };

    struct Entry {
        uint64 number = 0;
        State state = State::Queued;
        // AdvanceFrame을 한 번 지났다.
        bool waitedFrame = false;
        render::RenderHandle texture;
        uint32 mipLevel = 0;
        uint32 layer = 0;
        // lane의 readback 번호다(Posted).
        uint64 readback = 0;
        ErrorCode error = ErrorCode::None;
        RenderTargetRead result;
    };

    void Post(Entry& entry) noexcept;
    // lane이 준 결과로 요청을 끝낸다. 크기가 다르면 CorruptData다.
    static void Receive(Entry& entry, Result<render::RenderBlob>&& pixels) noexcept;

    render::RenderLane& lane_;
    Array<Entry> entries_;
    uint64 nextNumber_ = 1;
    // 마지막으로 본 RenderNotices::Dropped다.
    uint64 noticesDropped_ = 0;
    bool shutDown_ = false;
};

} // namespace rocks
