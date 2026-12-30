#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class ContentHasher;
class World;

// 스크립트 brush 하나의 저장되는 값을 해시에 넣는다(Docs/Design/Terrain 18.7절).
//
// brush의 파생 클래스가 더한 필드와, 그 필드가 가리키는 자기 안의 객체와 자기 component의 값이
// 든다. TerrainBrush와 Actor의 필드는 넣지 않는다: 결과에 드는 것은 부르는 쪽이 따로 넣는다. 다른
// Actor나 그 안의 객체는 무엇인지만 넣고 값은 넣지 않는다.
//
// 사용 예:
//   TerrainBrushStateRecord record(world);
//   if (auto added = record.Add(brush, hasher); !added) { return added; }
class TerrainBrushStateRecord {
public:
    // world는 이 객체보다 오래 산다.
    explicit TerrainBrushStateRecord(World& world) noexcept : world_(world) {
    }

    TerrainBrushStateRecord(const TerrainBrushStateRecord&) = delete;
    TerrainBrushStateRecord& operator=(const TerrainBrushStateRecord&) = delete;

    // 게임 스레드에서, brush를 빌리지 않은 채 부른다. 오류: brush나 그 객체를 읽지 못한 오류, 할당
    // 실패.
    Result<void> Add(ObjectHandle brush, ContentHasher& hasher) noexcept;

private:
    // object를 목록에서의 번호(1부터)로 바꾼다. 처음 보는 것이면 끝에 더한다.
    static Result<uint32> NumberOf(ObjectHandle target, bool weak, void* user) noexcept;
    // object가 brush 안에 있는지다.
    Result<bool> IsInside(ObjectHandle object, ObjectHandle brush) const noexcept;
    Result<void> AddValues(ObjectHandle object, Span<const Guid> skipped,
                           ContentHasher& hasher) noexcept;
    // 다시 열어도 같은 이름으로 object를 넣는다.
    Result<void> AddIdentity(ObjectHandle object, ContentHasher& hasher) const noexcept;

    World& world_;
    // 값을 넣었거나 넣을 객체다. 첫째가 brush다.
    Array<ObjectHandle> objects_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
