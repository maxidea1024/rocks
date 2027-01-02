#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>

// 나무의 본이다(Docs/Design/Foliage 18.1절). BuildPlantBones가 만든다.
namespace rocks::plant {

// 본 하나다. 자리와 회전은 나무의 공간이고 부모를 기준으로 하지 않는다.
struct PlantBone {
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    // PlantBones::bones의 색인이고 자기보다 작다. 뿌리 본이면 None이다.
    uint32 parent = None;
    // PlantBody::skeleton의 가지다. 뿌리 본이면 None이다.
    uint32 branch = None;
    // 그 가지에서 몇째 점에 놓였는지다.
    uint32 pointInBranch = 0;
    // 가지의 시작에서 점들을 이어 잰 길이(cm)다.
    float along = 0.0f;
    Vec3 position;
    // +X가 가지가 뻗는 쪽이다.
    Quat rotation;

    bool operator==(const PlantBone& other) const noexcept = default;
};

// 가지 하나의 본들이다. 하나 이상이고, 첫 본은 가지의 첫 점에 있다.
struct PlantBoneChain {
    uint32 firstBone = 0;
    uint32 boneCount = 0;
    // 가지의 길이(cm)다.
    float length = 0.0f;
    // 바람 묶음이다. 가장 굵은 가지가 0, 가장 가는 가지가 2다.
    uint32 windGroup = 0;

    bool operator==(const PlantBoneChain& other) const noexcept = default;
};

// 스레드: 고치지 않는 동안 여러 스레드가 함께 읽을 수 있다.
struct PlantBones {
    // 뿌리 본까지 센다. 엔진 스켈레톤의 한도다.
    static constexpr usize MaxBones = 65535;
    static constexpr uint32 WindGroups = 3;

    explicit PlantBones(Allocator& allocator) noexcept : bones(allocator), chains(allocator) {
    }

    // 배열들이 차지한 바이트다.
    usize ByteSize() const noexcept {
        return bones.Capacity() * sizeof(PlantBone) + chains.Capacity() * sizeof(PlantBoneChain);
    }

    // 첫 본이 뿌리 본이다. 부모가 늘 앞이고, 가지 하나의 본은 밑동부터 이어져 있다.
    Array<PlantBone> bones;
    // 뼈대의 가지와 차례가 같다.
    Array<PlantBoneChain> chains;
};

} // namespace rocks::plant
