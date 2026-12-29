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
#include <TextureStreaming/TextureGroupLimits.h>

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

struct TexturePinId {
    SlotHandle slot;

    bool IsNull() const noexcept {
        return slot.IsNull();
    }

    friend constexpr bool operator==(const TexturePinId&, const TexturePinId&) noexcept = default;
};

// 텍스처 하나에 필요한 mip을 미리 올려 달라는 요구다(TextureRenderCache::Pin).
struct TexturePinDesc {
    // 아직 쓰는 곳이 없어도 된다. pin이 텍스처를 불러오지는 않는다.
    AssetId texture;
    // 필요한 mip 수다(가장 작은 것부터). 0보다 커야 한다. 읽을 수 있는 수보다 크면 그 수로 본다.
    uint32 mips = 0;
    // 자리가 모자랄 때의 순서다. 큰 것이 먼저다.
    int32 priority = 0;
    // 이만큼의 Tick 동안만 산다. 0이면 Unpin할 때까지다.
    uint32 frames = 0;
};

enum class TexturePinState : uint8 {
    // 텍스처가 아직 없거나, 자리가 있는지 아직 정하지 않았다.
    Waiting,
    // 자리를 얻었고 올리는 중이다.
    Loading,
    // 요구한 mip이 모두 GPU에 있고 handle이 그것을 가리킨다. pin이 자리를 지키는 동안 내리지
    // 않는다.
    Ready,
    // 메모리 예산에 자리가 없다. pin은 남아 있고 자리가 나면 다시 올린다.
    Rejected,
    // 요구한 mip을 읽지 못했거나 텍스처를 불러오지 못했다.
    Failed,
    // 놓았거나, 기한이 지났거나, 없는 id다.
    Released
};

struct TexturePinStatus {
    TexturePinState state = TexturePinState::Released;
    // 읽을 수 있는 수로 자른 요구다. 0이면 아직 모른다.
    uint32 mips = 0;
    // 한 번이라도 자리를 얻었다. Rejected이면서 참이면 있던 자리를 잃은 것이다.
    bool wasApproved = false;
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
    // 상주 계획이 보는 값이다. tieBreaker, mipBias, groupMaxMips, globalMipBias는 streamer가
    // asset과 아래의 group, 설정에서 정하므로 채우지 않아도 된다.
    streaming::StreamingTextureDesc plan;
    // 그룹의 등급별 최대 크기다(TextureStreamer::SetGroupLevels).
    streaming::TextureGroupLimits group;
    uint32 residentMips = 0;
    // 0이면 계획이 목표를 정한다. 0이 아니면 고정 목표다(TextureStreamer::SetFixedMips).
    uint32 fixedMips = 0;
    // asset의 사용 기록을 이 등록에 이을지다. 옆에서 채우는 새 판은 거짓으로 등록하고, 바꿀 때
    // TextureStreamer::MakePrimary를 부른다.
    bool primary = true;
};

// 쓰임 하나가 상주 mip을 정하는 방식이다. 같은 텍스처의 쓰임을 합칠 때는 큰 값이 이긴다.
enum class TextureUseKind : uint8 {
    // 크기를 정하는 데 넣지 않는다. 같은 텍스처의 다른 쓰임이 있으면 그것만으로 정한다. 없으면
    // 화면에 보이는 동안 모든 mip을 요구하고, 보인 적이 있으면 그 뒤로 숨은 것으로 친다.
    Ignored,
    // 화면에 보이는 크기로 정한다.
    Measured,
    // 크기를 재지 못한다. 관찰 지점과 상관없이 모든 mip을 요구한다. 보이는지는 올리고 깎는 순서만
    // 정한다.
    FullMips,
    // 관찰 지점과 상관없이 texelFactor가 곧 필요한 크기(긴 변의 texel)다. 가상 텍스처의 페이지처럼
    // 정해진 해상도로 한 번 그려 두는 곳이 쓴다. 늘 보이는 것으로 친다. 화면의 쓰임과 합치지 않고
    // 따로 적는다. 이런 쓰임이 있는 사용자는 TextureUseRecorder::TakeSharperTextures로 다시 그릴
    // 때를 안다.
    FixedSize
};

// 컴포넌트 하나가 쓰는 텍스처 하나다.
struct TextureUse {
    AssetId texture;
    // UV 밀도 × 객체 scale ÷ 표본 배율이다(ResidencyTypes.h의 TextureUseDesc::texelFactor).
    // FixedSize이면 필요한 texel 수이고, 모든 mip이 필요하면 float의 최댓값을 넣는다. 두 종류에서는
    // 0보다 큰 유한 값이어야 한다. 다른 종류에서는 보지 않는다.
    float texelFactor = 0.0f;
    TextureUseKind kind = TextureUseKind::Measured;
};

// 사용자가 있는 자리다.
struct TextureUserPlace {
    // world bounds(cm)다.
    Box<double> bounds;
    // 표면이 bounds 밖으로 더 나갈 수 있는 길이(cm)다. 머티리얼이 정점을 밀거나 변위하면 그
    // 최댓값을 넣는다. 화면에 보이는지를 볼 때만 쓴다. 0 이상의 유한 값이어야 한다.
    float margin = 0.0f;
};

// 프레임 하나의 입력이다. 값은 Tick이 끝날 때까지만 살아 있으면 된다.
struct TextureStreamerInput {
    // view마다 하나다. 사용자는 자기 World(StreamingViewpoint::world)의 것하고만 견준다.
    Span<const streaming::StreamingViewpoint> viewpoints;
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

// 등록한 텍스처 하나의 지금 상태다(진단). mip 수는 모두 가장 작은 mip부터 센 것이다.
struct StreamedTextureState {
    AssetId asset;
    uint32 mipCount = 0;
    // 지금 상주하는 mip 수와 그 바이트다.
    uint32 residentMips = 0;
    uint64 residentBytes = 0;
    // 고정 목표다. 0이면 계획이 정하고, 아래 둘은 마지막 계산의 값이다. 0이 아니면 아래 둘은 0이다.
    uint32 fixedMips = 0;
    // 화면이 요구한 mip 수와, 예산을 나눈 뒤의 mip 수다.
    uint32 idealMips = 0;
    uint32 budgetedMips = 0;
};

// 진단 값이다.
struct TextureStreamerStats {
    usize textures = 0;
    usize plannedTextures = 0;
    usize users = 0;
    usize uses = 0;
    // 살아 있는 pin의 수다. pin 때문에 더 지키는 바이트는 plan.pinnedBytes다.
    usize pins = 0;
    // 고정 목표에 아직 닿지 못한 등록과, 실패해서 멈춘 등록의 수다.
    usize fixedWaiting = 0;
    usize fixedFailed = 0;
    // 고정 목표인 등록이 쓰는 바이트다. 아직 올리지 않았어도 목표까지 올린 크기로 센다(실패해 멈춘
    // 것은 지금 크기). 계획의 예산에서 이만큼을 뺀다.
    uint64 fixedBytes = 0;
    // 스트리밍 텍스처가 전송하는 동안까지 쓸 수 있는 장치 메모리다. 새 전송은 장치가 센 것과 곧
    // 만들 것(transfers.promisedBytes)의 합이 이것을 넘지 않을 때 시작한다. 넘게 되는 때는 다른
    // 길이 없을 때뿐이다(Docs/Design/TextureStreaming 5.10.3절).
    uint64 memoryCeiling = 0;
    // 장치가 텍스처를 만들지 못한 뒤로 배운 상한이다(memoryCeiling에 이미 들어 있다). 0이면 없다.
    // 한동안 실패가 없으면 조금씩 올리다가 없앤다(5.10.5절).
    uint64 deviceLimitBytes = 0;
    // 장치 메모리가 모자라 실패한 전송의 수다.
    uint64 deviceMemoryFailures = 0;
    // 장치 메모리가 모자라 잠시 뒤에 다시 올릴 등록의 수다.
    usize memoryRests = 0;
    // 계획에 넣지 못하고 남은 변경의 수다.
    usize pendingChanges = 0;
    // 시작한 상주 계산의 수다. 더 바뀔 것이 없는 동안에는 늘지 않는다.
    uint64 cyclesStarted = 0;
    streaming::ResidencyStats plan;
    streaming::MipTransferStats transfers;
};

} // namespace rocks
