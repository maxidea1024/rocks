#include <WorldTestFixtures/SkipFixture.generated.h>

// 레벨 패키지 시험 대상의 기본값 덮기다(Docs/Design/LevelPackage 4.1절 cookKey).
namespace rocks::world_fixture {

namespace {

// TunableActor의 logic.level 기본값이다(시험이 바꾼다).
int32 tunedLevel = 0;

} // namespace

void TunableActor::SetTunedLevel(int32 level) noexcept {
    tunedLevel = level;
}

Result<void> TunableActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&TunableActor::logic, [](SubobjectLogicComponent& value) noexcept {
        value.level = tunedLevel;
        return Result<void>::Success();
    });
}

} // namespace rocks::world_fixture
