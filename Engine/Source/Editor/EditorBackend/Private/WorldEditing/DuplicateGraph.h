#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/HashSet.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <ObjectSerialization/ObjectGraph.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;
class World;

} // namespace rocks

namespace rocks::editor::detail {

// 복제할 객체들을 저장한 메모리 그래프다(Docs/Design/RocksStrata/59-ActorDuplicate.ko.md 59.4절 4).
// Stage가 bytes를 빌리므로 Stage보다 오래 산다.
struct DuplicateGraph {
    explicit DuplicateGraph(Allocator& allocator) noexcept
        : bytes(allocator), importTypes(allocator), imports(allocator) {
    }

    Array<uint8> bytes;
    // 사본 밖을 가리키는 참조의 대상이다. 이미 없어진 weak 대상은 null이다.
    Array<TypeId> importTypes;
    Array<ObjectHandle> imports;
};

// actor가 레벨에 저장되지 않는지다(저장하지 않는 클래스, transient로 만든 것, 편집기 미리보기).
// 그래프는 이런 Actor와 그 안의 객체를 가리키는 참조를 비운다. 오류: 형을 읽지 못함.
Result<bool> IsUnsavedActor(World& world, ObjectHandle actor) noexcept;

// root와 그 아래 객체를 Outer가 앞서는 차례로 nodes 끝에 더한다. 저장하지 않는 객체와 그 아래는
// 빼고 skipped에 넣는다. 오류: 목록과 형을 읽지 못함, 할당 실패.
Result<void> AppendDuplicateNodes(World& world, ObjectHandle root, Array<ObjectHandle>& nodes,
                                  HashSet<ObjectHandle>& skipped) noexcept;

// 위와 같고 이미 모은 subtree(Outer가 앞서는 차례)에서 고른다. World가 없는 에셋의 객체에 쓴다.
Result<void> AppendSavedNodes(ObjectRegistry& registry, const ObjectAccessContext& access,
                              Span<const ObjectHandle> subtree, Array<ObjectHandle>& nodes,
                              HashSet<ObjectHandle>& skipped) noexcept;

// nodes를 out에 저장한다. 복제하지 않는 필드(DuplicateTransient)는 뺀다. 접근 구간
// (ObjectAccessScope) 안에서 부른다. 오류: SaveObjectGraphSet의 오류.
Result<void> SaveDuplicateGraph(ObjectRegistry& registry, const ObjectAccessContext& access,
                                Span<const ObjectHandle> nodes, DuplicateGraph& out) noexcept;

// graph를 읽을 Stage를 만들고 검증한다(Validate까지). baseOuter가 null이 아니면 맨 위 노드를 그
// 아래에 baseNames의 이름으로 만든다(ObjectGraphInput::baseNames). 오류: Stage의 오류, 할당 실패.
Result<UniquePtr<ObjectGraphStage>>
MakeDuplicateStage(ObjectRegistry& registry, const ObjectAccessContext& access,
                   const DuplicateGraph& graph, ObjectHandle baseOuter = {},
                   Span<const StringView> baseNames = {}) noexcept;

// 리플렉션 밖 편집 데이터를 from의 노드에서 같은 자리의 to의 노드로 옮긴다. 오류: 형 hook의 오류,
// 할당 실패.
Result<void> CopyDuplicateNativeData(Allocator& allocator, ObjectRegistry& registry,
                                     const ObjectAccessContext& access,
                                     Span<const ObjectHandle> from,
                                     Span<const ObjectHandle> to) noexcept;

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
