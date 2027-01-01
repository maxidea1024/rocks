#pragma once

#include <Base/Compiler.h>
#include <Base/Types.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Error.h>
#include <Foliage/Cells/FoliageEditBlock.h>

namespace rocks {

// 인스턴스가 번호로 가리키는 칸의 바닥 표를 byte와 함께 옮기는지다. 타입 표는 늘 옮긴다.
enum class FoliageEditTables : uint8 {
    Moved,
    // 표가 가지 않는다. 그 번호는 없음으로 쓴다.
    Left
};

// 칸 하나의 인스턴스를 레벨에 저장하는 byte 형식이다(Docs/Design/Foliage 8.4절). 타입과 바닥은 칸
// 컴포넌트의 리플렉션 필드이고 여기에는 그 번호만 있다. 같은 데이터는 늘 같은 byte다.
//
// little endian: 마커 "FOLE", uint16 판, uint32 묶음 수, 묶음마다 uint32 다음 번호와 uint32
// 인스턴스 수와 필드별 열(식생 번호, 자리, 회전, 맞추기 전 회전, 크기, zOffset, 깃발, 바닥 번호).
//
// 사용 예:
//   Array<uint8> bytes(FoliageAllocator());
//   if (auto written = FoliageEditDataFormat::TryWrite(blocks.View(), bytes); !written) { ... }
//   auto read = FoliageEditDataFormat::TryRead(bytes.View(), types.Size(), bases.Size());
struct FoliageEditDataFormat {
    static constexpr uint16 Version = 1;
    // 인스턴스 하나의 byte 수다.
    static constexpr usize InstanceBytes = 72;

    // blocks를 out 끝에 붙인다. 오류: 묶음이나 인스턴스의 수가 uint32를 넘음 CapacityExceeded, 할당
    // 실패(out은 부르기 전의 크기로 돌아간다).
    ROCKS_FOLIAGE_API static Result<void>
    TryWrite(Span<const FoliageEditBlock> blocks, Array<uint8>& out,
             FoliageEditTables tables = FoliageEditTables::Moved) noexcept;

    // bytes를 읽는다. blockCount와 baseCount는 칸의 타입 수와 바닥 수다. 오류: 새 판 Unsupported,
    // 그 밖의 어긋남(마커, 잘림, 남는 byte, 묶음 수, 오름차순이 아니거나 다음 번호보다 작지 않은
    // 식생 번호, FoliageInstance::Validate가 거부하는 값) CorruptData, 할당 실패 OutOfMemory.
    ROCKS_FOLIAGE_API static Result<Array<FoliageEditBlock>>
    TryRead(Span<const uint8> bytes, usize blockCount, usize baseCount) noexcept;
};

} // namespace rocks

#endif
