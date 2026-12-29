#pragma once

#include "../Tryout/TryoutWindowPlacement.h"

#include <Core/Optional.h>
#include <EditorBackend/Tryout/TryoutPlaySettings.h>
#include <EditorFramework/EditorFrameworkLog.h>
#include <EditorFramework/Settings/UserSettingsWriter.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::platform {

class FileSystem;

} // namespace rocks::platform

namespace rocks::editor {

// 셸이 읽고 쓰는 Play 설정이다(Docs/Design/RocksStrata 53.5c절). 값은 설정 문맥에서 그때그때
// 읽는다. 셸이 바꾸는 값(마지막 Play 방식, 새 창의 크기와 자리)은 사용자 층에 저장하고, 저장할 곳이
// 없으면(시험, 사람 없는 실행) 이 객체가 셸이 끝날 때까지 쥔다.
//
// 사용 예:
//   ShellTryoutPreferences preferences(args.settings);
//   preferences.Attach(*args.settings, platform::PhysicalFileSystem());   // 사람이 쓰는 셸만
//   preferences.SetPlayMode(TryoutPlayMode::NewWindow);
//   const TryoutPlaySettings now = preferences.Read();
//
// 수명: settings와 files는 이 객체보다 오래 산다. UI 스레드 전용이다.
class ShellTryoutPreferences final {
public:
    // settings가 null이면 기본값에서 시작한다.
    explicit ShellTryoutPreferences(const config::ConfigContext* settings) noexcept
        : settings_(settings) {
    }

    ShellTryoutPreferences(const ShellTryoutPreferences&) = delete;
    ShellTryoutPreferences& operator=(const ShellTryoutPreferences&) = delete;

    // 바꾼 값을 저장할 곳을 단다. 달지 못하면 값은 셸이 끝날 때까지만 남는다(원인은 로그에 있다).
    void Attach(config::ConfigContext& settings, platform::FileSystem& files) noexcept;

    TryoutPlaySettings Read() const noexcept;

    // 마지막 Play 방식을 바꾼다(같으면 무동작).
    void SetPlayMode(TryoutPlayMode mode) noexcept;

    // 함께 띄우는 플레이어 수를 바꾼다(1–TryoutMaxPlayers로 맞춘다, 같으면 무동작).
    void SetNumberOfPlayers(int32 count) noexcept;

    // 새 창의 마지막 크기와 자리를 적는다(UE PlayLevel.cpp TeardownPlaySession). 늘 가운데에 여는
    // 설정이면 크기도 자리도 적지 않는다. 크기가 비었으면 무동작이다.
    void StoreWindow(const TryoutWindowPlacement& placement) noexcept;

private:
    const config::ConfigContext* settings_ = nullptr;
    UserSettingsWriter writer_{LogEditorFramework, "Tryout"};
    // 저장하지 못한 값이다. 저장에 성공하면 비운다.
    Optional<TryoutPlayMode> mode_;
    Optional<int32> players_;
    Optional<TryoutWindowPlacement> window_;
};

} // namespace rocks::editor
