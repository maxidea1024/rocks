#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlacedPrefabLookup.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <EditorBackend/WorldEditing/MakePrefab.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor::detail {

// prefab 하나로 묶을 것이다.
struct MakePrefabSelection {
    explicit MakePrefabSelection(Allocator& allocator) noexcept
        : actors(allocator), instances(allocator) {
    }

    // 본문이 될 보통 Actor다. 고른 차례가 앞이고, 거기에 붙어 있어 함께 드는 것이 뒤다.
    Array<ObjectHandle> actors;
    // 중첩으로 넣을 인스턴스다.
    Array<PlacedPrefabTarget> instances;
    ObjectHandle level{};
};

// 고른 Actor와 거기에 붙은 Actor를 모두 모으고, 묶을 수 없는 구성이면 거부한다(Docs/Design/Prefab/
// 42-Pf10gMakePrefab.ko.md "거부"). 같은 Actor는 한 번만 넣고, 인스턴스의 Actor는 인스턴스 전체를
// 뜻한다. 자식 Actor는 컴포넌트가 다시 만들므로 넣지 않는다. World를 바꾸지 않는다.
//
// 참조, 기울임, 읽기 전용 Level, 칠한 식생의 데이터는 여기서 보지 않는다.
//
// 오류: 거부 Unsupported(빈 선택은 InvalidArgument)이고 failure에 까닭, 이 World의 Actor가 아님
// StaleHandle, 파괴 대기 InvalidArgument, 할당 실패. 실패하면 out의 내용은 정해져 있지 않다.
Result<void> CollectMakePrefabSelection(World& world, Span<const ObjectHandle> selected,
                                        MakePrefabSelection& out,
                                        MakePrefabFailure& failure) noexcept;

} // namespace rocks::editor::detail

#endif // ROCKS_WITH_EDITOR_DATA
