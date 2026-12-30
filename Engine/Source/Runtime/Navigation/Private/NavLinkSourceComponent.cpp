// off-mesh link 컴포넌트 공통 부모(Docs/Design/Navigation 6.3.2절·6.11절).
#include <Navigation/NavLinkSourceComponent.generated.h>
#include <Navigation/NavLinkSourceComponent.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>

#include <Core/Math/MathUtility.h>

namespace rocks {

NavLinkSourceComponent::NavLinkSourceComponent(Allocator& allocator) noexcept
    : PrimitiveComponent(allocator) {
    // UE UNavLinkComponent 생성자: 충돌·겹침 없음, navigation 관여(modifier).
    generateOverlapEvents_ = false;
    canEverAffectNavigation_ = true;
}

void NavLinkSourceComponent::NotifyLinksChanged() noexcept {
    InvalidateBounds();
    NotifyNavigationDataChanged();
}

void NavLinkSourceComponent::LinkLocalBounds(Span<const NavLink> links, const Box<double>* obstacle,
                                             ComponentBounds& local) noexcept {
    local = ComponentBounds{};
    Box<double> bounds = Box<double>::Empty();
    for (const NavLink& link : links) {
        const double snap = math::IsFinite(link.snapRadius) ? math::Max(link.snapRadius, 0.0) : 0.0;
        const Vec3d grow(snap, snap, snap);
        bounds = bounds.Union(Box<double>::Empty()
                                  .ExpandedToInclude(link.left)
                                  .ExpandedToInclude(link.right)
                                  .ExpandedBy(grow));
    }

    if (obstacle != nullptr) {
        bounds = bounds.Union(*obstacle);
    }

    if (bounds.IsEmpty()) {
        return;
    }

    local.origin = bounds.Center();
    local.boxExtent = bounds.HalfExtents();
    local.sphereRadius = local.boxExtent.Length();
}

} // namespace rocks
