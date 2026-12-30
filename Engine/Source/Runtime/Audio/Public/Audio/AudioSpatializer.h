#pragma once

#include <Audio/AudioBuffer.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/HostServiceKey.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>

// 외부 공간화 plugin(HRTF·binaural) 인터페이스다(Docs/Design/AudioSystem 3.55.2절 — UE
// IAudioSpatialization 대응). 엔진은 HRTF 알고리즘을 담지 않는다. plugin 모듈이 이 인터페이스를
// 구현하고, 장치(믹서)마다 인스턴스 하나를 믹서 설정(AudioMixerConfig::spatializer)으로 넘긴다.
//
// 스레드: Initialize·MaxChannels·IsExternalSend는 믹서를 만들 때 제어 스레드에서 부른다. 나머지
// hook은 렌더 스레드(AudioRT, Inline이면 렌더 호출자)에서 부른다 — 잠금·할당·IO 금지(효과와 같다).
//
// 사용 예(plugin 쪽):
//   class MySpatializer final : public AudioSpatializer {
//       Result<void> Initialize(const AudioSpatializerInit& init) noexcept override { ... }
//       void Process(uint32 voice, const AudioSpatialParams& params, const PlanarConstView& in,
//                    const PlanarView& out) noexcept override { ... HRTF ... }
//       ...
//   };
namespace rocks::audio {

// plugin 출력 채널 수다(stereo — UE ProcessAudio 출력).
inline constexpr uint32 SpatializerOutputChannels = 2;

// plugin이 받을 수 있는 원천 채널 수 상한이다(UE GetMaxSupportedChannels는 1 또는 2).
inline constexpr uint32 MaxSpatializerChannels = 2;

// Initialize 인자다(UE FAudioPluginInitializationParams).
struct AudioSpatializerInit {
    uint32 sampleRate = 0;
    // 한 번의 Process가 받는 frame 수 상한(믹서 블록 크기)이다. 블록 안 명령 구간 때문에 더 짧게도
    // 부른다.
    uint32 blockFrames = 0;
    uint32 maxVoices = 0;
    uint32 outputChannels = 0;
};

// voice 하나의 plugin 설정이다(에셋 SpatializerSourceSettings의 불변 스냅숏 — plugin은 TypeKey로
// 제 형식인지 확인한 뒤 static_cast한다). 호출자는 OnInitVoice에 넘긴 설정을 그 voice의
// OnReleaseVoice까지(믹서 voice를 놓을 때까지) 살려 둔다.
class ROCKS_AUDIO_API AudioSpatializerSettings {
public:
    virtual ~AudioSpatializerSettings() noexcept = default;

    // 설정 형식 키다(plugin마다 고유한 값).
    virtual uint64 TypeKey() const noexcept = 0;
};

// 공간 파라미터다(UE FSpatializationParams — NormalizedOmniRadius·AudioClock 없음). 위치는 UE 축·
// cm다. 청자 기준 위치는 청자 회전의 역으로 옮긴 값이다(+X 앞, +Y 오른쪽, +Z 위).
struct AudioSpatialParams {
    // 청자 세계 위치·회전이다.
    Vec3 listenerPosition;
    Quat listenerRotation;
    // 청자 기준 원천 위치와 원천 세계 위치·회전, 지난 게시의 원천 세계 회전이다.
    Vec3 emitterPosition;
    Vec3 emitterWorldPosition;
    Quat emitterWorldRotation;
    Quat lastEmitterWorldRotation;
    // stereo 원천의 L·R 채널 위치(청자 기준)다.
    Vec3 leftChannelPosition;
    Vec3 rightChannelPosition;
    // 청자–원천 거리와 감쇠에 쓴 거리(재정의가 있으면 다르다), 비공간화 비율([0, 1] — 1이면
    // 2D)이다.
    float distance = 0.0f;
    float attenuationDistance = 0.0f;
    float nonSpatializedAmount = 0.0f;
};

class ROCKS_AUDIO_API AudioSpatializer {
public:
    virtual ~AudioSpatializer() noexcept = default;

    // 장치를 열 때 한 번 부른다(제어 스레드). 실패하면 믹서 생성이 그 오류로 실패한다.
    virtual Result<void> Initialize(const AudioSpatializerInit& init) noexcept = 0;

    // 받을 수 있는 원천 채널 수(1 또는 2 — UE GetMaxSupportedChannels)다.
    virtual uint32 MaxChannels() const noexcept = 0;

    // plugin이 소리를 따로 내는지다(UE bSpatializationIsExternalSend). 참이면 믹서는 Process의
    // output을 쓰지 않고, 그 재생의 남은 send 원천은 2D 채널 맵이다.
    virtual bool IsExternalSend() const noexcept = 0;

    // plugin voice가 시작하는 블록의 렌더 전에 부른다(voice는 믹서 voice 색인, channels는 원천
    // 채널 수, settings는 없으면 nullptr).
    virtual void OnInitVoice(uint32 voice, uint32 channels,
                             const AudioSpatializerSettings* settings) noexcept = 0;

    // plugin voice가 끝날 때 부른다(OnInitVoice마다 한 번).
    virtual void OnReleaseVoice(uint32 voice) noexcept = 0;

    // 원천(LPF·HPF·거리 감쇠 뒤, 원천 채널)을 공간화해 output(SpatializerOutputChannels 채널, 0으로
    // 비운 상태)에 쓴다. 두 view의 frame 수는 같다.
    virtual void Process(uint32 voice, const AudioSpatialParams& params,
                         const PlanarConstView& input, const PlanarView& output) noexcept = 0;

    // 블록에서 모든 voice 렌더와 신호 버스 처리 뒤, 믹스 버스 처리 전에 한 번 부른다.
    virtual void OnAllVoicesProcessed() noexcept = 0;
};

// plugin 인스턴스 하나를 만드는 함수다(UE
// IAudioSpatializationFactory::CreateNewSpatializationPlugin).
using AudioSpatializerFactory =
    Result<UniquePtr<AudioSpatializer>> (*)(Allocator& allocator) noexcept;

// 등록부의 이름 칸 수다.
inline constexpr uint32 MaxSpatializerFactories = 8;

// 호스트가 HostServices에 올리는 공간화 plugin 등록부다(3.55.2절 — 디코더 등록부와 같은 방식).
// plugin 모듈의 Startup이 이름으로 factory를 넣고, 엔진이 장치를 열 때 CVar
// audio.spatialization.plugin의 이름으로 찾는다. 등록·조회는 로더 스레드에서 한다.
//
// 사용 예(plugin 모듈 Startup):
//   if (auto* registry = context.Services().Find<AudioSpatializerRegistry>()) {
//       (void)registry->SetFactory("myhrtf", &CreateMySpatializer);
//   }
class AudioSpatializerRegistry final {
public:
    // name의 factory를 넣거나 바꾼다(factory가 nullptr이면 지운다 — 모듈 Shutdown). name은
    // 등록부보다 오래 사는 저장소여야 한다(보통 문자열 리터럴). 빈 이름은 InvalidArgument, 칸이
    // 차면 CapacityExceeded.
    Result<void> SetFactory(StringView name, AudioSpatializerFactory factory) noexcept {
        if (name.IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        uint32 free = MaxSpatializerFactories;
        for (uint32 index = 0; index < MaxSpatializerFactories; ++index) {
            if (factories_[index] != nullptr && names_[index] == name) {
                factories_[index] = factory;
                return Result<void>::Success();
            }

            if (factories_[index] == nullptr && free == MaxSpatializerFactories) {
                free = index;
            }
        }

        if (factory == nullptr) {
            return Result<void>::Success();
        }

        if (free == MaxSpatializerFactories) {
            return Result<void>::Failure(ErrorCode::CapacityExceeded);
        }

        names_[free] = name;
        factories_[free] = factory;
        return Result<void>::Success();
    }

    // name의 factory다. 없으면 nullptr이다.
    AudioSpatializerFactory Find(StringView name) const noexcept {
        for (uint32 index = 0; index < MaxSpatializerFactories; ++index) {
            if (factories_[index] != nullptr && names_[index] == name) {
                return factories_[index];
            }
        }

        return nullptr;
    }

private:
    StringView names_[MaxSpatializerFactories] = {};
    AudioSpatializerFactory factories_[MaxSpatializerFactories] = {};
};

} // namespace rocks::audio

ROCKS_DECLARE_HOST_SERVICE(rocks::audio::AudioSpatializerRegistry, ROCKS_AUDIO_API)
