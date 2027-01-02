#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Mesh/StaticMesh/StaticMesh.h>
#include <Object/SoftObjectRef.h>

// 나무에 놓은 잎이다(Docs/Design/Foliage 17.11절). Foliage Distributor 노드가 만든다.
namespace rocks::plant {

struct PlantLeaf {
    Vec3 position;
    // 메시의 +Z가 뻗는 쪽, +Y가 앞면이다.
    Quat rotation;
    float scale = 1.0f;
    // PlantFoliage::meshes의 색인이다.
    uint32 mesh = 0;
    // 붙은 자리다: PlantBody::skeleton의 가지, 그 가지에서 바로 앞 점의 차례, 다음 점까지의
    // 비율이다. 비율은 가지의 끝에서만 1이다.
    uint32 branch = 0;
    uint32 segment = 0;
    float fraction = 0.0f;
    // 붙은 자리의, 뿌리에서 가지를 따라 잰 길이(cm)다.
    float lengthFromRoot = 0.0f;

    bool operator==(const PlantLeaf& other) const noexcept = default;
};

// 스레드: 고치지 않는 동안 여러 스레드가 함께 읽을 수 있다.
struct PlantFoliage {
    static constexpr usize MaxLeaves = 1000000;

    explicit PlantFoliage(Allocator& allocator) noexcept : meshes(allocator), leaves(allocator) {
    }

    // other의 내용을 복사한다. 오류: 할당 실패(내용이 섞일 수 있어 버려야 한다).
    ROCKS_PLANTGRAPHTOOLS_API Result<void> CopyFrom(const PlantFoliage& other) noexcept;

    // 배열들이 차지한 바이트다.
    ROCKS_PLANTGRAPHTOOLS_API usize ByteSize() const noexcept;

    // 겹치지 않는다.
    Array<SoftObjectRef<StaticMesh>> meshes;
    Array<PlantLeaf> leaves;
};

} // namespace rocks::plant
