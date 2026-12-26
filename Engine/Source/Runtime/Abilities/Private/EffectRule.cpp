#include <Abilities/EffectDataReader.h>
#include <Abilities/EffectRule.h>
#include <Abilities/EffectRuntimeRule.h>

namespace rocks {

EffectRule::EffectRule(Allocator&) noexcept {
}
EffectRule::~EffectRule() noexcept {
}

Result<UniquePtr<EffectRuntimeRule>>
EffectRule::CreateRuntimeRule(EffectDataReader& reader) const noexcept {
    (void)reader;
    // 빈 포인터는 reader가 데이터의 잘못으로 모은다.
    return Result<UniquePtr<EffectRuntimeRule>>::Success(UniquePtr<EffectRuntimeRule>{});
}

} // namespace rocks
