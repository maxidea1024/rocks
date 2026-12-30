#pragma once

#include <Audio/AudioBuffer.h>
#include <Audio/AudioStreamRing.h>
#include <Base/NumericLimits.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>

// 절차 원본 생성기다(Docs/Design/AudioSystem 3.57.8·3.57.11절 — UE ISoundGenerator·
// USoundWaveProcedural 대응). 믹서는 생성기를 clip 칸의 한 종류로 등록하고(RegisterGenerator),
// voice resampler가 요구하는 frame을 칸의 FIFO로 받아 늘 1배속으로 생성하게 한다(pitch·rate 변환은
// clip과 같은 voice resampler).
//
// 계약(AudioRT에서 부른다 — 무할당·무잠금·유한 시간):
// - Generate(out)는 out.frameCount frame을 늘 다 채운다. 낼 것이 없으면 0으로 채운다(UE "Generators
//   are responsible to zero memory").
// - EndFrame()은 끝을 아는 순간부터 생성 누계 frame 번호(그 frame부터 소리가 없다 — 앞 frame까지가
//   재생된다)이고, 모르면 NoGeneratorEndFrame이다. 한 번 정하면 바꾸지 않는다(Reset 전까지).
// - Reset()은 처음 상태로 되돌린다(같은 생성기를 다시 재생할 때 Play 적용 블록에 부른다).
//
// 사용 예(게임이 만드는 생성기):
//   class Tone final : public audio::AudioGenerator { ... Generate가 사인을 쓴다 ... };
//   auto id = mixer.RegisterGenerator(UniquePtr<AudioGenerator>(Move(tone)), allocator);
namespace rocks::audio {

// 끝을 모른다(무한 — Stop까지).
inline constexpr uint64 NoGeneratorEndFrame = NumericLimits<uint64>::Max();

class ROCKS_AUDIO_API AudioGenerator {
public:
    virtual ~AudioGenerator() = default;

    // 출력 채널(1·2·4·6·8 — clip 배치)과 rate(clip rate 범위)다. 등록 뒤 바뀌지 않는다.
    virtual uint32 Channels() const noexcept = 0;
    virtual uint32 SampleRate() const noexcept = 0;

    // out(채널 = Channels())의 frame을 다 채운다(AudioRT).
    virtual void Generate(const PlanarView& out) noexcept = 0;

    // 끝 frame 번호(생성 누계)다. 모르면 NoGeneratorEndFrame이다(AudioRT).
    virtual uint64 EndFrame() const noexcept = 0;

    // 처음 상태로 되돌린다(AudioRT — 무할당).
    virtual void Reset() noexcept = 0;
    // 이 생성기를 읽는 voice가 mixFrame(믹스 frame)에 시작했고 그 frame에 생성 frame sourceFrame을
    // 낸다(AudioRT — 재생 시작 블록, Reset 뒤·첫 Generate 앞). 생성 frame을 믹스 시간에 맞추는
    // 생성기(SoundGraph BeatClock — 3.57.44절 f7e)가 쓴다. 기본은 아무것도 하지 않는다.
    virtual void Started(uint64 mixFrame, uint64 sourceFrame) noexcept {
        (void)mixFrame;
        (void)sourceFrame;
    }
};

// PCM 큐다(3.57.11절 — UE USoundWaveProcedural::QueueAudio). 게임 스레드 하나가 planar float를
// 넣고(Queue), 생성기(AudioRT)가 꺼낸다. 비면 0을 내고 굶음을 센다(끝내지 않는다). Finish 뒤 큐가
// 비면 끝이다. Reset은 큐를 비우는 요청이다(소비자가 다음 Generate에서 비운다).
//
// 스레드: Queue·Finish·RequestReset·계수 읽기는 생산자 스레드 하나(보통 게임 스레드), 소비자
// 함수는 생성기(AudioRT)만 부른다.
class ROCKS_AUDIO_API AudioPcmQueue {
public:
    // channels는 1·2·4·6·8, sampleRate는 clip rate 범위, capacityFrames는 스트림 링 범위
    // (StreamRingMinFrames–StreamRingMaxFrames)다. 밖이면 InvalidArgument, 할당 실패 OutOfMemory.
    [[nodiscard]] static Result<SharedPtr<AudioPcmQueue>> TryCreate(Allocator& allocator,
                                                                    uint32 channels,
                                                                    uint32 sampleRate,
                                                                    uint32 capacityFrames) noexcept;

    AudioPcmQueue(UniquePtr<AudioStreamRing> ring, uint32 sampleRate) noexcept;

    uint32 Channels() const noexcept {
        return ring_->ChannelCount();
    }

    uint32 SampleRate() const noexcept {
        return sampleRate_;
    }

    // --- 생산자 ---

    // pcm(채널 = Channels())을 다 넣거나 하나도 넣지 않는다. 자리가 모자라면
    // CapacityExceeded(조용히 버리지 않는다), 채널이 다르거나 Finish 뒤면 InvalidArgument, 비유한
    // 표본은 CorruptData다(그 뒤 큐는 끝 상태다 — 스트림 링 규칙).
    Result<void> Queue(const PlanarConstView& pcm) noexcept;

    // 지금 넣을 수 있는 frame 수다.
    uint32 WritableFrames() const noexcept {
        return ring_->WritableFrames();
    }

    // 더 넣지 않는다(큐가 비면 생성기가 끝난다).
    void Finish() noexcept;

    // 큐를 비우라고 요청한다(소비자가 다음 Generate 앞에서 비운다 — 그 뒤 넣은 PCM은 남는다).
    void RequestReset() noexcept;

    // 굶은(0으로 채운) frame 누계와 굶기 시작한 횟수다(relaxed — 진단·재생 이벤트).
    uint64 StarvedFrames() const noexcept;
    uint64 StarvedEpisodes() const noexcept;

    // --- 소비자(생성기) ---

    // out을 큐에서 채우고 모자라면 0으로 채운다. 끝(Finish 뒤 비었음)이면 그 생성 누계 frame을
    // endFrame에 둔다(아니면 그대로).
    void Fill(const PlanarView& out, uint64 generated, uint64& endFrame) noexcept;

    // 소비자가 처음 상태로 되돌린다(남은 PCM을 버린다 — 재생 재시작).
    void ConsumerReset() noexcept;

    // 큐를 읽는 생성기가 있는지다(큐 하나는 생성기 하나만 읽는다 — 제어 쪽에서만 부른다:
    // CreatePcmQueueGenerator가 잡고 그 생성기를 놓을 때 푼다).
    bool HasConsumer() const noexcept {
        return consumerActive_;
    }

    void SetConsumer(bool active) noexcept {
        consumerActive_ = active;
    }

private:
    UniquePtr<AudioStreamRing> ring_;
    uint32 sampleRate_ = 0;
    // 소비자가 마지막으로 처리한 reset 요청 번호와 생산자 요청 번호다.
    uint64 resetRequests_ = 0;
    uint64 resetsDone_ = 0;
    uint64 starvedFrames_ = 0;
    uint64 starvedEpisodes_ = 0;
    bool starving_ = false;
    bool consumerActive_ = false;
};

// 큐를 원본으로 쓰는 생성기를 만든다(제어 쪽 — 할당). 오류: queue null InvalidArgument, 이미 그
// 큐를 읽는 생성기가 있음 Busy, 할당 실패.
ROCKS_AUDIO_API Result<UniquePtr<AudioGenerator>>
CreatePcmQueueGenerator(SharedPtr<AudioPcmQueue> queue, Allocator& allocator) noexcept;

} // namespace rocks::audio
