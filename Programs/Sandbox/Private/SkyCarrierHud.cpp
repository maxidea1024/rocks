#include "SkyCarrierHud.h"

#include "SkyCarrierCourse.h"
#include "SkyCarrierTour.h"
#include "SkyCarrierUiParts.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Engine/Engine.h>
#include <Platform/PlatformMath.h>
#include <UiWorld/GameViewportUi.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <World/World.h>

namespace sandbox {

namespace {

using namespace rocks;
using sky_carrier::MakeElement;
using sky_carrier::WholeSlot;

inline constexpr LogCategory LogSkyCarrierHud{"Sandbox.SkyCarrierHud"};

// 색이다. 흰 글자가 바탕이고, 이름표는 흐리다.
constexpr LinearColor White{1.0f, 1.0f, 1.0f, 1.0f};
constexpr LinearColor Quiet{0.86f, 0.93f, 1.0f, 0.66f};
constexpr LinearColor Gold{1.0f, 0.80f, 0.42f, 1.0f};
constexpr LinearColor Sky{0.25f, 0.68f, 1.0f, 1.0f};
constexpr LinearColor Hairline{1.0f, 1.0f, 1.0f, 0.20f};

// 화면 배치다(세로 1080 기준 UI 단위).
constexpr float StripWidth = 612.0f;
constexpr float StripHeight = 92.0f;
constexpr float StripTop = 36.0f;
constexpr float StripRadius = 30.0f;
constexpr float ColumnStep = 200.0f;
constexpr float StripLabelY = 25.0f;
constexpr float StripValueY = 54.0f;
constexpr float ProgressY = 79.0f;
constexpr float ProgressWidth = 540.0f;
constexpr float RuleThickness = 1.5f;
constexpr float ProgressThickness = 3.0f;

// 결과 카드는 화면 한가운데에 크게 뜬다. 도약하기 전에 사라지므로 떠나는 기체를 가리지 않는다.
constexpr float CardWidth = 760.0f;
constexpr float CardHeight = 452.0f;
constexpr float CardRadius = 56.0f;
constexpr float CardAnchorY = 0.47f;
constexpr float CardTitleY = 86.0f;
constexpr float CardRuleY = 148.0f;
constexpr float CardRowY = 212.0f;
constexpr float CardRowStep = 78.0f;
constexpr float CardHalf = 296.0f;

constexpr float ComboWidth = 180.0f;
constexpr float ComboHeight = 48.0f;
constexpr float ComboGap = 24.0f;
constexpr float SpeedWidth = 216.0f;
constexpr float SpeedHeight = 60.0f;
constexpr float SpeedMargin = 44.0f;

// 판정이 뜨는 높이(화면 비율)다. 쫓는 기체는 화면 가운데 아래에 있다.
constexpr float JudgementY = 0.275f;
constexpr float PointsBelow = 56.0f;
constexpr float JudgementRise = 14.0f;

// 시간(초)이다: 출발 글자, 판정, 판이 들어오는 시간, 이어서 지난 수가 떨어져 나오는 시간이다.
constexpr double GoSeconds = 1.4;
constexpr double JudgementSeconds = 0.68;
constexpr double EnterSeconds = 0.8;
constexpr double DropSeconds = 0.4;
// 마지막 링을 지난 뒤 이어서 지난 수가 띠로 돌아가고, 띠가 가운데로 내려와 카드가 되고, 카드의
// 글자가 나온다.
constexpr double DropBack = 0.1;
constexpr double CardDelay = 0.45;
constexpr double CardSeconds = 0.6;
constexpr double CardTextDelay = 0.3;
constexpr double CardTextSeconds = 0.3;
// 카드가 사라지기 시작해 다 사라지는 시각이다(도약하기 앞 초). 도약은 빈 화면에서 시작한다.
constexpr double CardLeaveStart = 1.25;
constexpr double CardLeaveEnd = 0.85;
// 판정이 튀어나오며 줄어드는 몫과 시간, 점수가 올라가는 시간이다.
constexpr double PopGrowth = 0.12;
constexpr double PopSeconds = 0.07;
constexpr double ScoreSeconds = 0.35;
constexpr double KilometersPerHour = 0.036;

constexpr const char* ResultNames[] = {"RINGS", "TIME", "SCORE"};

// 유리다. 밝은 구름 위에서도 흰 글자가 읽히게 어둡게 물들인다.
ui::GlassStyle GlassLook() noexcept {
    ui::GlassStyle style;
    style.blurStrength = 12.0f;
    style.bezelWidth = 16.0f;
    style.thickness = 26.0f;
    style.dispersion = 0.04f;
    style.saturation = 1.3f;
    style.brightness = 0.82f;
    style.tint = LinearColor{0.015f, 0.045f, 0.085f, 0.34f};
    style.rimIntensity = 0.7f;
    style.rimBackIntensity = 0.35f;
    style.mergeDistance = 20.0f;
    return style;
}

ui::BoxShadow PlateShadow() noexcept {
    ui::BoxShadow shadow;
    shadow.offset = Vec2(0.0f, 10.0f);
    shadow.blur = 34.0f;
    shadow.color = ui::ColorRef::Specified(LinearColor{0.0f, 0.01f, 0.03f, 0.42f});
    return shadow;
}

// 위 가운데(anchorY 0)나 아래 가운데(1)를 기준으로 한 자리다. alignY는 anchorY와 같은 쪽이다.
ui::CanvasSlot Middle(float anchorY, float alignY, float x, float y, float width,
                      float height) noexcept {
    ui::CanvasSlot slot;
    slot.anchorMin = Vec2(0.5f, anchorY);
    slot.anchorMax = slot.anchorMin;
    slot.alignment = Vec2(0.5f, alignY);
    slot.offset = Vec4(x, y, width, height);
    return slot;
}

ui::CanvasSlot Mix(const ui::CanvasSlot& from, const ui::CanvasSlot& to, float amount) noexcept {
    ui::CanvasSlot slot = from;
    slot.anchorMin = from.anchorMin + (to.anchorMin - from.anchorMin) * amount;
    slot.anchorMax = slot.anchorMin;
    slot.alignment = from.alignment + (to.alignment - from.alignment) * amount;
    slot.offset = from.offset + (to.offset - from.offset) * amount;
    return slot;
}

float Ramp(double since, double length) noexcept {
    return static_cast<float>(math::SmoothStep(0.0, length, since));
}

// 빠르게 나와 천천히 멈춘다(0–1).
float EaseOut(double since, double length) noexcept {
    const double left = 1.0 - math::Clamp(since / length, 0.0, 1.0);
    return static_cast<float>(1.0 - left * left * left);
}

float FadeOut(double since, double length) noexcept {
    return since < 0.0 || since > length
               ? 0.0f
               : static_cast<float>(1.0 - math::SmoothStep(0.6 * length, length, since));
}

LinearColor WithAlpha(LinearColor color, float alpha) noexcept {
    color.a *= alpha;
    return color;
}

} // namespace

SkyCarrierHud::SkyCarrierHud(Allocator& allocator) noexcept
    : Actor(allocator), allocator_(allocator) {
    PrimaryTick().tick = true;
    PrimaryTick().phase = TickPhase::PreRender;
}

void SkyCarrierHud::OnTick(const TickContext&) noexcept {
    const double seconds = SkyCarrierTourSecondsIn(GetWorld(), tour_);
    SkyCarrierSortieLeg leg = SkyCarrierSortieLeg::Launch;
    double legSeconds = 0.0;
    const bool racing = seconds >= 0.0 && SkyCarrierTourSortieAt(seconds, leg, legSeconds) &&
                        leg == SkyCarrierSortieLeg::Course;
    // 글자 그림은 붙일 때부터 읽으므로 코스가 시작되기 전에 미리 만들어 숨겨 둔다.
    if (!canvas_ && !failed_) {
        if (auto built = Build(); !built) {
            failed_ = true;
            Detach();
            Log::Error(LogSkyCarrierHud, "The sky course display could not be made ({Error})",
                       ErrorCodeName(built.Error()));
        }
    }

    if (!canvas_) {
        return;
    }

    canvas_->SetVisibility(racing ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed);
    if (racing) {
        Update(legSeconds);
    }
}

void SkyCarrierHud::OnDestroy(EndPlayReason) noexcept {
    Detach();
}

void SkyCarrierHud::Detach() noexcept {
    const auto* viewports = GetEngineSubsystem<GameViewportUiSubsystem>(GetWorld());
    GameViewportUi* viewport = viewports != nullptr ? viewports->Viewport() : nullptr;
    if (canvas_ && viewport != nullptr && viewport->FullScreenLayer()) {
        (void)viewport->FullScreenLayer()->RemoveChild(*canvas_);
    }

    SkyCarrierHudLine* const lines[] = {
        &stripValues_[0], &stripValues_[1], &stripValues_[2], &cardValues_[0], &cardValues_[1],
        &cardValues_[2],  &combo_,          &speed_,          &judgement_,     &points_};
    for (SkyCarrierHudLine* line : lines) {
        line->Clear();
    }

    main_ = Plate{};
    comboPlate_ = Plate{};
    speedPlate_ = Plate{};
    card_.Reset();
    progress_.Reset();
    glasses_.Reset();
    group_.Reset();
    canvas_.Reset();
}

Result<void> SkyCarrierHud::Build() noexcept {
    const auto* viewports = GetEngineSubsystem<GameViewportUiSubsystem>(GetWorld());
    GameViewportUi* viewport = viewports != nullptr ? viewports->Viewport() : nullptr;
    if (letters_.IsNull() || viewport == nullptr || !viewport->FullScreenLayer()) {
        // 화면이 없는 실행이다. 다시 묻지 않는다.
        failed_ = true;
        return Result<void>::Success();
    }

    auto made = MakeElement(allocator_, canvas_);
    if (made) {
        made = BuildPlates();
    }

    if (made) {
        made = BuildLines();
    }

    return made ? viewport->FullScreenLayer()->TryAddSlot(canvas_, WholeSlot()) : Move(made);
}

Result<void> SkyCarrierHud::BuildPlates() noexcept {
    Plate* const plates[] = {&main_, &comboPlate_, &speedPlate_};
    // 그림자가 맨 아래, 그 위에 유리, 맨 위가 글자다.
    for (Plate* plate : plates) {
        auto made = MakeElement(allocator_, plate->shadow);
        if (made) {
            made = plate->shadow->SetShadow(PlateShadow());
        }

        if (made) {
            made = canvas_->TryAddSlot(plate->shadow, ui::CanvasSlot{});
        }

        if (!made) {
            return made;
        }
    }

    auto made = MakeElement(allocator_, group_);
    if (made) {
        made = MakeElement(allocator_, glasses_);
    }

    if (made) {
        made = group_->Construct({.content = glasses_, .style = GlassLook()});
    }

    if (made) {
        made = canvas_->TryAddSlot(group_, WholeSlot());
    }

    for (Plate* plate : plates) {
        if (made) {
            made = MakeElement(allocator_, plate->glass);
        }

        if (made) {
            made = glasses_->TryAddSlot(plate->glass, ui::CanvasSlot{});
        }

        if (made) {
            made = MakeElement(allocator_, plate->content);
        }

        if (made) {
            made = canvas_->TryAddSlot(plate->content, ui::CanvasSlot{});
        }
    }

    if (made) {
        made = MakeElement(allocator_, card_);
    }

    return made ? canvas_->TryAddSlot(card_, ui::CanvasSlot{}) : Move(made);
}

Result<void> SkyCarrierHud::BuildLines() noexcept {
    const SkyCarrierHudLook label{&SkyCarrierSmallFace, 0.44f, Quiet, 1.6f};
    const SkyCarrierHudLook rowLabel{&SkyCarrierSmallFace, 0.86f, Quiet, 3.0f};
    ui::AnchorCanvas& strip = *main_.content;
    const Vec2 top(0.5f, 0.0f);
    SharedPtr<ui::Image> rule;
    SkyCarrierHudLine fixed;
    Result<void> made = Result<void>::Success();
    for (int32 index = 0; made && index < 3; ++index) {
        const float x = static_cast<float>(index - 1) * ColumnStep;
        const float row = CardRowY + static_cast<float>(index) * CardRowStep;
        made = AddLine(strip, 5, top, 0.5f, fixed);
        if (made) {
            fixed.Write(ResultNames[index], Vec2(x, StripLabelY), label);
            made = AddLine(strip, 8, top, 0.5f, stripValues_[index]);
        }

        if (made) {
            made = AddLine(*card_, 5, top, 0.0f, fixed);
        }

        if (made) {
            fixed.Write(ResultNames[index], Vec2(-CardHalf, row), rowLabel);
            made = AddLine(*card_, 8, top, 1.0f, cardValues_[index]);
        }

        if (made && index > 0) {
            made = AddRule(strip,
                           Middle(0.0f, 0.5f, x - 0.5f * ColumnStep, 0.5f * StripHeight - 6.0f,
                                  RuleThickness, 34.0f),
                           Hairline, rule);
        }
    }

    if (made) {
        made = AddRule(strip, Middle(0.0f, 0.5f, 0.0f, ProgressY, ProgressWidth, ProgressThickness),
                       Hairline, rule);
    }

    if (made) {
        made = AddRule(strip, Middle(0.0f, 0.5f, 0.0f, ProgressY, 0.0f, ProgressThickness), Sky,
                       progress_);
    }

    if (made) {
        made = AddLine(*card_, 12, top, 0.5f, fixed);
    }

    if (made) {
        fixed.Write("COURSE CLEAR", Vec2(0.0f, CardTitleY),
                    SkyCarrierHudLook{&SkyCarrierLargeFace, 0.80f, White, 7.0f});
        made = AddRule(*card_, Middle(0.0f, 0.5f, 0.0f, CardRuleY, 2.0f * CardHalf, RuleThickness),
                       Hairline, rule);
    }

    const Vec2 center(0.5f, 0.5f);
    if (made) {
        made = AddLine(*comboPlate_.content, 5, center, 0.0f, fixed);
    }

    if (made) {
        fixed.Write("COMBO", Vec2(-62.0f, 0.0f),
                    SkyCarrierHudLook{&SkyCarrierSmallFace, 0.50f, Quiet, 1.4f});
        made = AddLine(*comboPlate_.content, 2, center, 0.5f, combo_);
    }

    if (made) {
        made = AddLine(*speedPlate_.content, 4, center, 0.0f, fixed);
    }

    if (made) {
        fixed.Write("KM/H", Vec2(10.0f, 2.0f),
                    SkyCarrierHudLook{&SkyCarrierSmallFace, 0.52f, Quiet, 1.2f});
        made = AddLine(*speedPlate_.content, 4, center, 1.0f, speed_);
    }

    const Vec2 word(0.5f, JudgementY);
    if (made) {
        made = AddLine(*canvas_, 7, word, 0.5f, judgement_);
    }

    return made ? AddLine(*canvas_, 4, word, 0.5f, points_) : Move(made);
}

Result<void> SkyCarrierHud::AddLine(ui::AnchorCanvas& canvas, usize count, const Vec2& anchor,
                                    float align, SkyCarrierHudLine& line) noexcept {
    return line.Build(allocator_, canvas, letters_, count, anchor, align);
}

Result<void> SkyCarrierHud::AddRule(ui::AnchorCanvas& canvas, const ui::CanvasSlot& slot,
                                    const LinearColor& color, SharedPtr<ui::Image>& rule) noexcept {
    auto made = MakeElement(allocator_, rule);
    if (made) {
        const float radius = 0.5f * math::Min(slot.offset.w, ProgressThickness);
        made = rule->SetBrush(ui::Brush::RoundedBox(color, radius, LinearColor{}, 0.0f));
    }

    return made ? canvas.TryAddSlot(rule, slot) : Move(made);
}

void SkyCarrierHud::Place(const Plate& plate, const ui::CanvasSlot& slot, float radius) noexcept {
    const Vec4 corners(radius, radius, radius, radius);
    // 붙어 있는 요소와 정해진 값이라 실패하지 않는다.
    (void)canvas_->SetSlot(*plate.shadow, slot);
    (void)plate.shadow->SetCornerRadius(corners);
    (void)glasses_->SetSlot(*plate.glass, slot);
    (void)plate.glass->SetCornerRadius(corners);
    (void)canvas_->SetSlot(*plate.content, slot);
}

void SkyCarrierHud::Update(double seconds) noexcept {
    const uint32 passed = SkyCarrierRingsPassed(seconds);
    const double finish = SkyCarrierRingAt(Vec3d(), SkyCarrierCourseRings - 1).seconds;
    UpdatePlates(seconds, finish);
    UpdateResults(seconds, finish, passed);
    UpdateWords(seconds, passed);

    char storage[8];
    FixedStringBuilder text{Span<char>(storage)};
    // 상수 서식과 자리수가 정해진 값이라 실패하지 않는다.
    (void)text.TryAppendFormat(
        "{}", static_cast<uint32>(SkyCarrierCourseSpeedAt(seconds) * KilometersPerHour) % 10000);
    speed_.Write(text.View(), Vec2(0.0f, 0.0f),
                 SkyCarrierHudLook{&SkyCarrierLargeFace, 0.46f, White});
}

void SkyCarrierHud::UpdatePlates(double seconds, double finish) noexcept {
    const float enter = EaseOut(seconds, EnterSeconds);
    const float carded = Ramp(seconds - finish - CardDelay, CardSeconds);
    const ui::CanvasSlot strip =
        Middle(0.0f, 0.0f, 0.0f, math::Lerp(-StripHeight - StripTop, StripTop, enter), StripWidth,
               StripHeight);
    const ui::CanvasSlot card = Middle(CardAnchorY, 0.5f, 0.0f, 0.0f, CardWidth, CardHeight);
    const ui::CanvasSlot main = Mix(strip, card, carded);
    Place(main_, main, math::Lerp(StripRadius, CardRadius, carded));
    (void)canvas_->SetSlot(*card_, main);
    (void)main_.content->SetRenderOpacity(1.0f - Ramp(seconds - finish - CardDelay, 0.25));
    const float written = Ramp(seconds - finish - CardDelay - CardTextDelay, CardTextSeconds);
    const float left =
        1.0f - static_cast<float>(math::SmoothStep(SkyCarrierBoostSeconds - CardLeaveStart,
                                                   SkyCarrierBoostSeconds - CardLeaveEnd, seconds));
    (void)main_.shadow->SetRenderOpacity(left);
    (void)main_.glass->SetRenderOpacity(left);
    (void)card_->SetRenderOpacity(written * left);
    const auto plate = left > 0.0f ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed;
    main_.shadow->SetVisibility(plate);
    main_.glass->SetVisibility(plate);
    card_->SetVisibility(written * left > 0.0f ? ui::Visibility::HitTestInvisible
                                               : ui::Visibility::Collapsed);

    // 둘째 링부터 띠에서 떨어져 나오고, 끝나면 돌아간다. 다 들어가면 띠에 가려 보이지 않는다.
    const double second = SkyCarrierRingAt(Vec3d(), 1).seconds;
    const float drop = EaseOut(seconds - second, DropSeconds) *
                       (1.0f - Ramp(seconds - finish - DropBack, DropSeconds));
    const auto dropped = drop > 0.0f ? ui::Visibility::HitTestInvisible : ui::Visibility::Collapsed;
    comboPlate_.shadow->SetVisibility(dropped);
    comboPlate_.glass->SetVisibility(dropped);
    comboPlate_.content->SetVisibility(dropped);
    const float inside = StripTop + 0.5f * StripHeight;
    const float outside = StripTop + StripHeight + ComboGap + 0.5f * ComboHeight;
    const float width = math::Lerp(0.6f, 1.0f, drop);
    Place(comboPlate_,
          Middle(0.0f, 0.5f, 0.0f, math::Lerp(inside, outside, drop), ComboWidth * width,
                 ComboHeight),
          0.5f * ComboHeight);
    // 띠에 겹친 동안에는 그림자와 글자가 비치지 않는다.
    const float apart = static_cast<float>(math::SmoothStep(0.75, 1.0, static_cast<double>(drop)));
    (void)comboPlate_.shadow->SetRenderOpacity(apart);
    (void)comboPlate_.content->SetRenderOpacity(apart);

    const float leave = Ramp(seconds - finish - DropBack, EnterSeconds);
    const float hidden = SpeedHeight + 2.0f * SpeedMargin;
    Place(speedPlate_,
          Middle(1.0f, 1.0f, 0.0f, -SpeedMargin + hidden * (1.0f - enter + leave), SpeedWidth,
                 SpeedHeight),
          0.5f * SpeedHeight);
}

void SkyCarrierHud::UpdateResults(double seconds, double finish, uint32 passed) noexcept {
    uint32 score = 0;
    for (uint32 index = 0; index < passed; ++index) {
        score += SkyCarrierRingPoints(index);
    }

    // 방금 얻은 점수는 빠르게 올라간다.
    const double since = SkyCarrierSinceRing(seconds);
    if (passed > 0 && since < ScoreSeconds) {
        const auto points = static_cast<float>(SkyCarrierRingPoints(passed - 1));
        score -= static_cast<uint32>(points * (1.0f - EaseOut(since, ScoreSeconds)));
    }

    const SkyCarrierHudLook strip{&SkyCarrierLargeFace, 0.46f, White};
    const SkyCarrierHudLook card{&SkyCarrierLargeFace, 0.80f, White};
    char storage[24];
    FixedStringBuilder text{Span<char>(storage)};
    // 상수 서식과 자리수가 정해진 값이라 실패하지 않는다.
    const auto write = [&](usize index, usize dimFrom, StringView format,
                           const auto&... values) noexcept {
        text.RewindTo(0, false);
        (void)text.TryAppendFormat(format, values...);
        const auto column = static_cast<float>(static_cast<int32>(index) - 1);
        stripValues_[index].Write(text.View(), Vec2(column * ColumnStep, StripValueY), strip,
                                  dimFrom);
        cardValues_[index].Write(text.View(),
                                 Vec2(CardHalf, CardRowY + static_cast<float>(index) * CardRowStep),
                                 card, dimFrom);
    };
    write(0, 2, "{:02}/{:02}", passed, SkyCarrierCourseRings);
    const auto hundredths = static_cast<uint32>(math::Min(seconds, finish) * 100.0);
    write(1, SkyCarrierHudLine::MaxLetters, "{:02}:{:02}.{:02}", hundredths / 6000 % 100,
          hundredths / 100 % 60, hundredths % 100);
    if (score >= 1000) {
        write(2, SkyCarrierHudLine::MaxLetters, "{},{:03}", score / 1000 % 1000, score % 1000);
    } else {
        write(2, SkyCarrierHudLine::MaxLetters, "{}", score);
    }

    const auto done = static_cast<float>(math::Clamp(seconds / finish, 0.0, 1.0));
    const float length = ProgressWidth * done;
    (void)main_.content->SetSlot(*progress_, Middle(0.0f, 0.5f, 0.5f * (length - ProgressWidth),
                                                    ProgressY, length, ProgressThickness));
}

void SkyCarrierHud::UpdateWords(double seconds, uint32 passed) noexcept {
    if (passed == 0) {
        const float shown = FadeOut(seconds, GoSeconds);
        const auto pop = static_cast<float>(
            1.0 + PopGrowth * platform::PlatformMath::Exp(-seconds / PopSeconds));
        judgement_.Write(
            "GO", Vec2(0.0f, 0.0f),
            SkyCarrierHudLook{&SkyCarrierLargeFace, 1.3f * pop, WithAlpha(White, shown), 6.0f});
        points_.Write({}, Vec2(), SkyCarrierHudLook{&SkyCarrierSmallFace, 1.0f, White});
        return;
    }

    const uint32 last = passed - 1;
    const bool perfect = SkyCarrierRingAt(Vec3d(), last).perfect;
    const double since = SkyCarrierSinceRing(seconds);
    const float shown = FadeOut(since, JudgementSeconds);
    const auto pop =
        static_cast<float>(1.0 + PopGrowth * platform::PlatformMath::Exp(-since / PopSeconds));
    const float rise = -JudgementRise * EaseOut(since, JudgementSeconds);
    judgement_.Write(perfect ? "PERFECT" : "GREAT", Vec2(0.0f, rise),
                     SkyCarrierHudLook{&SkyCarrierLargeFace, 0.92f * pop,
                                       WithAlpha(perfect ? Gold : White, shown), 5.0f});
    char storage[8];
    FixedStringBuilder text{Span<char>(storage)};
    (void)text.TryAppendFormat("+{:03}", SkyCarrierRingPoints(last) % 1000);
    points_.Write(text.View(), Vec2(0.0f, PointsBelow + rise),
                  SkyCarrierHudLook{&SkyCarrierSmallFace, 0.95f, WithAlpha(White, shown), 1.5f});
    text.RewindTo(0, false);
    (void)text.TryAppendFormat("{}", passed % 100);
    // 지날 때마다 숫자가 살짝 튄다.
    const float bump = 1.0f + 2.0f * (pop - 1.0f);
    combo_.Write(text.View(), Vec2(42.0f, 0.0f),
                 SkyCarrierHudLook{&SkyCarrierLargeFace, 0.42f * bump, White});
}

} // namespace sandbox
