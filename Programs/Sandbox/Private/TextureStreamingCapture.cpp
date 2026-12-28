#include "TextureStreamingCapture.h"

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

// 바꾼 설정은 다음 프레임에 전해지고 그다음 계산에 든다. 그 전의 "가라앉음"을 세지 않도록 이만큼
// 이어서 본다.
constexpr uint32 SettledFrameCount = 4;

} // namespace

} // namespace TextureStreamingCapture_cpp

Result<bool> TextureStreamingCapture::Update(config::ConfigContext& settings,
                                             bool isSettled) noexcept {
    using namespace TextureStreamingCapture_cpp;
    using Out = Result<bool>;
    if (lowerMips_ == 0 || step_ == Step::Done) {
        step_ = Step::Done;
        return Out::Success(true);
    }

    settledFrames_ = isSettled ? settledFrames_ + 1 : 0;
    if (step_ != Step::Start && settledFrames_ < SettledFrameCount) {
        return Out::Success(false);
    }

    settledFrames_ = 0;
    if (step_ == Step::Raising) {
        Log::Info(LogTextureStreamingCapture, "Raised the texture mips again");
        step_ = Step::Done;
        return Out::Success(true);
    }

    Result<void> changed = Result<void>::Success();
    if (step_ == Step::Start) {
        char text[16];
        FixedStringBuilder value{Span<char>(text)};
        (void)value.TryAppendFormat("{}", lowerMips_);
        changed = settings.AddAssignment(config::ConfigLayer::Console, SettingsTag, MipBiasName,
                                         value.View());
        step_ = Step::Lowering;
    } else {
        Log::Info(LogTextureStreamingCapture, "Lowered the texture mips by {Mips}", lowerMips_);
        changed = settings.Unset(config::ConfigLayer::Console, SettingsTag);
        step_ = Step::Raising;
    }

    if (!changed) {
        Log::Error(LogTextureStreamingCapture, "{Name} could not be changed: {Error}", MipBiasName,
                   ErrorCodeName(changed.Error()));
        return Out::Failure(changed.Error());
    }

    return Out::Success(false);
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
    struct Total {
        const char* name;
        uint64 value;
    };
    const Total totals[] = {{"settled", streamer.IsSettled() ? 1u : 0u},
                            {"non_streaming_bytes", textures.NonStreamingBytes()},
                            {"fixed_bytes", stats.fixedBytes},
                            {"required_bytes", stats.plan.requiredBytes},
                            {"budgeted_bytes", stats.plan.budgetedBytes},
                            {"resident_bytes", stats.plan.residentBytes},
                            {"effective_budget_bytes", stats.plan.effectiveBudgetBytes},
                            {"dropped_mips", stats.plan.droppedMips},
                            {"kept_mips", stats.plan.keptMips},
                            {"grown", stats.transfers.grown},
                            {"shrunk", stats.transfers.completed - stats.transfers.grown},
                            {"failed", stats.transfers.failed}};
    for (const Total& total : totals) {
        if (written) {
            written = text.TryAppendFormat("{} {}\n", StringView(total.name), total.value);
        }
    }

    if (written) {
        platform::File file;
        const bool saved = file.Open(reportPath_, platform::FileOpenMode::CreateAlways) &&
                           file.WriteAll(text.CString(), text.ByteCount()).status && file.Close();
        written = saved ? Result<void>::Success() : Result<void>::Failure(ErrorCode::IoError);
    }

    if (!written) {
        Log::Error(LogTextureStreamingCapture,
                   "The texture streaming report {Path} could not be written: {Error}",
                   StringView(reportPath_), ErrorCodeName(written.Error()));
    }

    return written;
}

} // namespace sandbox
