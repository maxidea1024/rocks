#pragma once

#include "../Transactions/ImportPins.h"
#include "SnapshotParts.h"

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class ObjectSlotHold;
class World;
struct GraphDeferredEvent;

} // namespace rocks

namespace rocks::editor::detail {

// 없앤 prefab 인스턴스 하나의 객체들이다(Docs/Design/Prefab/38-Pf10Stages.ko.md 16.45.17절). 모든
// 루트 Actor를 그래프 하나에 담으므로 루트끼리 강하게 참조해도 된다. 추적 항목과 슬롯 잡기는
// PlacedPrefabRecord가 따로 쥔다. 소유 스레드 전용이고 World보다 먼저 부순다.
//
// 사용 예:
//   if (auto taken = snapshot.Capture(world, actors, nodes); !taken) { return taken; }
//   ... PrefabWorld::RemoveInstance(id, hold, removed), 회수 ...
//   if (auto made = snapshot.Create(world, level, hold, events, roots); !made) { return made; }
//   ... PrefabWorld::RestoreInstance(removed, roots) ...
//   snapshot.RestoreEditorState(world);
//   snapshot.Clear();
class PlacedPrefabSnapshot {
public:
    explicit PlacedPrefabSnapshot(Allocator& allocator) noexcept;

    // actors와 그 아래 객체를 찍는다. nodes는 비운 뒤 찍은 노드를 받는다(Actor마다 CollectSubtree
    // 순서로 잇는다). World는 바꾸지 않는다. 오류: CollectSubtree, 그래프 저장, native 편집
    // 데이터의 오류, 할당 실패. 실패하면 비어 있다.
    Result<void> Capture(World& world, Span<const ObjectHandle> actors,
                         Array<ObjectHandle>& nodes) noexcept;

    // 찍은 객체를 hold가 잡은 슬롯에 만들어 공개한다. 아직 World에는 넣지 않는다. roots는 비운 뒤
    // Actor를 찍은 순서로 받는다. 없는 동안 클래스가 선언을 잃은 부분은 만들지 않고 자리를 옮긴다.
    // 대상이 아직 없는 이벤트 연결은 events에 더한다. 부르는 쪽이 ScriptCreationScope를 연다.
    //
    // native 편집 데이터를 읽지 못한 것은 실패가 아니다. nativeError에 첫 오류를 둔다.
    //
    // 오류: World::BeginExternalCreation, 그래프 읽기, World::PrepareActorCluster의 오류, 할당
    // 실패. 실패하면 아무것도 공개되지 않고, 회수하면 슬롯이 다시 잡혀 다시 부를 수 있다.
    Result<void> Create(World& world, ObjectHandle level, const ObjectSlotHold& hold,
                        Array<GraphDeferredEvent>& events, Array<RootRef<Object>>& roots,
                        ErrorCode& nativeError) noexcept;

    // 저장하지 않는 편집 상태(부착 자식의 순서, 임시로 숨긴 Actor)를 찍을 때로 맞춘다. World에 넣은
    // 뒤에 부른다.
    void RestoreEditorState(World& world) const noexcept;

    void Clear() noexcept;

    // 강한 import의 고정이다(기록부의 규칙은 SubtreeRecord와 같다).
    ImportPins& Pins() noexcept {
        return pins_;
    }

    // 쥔 handle을 바꾸고 바뀌었는지를 돌려준다. 끝난 import는 null이 되어 그 참조만 비운 채
    // 되살아난다.
    bool RemapObjects(const ObjectRemapTable& table) noexcept;

    usize Bytes() const noexcept {
        return graph_.Size() + nativeData_.Size();
    }

private:
    // 그래프 밖의 참조 대상이다.
    struct Import {
        ObjectHandle target{};
        // 찍을 때의 타입이다(죽은 weak 대상이면 비었다).
        TypeId type{};
        // type의 가장 가까운 native 형식이다. 스크립트 클래스는 reload로 사라질 수 있다.
        TypeId nativeType{};
        bool strong = false;
    };

    Result<void> CaptureParts(World& world, Span<const ObjectHandle> actors,
                              Array<ObjectHandle>& nodes) noexcept;
    // 지금 살아 있는 대상만 남긴 import 목록과 그 타입이다.
    Result<void> ResolveImports(World& world, Array<ObjectHandle>& targets,
                                Array<TypeId>& types) const noexcept;

    Allocator& allocator_;
    Array<uint8> graph_;
    Array<uint8> nativeData_;
    Array<Import> imports_;
    // Actor마다 그래프 노드의 위치다.
    Array<uint32> rootNodes_;
    Array<ObjectHandle> hiddenActors_;
    ImportPins pins_;
    ChildOrders orders_;
};

} // namespace rocks::editor::detail
