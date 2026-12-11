// off-mesh link 컴포넌트(Docs/Design/Navigation 6.3.2절 NV6a2 — UE UNavLinkComponent).
#include <Navigation/NavLink.generated.h>
#include <Navigation/NavLinkComponent.generated.h>
#include <Navigation/NavLinkComponent.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>

#include <Core/Math/MathUtility.h>

namespace rocks {

NavLinkComponent::NavLinkComponent(Allocator& allocator) noexcept
    : PrimitiveComponent(allocator), links(allocator) {
    // UE UNavLinkComponent 생성자: 충돌·겹침 없음, navigation 관여(modifier).
    generateOverlapEvents_ = false;
    canEverAffectNavigation_ = true;
    (void)links.TryPushBack(NavLink{});
}

Result<void> NavLinkComponent::SetLinks(Span<const NavLink> value) noexcept {
    Array<NavLink> copy(links.GetAllocator());
    if (!copy.TryAppend(value)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    links = Move(copy);
    NotifyLinksChanged();
    return Result<void>::Success();
}

bool NavLinkComponent::SetLink(usize index, const NavLink& value) noexcept {
    if (index >= links.Size()) {
        return false;
    }

    links[index] = value;
    NotifyLinksChanged();
    return true;
}

bool NavLinkComponent::TryLocalBounds(ComponentBounds& local) const noexcept {
    local = ComponentBounds{};
    if (links.IsEmpty()) {
        return true;
    }

    Vec3d low = links[0].left;
    Vec3d high = links[0].left;
    for (const NavLink& link : links) {
        const double snap = math::IsFinite(link.snapRadius) ? math::Max(link.snapRadius, 0.0) : 0.0;
        const Vec3d grow(snap, snap, snap);
        low = ComponentMin(low, ComponentMin(link.left, link.right) - grow);
        high = ComponentMax(high, ComponentMax(link.left, link.right) + grow);
    }

    local.origin = (low + high) * 0.5;
    local.boxExtent = (high - low) * 0.5;
    local.sphereRadius = local.boxExtent.Length();
    return true;
}

void NavLinkComponent::NotifyLinksChanged() noexcept {
    InvalidateBounds();
    NotifyNavigationDataChanged();
}

} // namespace rocks
