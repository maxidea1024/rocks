#include <WorldTestFixtures/InspectorOptionsFixture.h>

#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <WorldTestFixtures/InspectorOptionsFixture.generated.h>

// Inspector 후보 콤보 fixture의 후보 함수다(Docs/Design/Localization 8.4절 LZ5e3).
namespace rocks::world_fixture {

namespace {

// names를 allocator의 글자 배열로 복사한다(할당 실패면 그때까지 복사한 것).
Array<String> CopyNames(Allocator& allocator, Span<const StringView> names) noexcept {
    Array<String> options(allocator);
    for (const StringView name : names) {
        String option(allocator);
        if (!option.TryAssign(name) || !options.TryPushBack(Move(option))) {
            break;
        }
    }

    return options;
}

} // namespace

Array<String> InspectorOptionsProbeComponent::QualityOptions() const noexcept {
    const StringView names[] = {"Low", "High", "Ultra"};
    return CopyNames(*allocator_, Span<const StringView>(names, extended ? 3 : 2));
}

Array<String> InspectorOptionsProbeComponent::ChannelOptions() noexcept {
    // 후보 배열의 allocator다(모듈 수명 — 배열이 함수 밖에서 산다).
    static SystemAllocator allocator;
    const StringView names[] = {"Music", "Voice"};
    return CopyNames(allocator, Span<const StringView>(names));
}

} // namespace rocks::world_fixture
