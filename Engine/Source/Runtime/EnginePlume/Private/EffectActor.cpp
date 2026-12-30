#include <EnginePlume/EffectActor.h>

#include <EnginePlume/EffectActor.generated.h>

// 효과 그릇 Actor다(Docs/Design/Plume/08-Simulation/08.24-Pu5h4SpawnFunctions.ko.md 8.24.1절).
// 함께 없어지는 규칙은 root 효과 컴포넌트의 OnDestroy가 맡는다(PUD192).
namespace rocks {

EffectActor::EffectActor(Allocator& allocator) noexcept : Actor(allocator) {
}

} // namespace rocks
