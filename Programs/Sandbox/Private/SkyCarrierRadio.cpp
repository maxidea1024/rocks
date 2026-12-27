#include "SkyCarrierRadio.h"

#include "SkyCarrierTour.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <World/World.h>

namespace sandbox {

namespace {

inline constexpr rocks::LogCategory LogSkyCarrierRadio{"Sandbox.SkyCarrierRadio"};

// 다른 소리가 비켜 주는 데 걸리는 시간과 되돌아오는 시간(초)이다.
constexpr double TalkIn = 0.08;
constexpr double TalkOut = 0.25;
// 자막이 나타나고 사라지는 시간, 말이 끝난 뒤 더 머무는 시간(초)이다.
constexpr double CaptionIn = 0.12;
constexpr double CaptionOut = 0.25;
constexpr double CaptionHold = 0.5;
// 화면 아래 끝에서 두 줄의 가운데까지(UI 단위)다. 링 코스의 속력 알약 위다.
constexpr float SpeakerY = -176.0f;
constexpr float WordsY = -136.0f;
constexpr rocks::LinearColor SpeakerColor{1.0f, 0.74f, 0.32f, 1.0f};
constexpr rocks::LinearColor WordsColor{1.0f, 1.0f, 1.0f, 1.0f};

// seconds에 [start, end]의 앞뒤를 in과 out에 걸쳐 여닫는 값(0–1)이다.
double Window(double seconds, double start, double end, double in, double out) noexcept {
    return rocks::math::SmoothStep(start, start + in, seconds) *
           (1.0 - rocks::math::SmoothStep(end, end + out, seconds));
}

} // namespace

double SkyCarrierRadioTalkAt(double tourSeconds) noexcept {
    if (tourSeconds < 0.0) {
        return 0.0;
    }

    const double lap = rocks::math::Fmod(tourSeconds, SkyCarrierTourLapSeconds());
    double talk = 0.0;
    for (const SkyCarrierRadioLine& line : SkyCarrierRadioLines) {
        talk = rocks::math::Max(
            talk, Window(lap, line.second, line.second + line.seconds, TalkIn, TalkOut));
    }

    return talk;
}

SkyCarrierRadio::SkyCarrierRadio(rocks::Allocator& allocator) noexcept
    : Actor(allocator), allocator_(allocator) {
    PrimaryTick().tick = true;
    PrimaryTick().phase = rocks::TickPhase::PreRender;
}

void SkyCarrierRadio::OnTick(const rocks::TickContext&) noexcept {
    const double tour = SkyCarrierTourSecondsIn(GetWorld(), tour_);
    const double seconds = tour < 0.0 ? tour : rocks::math::Fmod(tour, SkyCarrierTourLapSeconds());
    if (!canvas_ && !failed_) {
        if (auto built = Build(); !built) {
            failed_ = true;
            Detach();
            rocks::Log::Error(LogSkyCarrierRadio, "The radio captions could not be made ({Error})",
                              rocks::ErrorCodeName(built.Error()));
        }
    }

    if (!canvas_) {
        return;
    }

    const SkyCarrierRadioLine* shown = nullptr;
    for (const SkyCarrierRadioLine& line : SkyCarrierRadioLines) {
        if (seconds >= line.second &&
            seconds < line.second + line.seconds + CaptionHold + CaptionOut) {
            shown = &line;
        }
    }

    canvas_->SetVisibility(shown != nullptr ? rocks::ui::Visibility::HitTestInvisible
                                            : rocks::ui::Visibility::Collapsed);
    if (shown == nullptr) {
        return;
    }

    (void)canvas_->SetRenderOpacity(static_cast<float>(
        Window(seconds, shown->second, shown->second + shown->seconds + CaptionHold, CaptionIn,
               CaptionOut)));
    speaker_.Write(shown->speaker, rocks::Vec2(0.0f, SpeakerY),
                   SkyCarrierHudLook{&SkyCarrierSmallFace, 0.56f, SpeakerColor, 3.0f});
    words_.Write(shown->words, rocks::Vec2(0.0f, WordsY),
                 SkyCarrierHudLook{&SkyCarrierCaptionFace, 0.68f, WordsColor});
}

void SkyCarrierRadio::OnDestroy(rocks::EndPlayReason) noexcept {
    Detach();
}

rocks::Result<void> SkyCarrierRadio::Build() noexcept {
    const auto* viewports = rocks::GetEngineSubsystem<rocks::GameViewportUiSubsystem>(GetWorld());
    rocks::GameViewportUi* viewport = viewports != nullptr ? viewports->Viewport() : nullptr;
    if (letters_.IsNull() || viewport == nullptr || !viewport->FullScreenLayer()) {
        // 화면이 없는 실행이다. 다시 묻지 않는다.
        failed_ = true;
        return rocks::Result<void>::Success();
    }

    auto canvas = rocks::SharedPtr<rocks::ui::AnchorCanvas>::TryMake(allocator_, allocator_);
    if (!canvas) {
        return rocks::Result<void>::Failure(canvas.Error());
    }

    canvas_ = rocks::Move(canvas.Value());
    const rocks::Vec2 bottom(0.5f, 1.0f);
    auto made =
        speaker_.Build(allocator_, *canvas_, letters_, SkyCarrierHudLine::MaxLetters, bottom, 0.5f);
    if (made) {
        made = words_.Build(allocator_, *canvas_, letters_, SkyCarrierHudLine::MaxLetters, bottom,
                            0.5f);
    }

    if (!made) {
        return made;
    }

    rocks::ui::CanvasSlot whole;
    whole.anchorMax = rocks::Vec2(1.0f, 1.0f);
    whole.offset = rocks::Vec4(0.0f, 0.0f, 0.0f, 0.0f);
    whole.alignment = rocks::Vec2(0.0f, 0.0f);
    return viewport->FullScreenLayer()->TryAddSlot(canvas_, whole);
}

void SkyCarrierRadio::Detach() noexcept {
    const auto* viewports = rocks::GetEngineSubsystem<rocks::GameViewportUiSubsystem>(GetWorld());
    rocks::GameViewportUi* viewport = viewports != nullptr ? viewports->Viewport() : nullptr;
    if (canvas_ && viewport != nullptr && viewport->FullScreenLayer()) {
        (void)viewport->FullScreenLayer()->RemoveChild(*canvas_);
    }

    speaker_.Clear();
    words_.Clear();
    canvas_.Reset();
}

} // namespace sandbox
