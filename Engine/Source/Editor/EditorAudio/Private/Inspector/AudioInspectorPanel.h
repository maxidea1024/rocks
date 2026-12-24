#pragma once

#include "../Analyzers/SoundAnalyzersPanel.h"
#include "AudioInspectorBusesView.h"
#include "AudioInspectorDeviceView.h"
#include "AudioInspectorModulationView.h"
#include "AudioInspectorSession.h"
#include "AudioInspectorViewArgs.h"

#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Text/StringView.h>
#include <UiCore/Element.h>

namespace rocks::ui {

class DockManager;
class MenuBuilder;
class TextLabel;
class VerticalStack;

} // namespace rocks::ui

namespace rocks::editor {

class AudioInspectorEventsView;
class AudioInspectorPlaybacksView;

inline constexpr StringView AudioInspectorPlaybacksTab = "AudioInspectorPlaybacks";
inline constexpr StringView AudioInspectorBusesTab = "AudioInspectorBuses";
inline constexpr StringView AudioInspectorModulationTab = "AudioInspectorModulation";
inline constexpr StringView AudioInspectorDeviceTab = "AudioInspectorDevice";
inline constexpr StringView AudioInspectorOutputTab = "AudioInspectorOutput";
inline constexpr StringView AudioInspectorEventsTab = "AudioInspectorEvents";

// Audio Inspector 패널의 내용이다(Docs/Design/AudioSystem 3.61.5절): 볼 엔진과 소리 끄기를 다루는
// 툴바, 무엇을 보는지의 글, 탭의 독. 세션과 설정은 등록이 쥔다. UI 스레드 전용이다.
//
// 사용 예(패널의 내용을 만들 때와 셸 프레임마다):
//   auto panel = SharedPtr<AudioInspectorPanel>::TryMake(allocator, allocator, args);
//   (void)panel.Value()->Initialize();
//   if (args.session.Tick(seconds, panel.Value()->Shown())) { panel.Value()->Refresh(); }
//   panel.Value()->UpdateOutput();
class AudioInspectorPanel final : public ui::Element {
    ROCKS_UI_ELEMENT(AudioInspectorPanel, ui::Element)

public:
    AudioInspectorPanel(Allocator& allocator, const AudioInspectorViewArgs& args) noexcept;
    ~AudioInspectorPanel() noexcept override;

    // 화면을 만든다. 오류: 할당 실패, 독의 오류, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    // 화면에 붙어 있고 어느 조상도 숨지 않았는지다(닫힌 탭과 내려 둔 창은 거짓).
    bool IsShown() const noexcept;
    // 무엇이 보이는지다.
    AudioInspectorShown Shown() const noexcept;

    // 세션의 지금 모습을 다시 보인다. Buses, Modulation, Device는 보이는 탭만 고친다.
    void Refresh() noexcept;
    // 출력의 그림을 고친다. 소리는 테이블보다 자주 바뀌므로 셸 프레임마다 부른다.
    void UpdateOutput() noexcept;
    // 끝난 엔진의 값처럼 흐리게 보일지다.
    void SetLive(bool live) noexcept;
    // Buses, Modulation, Device를 비운다.
    void ClearValues() noexcept;

    // 시험과 self-check가 쓴다.
    AudioInspectorPlaybacksView& Playbacks() noexcept {
        return *playbacks_;
    }

    AudioInspectorEventsView& Events() noexcept {
        return *events_;
    }

    AudioInspectorBusesView& Buses() noexcept {
        return buses_;
    }

    AudioInspectorModulationView& Modulation() noexcept {
        return modulation_;
    }

    AudioInspectorDeviceView& Device() noexcept {
        return device_;
    }

    const SoundAnalyzersPanel& Output() const noexcept {
        return output_;
    }

    ui::DockManager* Docks() const noexcept {
        return docks_.Get();
    }

    StringView StatusText() const noexcept;

    Vec2 ComputeDesiredSize(float scale) const noexcept override;
    Result<void> Arrange(const ui::Geometry& geometry) noexcept override;

private:
    // 상태 글의 종류다.
    enum class Status : uint8 {
        NoEngine,
        Tryout,
        Preview,
        TryoutEnded,
        PreviewEnded
    };

    Result<SharedPtr<ui::Element>> MakeToolBar() noexcept;
    Result<void> FillSourceMenu(ui::MenuBuilder& menu) noexcept;
    // Buses, Modulation, Device, Output의 화면을 만든다.
    Result<void> BuildViews() noexcept;
    Result<void> BuildDocks() noexcept;
    void UpdateStatus() noexcept;

    Allocator& allocator_;
    AudioInspectorViewArgs args_;
    SharedPtr<ui::VerticalStack> stack_;
    SharedPtr<ui::TextLabel> status_;
    SharedPtr<ui::DockManager> docks_;
    SharedPtr<AudioInspectorPlaybacksView> playbacks_;
    SharedPtr<AudioInspectorEventsView> events_;
    AudioInspectorBusesView buses_;
    AudioInspectorModulationView modulation_;
    AudioInspectorDeviceView device_;
    SoundAnalyzersPanel output_;
    // 값을 보인 엔진이다(AudioInspectorSession::WatchCount).
    uint64 watch_ = 0;
    Optional<Status> shownStatus_;
};

} // namespace rocks::editor
