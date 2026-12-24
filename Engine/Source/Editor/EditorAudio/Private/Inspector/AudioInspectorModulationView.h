#pragma once

#include "AudioInspectorViewArgs.h"

#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Localization/Loc.h>
#include <Object/AssetId.h>

namespace rocks {

class AudioEngineSubsystem;
struct AudioControlMixSnapshot;
struct AudioModulatorSnapshot;

} // namespace rocks

namespace rocks::ui {

class Element;
class Splitter;

} // namespace rocks::ui

namespace rocks::editor {

class AudioInspectorNames;
class AudioInspectorValueTable;

// 위 테이블의 열이다.
enum class AudioInspectorModulatorColumn : uint8 {
    Name,
    Type,
    Value,
    UnitValue,
    Address
};

// 아래 테이블의 열이다. 줄은 믹스와 버스의 짝이다.
enum class AudioInspectorMixColumn : uint8 {
    Mix,
    Bus,
    Value,
    Target,
    State,
    TimeLeft
};

// Audio Inspector의 Modulation 탭이다(Docs/Design/AudioSystem 3.61.5절): 위는 도는 모듈레이터와
// 컨트롤 버스의 값, 아래는 켠 컨트롤 믹스. UI 스레드 전용이다.
//
// 사용 예:
//   (void)modulation.Initialize();
//   modulation.Refresh(audio, session.Names());
class AudioInspectorModulationView final {
public:
    AudioInspectorModulationView(Allocator& allocator, const AudioInspectorViewArgs& args) noexcept;
    ~AudioInspectorModulationView() noexcept;

    // 화면을 만든다. 오류: 할당 실패, 두 번 부르면 AlreadyExists.
    Result<void> Initialize() noexcept;

    // 들여다보기를 켠 엔진의 값을 보인다.
    void Refresh(const AudioEngineSubsystem& audio, AudioInspectorNames& names) noexcept;
    void Show(Span<const AudioModulatorSnapshot> modulators,
              Span<const AudioControlMixSnapshot> mixes, AudioInspectorNames& names) noexcept;
    void Clear() noexcept;
    void SetLive(bool live) noexcept;

    // Initialize 뒤에만 null이 아니다.
    SharedPtr<ui::Element> Root() const noexcept;

    const SharedPtr<AudioInspectorValueTable>& Modulators() const noexcept {
        return modulators_;
    }

    const SharedPtr<AudioInspectorValueTable>& Mixes() const noexcept {
        return mixes_;
    }

private:
    // 제목을 붙인 칸 하나를 더한다.
    Result<void> AddSection(ui::Splitter& splitter, TextLiteral title,
                            const SharedPtr<AudioInspectorValueTable>& table) noexcept;
    void ShowModulator(const AudioModulatorSnapshot& modulator,
                       AudioInspectorNames& names) noexcept;
    void ShowMix(const AudioControlMixSnapshot& mix, AudioInspectorNames& names) noexcept;
    // 에셋의 이름이다. 실행 중에 만든 것이면 객체의 이름이다. 다음에 부를 때까지 유효하다.
    StringView NameOf(AssetId asset, StringView objectName, AudioInspectorNames& names) noexcept;

    Allocator& allocator_;
    AudioInspectorViewArgs args_;
    SharedPtr<ui::Splitter> splitter_;
    SharedPtr<AudioInspectorValueTable> modulators_;
    SharedPtr<AudioInspectorValueTable> mixes_;
    String name_;
};

} // namespace rocks::editor
