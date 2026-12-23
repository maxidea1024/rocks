#include <WorldTestFixtures/CookedComponentFixture.generated.h>

// 쿠킹 componentData 시험 대상의 관찰 창이다(Docs/Design/WorldStreaming 4.3.1절 — 준비 중 hook의
// 재진입).
namespace rocks::world_fixture {

namespace {

CookedReadObserver cookedReadObserver = nullptr;
void* cookedReadContext = nullptr;

} // namespace

void SetCookedReadObserver(CookedReadObserver observer, void* context) noexcept {
    cookedReadObserver = observer;
    cookedReadContext = context;
}

void NotifyCookedRead() noexcept {
    if (cookedReadObserver != nullptr) {
        cookedReadObserver(cookedReadContext);
    }
}

} // namespace rocks::world_fixture
