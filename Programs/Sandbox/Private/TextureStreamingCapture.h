#pragma once

#include <Config/ConfigContext.h>
#include <Core/Result.h>
#include <Graphics/Device.h>
#include <WorldIntegration/Textures/TextureRenderCache.h>

#include "TextureStreamingCaptureOptions.h"
#include "TextureStreamingSweep.h"

namespace sandbox {

// 텍스처 스트리밍을 움직였다가 가라앉힌 뒤 찍는 캡처의 진행과 보고다(Docs/Design/TextureStreaming
// 5.9.2·5.10.7절). 단계는 프레임 수가 아니라 스트리밍의 상태를 보고 넘어간다.
//
// 사용 예(장면이 준비된 뒤, 텍스처 캐시를 갱신한 프레임마다):
//   TextureStreamingCapture streaming({.lowerMips = 3, .reportPath = "states.txt"});
//   auto ready = streaming.Update(*engine.Settings(), textures, device, updateNanoseconds);
//   if (ready && ready.Value()) { captureFrame = frame + settleFrames; }
//   ...
//   streaming.WriteReport(textures);  // 찍은 뒤
//
// 게임 스레드 전용이다. 이 객체가 건 pin은 도중에 그만두면 텍스처 캐시가 끝날 때 없어진다.
class TextureStreamingCapture {
public:
    explicit TextureStreamingCapture(const TextureStreamingCaptureOptions& options) noexcept
        : options_(options) {
    }

    bool HasReport() const noexcept {
        return options_.reportPath != nullptr;
    }

    // 찍기 전에 할 일이 있는가다.
    bool HasWork() const noexcept {
        return options_.lowerMips != 0 || options_.sweeps || !options_.pin.IsNull();
    }

    // 다음 단계로 넘어갈 수 있으면 넘어간다. updateNanoseconds는 이 프레임에
    // TextureRenderCache::Update가 쓴 시간이다. 돌려주는 값은 찍을 상태에 이르렀는지다. 이른
    // 뒤에는 늘 참이다.
    // 오류(Error 로그): 설정을 넣지 못하거나 pin을 걸지 못함(그 오류), pin이 해야 할 답을 주지
    // 않거나 되돌린 뒤 장치 메모리가 처음과 다름 DependencyFailed.
    rocks::Result<bool> Update(rocks::config::ConfigContext& settings,
                               rocks::TextureRenderCache& textures,
                               const rocks::graphics::Device& device,
                               rocks::uint64 updateNanoseconds) noexcept;

    // 지금 기다리는 일의 이름이다(영어). 상한까지 끝나지 않았을 때 로그에 적는다.
    const char* StepName() const noexcept;

    // 등록한 텍스처마다의 mip 수와 합계를 파일로 쓴다. 로그는 줄이 많으면 잘리므로 파일을 쓴다. 첫
    // 줄부터 `texture <AssetId> <전체> <상주> <고정> <요구> <예산> <바이트>`이고, 뒤에
    // `<이름> <값>` 줄이 온다. 오류(Error 로그): 할당 실패, 파일 IO 오류 IoError.
    rocks::Result<void> WriteReport(rocks::TextureRenderCache& textures) const noexcept;

private:
    enum class Step : rocks::uint8 {
        Start,
        // mip을 내리는 중이다.
        Lowering,
        Sweeping,
        // pin이 준비되기를, 그다음에는 철회되기를 기다린다.
        Pinning,
        Revoking,
        // 되돌린 뒤 다시 다 올라오기를 기다린다.
        Restoring,
        // 왕복이 끝난 뒤 가라앉기를 기다린다.
        Stopping,
        Done
    };

    // Console 층에 설정 하나를 넣거나, 넣은 것을 뺀다.
    static rocks::Result<void> Assign(rocks::config::ConfigContext& settings,
                                      rocks::StringView name, rocks::uint64 value) noexcept;
    static rocks::Result<void> Restore(rocks::config::ConfigContext& settings) noexcept;

    rocks::Result<void> Begin(rocks::config::ConfigContext& settings,
                              rocks::TextureRenderCache& textures,
                              const rocks::graphics::Device& device) noexcept;
    rocks::Result<void> StepPin(rocks::config::ConfigContext& settings,
                                rocks::TextureRenderCache& textures) noexcept;
    // 되돌린 뒤 스트리밍 텍스처의 장치 메모리가 처음과 같은지 본다.
    rocks::Result<void> CheckMemory(const rocks::graphics::Device& device) const noexcept;

    TextureStreamingCaptureOptions options_;
    Step step_ = Step::Start;
    // 가라앉은 프레임이 이어진 수다.
    rocks::uint32 settledFrames_ = 0;
    // 시작할 때 장치의 스트리밍 텍스처 바이트다.
    rocks::uint64 startBytes_ = 0;
    rocks::TexturePinId pin_;
    TextureStreamingSweep sweep_;
};

} // namespace sandbox
