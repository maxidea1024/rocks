#pragma once

#include "PlumeUvQuadTree.h"

#include <AssetRuntime/AssetManager.h>
#include <Base/Types.h>
#include <Core/Error.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Variant.h>
#include <Mesh/SkeletalMesh/SkinnedMeshLodVertices.h>
#include <Mesh/StaticMesh/StaticMeshLodVertices.h>

namespace rocks {

// 정적·스킨 메시 LOD 하나의 UV 매핑이다(UE FStaticMeshUvMapping·FSkeletalMeshUvMapping —
// Docs/Design/Plume/09-DataPorts/09.20.9-Pu8g3UvMapping.ko.md "매핑 만들기"·"찾기"·"World 캐시",
// 09.21.8-Pu8g4UvMapping.ko.md). 메시 정점 창(정적 또는 스킨 — UV만 읽는다)을 빌리므로 그 메시
// lease를 하나 쥔다. World 캐시(PlumeUvMappingCache)가 만들고 메시 포트 인스턴스가 같이 쥔다.
//
// 사용 예:
//   Vec3d bary;
//   const int32 triangle = mapping.FindAt(Vec2d(0.25, 0.75), 1.0e-4f, bary);
//
// 스레드: 만들기는 게임 스레드(포트 tick), 다 만든 뒤에는 바뀌지 않아 VM worker 여럿이 함께 찾는다.
// 수명: lease를 쥔 동안 정점 창이 그대로다(정점 창 수명 규칙).
class ROCKS_ENGINEPLUME_API PlumeMeshUvMapping final {
public:
    // 정점 창 하나다(정적 또는 스킨 — 같은 읽기 함수 Index·TexCoord·IndexCount).
    using Vertices = Variant<StaticMeshLodVertices, SkinnedMeshLodVertices>;

    // vertices의 uvSet UV로 찾기를 준비한다(아직 빈 트리 — Build가 채운다). uvSet은 vertices의 UV
    // 채널 수보다 작아야 한다(부르는 쪽이 검사).
    PlumeMeshUvMapping(Allocator& allocator, AssetLease lease,
                       const StaticMeshLodVertices& vertices, uint32 uvSet) noexcept;
    PlumeMeshUvMapping(Allocator& allocator, AssetLease lease,
                       const SkinnedMeshLodVertices& vertices, uint32 uvSet) noexcept;

    PlumeMeshUvMapping(const PlumeMeshUvMapping&) = delete;
    PlumeMeshUvMapping& operator=(const PlumeMeshUvMapping&) = delete;

    // 삼각형마다 UV box를 넣는다(퇴화·비유한 삼각형은 건너뜀). 오류: 할당 실패 OutOfMemory(이
    // 매핑은 버린다).
    Result<void> Build() noexcept;

    // 점 uv를 덮는 첫 삼각형이다(UE FindFirstTriangle(uv, tolerance)). 없으면 −1이고 bary는
    // 그대로다.
    int32 FindAt(const Vec2d& uv, float tolerance, Vec3d& bary) const noexcept;
    // box에 겹치는 첫 삼각형과 box 중심의 좌표다(UE FindFirstTriangle(box)). 없으면 −1이고 bary는
    // 그대로다.
    int32 FindIn(const Box2<double>& box, Vec3d& bary) const noexcept;

    uint32 UvSet() const noexcept {
        return uvSet_;
    }

    // 시험·진단용 트리다.
    const PlumeUvQuadTree& Tree() const noexcept {
        return tree_;
    }

private:
    // 삼각형 꼭짓점 UV를 double로 읽는다(index 차례 — 삼각형 t의 꼭짓점 k는 index t·3 + k). 창
    // 종류는 tag로 가른다(만들기와 찾기의 box 검사 뒤 좌표 계산에서만 부른다).
    struct Corners {
        const Vertices* vertices;
        uint32 uvSet;

        Vec2d operator()(int32 triangle, int32 corner) const noexcept {
            const usize position = static_cast<usize>(triangle) * 3 + static_cast<usize>(corner);
            const Vec2 uv = Visit(
                [this, position](const auto& window) noexcept {
                    return window.TexCoord(uvSet, window.Index(position));
                },
                *vertices);
            return Vec2d(static_cast<double>(uv.x), static_cast<double>(uv.y));
        }
    };

    Corners Uvs() const noexcept {
        return Corners{&vertices_, uvSet_};
    }

    AssetLease lease_;
    Vertices vertices_;
    uint32 uvSet_;
    PlumeUvQuadTree tree_;
};

} // namespace rocks
