// 지형 proxy가 충돌 component에 넣는 값(Docs/Design/Terrain 4.6절 1 "주인 값").
#include <Terrain/Actors/TerrainSharedCollisionSettings.h>
#include <Terrain/Components/TerrainCollisionComponent.h>

#include <Collision/CollisionProfileTable.h>
#include <Collision/CollisionResponses.h>
#include <Core/Text/StringView.h>
#include <World/World.h>

namespace rocks {

namespace {

// component의 충돌 값이 defaults를 넣은 결과와 이미 같은지다(같으면 넣지 않는다 — proxy 편집마다
// 모든 component에 다시 넣어 body 갱신과 없는 profile Warning이 반복되지 않게).
bool TerrainCollisionValuesApplied(const TerrainCollisionComponent& component,
                                   const BodyCollisionDefaults& defaults) noexcept {
    if (!component.HasWorld()) {
        return false;
    }

    const CollisionProfileTable& table = component.GetWorld().CollisionProfiles();
    const ResolvedCollision wanted = ResolveCollision(table, defaults);
    const StringView wantedName = wanted.fromProfile      ? wanted.profileName
                                  : wanted.profileMissing ? EffectiveProfileName(defaults)
                                                          : CustomCollisionProfileName;
    if (!EqualsIgnoringAsciiCase(component.CollisionProfileName(), wantedName)) {
        return false;
    }

    // 표에 없는 이름은 넣어도 자기 값을 두므로 이름만 같으면 된다(UseExternalCollision 규칙).
    if (wanted.profileMissing) {
        return true;
    }

    const ResolvedCollision current =
        ResolveCollision(table, component.CollisionProfileName(), component.GetBodySettings());
    if (current.collisionEnabled != wanted.collisionEnabled ||
        current.objectType != wanted.objectType) {
        return false;
    }

    for (uint32 index = 0; index < CollisionChannelCount; ++index) {
        const auto channel = static_cast<CollisionChannel>(index);
        if (current.responses.Get(channel) != wanted.responses.Get(channel)) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void>
TerrainSharedCollisionSettings::ApplyTo(TerrainCollisionComponent& component) const noexcept {
    Result<void> first = TerrainCollisionValuesApplied(component, bodyCollision)
                             ? Result<void>::Success()
                             : component.UseExternalCollision(bodyCollision);
    if (component.GeneratesOverlapEvents() != generateOverlapEvents) {
        component.SetGenerateOverlapEvents(generateOverlapEvents);
        // UE는 이 값이 바뀌면 충돌 component를 다시 만들어 등록이 겹침을 다시 구한다.
        if (component.IsRegistered()) {
            component.UpdateOverlaps();
        }
    }

    component.SetCanEverAffectNavigation(usedForNavigation);
    component.SetFillCollisionUnderneathForNavigation(fillCollisionUnderneathForNavigation);

    return first;
}

} // namespace rocks
