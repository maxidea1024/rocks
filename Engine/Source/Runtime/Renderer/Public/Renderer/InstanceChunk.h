#pragma once

#include <Base/Types.h>
#include <Core/Math/Vector3.h>

namespace rocks::render {

// chunk 하나가 담는 자리 수다(Docs/Design/Renderer 55.3절). 점유 bit와 부호 bit가 uint64
// 하나씩이다.
inline constexpr uint32 InstanceChunkSlots = 64;

// 자리 slotCount개를 담는 chunk 수다.
constexpr uint32 InstanceChunkCount(uint32 slotCount) noexcept {
    return slotCount / InstanceChunkSlots + (slotCount % InstanceChunkSlots != 0 ? 1u : 0u);
}

// 묶음에서 연속한 자리 64개의 상자다. 점유한 자리의 메시 상자만 감싼다. 점유한 자리가 없는 chunk의
// 값은 뜻이 없다.
//
// 스레드: 값 타입이다(동기화 없음).
struct InstanceChunk {
    // 그리는 행렬(InstanceWorldMatrix)로 옮긴 world 축 상자다. primitive 원점 상대(cm)이고
    // 머티리얼의 WPO 변위는 더하지 않았다.
    Vec3 relativeMin;
    Vec3 relativeMax;
    // local 행렬로만 옮긴 primitive local 상자다(머티리얼의 object bounds).
    Vec3 localMin;
    Vec3 localMax;
    // 가장 큰 인스턴스의 world 경계 구 반지름(cm)이다.
    float largestRadius = 0.0f;
    // 가장 작은 인스턴스의 반지름(cm)이다. LOD를 인스턴스마다 고르는 묶음만 갖는다(55.6절).
    float smallestRadius = 0.0f;
};

} // namespace rocks::render
