#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>

namespace rocks::streaming {

// 상주 계획에 등록한 텍스처와 사용 기록을 가리킨다. 지운 뒤 같은 자리를 다시 써도 옛 핸들은 듣지
// 않는다.
struct StreamingTextureHandle {
    SlotHandle slot;

    friend constexpr bool operator==(const StreamingTextureHandle&,
                                     const StreamingTextureHandle&) noexcept = default;
};

struct TextureUseHandle {
    SlotHandle slot;

    friend constexpr bool operator==(const TextureUseHandle&,
                                     const TextureUseHandle&) noexcept = default;
};

// 사용 기록이 필요한 크기를 정하는 방식이다.
enum class StreamingUseKind : uint8 {
    // 크기 = texelFactor × 화면 크기 ÷ bounds까지의 거리다. 보통의 메시가 쓴다.
    Distance,
    // 거리와 상관없이 texelFactor가 곧 필요한 크기(texel)다. 가상 텍스처의 페이지처럼 정해진 크기로
    // 그리는 곳이 쓴다. 텍스처의 assetScale을 곱하지 않는다.
    FixedSize,
    // 모든 mip이 필요하다. 밀도나 표본 배율을 모르는 메시가 쓴다. 화면에 보이는지는 올리고 깎는
    // 순서만 정한다.
    FullMips,
    // 크기를 정하지 않는다. 같은 텍스처의 다른 종류 기록이 있으면 그것만으로 정한다. 없으면 화면에
    // 보이는 동안 모든 mip이 필요하고, 보인 적이 있으면 그 뒤로 숨은 것으로 친다.
    Unsized,
};

// 텍스처가 장면에서 쓰이는 한 곳이다.
struct TextureUseDesc {
    StreamingUseKind kind = StreamingUseKind::Distance;
    // 화면 크기와 상관없이 모든 mip을 올린다. 요청은 하나다(보이는 mip을 먼저 올리는 나눔은
    // Docs/Design/TextureStreaming 10절 TS4). Distance에서만 쓴다.
    bool loadFully = false;
    // Distance는 UV 밀도 × 객체 scale ÷ 머티리얼 표본 배율이고, FixedSize는 texel 크기다. 0 이상의
    // 유한 값이어야 한다.
    float texelFactor = 0.0f;
    // 물체의 world bounds(cm)다. FixedSize에서는 읽지도 확인하지도 않는다.
    Box<double> bounds;
    // bounds 밖으로 더 그려질 수 있는 길이(cm)다. 머티리얼이 정점을 밀거나 변위하면 그 최댓값을
    // 넣는다. 화면에 보이는지를 볼 때만 쓰고 거리에는 쓰지 않는다. 0 이상의 유한 값이어야 한다.
    float boundsMargin = 0.0f;
    // 물체가 있는 World의 번호다. 같은 번호의 관찰 지점하고만 견준다. World가 하나면 0으로 둔다.
    uint32 world = 0;
};

// 화면을 보는 한 지점이다. view마다 하나씩 넣는다.
struct StreamingViewpoint {
    Vector3<double> position;
    // 표본 해상도의 가로 texel 수다. 렌더 폭 × 2^(−텍스처 mip bias)로 구한다. 0보다 커야 한다.
    float sampleWidth = 0.0f;
    // 요구를 키우는 배율이다. 좁은 FOV로 확대해 볼 때 1보다 크다. 0보다 커야 한다.
    float boost = 1.0f;
    // 0보다 크면 물체까지의 거리(cm) 대신 쓴다. 어디서나 크기가 같은 직교 view가 화면 폭이 덮는
    // 길이의 절반을 넣는다. 0이면 position에서 bounds까지의 거리를 잰다.
    float fixedDistance = 0.0f;
    // 이 지점이 보는 World의 번호다(TextureUseDesc::world).
    uint32 world = 0;
    // 화면에 보이는 영역이다. 평면의 normal은 안쪽을 향하고, 좌표는 position에서 본 상대
    // 좌표다. 평면이 없으면(기본값) 모든 것이 보인다. 크기가 아니라 보이는지만 정한다.
    ConvexVolume<double> frustum{};
};

// ResidencyInput::deviceBytes가 이 값이면 장치 메모리를 보지 않는다.
inline constexpr uint64 UnknownDeviceBytes = NumericLimits<uint64>::Max();

// 상주 계획의 설정이다. 기본값은 UE 5.8과 같다. 창은 모두 프레임 수이며 기본은 초당 60프레임으로
// 바꾼 값이다.
struct ResidencySettings {
    // 계산 한 번을 나눠 하는 프레임 수다. 1 이상이다.
    uint32 framesPerUpdate = 5;

    // 스트리밍 텍스처와 비스트리밍 텍스처가 함께 쓰는 풀이다.
    uint64 poolBytes = 1000ull * 1024 * 1024;
    // 풀에서 늘 비워 두는 양이다.
    uint64 marginBytes = 5ull * 1024 * 1024;
    // 장치에 남은 메모리(ResidencyInput::deviceBytes)가 풀보다 작으면 풀을 그만큼으로 줄인다.
    // 거짓이면 장치에 자리가 더 있을 때 늘리기만 한다.
    bool limitToDevice = false;
    // 진행 중인 전송이 새로 만드는 텍스처를 합친 크기의 상한이다. 0보다 커야 한다. 올림의 자리에서
    // 내림은 빼지 않는다. 이보다 큰 올림은 다른 올림과 자리를 못 얻은 내림이, 큰 내림은 다른 전송이
    // 없을 때 하나씩 나간다.
    uint64 temporaryBytes = 50ull * 1024 * 1024;

    // 숨은 것의 요구 크기에 곱하는 값이다(0 초과 1 이하). 0.5이면 숨은 것은 한 mip 낮게 둔다.
    float hiddenScale = 0.5f;
    // 관찰 지점의 boost 가운데 이 값을 넘는 부분은 보이는 것에만 적용한다. 0보다 커야 한다.
    float maxHiddenBoost = 1.5f;
    // 표본 해상도의 상한이다. 0이면 상한이 없다.
    float maxEffectiveScreenSize = 0.0f;

    // 화면을 벗어난 지 이 프레임 수 안이면 아직 "보임"이다(0.5초).
    uint32 visibleFrames = 30;
    // 숨은 텍스처의 우선순위가 1씩 떨어지는 간격이다(1초). 1 이상이다.
    uint32 priorityDecayFrames = 60;

    friend constexpr bool operator==(const ResidencySettings&,
                                     const ResidencySettings&) noexcept = default;
};

// 텍스처 하나에 mip이 mips개 있어야 한다는 요구다(Docs/Design/TextureStreaming 5.10.4절). 승인하면
// 화면의 요구와 상관없이 올리고, 예산이 모자라도 그 아래로 깎지 않는다.
struct ResidencyPin {
    StreamingTextureHandle texture;
    // 가장 작은 mip부터 센 수다. 0보다 커야 한다. 읽을 수 있는 수보다 크면 그 수로 본다.
    uint32 mips = 0;
    // 자리가 모자랄 때의 순서다. 큰 것이 먼저다.
    int32 priority = 0;
    // 앞의 계산이 승인했다. 우선순위가 같으면 먼저 본다. 그러지 않으면 같은 pin 둘이 번갈아
    // 승인된다.
    bool approved = false;
};

// 계산이 pin 하나에 준 답이다.
struct ResidencyPinResult {
    // 읽을 수 있는 수로 자른 요구다. 필수 mip이 다 올라오기 전에도 선택 mip까지 센다. 0이면
    // 텍스처가 계획에 없어 정하지 못했다.
    uint32 mips = 0;
    bool approved = false;
    // 전송이 실패한 mip이 요구에 들어 있다. 승인하지 않는다.
    bool failed = false;
};

// 계산 한 번의 입력이다. Begin이 필요한 값을 복사하므로 viewpoints와 pins는 Begin이 끝날 때까지만
// 살아 있으면 된다.
struct ResidencyInput {
    Span<const StreamingViewpoint> viewpoints;
    // 지금 살아 있는 pin 전부다. 답은 ResidencyPlanner::PinResults가 같은 순서로 준다. 우선순위와
    // 승인 여부와 텍스처의 tieBreaker가 모두 같으면 앞의 것이 먼저다.
    Span<const ResidencyPin> pins;
    // 앞의 Begin 뒤로 지난 프레임 수다. 화면을 벗어난 물체가 이만큼 오래된 것이 된다. 계산을 쉰
    // 동안은 넣지 않아도 된다: 그러면 방금까지 보던 것이 오래 쉰 뒤에도 보이는 것으로 남는다.
    uint32 elapsedFrames = 0;
    // 비스트리밍 텍스처가 쓰는 바이트다. 풀에서 먼저 뺀다. 조금 줄어든 것은 1초쯤 이어진 뒤에
    // 예산에 돌려준다(ResidencyStats::growingBudgetBytes).
    uint64 nonStreamingBytes = 0;
    // 스트리밍하는 텍스처지만 지금은 계획 밖에서 크기를 고정한 것의 바이트다. 역시 풀에서 뺀다.
    // 계획과 오가는 양이라, 줄어든 만큼 바로 예산에 돌아온다.
    uint64 fixedBytes = 0;
    // 스트리밍 텍스처 전체가 쓸 수 있는 장치 메모리다(DeviceMemoryBudget). 다른 것이 쓰는 몫은 이미
    // 뺀 값이다. 풀에 끝이 없으면(poolBytes가 최댓값) 보지 않는다.
    uint64 deviceBytes = UnknownDeviceBytes;
    // 풀과 deviceBytes로 구한 몫의 상한이다(DeviceMemoryPressure). 풀에 끝이 없어도 듣는다.
    // 고정분도 이 안에 든다.
    uint64 shareLimitBytes = NumericLimits<uint64>::Max();
};

// 장치 메모리가 모자라 텍스처 하나가 지금 할 수 없는 것이다(Docs/Design/TextureStreaming 5.10.5절).
struct TextureMemoryLimit {
    // 이보다 많이 올리지 않는다. 0이면 없다.
    uint32 maxMips = 0;
    // 내릴 때는 상주 꼬리까지 내린다. 꼬리보다 큰 텍스처를 만들 자리가 없었다.
    bool shrinksToTail = false;
};

// mip 전송 요청 하나다.
struct MipTransferRequest {
    StreamingTextureHandle texture;
    // 지금 상주하는 mip 수와 바꿀 mip 수다. target이 크면 올림, 작으면 내림이다.
    uint32 residentMips = 0;
    uint32 targetMips = 0;
    // 클수록 먼저 처리한다.
    int32 priority = 0;
    // 올림이 급한지다: 지금 상주한 mip이 화면에 보이는 mip(예산 안에서)보다 적고, 먼저 올릴
    // 텍스처(전체 상주, 지형, 우선 그룹)이거나 그 차이가 2 mip(다 올려도 흐린 텍스처는 1 mip)을
    // 넘는다. 급하지 않은 올림보다 먼저 읽게 한다(RenderStreamPriority::Normal).
    bool urgent = false;
    // 요청을 만들 때의 StreamingTextureDesc::revision이다. 처리할 때 텍스처의 판이 이와 다르면
    // 버린다.
    uint64 revision = 0;
};

// 최대 mip 수를 낮춘 이유다. 여럿이 함께 켜질 수 있다.
enum class MipLimitReason : uint8 {
    None = 0,
    // 품질·메모리 등급, 시네마틱 mip, 전역 mip bias로 줄인 것이다.
    Bias = 1 << 0,
    // 선택 mip을 읽을 수 없거나, 필수 mip이 아직 다 상주하지 않았다.
    OptionalMips = 1 << 1,
    // 전송이 실패한 mip이다. 텍스처의 판이 바뀌거나 ClearFailures를 부르면 풀린다.
    Failure = 1 << 2,
    // 장치에 더 큰 텍스처를 만들 메모리가 없었다(ResidencyPlanner::SetMemoryLimit).
    Memory = 1 << 3,
};

constexpr MipLimitReason operator|(MipLimitReason left, MipLimitReason right) noexcept {
    return static_cast<MipLimitReason>(static_cast<uint8>(left) | static_cast<uint8>(right));
}

// value에 reason이 들어 있는지다.
constexpr bool HasLimit(MipLimitReason value, MipLimitReason reason) noexcept {
    return (static_cast<uint8>(value) & static_cast<uint8>(reason)) != 0;
}

// 마지막으로 끝난 계산이 텍스처 하나에 내린 결정이다(진단용).
struct TextureResidency {
    // 허용 범위와, 최대를 낮춘 이유다.
    uint32 minMips = 0;
    uint32 maxMips = 0;
    MipLimitReason limits = MipLimitReason::None;

    // 보이는 쓰임과 숨은 쓰임이 요구한 mip 수다. 이상적 mip 수는 둘 가운데 큰 값이다.
    uint32 visibleMips = 0;
    uint32 hiddenMips = 0;
    uint32 idealMips = 0;
    // 예산을 나눈 뒤의 mip 수다. 이상적 mip 수보다 작으면 예산이 모자라 깎은 것이고, 크면 이미
    // 상주한 mip을 남겨 둔 것이다.
    uint32 budgetedMips = 0;

    // 계산할 때의 상주 mip 수와 진행 중인 전송의 목표다.
    uint32 residentMips = 0;
    uint32 requestedMips = 0;

    int32 retentionPriority = 0;
    int32 loadPriority = 0;
    // 요구가 최대 해상도를 크게 넘어서, 다 올려도 흐릿하게 보인다.
    bool looksLowResolution = false;
    // 필요한 크기를 아직 모르는 기록이 있어(그 World에 관찰 지점이 있은 적이 없거나 계산 도중에
    // 더했다) 지금 있는 mip을 지켰다.
    bool sizeUnknown = false;

    constexpr uint32 DroppedMips() const noexcept {
        return idealMips > budgetedMips ? idealMips - budgetedMips : 0;
    }
};

// 마지막으로 끝난 계산의 전체 값이다(진단용).
struct ResidencyStats {
    usize textureCount = 0;
    usize useCount = 0;
    // 이상적 mip, 예산을 나눈 mip, 상주 mip이 차지하는 바이트다.
    uint64 requiredBytes = 0;
    uint64 budgetedBytes = 0;
    uint64 residentBytes = 0;
    // 계획이 나눌 수 있는 양이다. 풀(장치에 맞춘 것)에서 비스트리밍과 여유분, 고정분을 뺀 값이다.
    // 비스트리밍이 줄어든 만큼은 천천히 늘고, 고정분이 줄어든 만큼은 바로 는다.
    uint64 effectiveBudgetBytes = 0;
    // 비스트리밍이 조금 줄거나 장치의 자리가 조금 늘어, 이대로 이어지면 곧 예산에 돌려줄 바이트다.
    // 0이 아니면 프레임이 지나는 것만으로 결과가 바뀐다.
    uint64 growingBudgetBytes = 0;
    // 예산 때문에 깎은 mip의 수와, 필요 없지만 예산이 남아 그대로 둔 mip의 수다.
    uint64 droppedMips = 0;
    uint64 keptMips = 0;
    // 승인한 pin 때문에 더 지켜야 하는 바이트다. budgetedBytes에 들어 있다.
    uint64 pinnedBytes = 0;
    // 임시 상한 때문에 이번에 내지 못한 전송의 수다.
    usize deferredTransfers = 0;
    // deferredTransfers 가운데 내림이다.
    usize deferredStreamOuts = 0;
    // 내려야 하지만 앞서 내림이 실패해 요청하지 않은 텍스처의 수다.
    usize failedStreamOuts = 0;
    // 지금은 화면 밖이지만 아직 보이는 것으로 치는 기록의 수다. 0이 아니면 프레임이 지나는 것만으로
    // 결과가 바뀐다.
    usize expiringUses = 0;
};

} // namespace rocks::streaming
