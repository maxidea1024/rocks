#include <Base/Compiler.h>
#include <World/Component.generated.h>
#include <World/Primitives/DrawSphereComponent.generated.h>
#include <World/Primitives/DrawSphereComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/Primitives/SphereComponent.generated.h>
#include <World/SceneComponent.generated.h>

// 보이기만 하는 구다(Docs/Design/EngineRuntime 24.3.6절 — UE DrawSphereComponent.cpp).
namespace rocks {

DrawSphereComponent::DrawSphereComponent(Allocator& allocator) noexcept
    : SphereComponent(allocator) {
    generateOverlapEvents_ = false;
}

} // namespace rocks
