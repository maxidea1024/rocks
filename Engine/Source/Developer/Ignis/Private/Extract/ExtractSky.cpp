#include "ExtractState.h"

// 하늘 고르기다(Docs/Design/Ignis 14.8.4절 하늘 — 결정 IGD35): 하늘 광원이 둘 이상이면 굽기 키가
// 가장 작은 것 하나를 쓰고 나머지마다 IGN029를 낸다(등록 순서는 결정적이지 않아 키로 고른다).
namespace rocks::bake_extract {

Result<void> SelectSky(ExtractState& state) noexcept {
    const usize count = state.skies.Size();
    if (count == 0) {
        return Result<void>::Success();
    }

    usize chosen = 0;
    for (usize index = 1; index < count; ++index) {
        if (LightBakeKeyLess(state.skies[index].sky.key, state.skies[chosen].sky.key)) {
            chosen = index;
        }
    }

    for (usize index = 0; index < count; ++index) {
        if (index == chosen) {
            continue;
        }

        const SkyRecord& unused = state.skies[index];
        if (auto added = AddDiagnostic(state, IgnisDiagnosticCode::MultipleSkyLights,
                                       IgnisDiagnosticSeverity::Warning, unused.component,
                                       unused.sky.key, 0);
            !added) {
            return added;
        }
    }

    // 고른 것을 맨 앞에 둔다(조립이 skies[0]만 본다).
    if (chosen != 0) {
        SkyRecord first = Move(state.skies[0]);
        state.skies[0] = Move(state.skies[chosen]);
        state.skies[chosen] = Move(first);
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_extract
