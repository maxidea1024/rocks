#pragma once

#include "GameConsoleKeys.h"

#include <ConsoleUi/ConsoleSession.h>
#include <Core/Memory/SharedPtr.h>
#include <GameConsole/GameConsoleDesc.h>

namespace rocks {

class GameViewportUi;
struct GameConsoleSettings;

namespace ui {

class EditableText;
class Element;
class OutputLog;
class ScaleLayer;
class TextShaper;

} // namespace ui

namespace detail {

class GameConsoleHandle;
class GameConsoleRoot;

// GameConsole의 창이다. 요소를 만들어 viewport의 맨 위 canvas에 붙이고, 덮는 입력 층을 여닫는다.
//
// 사용 예(GameConsole::Open):
//   if (auto shown = window_->Show(); !shown) { return shown; }
class ROCKS_GAMECONSOLE_API GameConsoleWindow {
public:
    // desc의 settings, log, shaper가 있고 viewport를 만든 뒤여야 한다.
    GameConsoleWindow(Allocator& allocator, GameViewportUi& viewport,
                      const GameConsoleDesc& desc) noexcept;
    ~GameConsoleWindow() noexcept;
    GameConsoleWindow(const GameConsoleWindow&) = delete;
    GameConsoleWindow& operator=(const GameConsoleWindow&) = delete;

    // 처음이면 창을 만든다. 오류: GameConsole::Open과 같다. 오류면 숨긴 채다.
    Result<void> Show() noexcept;
    void Hide() noexcept;
    void Update() noexcept;
    bool IsToggleKey(input::Key key) const noexcept;

    bool IsShown() const noexcept {
        return shown_;
    }

    // 처음 열기 전에는 null이다(시험).
    GameConsoleRoot* Root() const noexcept;
    GameConsoleHandle* Handle() const noexcept;
    ui::OutputLog* LogView() const noexcept;
    ui::ScaleLayer* ScaleRoot() const noexcept;

private:
    // 높이를 저장하는 차례다. 쓴 값은 다음 Sync에 들어가므로 파일은 그 뒤의 Update에서 쓴다.
    enum class SaveStep : uint8 {
        Clean,
        Changed,
        Written
    };

    Result<void> Build() noexcept;
    Result<SharedPtr<ui::OutputLog>> MakeLog() noexcept;
    Result<SharedPtr<ui::Element>> MakePanel(const SharedPtr<ui::OutputLog>& log) noexcept;
    void HandleEscape() noexcept;
    void UpdateScale() noexcept;
    // 설정의 높이를 창에 넣는다. 끄는 중이거나 저장할 높이가 있으면 그대로 둔다.
    void ReadHeight() noexcept;
    void SaveHeight() noexcept;
    Result<void> WriteHeight() noexcept;
    ui::EditableText& InputEditor() const noexcept;
    const GameConsoleSettings* Settings() const noexcept;

    Allocator& allocator_;
    GameViewportUi& viewport_;
    config::ConfigContext& settings_;
    SharedPtr<RingLogSink> sink_;
    SharedPtr<ui::TextShaper> shaper_;
    ui::Platform platform_;
    GameConsoleKeys keys_;
    ui::ConsoleSession session_;
    SharedPtr<GameConsoleRoot> root_;
    SharedPtr<ui::ScaleLayer> scale_;
    SharedPtr<ui::OutputLog> log_;
    SharedPtr<GameConsoleHandle> handle_;
    SaveStep saveStep_ = SaveStep::Clean;
    bool shown_ = false;
    bool saveWarned_ = false;
    bool keysWarned_ = false;
    bool textInputChecked_ = false;
};

} // namespace detail
} // namespace rocks
