#pragma once

#include <Core/Diagnostics/RingLogSink.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <UiFramework/Application/Platform.h>

namespace rocks::config {

class ConfigContext;

} // namespace rocks::config

namespace rocks::ui {

class TextShaper;

} // namespace rocks::ui

namespace rocks {

// GameConsole::Attach가 받는 것이다.
struct GameConsoleDesc {
    // 줄을 실행하고 콘솔 설정을 읽을 문맥이다(필수). 콘솔보다 오래 산다.
    config::ConfigContext* settings = nullptr;
    // 창이 보일 로그다(필수). 호스트가 시작할 때 로그에 달아 두면 그때부터의 로그가 보인다.
    SharedPtr<RingLogSink> log{};
    // 글자를 만드는 셰이퍼다(필수).
    SharedPtr<ui::TextShaper> shaper{};
    // 클립보드다. 비었으면 복사와 붙여넣기가 되지 않는다.
    ui::Platform platform{};
    // 입력한 줄의 기록을 둘 폴더다. Attach 중에만 빌린다. 비었으면 기록은 이번 실행에만 남는다.
    StringView historyDirectory{};
};

} // namespace rocks
