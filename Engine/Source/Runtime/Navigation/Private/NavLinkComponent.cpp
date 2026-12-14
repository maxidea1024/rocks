// off-mesh link 컴포넌트(Docs/Design/Navigation 6.3.2절 NV6a2 — UE UNavLinkComponent).
#include <Navigation/NavLink.generated.h>
#include <Navigation/NavLinkComponent.generated.h>
#include <Navigation/NavLinkComponent.h>
#include <Navigation/NavLinkSourceComponent.generated.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/SceneComponent.generated.h>

namespace rocks {

NavLinkComponent::NavLinkComponent(Allocator& allocator) noexcept
    : NavLinkSourceComponent(allocator), links(allocator) {
    // UE UNavLinkComponent 생성자: 기본 link 하나.
    (void)links.TryPushBack(NavLink{});
}

Result<void> NavLinkComponent::AppendNavigationLinks(Array<NavLink>& out) const noexcept {
    return out.TryAppend(links.View()) ? Result<void>::Success()
                                       : Result<void>::Failure(ErrorCode::OutOfMemory);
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
    LinkLocalBounds(links.View(), nullptr, local);
    return true;
}

} // namespace rocks
