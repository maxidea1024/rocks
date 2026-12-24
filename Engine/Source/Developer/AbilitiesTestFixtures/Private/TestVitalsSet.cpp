#include <AbilitiesTestFixtures/TestVitalsSet.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <Platform/PlatformMath.h>

namespace rocks::abilities_fixture {

TestVitalsSet::~TestVitalsSet() noexcept = default;

float TestVitalsSet::ClampBase(const AttributeKey& attribute, float value) const noexcept {
    if (clampBaseHook != nullptr) {
        clampBaseHook(*this, attribute);
    }

    if ((breaksBase || value == BrokenMana) && Is(attribute, mana)) {
        return platform::PlatformMath::QuietNaN<float>();
    }

    return Is(attribute, health) ? math::Clamp(value, 0.0f, maxHealth.currentValue) : value;
}

float TestVitalsSet::ClampCurrent(const AttributeKey& attribute, float value) const noexcept {
    if (clampHook != nullptr) {
        clampHook(*this, attribute);
    }

    if (breaksCurrent && Is(attribute, mana)) {
        return platform::PlatformMath::QuietNaN<float>();
    }

    return Is(attribute, health) ? math::Clamp(value, 0.0f, maxHealth.currentValue) : value;
}

void TestVitalsSet::OnBaseChanged(const AttributeKey& attribute, float old, float now) noexcept {
    ++baseChanges;
    lastOld = old;
    lastNow = now;
    for (const AttributeValue* const member : {&health, &maxHealth, &mana}) {
        if (Is(attribute, *member)) {
            lastSeenCurrent = member->currentValue;
        }
    }

    if (baseHook != nullptr) {
        baseHook(*this, attribute, old, now);
    }
}

void TestVitalsSet::OnCurrentChanged(const AttributeKey& attribute, float old, float now) noexcept {
    ++currentChanges;
    if (currentHook != nullptr) {
        currentHook(*this, attribute, old, now);
    }
}

} // namespace rocks::abilities_fixture
