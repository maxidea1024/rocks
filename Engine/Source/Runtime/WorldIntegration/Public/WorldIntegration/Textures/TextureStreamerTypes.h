#pragma once

#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Result.h>
#include <Graphics/DeviceTypes.h>
#include <Object/AssetId.h>
#include <RenderBase/RenderHandle.h>
#include <TextureStreaming/MipTransferQueue.h>
#include <TextureStreaming/ResidencyTypes.h>
#include <TextureStreaming/StreamingTextureDesc.h>

namespace rocks::render {
class RenderStreamSource;
} // namespace rocks::render

namespace rocks {

// TextureStreamer에 등록한 텍스처와 사용자 묶음을 가리킨다. 지운 뒤에는 듣지 않는다.
struct StreamedTextureId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    friend constexpr bool operator==(const StreamedTextureId&,
                                     const StreamedTextureId&) noexcept = default;
};

struct TextureUserId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    friend constexpr bool operator==(const TextureUserId&, const TextureUserId&) noexcept = default;
};

// 전송이 읽을 mip을 여는 곳이다. 텍스처 캐시가 구현한다(에셋의 sidecar). 시험은 메모리로 구현한다.
class TextureMipProvider {
public:
    // texture가 가리키는 텍스처의 mip [firstMip, firstMip + mipCount)를 읽을 소스를 연다. mip
    // 번호는 0이 가장 크고, 소스의 조각 번호와 같다. 전송이 끝나면 streamer가 소스의
    // OnRendererReleased를 한 번 부른다. 실패하면 부르지 않는다.
    //
    // 오류: OutOfMemory는 지금 메모리가 모자란 것으로 보고 나중에 다시 연다. 그 밖의 오류는 그
    // 전송의 실패가 되고, streamer는 같은 mip을 다시 요구하지 않는다.
    virtual Result<render::RenderStreamSource*> OpenMips(AssetId asset,
                                                         render::RenderHandle texture,
                                                         uint32 firstMip,
                                                         uint32 mipCount) noexcept = 0;

protected:
    ~TextureMipProvider() = default;
};

// 등록할 텍스처다. 장치 텍스처가 이미 있고, 가장 작은 mip부터 residentMips개가 상주해야 한다.
struct StreamedTextureDesc {
    AssetId asset;
    render::RenderHandle handle;
    // 모든 mip이 상주할 때의 장치 텍스처 설정이다. mipLevels는 plan.mipCount와 같다.
    graphics::TextureDesc fullDesc;
    // 상주 계획이 보는 값이다. tieBreaker는 streamer가 asset에서 정하므로 채우지 않아도 된다.
    streaming::StreamingTextureDesc plan;
    uint32 residentMips = 0;
    // 0이면 계획이 목표를 정한다. 0이 아니면 고정 목표다(TextureStreamer::SetFixedMips).
    uint32 fixedMips = 0;
    // asset의 사용 기록을 이 등록에 이을지다. 옆에서 채우는 새 판은 거짓으로 등록하고, 바꿀 때
    // TextureStreamer::MakePrimary를 부른다.
    bool primary = true;
};

// 쓰임 하나가 상주 mip을 정하는 방식이다. 같은 텍스처의 쓰임을 합칠 때는 큰 값이 이긴다.
enum class TextureUseKind : uint8 {
    // 크기를 정하는 데 넣지 않는다. 다른 Measured 쓰임이 있으면 그것만으로 정한다. 없으면 필요한
    // 크기를 모르는 텍스처가 되어, 그리는 동안 모든 mip을 요구한다.
    Ignored,
    // 화면에 보이는 크기로 정한다.
    Measured,
    // 크기를 재지 못한다. 관찰 지점과 상관없이 모든 mip을 요구한다.
    FullMips
};

// 컴포넌트 하나가 쓰는 텍스처 하나다.
struct TextureUse {
    AssetId texture;
    // UV 밀도 × 객체 scale ÷ 표본 배율이다(ResidencyTypes.h의 TextureUseDesc::texelFactor).
    // Measured이면 0보다 큰 유한 값이어야 한다. 다른 종류에서는 보지 않는다.
    float texelFactor = 0.0f;
    TextureUseKind kind = TextureUseKind::Measured;
};

// 프레임 하나의 입력이다. 값은 Tick이 끝날 때까지만 살아 있으면 된다.
struct TextureStreamerInput {
    Span<const streaming::StreamingViewpoint> viewpoints;
    // 화면에 그린 결과가 확정된 마지막 프레임 번호와, 렌더러가 그린 신호를 보내는지다
    // (ResidencyInput의 같은 칸).
    uint64 confirmedFrame = 0;
    bool drawnFramesKnown = false;
    // 스트리밍하지 않는 텍스처가 쓰는 바이트다. 고정 목표인 등록은 streamer가 더하므로 넣지 않는다.
    uint64 nonStreamingBytes = 0;
};

// Tick 하나에서 끝난 전송의 결과다.
struct StreamedTextureChange {
    StreamedTextureId texture;
    // 등록할 때 준 값이다.
    AssetId asset;
    render::RenderHandle handle;
    // 지금 상주하는 mip 수다.
    uint32 residentMips = 0;
    // None이면 바뀌었다. 아니면 그 전송이 실패했고 mip 수는 그대로다.
    ErrorCode error = ErrorCode::None;
};

// 진단 값이다.
struct TextureStreamerStats {
    usize textures = 0;
    usize plannedTextures = 0;
    usize users = 0;
    usize uses = 0;
    // 고정 목표에 아직 닿지 못한 등록과, 실패해서 멈춘 등록의 수다.
    usize fixedWaiting = 0;
    usize fixedFailed = 0;
    // 고정 목표인 등록이 쓰는 바이트다. 올리는 중이면 다 올린 뒤의 크기로 센다. 계획의 예산에서
    // 이만큼을 뺀다.
    uint64 fixedBytes = 0;
    // 계획에 넣지 못하고 남은 변경의 수다.
    usize pendingChanges = 0;
    // 시작한 상주 계산의 수다. 더 바뀔 것이 없는 동안에는 늘지 않는다.
    uint64 cyclesStarted = 0;
    streaming::ResidencyStats plan;
    streaming::MipTransferStats transfers;
};

} // namespace rocks
