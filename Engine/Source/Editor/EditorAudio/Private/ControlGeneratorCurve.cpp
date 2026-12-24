#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ControlGeneratorCurve.h"

namespace rocks::editor {

namespace {

constexpr usize ShownRepeats = 2;
constexpr double HeldLfoSeconds = 1.0;
constexpr double EmptyAdSeconds = 0.1;
constexpr double BypassValue = 1.0;

Result<void> BuildLine(double seconds, double value, Array<ui::ChartPoint>& out) noexcept {
    const ui::ChartPoint points[] = {{0.0, value}, {seconds, value}};
    return out.TryAppend(Span<const ui::ChartPoint>(points));
}

// from부터 part초 동안의 점을 더한다. step(seconds)은 지금 값을 내고 그만큼 나아간다.
template <class Step>
void AddPart(double from, double part, const Step& step, Array<ui::ChartPoint>& out) noexcept {
    const double seconds = part / static_cast<double>(ControlCurvePartPoints);
    for (usize at = 0; at < ControlCurvePartPoints; ++at) {
        // 부르는 쪽이 자리를 잡아 두었다.
        (void)out.TryPushBack({from + seconds * static_cast<double>(at), step(seconds)});
    }
}

// 오른쪽 끝 점을 더한다. 반복하면 다음 주기의 첫 값으로 뛰지 않게 앞 값을 잇는다.
template <class Step>
void AddEnd(double seconds, bool looping, const Step& step, Array<ui::ChartPoint>& out) noexcept {
    const double value = looping ? out[out.Size() - 1].y : step(0.0);
    (void)out.TryPushBack({seconds, value});
}

} // namespace

Result<void> BuildControlCurve(const audio::ControlLfoSettings& settings, uint64 seed, bool bypass,
                               Array<ui::ChartPoint>& out) noexcept {
    out.Clear();
    if (auto valid = audio::ValidateControlLfo(settings); !valid) {
        return valid;
    }

    audio::ControlLfoState state;
    audio::ResetControlLfo(state, seed);
    const bool held = !(settings.frequency > 0.0f);
    const double period = held ? 0.0 : 1.0 / static_cast<double>(settings.frequency);
    const double total = held ? HeldLfoSeconds : period * static_cast<double>(ShownRepeats);
    if (held || bypass) {
        return BuildLine(total, bypass ? BypassValue : static_cast<double>(state.value), out);
    }

    if (auto reserved = out.TryReserve(ShownRepeats * ControlCurvePartPoints + 1); !reserved) {
        return reserved;
    }

    const auto step = [&settings, &state](double seconds) noexcept {
        return static_cast<double>(audio::StepControlLfo(settings, state, seconds));
    };
    for (usize repeat = 0; repeat < ShownRepeats; ++repeat) {
        AddPart(period * static_cast<double>(repeat), period, step, out);
    }

    AddEnd(total, settings.looping, step, out);
    return Result<void>::Success();
}

Result<void> BuildControlCurve(const audio::ControlAdSettings& settings, bool bypass,
                               Array<ui::ChartPoint>& out) noexcept {
    out.Clear();
    if (auto valid = audio::ValidateControlAd(settings); !valid) {
        return valid;
    }

    const double attack = settings.attackSeconds;
    const double decay = settings.decaySeconds;
    const double length = attack + decay;
    const usize repeats = settings.looping ? ShownRepeats : 1;
    const bool empty = !(length > 0.0);
    const double total = empty ? EmptyAdSeconds : length * static_cast<double>(repeats);
    audio::ControlAdState state;
    const auto step = [&settings, &state](double seconds) noexcept {
        return static_cast<double>(audio::StepControlAd(settings, state, seconds));
    };
    if (empty || bypass) {
        return BuildLine(total, bypass ? BypassValue : step(0.0), out);
    }

    if (auto reserved = out.TryReserve(2 * repeats * ControlCurvePartPoints + 1); !reserved) {
        return reserved;
    }

    for (usize repeat = 0; repeat < repeats; ++repeat) {
        const double from = length * static_cast<double>(repeat);
        if (attack > 0.0) {
            AddPart(from, attack, step, out);
        }

        if (decay > 0.0) {
            AddPart(from + attack, decay, step, out);
        }
    }

    AddEnd(total, settings.looping, step, out);
    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
