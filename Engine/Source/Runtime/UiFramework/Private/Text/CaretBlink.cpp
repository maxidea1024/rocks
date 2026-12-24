#include <UiFramework/Text/CaretBlink.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <UiCore/Element.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Application/UiTimer.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogCaretBlink{"UiFramework.CaretBlink"};
// caret 폭은 줄 높이의 이 비율을 [최소, 최대] px로 자른 값이다(UE CaretWidthPercent —
// TextEditHelper.cpp 15–19행).
constexpr float CaretWidthPercent = 0.08f;
constexpr float MinCaretWidth = 1.0f;
constexpr float MaxCaretWidth = 2.0f;
// caret 깜박임(UE EditableTextDefs — TextEditHelper.h 20–24행): 상호작용 뒤 이 시간(초)은 늘
// 보이고, 그 뒤는 초당 이 횟수로 켜짐·꺼짐을 되풀이한다(SlateEditableTextTypes.cpp 127–130행).
constexpr double CaretBlinkPauseTime = 0.1;
constexpr double BlinksPerSecond = 1.0;
// 깜박임 사각파가 바뀌는 자리다: 상호작용 뒤 0.25주기에 처음 꺼지고, 그 뒤 반주기마다 바뀐다
// (cos(2πt) 부호 — 22.5절).
constexpr double CaretBlinkFirstEdge = 0.25 / BlinksPerSecond;
constexpr double CaretBlinkHalfPeriod = 0.5 / BlinksPerSecond;
// 프레임 시각이 경계를 확실히 넘은 뒤 깨도록 더하는 여유(초)다.
constexpr double CaretBlinkEdgeSlack = 0.001;

} // namespace

float CaretWidthFor(float lineHeight) noexcept {
    return math::Clamp(CaretWidthPercent * lineHeight, MinCaretWidth, MaxCaretWidth);
}

CaretBlink::CaretBlink() noexcept = default;

CaretBlink::~CaretBlink() noexcept = default;

void CaretBlink::Restart(Element& owner, bool focused) noexcept {
    lastInteraction_ = owner.FindFrameTime().current;
    owner.InvalidatePaint();
    if (focused) {
        Schedule(owner);
    }
}

void CaretBlink::Stop(Element& owner) noexcept {
    timer_.Reset();
    owner.SetVolatile(false);
}

void CaretBlink::Schedule(Element& owner) noexcept {
    Application* app = Application::Find(owner);
    // 타이머 주인 참조다(루트면 Application이 쥔 루트 참조).
    SharedPtr<Element> self =
        owner.Parent() ? owner.Parent()->FindChild(&owner) : SharedPtr<Element>{};
    if (!self && app && app->GetRoot().Get() == &owner) {
        self = app->GetRoot();
    }

    if (!app || !self) {
        // Application 타이머가 없는 트리다 — 매 프레임 다시 기록한다(그 호스트가 프레임을 돌린다).
        timer_.Reset();
        owner.SetVolatile(true);
        return;
    }

    // 다음 경계까지다(UE는 0.5초 active timer — 상호작용과 어긋나 최대 반주기 늦게 보인다. Rocks는
    // 경계에 맞춰 깬다, 22.5절).
    const double elapsed = math::Max(0.0, owner.FindFrameTime().current - lastInteraction_);
    double edge = CaretBlinkFirstEdge;
    if (elapsed >= edge) {
        edge += CaretBlinkHalfPeriod * (math::Floor((elapsed - edge) / CaretBlinkHalfPeriod) + 1);
    }

    const double delay = edge - elapsed + CaretBlinkEdgeSlack;
    if (timer_ && app->RescheduleTimer(*timer_, delay)) {
        owner.SetVolatile(false);
        return;
    }

    auto timer =
        app->StartTimer(self, delay, Delegate<void()>::CreateLambda([this, &owner]() noexcept {
                            owner.InvalidatePaint();
                            Schedule(owner);
                        }));
    if (!timer) {
        Log::Warning(LogCaretBlink,
                     "The caret blink timer could not start ({Error}); repainting every frame",
                     ErrorCodeName(timer.Error()));
        timer_.Reset();
        owner.SetVolatile(true);
        return;
    }

    timer_ = Move(timer.Value());
    owner.SetVolatile(false);
}

bool CaretBlink::IsVisible(const Element& owner) const noexcept {
    // UE: 상호작용 뒤 CaretBlinkPauseTime은 늘 보이고, 그 뒤는 RoundToFloat(MakePulsatingValue(t,
    // BlinksPerSecond))가 1일 때만 보인다 — 0.5 + 0.5·sin(π/2 + 2π·t·BlinksPerSecond)를 반올림한
    // 켜짐·꺼짐 사각파다.
    const double elapsed = owner.FindFrameTime().current - lastInteraction_;
    if (!(elapsed >= 0) || elapsed < CaretBlinkPauseTime) {
        return true;
    }

    const double phase =
        math::Pi<double> * 0.5 + 2.0 * math::Pi<double> * elapsed * BlinksPerSecond;
    const double pulse = 0.5 + 0.5 * math::Sin(phase);
    return math::Floor(pulse + 0.5) >= 1.0;
}

} // namespace rocks::ui
