#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/Allocator.h>
#include <World/Physics/TriangleMeshData.h>

namespace rocks {

// 삼각형 메시 원소의 모서리 UV다(Docs/Design/PhysicsModule 14.6절 — UE FBodySetupUVInfo). 질의가
// 맞은 점의 UV를 찾는 데 쓴다. 삼각형과 모서리의 차례는 그 원소의 TriangleMeshData::indices와 같다.
// 정점을 거치지 않으므로 쿠킹 형상만 있는 원소에도 쓴다.
//
// 사용 예(채널 0에서 삼각형 하나의 UV):
//   if (faceIndex < uvs->triangleCount && uvs->channelCount != 0) {
//       const Vec2 first = uvs->At(0, faceIndex, 0);
//   }
//
// 스레드: 값 타입이다. 만든 뒤 바꾸지 않는다(원소들이 SharedPtr로 나눠 쥔다).
struct TriangleUvData {
    explicit TriangleUvData(Allocator& allocator) noexcept : uvs(allocator) {
    }

    // 범위를 검사하지 않는다. channel, triangle, corner는 각각 channelCount, triangleCount, 3보다
    // 작아야 한다.
    const Vec2& At(uint32 channel, uint32 triangle, uint32 corner) const noexcept {
        return uvs[(static_cast<usize>(channel) * triangleCount + triangle) *
                       TriangleMeshIndicesPerTriangle +
                   corner];
    }

    uint32 triangleCount = 0;
    uint32 channelCount = 0;
    // 채널마다 이어 둔 모서리 UV다. 길이는 channelCount × triangleCount × 3이다.
    Array<Vec2> uvs;
};

} // namespace rocks
