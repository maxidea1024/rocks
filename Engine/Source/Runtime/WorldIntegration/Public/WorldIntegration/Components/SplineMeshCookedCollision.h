#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/CookedShape.h>
#include <WorldIntegration/Components/SplineMeshCurve.h>

namespace rocks {

// 쿠킹이 휘어 구운 충돌이다(Docs/Design/EngineRuntime 46.6절). 쿠커(MeshComponentCook
// SplineMeshCollisionCooker)가 레벨의 componentData 행으로 쓰고
// SplineMeshComponent::ReadCookedLevelData가 읽는다. 배포 빌드는 실행 중에 convex 껍질과 삼각형
// 형상을 만들지 않으므로 이 데이터로만 부딪힌다.
//
// key가 구운 때의 곡선과 메시를 가리킨다. 지금 값의 KeyOf와 다르면 그 형상은 맞지 않는다.
//
// 사용 예(쿠커):
//   SplineMeshCookedCollision cooked(allocator);
//   cooked.key = SplineMeshCookedCollision::KeyOf(curve, meshId);
//   ...   // elements와 triangles를 채운다
//   if (auto written = cooked.TryWrite(out); !written) { return written; }
struct ROCKS_WORLDINTEGRATION_API SplineMeshCookedCollision {
    // 2: 거울상 삼각형의 번호.
    static constexpr uint16 Version = 2;

    explicit SplineMeshCookedCollision(Allocator& allocator) noexcept
        : elements(allocator), mirroredTriangles(allocator) {
    }

    // 곡선이 점을 옮기는 값과 메시 에셋의 해시다. 단면 상자(meshBounds)와 Polyte cluster 배율은
    // 충돌을 바꾸지 않아 들지 않는다.
    static ContentHash KeyOf(const SplineMeshCurve& curve, const AssetId& mesh) noexcept;

    // 쿠킹 byte를 out 끝에 쓴다. 오류: 원소가 구·캡슐·테이퍼드 캡슐·convex가 아니거나 유한하지
    // 않음, 원소가 BodyGeometryMaxElements보다 많음, 거부한 삼각형에 형상이 있음, 거울상 번호가
    // 커지지 않거나 형상 없이 있음(InvalidArgument), 형상 byte의 오류(WriteCookedShape), 할당 실패.
    // 실패하면 out에 일부가 남을 수 있다.
    Result<void> TryWrite(Array<uint8>& out) const noexcept;

    // TryWrite가 쓴 byte를 읽어 allocator로 만든다. 오류: 손상된 byte CorruptData, 이 빌드보다 새
    // 판 Unsupported, 할당 실패.
    static Result<SharedPtr<SplineMeshCookedCollision>> TryRead(Span<const uint8> bytes,
                                                                Allocator& allocator) noexcept;

    ContentHash key{};
    // 휜 원소 전부다(메시 원소의 차례). convex는 구운 형상(cooked)만 갖고 점이 없다. 물리가 거부한
    // 껍질은 cooked도 비어 있다.
    Array<BodyShapeElement> elements;
    // 휜 복잡 충돌 삼각형을 구운 형상이다. 메시에 없거나 물리가 거부했으면 비어 있다.
    SharedPtr<CookedShape> triangles;
    // 휘면서 모서리의 차례를 바꾼 삼각형의 번호다(FindMirroredTriangles). 늘 커진다. 모서리 UV를
    // 형상에 맞추는 데 쓴다. triangles가 비면 비어 있다.
    Array<uint32> mirroredTriangles;
    // 물리가 휜 삼각형을 거부했는지다(triangles는 비어 있다). 쿠킹이 행을 다시 쓸 때 경고한다.
    bool hasRefusedTriangles = false;
    // 휜 값이 유한하지 않아 elements에서 빠진 원소 수다. 쓰임은 hasRefusedTriangles와 같다.
    uint32 skippedElements = 0;
};

} // namespace rocks
