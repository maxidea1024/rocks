#pragma once

#include "AudioInspectorViewArgs.h"

#include <Base/Types.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

class AudioEngineSubsystem;

} // namespace rocks

namespace rocks::audio {

struct AudioDeviceId;

} // namespace rocks::audio

namespace rocks::editor {

class AudioInspectorValueTable;

// Device 탭의 줄이다(줄의 키이기도 해서 0이 없다).
enum class AudioInspectorDeviceRow : uint8 {
    Device = 1,
    Backend,
    SampleRate,
    Channels,
    BlockFrames,
    Buffers,
    Voices,
    VoiceLimit,
    Streams,
    AverageRenderTime,
    LongestRenderTime,
    RenderLoad,
    Underruns,
    DeviceChanges
};

// Device 탭이 보일 값이다. 글자는 Show 동안 유효하면 된다.
struct AudioInspectorDeviceValues {
    // 비면 이름을 모른다.
    StringView name{};
    StringView backend{};
    // 장치를 열지 못해 소리가 나가지 않는다.
    bool silent = false;
    uint32 sampleRate = 0;
    uint32 channels = 0;
    uint32 blockFrames = 0;
    uint32 buffers = 0;
    uint32 voices = 0;
    uint32 voiceLimit = 0;
    uint32 streams = 0;
    // 블록 하나의 렌더 시간이다(장치를 연 뒤부터).
    uint64 averageRenderNanoseconds = 0;
    uint64 longestRenderNanoseconds = 0;
    // 블록 1000개 가운데 999개가 이 안에 끝난다. 블록 길이의 백분율이고, 재는 범위를 넘으면
    // audio::TimingOverflowPercent다.
    uint32 renderLoadPercent = 0;
    uint64 underruns = 0;
    uint32 deviceChanges = 0;
};

// Audio Inspector의 Device 탭이다(Docs/Design/AudioSystem 3.61.5절): 출력 장치, 형식, voice와
// 스트림, 렌더 시간, 끊김. UI 스레드 전용이다.
//
// 사용 예:
//   (void)device.Initialize();
//   device.Refresh(audio);
class AudioInspectorDeviceView final {
public:
    AudioInspectorDeviceView(Allocator& allocator, const AudioInspectorViewArgs& args) noexcept;
    ~AudioInspectorDeviceView() noexcept;

    // 화면을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    // 엔진의 값을 보인다. 출력이 없는 엔진이면 비운다.
    void Refresh(AudioEngineSubsystem& audio) noexcept;
    void Show(const AudioInspectorDeviceValues& values) noexcept;
    void Clear() noexcept;

    // Initialize 뒤에만 null이 아니다.
    const SharedPtr<AudioInspectorValueTable>& Table() const noexcept {
        return table_;
    }

private:
    // 장치의 이름을 찾는다. 목록을 읽는 데 몇 ms가 걸리므로 장치가 바뀔 때만 한다.
    void FindName(AudioEngineSubsystem& audio, const audio::AudioDeviceId& device,
                  uint32 deviceChanges) noexcept;
    void AddText(AudioInspectorDeviceRow row, StringView text) noexcept;
    void AddValue(AudioInspectorDeviceRow row, uint64 value) noexcept;

    Allocator& allocator_;
    AudioInspectorViewArgs args_;
    SharedPtr<AudioInspectorValueTable> table_;
    // name_이 지금 장치의 이름인지와 그 장치다.
    bool named_ = false;
    uint32 namedChanges_ = 0;
    String namedDevice_;
    String name_;
};

} // namespace rocks::editor
