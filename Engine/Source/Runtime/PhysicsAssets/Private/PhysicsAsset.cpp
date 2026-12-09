#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.h>

// physics asset 찾기 함수다(Docs/Design/PhysicsModule 9.3절, UE PhysicsAsset.cpp:217–230·455–477).
namespace rocks {

int32 PhysicsAsset::FindBodyIndex(Name bone) const noexcept {
    for (usize index = 0; index < bodies.Size(); ++index) {
        if (bodies[index].boneName == bone) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

int32 PhysicsAsset::FindConstraintIndex(Name joint) const noexcept {
    for (usize index = 0; index < constraints.Size(); ++index) {
        if (constraints[index].jointName == joint) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

bool PhysicsAsset::IsCollisionEnabled(int32 first, int32 second) const noexcept {
    const int32 count = static_cast<int32>(bodies.Size());
    if (first == second || first < 0 || second < 0 || first >= count || second >= count) {
        return false;
    }

    const int32 low = first < second ? first : second;
    const int32 high = first < second ? second : first;
    for (const PhysicsAssetBodyPair& pair : collisionDisabledPairs) {
        if (pair.first == low && pair.second == high) {
            return false;
        }
    }

    return true;
}

} // namespace rocks
