#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Foliage/Cells/FoliagePlacedInstance.h>
#include <Foliage/FoliageAllocator.h>

namespace rocks {

// 쿠킹한 식생 하나다. 편집할 때만 쓰는 값은 없다.
struct FoliageCookedInstance {
    Vector3<float> position{};
    // 단위 회전을 snorm16으로 줄인 x, y, z, w다.
    int16 rotation[4] = {0, 0, 0, 32767};
    Vector3<float> scale{1.0f, 1.0f, 1.0f};
    // FoliageVariation::Of의 값이다.
    uint16 variation = 0;

    ROCKS_FOLIAGE_API static FoliageCookedInstance Of(const FoliagePlacedInstance& plant) noexcept;

    // 회전은 다시 단위 길이로 맞춘다.
    ROCKS_FOLIAGE_API FoliagePlacedInstance ToPlaced() const noexcept;
};

// 칸의 묶음 하나다. 게임에 놓이지 않는 타입의 묶음은 비어 있다.
struct FoliageCookedBlock {
    Array<FoliageCookedInstance> instances{FoliageAllocator()};
};

// 게임이 읽는 칸 하나의 인스턴스 형식이다(Docs/Design/Foliage 8.8절). 묶음의 번호는 칸의 타입 표와
// 같다.
//
// little endian: 마커 "FOLC", uint16 판, uint32 묶음 수, 묶음마다 uint32 인스턴스 수, 그 뒤에
// 묶음마다 필드별 열(자리, 회전, 크기, 수).
//
// 사용 예:
//   if (auto written = FoliageCookedCellData::TryWrite(blocks.View(), bytes); !written) { ... }
//   auto read = FoliageCookedCellData::TryRead(bytes.View(), types.Size());
struct FoliageCookedCellData {
    // FoliageVariation이나 형식을 바꾸면 올린다. 쿠킹한 레벨이 모두 다시 만들어진다.
    static constexpr uint16 Version = 1;
    // 인스턴스 하나의 byte 수다.
    static constexpr usize InstanceBytes = 34;

    // blocks를 out 끝에 붙인다. 오류: 묶음이나 인스턴스의 수가 uint32를 넘음 CapacityExceeded, 할당
    // 실패(out은 부르기 전의 크기로 돌아간다).
    ROCKS_FOLIAGE_API static Result<void> TryWrite(Span<const FoliageCookedBlock> blocks,
                                                   Array<uint8>& out) noexcept;

    // bytes를 읽는다. blockCount는 칸의 타입 수다. 오류: 어긋남(마커, 다른 판, 잘림, 남는 byte,
    // 묶음 수, 유한하지 않은 자리나 크기, 길이가 0인 회전) CorruptData, 할당 실패 OutOfMemory.
    ROCKS_FOLIAGE_API static Result<Array<FoliageCookedBlock>> TryRead(Span<const uint8> bytes,
                                                                       usize blockCount) noexcept;
};

} // namespace rocks
