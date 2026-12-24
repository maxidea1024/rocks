#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <SoundGraph/SoundGraphProbes.h>

namespace rocks::soundgraph {

struct SoundGraphProbeTable;

} // namespace rocks::soundgraph

namespace rocks::editor {

// 문서 노드의 출력 핀 하나다.
struct SoundPreviewPin {
    Guid node{};
    Name pin;

    bool operator==(const SoundPreviewPin& other) const noexcept {
        return node == other.node && pin == other.pin;
    }
};

// 재생 중인 그래프에서 볼 출력 핀과 그 값이다(Docs/Design/AudioSystem 3.60b.4절). 문서 핀을
// 프로그램의 자리로 바꾸고, 핀이나 프로그램이 바뀔 때만 감시 묶음을 다시 만든다.
//
// 사용 예:
//   (void)watch.SetPins(pins);
//   auto rebuilt = watch.Rebuild(program, table);          // 프로그램이 바뀐 뒤와 IsStale일 때
//   audio->SetGraphProbes(handle, rebuilt.Value());
//   const auto value = watch.Read(0);                       // pins 순서, 프레임마다 한 번
//
// UI 스레드 전용이다.
class SoundPreviewPinWatch final {
public:
    explicit SoundPreviewPinWatch(Allocator& allocator) noexcept;

    SoundPreviewPinWatch(const SoundPreviewPinWatch&) = delete;
    SoundPreviewPinWatch& operator=(const SoundPreviewPinWatch&) = delete;

    // 볼 핀이다. 앞과 같으면 할 일이 없다. MaxSoundGraphProbes를 넘는 뒤쪽 핀은 값이 없다. 오류:
    // 할당 실패(앞 목록 그대로).
    Result<void> SetPins(Span<const SoundPreviewPin> pins) noexcept;

    Span<const SoundPreviewPin> Pins() const noexcept {
        return pins_.View();
    }

    // Rebuild를 불러야 하는지다.
    // 만든 묶음을 걸지 못했을 때 부른다. 다음 갱신에서 다시 만든다.
    void MarkStale() noexcept {
        stale_ = true;
    }

    bool IsStale() const noexcept {
        return stale_;
    }

    // 핀 목록은 두고 프로그램과 값을 놓는다(재생이 끝남·프로그램이 바뀜). 다음 Rebuild까지 값이
    // 없다.
    void Reset() noexcept;

    // program의 감시 묶음을 만든다(table은 같은 컴파일의 출처 테이블). 볼 노드 출력이 없으면 null
    // 묶음이다. 출처가 같은 핀(Reroute 앞뒤 등)은 감시 하나를 나눠 쓴다. 오류: program null·출처의
    // 번호가 프로그램 밖 InvalidArgument, 할당 실패(값이 없는 상태가 된다).
    Result<SharedPtr<soundgraph::SoundGraphProbeSet>>
    Rebuild(SharedPtr<const soundgraph::SoundGraphProgram> program,
            const soundgraph::SoundGraphProbeTable& table) noexcept;

    // Pins 순서로 index번째 핀의 값이다. 프로그램에 없는 핀이나 아직 돌지 않은 노드면 hasValue가
    // 거짓이다. Audio와 Trigger는 앞 Read 뒤의 것이므로 프레임마다 한 번, 0번부터 모두 읽는다.
    // 감시를 나눠 쓰는 핀은 앞 핀이 그 프레임에 읽은 값을 준다.
    soundgraph::SoundGraphProbeReading Read(usize index) noexcept;

    // index번째 핀이 지금 프로그램에 없는지다. 다음 Rebuild까지는 거짓이다.
    bool IsMissing(usize index) const noexcept {
        return index < places_.Size() && places_[index].missing;
    }

private:
    // 핀 하나의 자리다.
    struct Place {
        // 묶음의 번호다(NoSoundSlot이면 고정 값이거나 값이 없다).
        uint32 probe = soundgraph::NoSoundSlot;
        // 같은 감시를 쓰는 앞 핀의 번호다(자기 자신이면 직접 읽는다).
        usize first = 0;
        bool missing = false;
        // 고정 값이거나 마지막으로 읽은 값이다.
        soundgraph::SoundGraphProbeReading reading;
    };

    Allocator& allocator_;
    Array<SoundPreviewPin> pins_;
    Array<Place> places_;
    SharedPtr<soundgraph::SoundGraphProbeSet> set_;
    bool stale_ = false;
};

} // namespace rocks::editor
