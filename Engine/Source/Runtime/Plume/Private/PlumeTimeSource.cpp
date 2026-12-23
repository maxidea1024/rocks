#include <Platform/Clock.h>
#include <Plume/PlumeTimeSource.h>

// 시각 원천이다(Docs/Design/Plume/08-Simulation/08.20-Pu5fTimeAndDeterminism.ko.md 8.20.3절,
// PUD152).

namespace rocks {

namespace {

constexpr double TimeSourceNanosecondsPerSecond = 1.0e9;

} // namespace

double PlumeReadTime(const PlumeTimeSource& source) noexcept {
    if (source.function != nullptr) {
        return source.function(source.context);
    }

    return static_cast<double>(platform::MonotonicNanoseconds()) / TimeSourceNanosecondsPerSecond;
}

} // namespace rocks
