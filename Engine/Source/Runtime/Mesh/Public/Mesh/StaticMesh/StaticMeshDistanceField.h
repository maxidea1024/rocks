#pragma once

#include <AssetRuntime/BulkData.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Shapes.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

// 정적 메시의 쿠킹 거리장이다(Docs/Design/Renderer 37.5a절 RD1, UE FDistanceFieldVolumeData).
namespace rocks {

// 거리장 mip 하나다. data는 indirection 표(칸마다 uint32 little-endian — brick 번호 또는
// MeshDistanceFieldEmptyBrick, x가 가장 빨리 돈다) 뒤에 brick byte(MeshDistanceFieldBrickBytes씩,
// 번호 순서)를 이은 것이다.
//
// 스레드: 값 타입이다(동기화 없음).
ROCKS_STRUCT()
struct StaticMeshDistanceFieldMip {
    ROCKS_GENERATED_BODY()

    // 축마다의 indirection 칸 수다.
    ROCKS_PROPERTY() uint32 brickCountX = 0;
    ROCKS_PROPERTY() uint32 brickCountY = 0;
    ROCKS_PROPERTY() uint32 brickCountZ = 0;
    // 값이 든 brick 수다(빈 칸은 세지 않는다).
    ROCKS_PROPERTY() uint32 brickCount = 0;
    ROCKS_PROPERTY() BulkDataRef data;

    uint64 CellCount() const noexcept {
        return uint64{brickCountX} * brickCountY * brickCountZ;
    }
};

// 메시 표면까지의 부호 있는 거리다. 안쪽이 음수다. 에디터 패키지·서버 쿠킹·거리장을 만들지 않은
// 메시는 비어 있다. mip 0이 가장 곱고, 마지막 mip은 메시와 함께 올라온다(나머지는 스트리밍).
// 배치 값(voxel 크기·부호화 폭·UV 변환)은 MeshDistanceFieldMipLayoutOf가 bounds와 칸 수에서 구한다.
//
// 사용 예:
//   if (mesh.distanceField.IsPresent()) {
//       const StaticMeshDistanceFieldMip& coarse = mesh.distanceField.mips.Last();
//       const MeshDistanceFieldMipLayout layout =
//           MeshDistanceFieldMipLayoutOf(mesh.distanceField.bounds, coarse);
//   }
ROCKS_STRUCT()
struct StaticMeshDistanceField {
    ROCKS_GENERATED_BODY()

    explicit StaticMeshDistanceField(Allocator& allocator) noexcept : mips(allocator) {
    }

    bool IsPresent() const noexcept {
        return !mips.IsEmpty();
    }

    // 비운다(할당기는 그대로).
    void Reset() noexcept {
        bounds = Box<double>{};
        mostlyTwoSided = false;
        mips.Clear();
    }

    // 빌드가 넓힌 메시 상자다(메시 공간 cm — 값은 float로 정확하다).
    ROCKS_PROPERTY() Box<double> bounds {};
    // 양면 섹션이 넷에 하나를 넘는 메시다. 추적이 뒤집힌 거리를 표면으로 다룬다.
    ROCKS_PROPERTY() bool mostlyTwoSided = false;
    // 비었거나 MeshDistanceFieldMips개다.
    ROCKS_PROPERTY() Array<StaticMeshDistanceFieldMip> mips;
};

} // namespace rocks
