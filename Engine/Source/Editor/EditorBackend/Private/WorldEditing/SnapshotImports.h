#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;
struct GraphExternal;

} // namespace rocks

namespace rocks::editor {

class ObjectRemapTable;

} // namespace rocks::editor

namespace rocks::editor::detail {

// 죽은 강한 import를 어떻게 푸는지다.
enum class DeadImportMode : uint8 {
    // handle을 그대로 둔다. 그래프 읽기가 StaleHandle로 거부하므로, 그 객체가 되살아난 뒤 다시 할
    // 수 있다.
    Keep,
    // 그 참조만 비운다.
    Clear
};

// 없앤 객체의 스냅샷이 가리키는 바깥
// 객체다(Docs/Design/Prefab/40-Pf10cPropagation.ko.md 16.45.19절). 대상이 끝나도 타입을 쥐고 있어
// 그 참조만 비운 채 나머지를 되살릴 수 있다. 소유 스레드 전용이다.
//
// 사용 예:
//   if (auto kept = imports.Assign(world, saved.Value().Externals()); !kept) { return kept; }
//   ...
//   auto lost = imports.Resolve(world, DeadImportMode::Keep, targets, types);
class SnapshotImports {
public:
    explicit SnapshotImports(Allocator& allocator) noexcept : imports_(allocator) {
    }

    // externals로 새로 채운다. 오류: 할당 실패(그때 비어 있다).
    Result<void> Assign(World& world, Span<const GraphExternal> externals) noexcept;

    // 그래프 읽기에 줄 대상과 타입을 채운다(둘 다 비운 뒤). 돌려주는 값은 Clear가 비운 강한 참조의
    // 수다. 오류: 할당 실패, 접근 오류.
    Result<usize> Resolve(World& world, DeadImportMode mode, Array<ObjectHandle>& targets,
                          Array<TypeId>& types) const noexcept;

    // 대상을 바꾸고 바뀌었는지를 돌려준다. 끝난 대상은 null이 된다.
    bool Remap(const ObjectRemapTable& table) noexcept;

    void Empty() noexcept {
        imports_.Empty();
    }

private:
    struct Import {
        ObjectHandle target{};
        // 찍을 때의 타입이다(죽은 weak 대상이면 비었다).
        TypeId type{};
        // type의 가장 가까운 native 형식이다. 스크립트 클래스는 reload로 사라질 수 있다.
        TypeId nativeType{};
        bool strong = false;
    };

    Array<Import> imports_;
};

} // namespace rocks::editor::detail
