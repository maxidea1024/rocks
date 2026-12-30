#pragma once

#include "RootNodes.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Object/EditObjects.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

class ObjectRemapTable;

} // namespace rocks::editor

namespace rocks::editor::detail {

// 다른 루트를 강하게 가리키는 owner 하나의 필드들이다. 객체에 끊긴 값이 있는 동안 values는 끊기 전
// 값을 담는다(AssignDetachedValues가 맞바꾼다).
struct RootLinkOwner {
    explicit RootLinkOwner(Allocator& allocator) noexcept : fields(allocator), values(allocator) {
    }

    ObjectHandle owner{};
    Array<Guid> fields;
    Array<UniquePtr<UndoReferenceValue>> values;
};

// 함께 만든 루트들 사이의 강한 참조다(Docs/Design/RocksStrata/59-ActorDuplicate.ko.md STD429). 생성
// 기록의 undo는 스냅샷을 찍기 전에 끊어 두고, redo는 루트를 하나씩 되살린 뒤 다시 쓴다(되살리는
// 동안 아직 없는 대상을 강하게 가리키면 로드가 실패한다). 삭제는 TransactionHistory::
// CutStrongReferences가 값 단계로 기록하므로 쓰지 않는다. 쓰기는 통지하지 않는다(곧 없앨 객체이거나
// 막 되살린 객체다). 소유 스레드 전용이고 Registry보다 먼저 부순다.
class RootLinks {
public:
    RootLinks(Allocator& allocator, World& world) noexcept;

    // nodes(handle 순)의 서로 다른 루트 사이 강한 참조를 모두 끊을 수 있는지 본다(바꾸지 않는다).
    // 끊을 수 없으면(Required 필드, 되쓸 수 없는 모양) Warning과 Unsupported다.
    static Result<void> Check(Allocator& allocator, World& world,
                              Span<const RootNode> nodes) noexcept;

    // nodes의 서로 다른 루트 사이 강한 참조를 null로 바꾸고 끊기 전 값을 쥔다. 오류는 Check와 같고
    // 실패하면 바뀐 것이 없다.
    Result<void> Cut(Span<const RootNode> nodes) noexcept;

    // 쥔 값을 다시 쓰고 놓는다. 쓰지 못한 owner(되살리지 못함 등)는 Warning을 남기고 계속 쥔다(다시
    // 부르면 그것만 쓴다). 첫 오류를 돌려준다.
    Result<void> Restore() noexcept;

    // 쥔 owner와 값의 handle을 바꾼다(15장 15.13절 4). 바뀌었는지를 돌려준다.
    bool RemapObjects(const ObjectRemapTable& table) noexcept;

    usize OwnerCount() const noexcept {
        return owners_.Size();
    }

private:
    // 끊긴 값(적용 전)을 owner마다 out에 모은다.
    static Result<void> Collect(Allocator& allocator, World& world, Span<const RootNode> nodes,
                                Array<UniquePtr<RootLinkOwner>>& out) noexcept;
    // entry의 값을 객체와 맞바꾼다.
    static Result<void> Swap(Allocator& allocator, World& world, RootLinkOwner& entry) noexcept;

    Allocator& allocator_;
    World& world_;
    Array<UniquePtr<RootLinkOwner>> owners_;
};

} // namespace rocks::editor::detail
