#pragma once

#include "MeshDrawGeometry.h"

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Vector3.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 지금 그리는 메시와 LOD다. 달라지면 푼 사본과 고른 변은 옛것이다.
struct MeshDrawKey {
    ObjectHandle mesh{};
    uint32 lod = 0;

    friend bool operator==(const MeshDrawKey&, const MeshDrawKey&) noexcept = default;
};

// 그리는 메시의 Polyte 데이터다(viewport의 글 — 18.7절 6).
struct MeshDrawPolyte {
    uint32 triangleCount = 0;
    uint32 clusterCount = 0;
    // 그 가운데 voxel cluster의 수와, 그 brick과 voxel의 수다.
    uint32 voxelClusterCount = 0;
    uint32 brickCount = 0;
    uint32 voxelCount = 0;
    // 위치 격자의 간격은 2^-positionPrecision cm다.
    int32 positionPrecision = 0;
    uint32 normalBits = 0;
    // 늘 올라와 있는 byte 수(표와 루트 page)와 필요할 때 읽는 byte 수다.
    uint64 residentBytes = 0;
    uint64 streamedBytes = 0;

    friend bool operator==(const MeshDrawPolyte&, const MeshDrawPolyte&) noexcept = default;
};

// 굽기가 그리는 LOD에 쓰는 라이트맵이다. 컴포넌트가 해상도를 바꾼 것은 모른다.
struct MeshDrawLightmap {
    // 라이트맵이 읽는 UV 채널이다.
    uint32 channel = 0;
    // 라이트맵의 한 변(texel)이다. 1–4096이다.
    uint32 resolution = 0;

    friend bool operator==(const MeshDrawLightmap&, const MeshDrawLightmap&) noexcept = default;
};

// 그리는 LOD의 크기와 메시 경계다.
struct MeshDrawInfo {
    MeshDrawKey key{};
    // 그리는 메시의 LOD 수다.
    uint32 lodCount = 1;
    uint32 vertexCount = 0;
    uint32 triangleCount = 0;
    uint32 uvChannels = 0;
    // 메시 공간의 경계 상자와 구의 반지름이다(cm).
    Box<double> bounds{};
    double boundsRadius = 0.0;
    // 있으면 위의 정점과 삼각형 수는 대체 메시의 것이다.
    Optional<MeshDrawPolyte> polyte{};
    // 굽기가 받지 않는 해상도(0 이하, 4096 초과)면 없다.
    Optional<MeshDrawLightmap> lightmap{};
};

// 충돌에 쓰는 삼각형이다(메시 공간 cm).
struct MeshCollisionTriangles {
    explicit MeshCollisionTriangles(Allocator& allocator) noexcept
        : vertices(allocator), indices(allocator) {
    }

    Array<Vec3d> vertices;
    Array<uint32> indices;
};

// viewport 도구가 그리는 메시를 읽는 길이다(Docs/Design/MeshEditor 16.6절 2). 창은 미리보기
// 메시를 읽는 PreviewMeshReader를, 시험은 만든 메시를 쓴다. 소유 스레드 전용이다.
class MeshDrawSource {
public:
    virtual ~MeshDrawSource() noexcept = default;

    // 그리는 메시다. 로드 전이거나 장면이 없으면 빈 값이다. 프레임마다 부른다.
    virtual Optional<MeshDrawInfo> Info() const noexcept = 0;
    // 그리는 LOD를 푼다. 오류: 그릴 것이 없음 NotReady, 자료 읽기·풀기의 오류.
    virtual Result<void> ReadGeometry(MeshDrawGeometry& out) const noexcept = 0;
    // 복잡 충돌에 쓰는 삼각형을 읽는다(out은 비운 뒤 채운다). 오류는 위와 같다.
    virtual Result<void> ReadCollision(MeshCollisionTriangles& out) const noexcept = 0;
    // 슬롯 material의 머티리얼이 양면인지다. 머티리얼이 없거나 읽지 못하면 거짓이다.
    virtual bool IsTwoSided(uint32 material) const noexcept = 0;
};

} // namespace rocks::editor
