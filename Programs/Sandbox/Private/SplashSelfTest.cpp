#include "SplashSelfTest.h"

#include "FirstScreenGate.h"

#include <Core/Error.h>
#include <HostConfig/HostSettings.h>
#include <Platform/Thread.h>
#include <PlatformWindow/Window.h>
#include <SplashScreen/SplashScreen.h>
#include <stdio.h>

namespace sandbox {

namespace {

using namespace rocks;

// 되풀이 횟수다(창 클래스 등록·해제가 매번 다시 되는지 본다).
constexpr uint32 SplashSelfTestRounds = 3;

constexpr int PassExitCode = 0;
constexpr int FailExitCode = 1;
constexpr int NotRunExitCode = 2;

// 엔진 폴더 경로 버퍼 크기다.
constexpr usize EnginePathCapacity = 4096;

// Custom 칸 시험 배치의 폭·높이(논리 px)다.
constexpr int32 CustomSlotWidth = 200;
constexpr int32 CustomSlotHeight = 16;

// 스플래시 스레드가 창 생성을 마칠 때까지 기다린다(Starting이 아닐 때까지 — 시간 상한 없이 상태로
// 판정한다). 스레드는 창을 만들거나 실패를 기록한 뒤 반드시 상태를 바꾼다.
splash::SplashState WaitUntilCreated(const splash::SplashScreen& screen) noexcept {
    splash::SplashState state = screen.State();
    while (state == splash::SplashState::Starting) {
        platform::YieldThread();
        state = screen.State();
    }

    return state;
}

int NotRun(const char* reason) noexcept {
    printf("  [NOT RUN] splash: real window rounds (%s)\n", reason);
    return NotRunExitCode;
}

int Fail(const char* reason, uint32 round) noexcept {
    printf("  [FAIL] splash: real window rounds (%s in round %u)\n", reason, round);
    return FailExitCode;
}

// 첫 화면 판정이다(9.4절): 읽는 프레임이 끼면 다시 세고, 넘치게 이어지면 준비이며, 읽기가 끝나지
// 않아도 상한에서 끝난다. 끝난 판정은 바뀌지 않는다. 시각은 시험이 준다.
bool CheckFirstScreenGate() noexcept {
    using State = FirstScreenGate::State;
    constexpr uint64 Frames = 2;
    constexpr uint64 MaxWait = 100;
    FirstScreenGate ready(Frames, MaxWait);
    const bool counted =
        ready.Update(true, 1) == State::Waiting && ready.Update(true, 2) == State::Waiting &&
        ready.Update(false, 3) == State::Waiting && ready.Update(true, 4) == State::Waiting &&
        ready.Update(true, 5) == State::Waiting && ready.Update(true, 6) == State::Ready &&
        ready.Update(false, 1000) == State::Ready;
    // 시계가 0에서 시작해도 첫 호출이 기준이다.
    FirstScreenGate stuck(Frames, MaxWait);
    const bool bounded = stuck.Update(false, 0) == State::Waiting &&
                         stuck.Update(false, MaxWait - 1) == State::Waiting &&
                         stuck.Update(false, MaxWait) == State::TimedOut &&
                         stuck.Update(true, MaxWait + 1) == State::TimedOut;
    // 상한이 지난 프레임이라도 그 프레임에 준비됐으면 준비다.
    FirstScreenGate late(0, MaxWait);
    const bool preferred =
        late.Update(false, 7) == State::Waiting && late.Update(true, 7 + MaxWait) == State::Ready;
    return counted && bounded && preferred;
}

} // namespace

int RunSplashSelfTest(Allocator& allocator) noexcept {
    if (!CheckFirstScreenGate()) {
        printf("  [FAIL] splash: the first screen gate\n");
        return FailExitCode;
    }

    printf("  [PASS] splash: the first screen gate\n");
    if (platform::QueryDesktopSessionState() == platform::DesktopSessionState::Disconnected) {
        return NotRun("the desktop session is disconnected");
    }

    char engineDirectory[EnginePathCapacity] = {};
    auto found = FindEngineDirectory(Span<char>(engineDirectory));
    if (!found) {
        printf("  [FAIL] splash: Engine/Config was not found above the executable (%s)\n",
               ErrorCodeName(found.Error()));
        return FailExitCode;
    }

    // Custom 칸 하나를 오른쪽 위에 둔다(6.5절 덮어쓰기가 실제 presenter를 지나는지 본다).
    splash::SplashTextPlacement custom;
    custom.slot = splash::SplashTextSlot::Custom1;
    custom.anchor = splash::SplashTextAnchor::TopRight;
    custom.x = splash::SplashSideMargin;
    custom.y = splash::SplashSideMargin;
    custom.width = CustomSlotWidth;
    custom.height = CustomSlotHeight;
    custom.align = splash::SplashTextAlign::Right;
    const splash::SplashTextValue texts[] = {
        {splash::SplashTextSlot::Title, "Splash self-test"},
        {splash::SplashTextSlot::Custom1, "Custom slot"},
    };
    for (uint32 round = 1; round <= SplashSelfTestRounds; ++round) {
        splash::SplashShowDesc desc;
        desc.engineDirectory = StringView(engineDirectory, found.Value());
        desc.texts = texts;
        desc.placements = Span<const splash::SplashTextPlacement>(&custom, 1);
        desc.minimumDisplaySeconds = 0.0;
        auto shown = splash::SplashScreen::Show(allocator, desc);
        if (!shown) {
            return shown.Error() == ErrorCode::Unsupported
                       ? NotRun("no splash presenter on this platform")
                       : Fail("Show failed", round);
        }

        splash::SplashScreen& screen = shown.Value();
        if (WaitUntilCreated(screen) == splash::SplashState::Failed) {
            // 사유·OS 오류는 스플래시 스레드가 Warning 로그로 남겼다.
            screen.Hide();
            return NotRun("the splash window could not be created");
        }

        screen.SetText(splash::SplashTextSlot::Progress, "Self-test");
        screen.Suspend();
        screen.Resume();
        if (!screen.CanHide()) {
            screen.Hide();
            return Fail("CanHide is false with a zero minimum display time", round);
        }

        screen.Hide();
        if (screen.State() != splash::SplashState::Hidden) {
            return Fail("the splash is not hidden after Hide", round);
        }
    }

    printf("  [PASS] splash: real window rounds (%u rounds of Show, Shown, SetText, Suspend, "
           "Resume and Hide)\n",
           SplashSelfTestRounds);
    return PassExitCode;
}

} // namespace sandbox
