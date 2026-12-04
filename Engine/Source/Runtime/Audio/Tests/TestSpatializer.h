#pragma once

#include <Audio/AudioSpatializer.h>

// 시험용 공간화 plugin이다(Docs/Design/AudioSystem 3.55.2절 — 엔진 실행 파일에는 넣지 않는다).
// 원천 첫 채널을 청자 기준 원천 위치의 y 부호로 L(y ≤ 0) 또는 R(y > 0) 한쪽에만 낸다. hook 호출
// 순서를 기록하고, external 표지·MaxChannels를 고를 수 있다.
namespace rocks::audio::audiotest {

enum class SpatializerEvent : uint8 {
    Init,
    Process,
    Release,
    AllProcessed
};

class TestSpatializer final : public AudioSpatializer {
public:
    static constexpr uint32 MaxEvents = 4096;

    explicit TestSpatializer(bool external = false, uint32 maxChannels = 1) noexcept
        : external_(external), maxChannels_(maxChannels) {
    }

    Result<void> Initialize(const AudioSpatializerInit& init) noexcept override {
        init_ = init;
        ++initializeCalls_;
        return Result<void>::Success();
    }

    uint32 MaxChannels() const noexcept override {
        return maxChannels_;
    }

    bool IsExternalSend() const noexcept override {
        return external_;
    }

    void OnInitVoice(uint32 voice, uint32 channels,
                     const AudioSpatializerSettings* settings) noexcept override {
        lastVoice_ = voice;
        lastChannels_ = channels;
        lastSettings_ = settings;
        Record(SpatializerEvent::Init);
    }

    void OnReleaseVoice(uint32 voice) noexcept override {
        lastVoice_ = voice;
        Record(SpatializerEvent::Release);
    }

    void Process(uint32 voice, const AudioSpatialParams& params, const PlanarConstView& input,
                 const PlanarView& output) noexcept override {
        lastVoice_ = voice;
        lastParams_ = params;
        const uint32 side = params.emitterPosition.y > 0.0f ? 1u : 0u;
        for (uint32 frame = 0; frame < input.frameCount; ++frame) {
            output.channels[side][frame] = input.channels[0][frame];
        }

        Record(SpatializerEvent::Process);
    }

    void OnAllVoicesProcessed() noexcept override {
        Record(SpatializerEvent::AllProcessed);
    }

    uint32 EventCount() const noexcept {
        return eventCount_;
    }

    SpatializerEvent Event(uint32 index) const noexcept {
        return events_[index];
    }

    uint32 Count(SpatializerEvent event) const noexcept {
        uint32 count = 0;
        for (uint32 index = 0; index < eventCount_; ++index) {
            count += events_[index] == event ? 1u : 0u;
        }

        return count;
    }

    uint32 InitializeCalls() const noexcept {
        return initializeCalls_;
    }

    const AudioSpatializerInit& InitArgs() const noexcept {
        return init_;
    }

    uint32 LastChannels() const noexcept {
        return lastChannels_;
    }

    const AudioSpatializerSettings* LastSettings() const noexcept {
        return lastSettings_;
    }

    const AudioSpatialParams& LastParams() const noexcept {
        return lastParams_;
    }

private:
    void Record(SpatializerEvent event) noexcept {
        if (eventCount_ < MaxEvents) {
            events_[eventCount_++] = event;
        }
    }

    bool external_ = false;
    uint32 maxChannels_ = 1;
    AudioSpatializerInit init_;
    uint32 initializeCalls_ = 0;
    uint32 lastVoice_ = 0;
    uint32 lastChannels_ = 0;
    const AudioSpatializerSettings* lastSettings_ = nullptr;
    AudioSpatialParams lastParams_;
    SpatializerEvent events_[MaxEvents] = {};
    uint32 eventCount_ = 0;
};

} // namespace rocks::audio::audiotest
