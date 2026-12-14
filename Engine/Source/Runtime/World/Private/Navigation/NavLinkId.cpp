// smart link 표지다(Docs/Design/AiRuntime 10.2절 — UE FNavLinkId).
#include <World/Navigation/NavLinkId.h>

#include <ContentHashing/DeriveGuid.h>
#include <Core/Guid.h>

namespace rocks {

namespace {

// 결정적 link id의 DeriveGuid 도메인이다(형식을 바꾸면 버전을 올린다 — 저장 tile의 userId가
// 바뀐다).
constexpr const char* NavLinkIdDomain = "Rocks.Navigation.LinkId.v1";

// 128비트를 32비트로 접는다. 0이면 1이다(0은 일반 link의 userId).
NavLinkId FoldNavLinkGuid(const Guid& value) noexcept {
    const uint64 mixed = value.high ^ value.low;
    const uint32 folded = static_cast<uint32>(mixed ^ (mixed >> 32));
    return NavLinkId{folded == 0 ? 1u : folded};
}

} // namespace

NavLinkId NavLinkId::Derive(const Guid& auxiliaryId, const Guid& actorEntityId) noexcept {
    return FoldNavLinkGuid(DeriveGuid(StringView(NavLinkIdDomain), auxiliaryId, actorEntityId));
}

Result<NavLinkId> NavLinkId::Generate() noexcept {
    auto issued = TryNewGuid();
    if (!issued) {
        return Result<NavLinkId>::Failure(issued.Error());
    }

    return Result<NavLinkId>::Success(FoldNavLinkGuid(issued.Value()));
}

} // namespace rocks
