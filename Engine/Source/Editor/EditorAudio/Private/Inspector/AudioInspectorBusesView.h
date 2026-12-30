#pragma once

#include "AudioInspectorViewArgs.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks {

struct AudioBusMeterSample;
struct AudioSignalBusMeterSample;

} // namespace rocks

namespace rocks::editor {

class AudioInspectorNames;
class AudioInspectorValueTable;

// Buses 탭의 열이다.
enum class AudioInspectorBusColumn : uint8 {
    Name,
    Type,
    Peak,
    Rms,
    Effects,
    Channels,
    Readers
};

// Audio Inspector의 Buses 탭이다(Docs/Design/AudioSystem 3.61.5절): 믹스 버스와 신호 버스의 크기,
// 효과 수, 듣는 수. UI 스레드 전용이다.
//
// 사용 예:
//   (void)buses.Initialize();
//   buses.Show(audio.BusMeters(), audio.SignalBusMeters(), session.Names());
class AudioInspectorBusesView final {
public:
    AudioInspectorBusesView(Allocator& allocator, const AudioInspectorViewArgs& args) noexcept;
    ~AudioInspectorBusesView() noexcept;

    // 화면을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    void Show(Span<const AudioBusMeterSample> mixBuses,
              Span<const AudioSignalBusMeterSample> signalBuses,
              AudioInspectorNames& names) noexcept;

    // Initialize 뒤에만 null이 아니다.
    const SharedPtr<AudioInspectorValueTable>& Table() const noexcept {
        return table_;
    }

private:
    Allocator& allocator_;
    AudioInspectorViewArgs args_;
    SharedPtr<AudioInspectorValueTable> table_;
    String name_;
};

} // namespace rocks::editor
