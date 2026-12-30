#include "TextureStreamingCapture.h"

#include "TextureStreamingTotal.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/File.h>
#include <WorldIntegration/Textures/TextureStreamer.h>

namespace sandbox {

using namespace rocks;

namespace TextureStreamingCapture_cpp {

namespace {

constexpr LogCategory LogTextureStreamingCapture{"Sandbox.TextureStreaming"};
constexpr StringView SettingsTag = "Sandbox texture streaming capture";
constexpr StringView MipBiasName = "render.texture_streaming.mip_bias";
constexpr StringView PoolSizeName = "render.texture_streaming.pool_size_mb";

// 바꾼 설정은 다음 프레임에 전해지고 그다음 계산에 든다. 그 전의 "가라앉음"을 세지 않도록 이만큼
// 이어서 본다.
constexpr uint32 SettledFrameCount = 4;
// pin을 철회시키는 풀의 크기(MiB)다. 0은 끝이 없다는 뜻이다.
constexpr uint64 RevokingPoolSize = 1;

Result<void> Fail(ErrorCode code) noexcept {
    return Result<void>::Failure(code);
}

const char* PinStateName(TexturePinState state) noexcept {
    switch (state) {
    case TexturePinState::Waiting:
        return "waiting";
    case TexturePinState::Loading:
        return "loading";
    case TexturePinState::Ready:
        return "ready";
    case TexturePinState::Rejected:
        return "rejected";
    case TexturePinState::Failed:
        return "failed";
    case TexturePinState::Released:
        return "released";
    }

    return "unknown";
}

} // namespace

} // namespace TextureStreamingCapture_cpp

Result<void> TextureStreamingCapture::Assign(config::ConfigContext& settings, StringView name,
                                             uint64 value) noexcept {
    using namespace TextureStreamingCapture_cpp;
    char storage[32];
    FixedStringBuilder text{Span<char>(storage)};
    (void)text.TryAppendFormat("{}", value);
    auto changed =
        settings.AddAssignment(config::ConfigLayer::Console, SettingsTag, name, text.View());
    if (!changed) {
        Log::Error(LogTextureStreamingCapture, "{Name} could not be changed: {Error}", name,
                   ErrorCodeName(changed.Error()));
    }

    return changed;
}

Result<void> TextureStreamingCapture::Restore(config::ConfigContext& settings) noexcept {
    using namespace TextureStreamingCapture_cpp;
    auto changed = settings.Unset(config::ConfigLayer::Console, SettingsTag);
    if (!changed) {
        Log::Error(LogTextureStreamingCapture,
                   "The texture streaming settings could not be restored: {Error}",
                   ErrorCodeName(changed.Error()));
    }

    return changed;
}

Result<bool> TextureStreamingCapture::Update(config::ConfigContext& settings,
                                             TextureRenderCache& textures,
                                             const graphics::Device& device,
                                             uint64 updateNanoseconds) noexcept {
    using namespace TextureStreamingCapture_cpp;
    using Out = Result<bool>;
    if (!HasWork() || step_ == Step::Done) {
        step_ = Step::Done;
        return Out::Success(true);
    }

    // 바꾼 옛 텍스처를 GPU가 다 쓰고 돌려줄 때까지 기다려야 메모리를 견줄 수 있다.
    const bool isSettled =
        textures.Streamer().IsSettled() && device.QueryMemoryUsage().retiringStreamedBytes == 0;
    settledFrames_ = isSettled ? settledFrames_ + 1 : 0;
    const Step before = step_;
    Result<void> stepped = Result<void>::Success();
    switch (step_) {
    case Step::Start:
        stepped = Begin(settings, textures, device);
        break;
    case Step::Lowering:
        if (settledFrames_ >= SettledFrameCount) {
            Log::Info(LogTextureStreamingCapture, "Lowered the texture mips by {Mips}",
                      options_.lowerMips);
            stepped = Restore(settings);
            step_ = Step::Restoring;
        }
        break;
    case Step::Pinning:
    case Step::Revoking:
        stepped = StepPin(settings, textures);
        break;
    case Step::Restoring:
        if (settledFrames_ >= SettledFrameCount) {
            Log::Info(LogTextureStreamingCapture, "Raised the texture mips again");
            stepped = CheckMemory(device);
            step_ = Step::Done;
        }
        break;
    case Step::Stopping:
        if (settledFrames_ >= SettledFrameCount) {
            step_ = Step::Done;
        }
        break;
    case Step::Sweeping:
    case Step::Done:
        break;
    }

    // 카메라는 장면이 준비된 프레임부터 움직이므로 시작한 프레임도 잰다.
    if (step_ == Step::Sweeping && sweep_.Measure(textures, device, updateNanoseconds)) {
        Log::Info(LogTextureStreamingCapture, "The camera stopped sweeping");
        step_ = Step::Stopping;
    }

    // 앞 단계에서 가라앉은 프레임을 다음 단계의 것으로 세지 않는다.
    settledFrames_ = step_ == before ? settledFrames_ : 0;
    return stepped ? Out::Success(step_ == Step::Done) : Out::Failure(stepped.Error());
}

Result<void> TextureStreamingCapture::Begin(config::ConfigContext& settings,
                                            TextureRenderCache& textures,
                                            const graphics::Device& device) noexcept {
    using namespace TextureStreamingCapture_cpp;
    if (options_.sweeps) {
        step_ = Step::Sweeping;
        return Result<void>::Success();
    }

    if (settledFrames_ == 0) {
        return Result<void>::Success();
    }

    startBytes_ = device.QueryMemoryUsage().streamedTextureBytes;
    if (options_.lowerMips != 0) {
        step_ = Step::Lowering;
        return Assign(settings, MipBiasName, options_.lowerMips);
    }

    // 읽을 수 있는 수보다 크면 그 수로 본다.
    constexpr uint32 EveryMip = 64;
    auto pin = textures.Pin({.texture = options_.pin, .mips = EveryMip});
    if (!pin) {
        Log::Error(LogTextureStreamingCapture, "Texture {Asset} could not be pinned: {Error}",
                   options_.pin, ErrorCodeName(pin.Error()));
        return Fail(pin.Error());
    }

    pin_ = pin.Value();
    step_ = Step::Pinning;
    return Result<void>::Success();
}

Result<void> TextureStreamingCapture::StepPin(config::ConfigContext& settings,
                                              TextureRenderCache& textures) noexcept {
    using namespace TextureStreamingCapture_cpp;
    const TexturePinStatus status = textures.PinStatus(pin_);
    const auto fail = [&](const char* what) noexcept {
        Log::Error(LogTextureStreamingCapture,
                   "The pin on texture {Asset} is {State} ({Mips} mips): {What}", options_.pin,
                   StringView(PinStateName(status.state)), status.mips, StringView(what));
        return Fail(ErrorCode::DependencyFailed);
    };

    if (step_ == Step::Pinning) {
        if (status.state == TexturePinState::Waiting || status.state == TexturePinState::Loading) {
            return Result<void>::Success();
        }

        if (status.state != TexturePinState::Ready) {
            return fail("the pool has room for it");
        }

        // Ready라는 답이 상주 mip과 맞는지 따로 본다.
        SystemAllocator allocator;
        Array<StreamedTextureState> states(allocator);
        if (auto listed = textures.Streamer().AppendStates(states); !listed) {
            return fail("the resident mips could not be listed");
        }

        bool isWhole = false;
        for (const StreamedTextureState& state : states) {
            isWhole = isWhole || (state.asset == options_.pin && state.mipCount == status.mips &&
                                  state.residentMips == state.mipCount);
        }

        if (!isWhole) {
            return fail("not every mip is resident");
        }

        Log::Info(LogTextureStreamingCapture,
                  "The pin on texture {Asset} is ready with {Mips} mips", options_.pin,
                  status.mips);
        step_ = Step::Revoking;
        return Assign(settings, PoolSizeName, RevokingPoolSize);
    }

    if (status.state == TexturePinState::Failed || status.state == TexturePinState::Released) {
        return fail("a smaller pool must only reject it");
    }

    // 풀이 줄어 모두 꼬리로 내려간 뒤에 되돌린다.
    if (status.state != TexturePinState::Rejected || settledFrames_ < SettledFrameCount) {
        return Result<void>::Success();
    }

    if (!status.wasApproved) {
        return fail("the status forgot that it had been approved");
    }

    Log::Info(LogTextureStreamingCapture, "The smaller pool revoked the pin on texture {Asset}",
              options_.pin);
    textures.Unpin(pin_);
    step_ = Step::Restoring;
    return Restore(settings);
}

Result<void> TextureStreamingCapture::CheckMemory(const graphics::Device& device) const noexcept {
    using namespace TextureStreamingCapture_cpp;
    const uint64 bytes = device.QueryMemoryUsage().streamedTextureBytes;
    if (bytes == startBytes_) {
        return Result<void>::Success();
    }

    Log::Error(LogTextureStreamingCapture,
               "Streamed textures use {Bytes} bytes of device memory after the mips came back, "
               "not the {Start} bytes from before",
               bytes, startBytes_);
    return Fail(ErrorCode::DependencyFailed);
}

const char* TextureStreamingCapture::StepName() const noexcept {
    switch (step_) {
    case Step::Start:
        return "texture streaming to settle";
    case Step::Lowering:
        return "the texture mips to go down";
    case Step::Sweeping:
        return "the camera sweep to end";
    case Step::Pinning:
        return "the pinned mips";
    case Step::Revoking:
        return "the pin to be rejected";
    case Step::Restoring:
        return "the texture mips to come back";
    case Step::Stopping:
        return "texture streaming to settle after the camera sweep";
    case Step::Done:
        break;
    }

    return "nothing";
}

Result<void> TextureStreamingCapture::WriteReport(TextureRenderCache& textures) const noexcept {
    using namespace TextureStreamingCapture_cpp;
    SystemAllocator allocator;
    Array<StreamedTextureState> states(allocator);
    StringBuilder<> text(allocator);
    TextureStreamer& streamer = textures.Streamer();
    Result<void> written = streamer.AppendStates(states);
    for (usize index = 0; written && index < states.Size(); ++index) {
        const StreamedTextureState& state = states[index];
        written = text.TryAppendFormat("texture {} {} {} {} {} {} {}\n", state.asset,
                                       state.mipCount, state.residentMips, state.fixedMips,
                                       state.idealMips, state.budgetedMips, state.residentBytes);
    }

    const TextureStreamerStats stats = streamer.Stats();
    uint64 totals[TextureStreamingTotalCount] = {};
    const auto set = [&totals](TextureStreamingTotal total, uint64 value) noexcept {
        totals[static_cast<usize>(total)] = value;
    };
    set(TextureStreamingTotal::Settled, streamer.IsSettled() ? 1u : 0u);
    set(TextureStreamingTotal::NonStreamingBytes, textures.NonStreamingBytes());
    set(TextureStreamingTotal::FixedBytes, stats.fixedBytes);
    set(TextureStreamingTotal::RequiredBytes, stats.plan.requiredBytes);
    set(TextureStreamingTotal::BudgetedBytes, stats.plan.budgetedBytes);
    set(TextureStreamingTotal::ResidentBytes, stats.plan.residentBytes);
    set(TextureStreamingTotal::EffectiveBudgetBytes, stats.plan.effectiveBudgetBytes);
    set(TextureStreamingTotal::DroppedMips, stats.plan.droppedMips);
    set(TextureStreamingTotal::KeptMips, stats.plan.keptMips);
    set(TextureStreamingTotal::Grown, stats.transfers.grown);
    set(TextureStreamingTotal::Shrunk, stats.transfers.completed - stats.transfers.grown);
    set(TextureStreamingTotal::Failed, stats.transfers.failed);
    sweep_.CopyTotals(Span<uint64>(totals));
    for (usize index = 0; written && index < TextureStreamingTotalCount; ++index) {
        const char* name = TextureStreamingTotalName(static_cast<TextureStreamingTotal>(index));
        written = text.TryAppendFormat("{} {}\n", StringView(name), totals[index]);
    }

    if (written) {
        platform::File file;
        const bool saved = file.Open(options_.reportPath, platform::FileOpenMode::CreateAlways) &&
                           file.WriteAll(text.CString(), text.ByteCount()).status && file.Close();
        written = saved ? Result<void>::Success() : Result<void>::Failure(ErrorCode::IoError);
    }

    if (!written) {
        Log::Error(LogTextureStreamingCapture,
                   "The texture streaming report {Path} could not be written: {Error}",
                   StringView(options_.reportPath), ErrorCodeName(written.Error()));
    }

    return written;
}

} // namespace sandbox
