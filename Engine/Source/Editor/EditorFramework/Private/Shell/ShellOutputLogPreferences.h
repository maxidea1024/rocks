#pragma once

#include <ConsoleUi/OutputLog.h>
#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/Diagnostics/OutputLogSettings.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>

namespace rocks::editor {

// Output Log의 사용자 설정과 그것을 따르는 창들이다(Docs/Design/RocksStrata 21.8절). 독 탭과 서랍의
// 창은 시각 표시를 함께 쓴다. 거르기는 창마다 다르고, 마지막에 바꾼 창의 것을 다음에 여는 창이
// 이어받는다(UE OutputLogTabFilter). 설정 문맥을 붙이지 않으면(사람 없는 실행) 값은 이 객체에만
// 남는다.
//
// 사용 예:
//   ShellOutputLogPreferences preferences(allocator);
//   preferences.Attach(settings, platform::PhysicalFileSystem());
//   args.fillSettingsMenu = ...CreateRaw(&preferences, &ShellOutputLogPreferences::FillMenu);
//   args.onFiltersChanged = ...CreateRaw(&preferences, &ShellOutputLogPreferences::SaveFilters);
//   (void)preferences.Show(*view, WeakPtr<ui::OutputLog>(view));
//
// 수명: 창보다 오래 산다. UI 스레드 전용이다.
class ShellOutputLogPreferences {
public:
    explicit ShellOutputLogPreferences(Allocator& allocator) noexcept;
    ShellOutputLogPreferences(const ShellOutputLogPreferences&) = delete;
    ShellOutputLogPreferences& operator=(const ShellOutputLogPreferences&) = delete;

    // settings와 files는 이 객체보다 오래 산다. 실패는 Warning이고 값은 이 객체에만 남는다.
    void Attach(config::ConfigContext& settings, platform::FileSystem& files) noexcept;

    const OutputLogSettings& Values() const noexcept {
        return attached_ != nullptr ? *attached_ : own_;
    }

    // 저장된 시각과 거르기를 새 창에 넣고, 시각이 바뀌면 따르게 기억한다. 오류: 할당 실패.
    Result<void> Show(const SharedPtr<ui::OutputLog>& log) noexcept;
    // Settings 단추의 메뉴다(UE SOutputLog::RegisterSettingsMenu).
    Result<void> FillMenu(ui::MenuBuilder& menu, ui::OutputLog& log) noexcept;
    void SaveFilters(ui::OutputLog& log) noexcept;
    // Tryout이 시작된다. 켜져 있으면 열린 창을 모두 비운다(UE FOutputLogModule::ClearOnPIE).
    void OnTryoutStarting() noexcept;

private:
    void SetTimestamps(OutputLogTimestampMode mode) noexcept;
    void SetClearOnTryout(bool clears) noexcept;

    Allocator& allocator_;
    UserSettingsWriter writer_;
    const OutputLogSettings* attached_ = nullptr;
    OutputLogSettings own_;
    Array<WeakPtr<ui::OutputLog>> views_;
};

} // namespace rocks::editor
