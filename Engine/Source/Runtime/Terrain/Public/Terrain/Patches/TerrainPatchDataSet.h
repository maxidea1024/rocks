#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Terrain/Patches/TerrainPatchData.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

// 텍스처 패치 하나가 쥔 내부 데이터다(Docs/Design/Terrain 15.9절). 필드는 id만 두고 여기서 찾는다.
// 쓰지 않게 된 것도 undo가 되돌릴 수 있으므로 지우지 않는다. 저장할 때 쓰는 것만 적는다.
//
// byte 형식은 모두 little-endian이고 마커 "TNPD"와 버전으로 시작한다. 묶음은 id 순서다.
//
// 사용 예:
//   TerrainPatchDataSet set;
//   auto id = set.Add(data);
//   const Guid used[] = {id.Value()};
//   Array<uint8> bytes(TerrainAllocator());
//   (void)set.Write(used, bytes);
//   auto read = TerrainPatchDataSet::Read(bytes.View());   // read.Value().Find(id.Value())
class ROCKS_TERRAIN_API TerrainPatchDataSet {
public:
    // 이 코드가 쓰는 버전이다. 읽기는 이 버전까지다.
    static constexpr uint16 Version = 1;

    usize Count() const noexcept {
        return items_.Size();
    }

    // id의 데이터다. 없으면 null이다.
    SharedPtr<const TerrainPatchData> Find(const Guid& id) const noexcept;

    // data를 더하고 그 id를 준다. 이미 있으면 그대로다. 오류: null이면 InvalidArgument, 할당 실패.
    Result<Guid> Add(const SharedPtr<const TerrainPatchData>& data) noexcept;

    // used에 든 것만 output 끝에 적는다. 없는 id와 겹친 id는 건너뛴다. 적을 것이 없으면 아무것도
    // 쓰지 않는다. 오류: 할당 실패.
    Result<void> Write(Span<const Guid> used, Array<uint8>& output) const noexcept;

    // 모두 적는다. 나머지는 Write와 같다.
    Result<void> WriteAll(Array<uint8>& output) const noexcept;

    // bytes 전체를 읽는다. 0 byte면 빈 묶음이다. 오류: 마커나 id가 다름, 잘림, 남는 byte, 차례가
    // 어긋남, 모르는 마커, 맞지 않는 크기는 CorruptData, 새 버전은 Unsupported, 할당 실패.
    static Result<TerrainPatchDataSet> Read(Span<const uint8> bytes) noexcept;

private:
    // id가 들어갈 자리다(id 순서).
    usize LowerBound(const Guid& id) const noexcept;

    static Result<void> WriteItems(Span<const SharedPtr<const TerrainPatchData>> items,
                                   Array<uint8>& output) noexcept;

    // id 순서다.
    Array<SharedPtr<const TerrainPatchData>> items_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
