#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Object/ObjectHandle.h>

// 받은 값을 객체에 넣은 뒤의 통지가 도는 동안, 그 통지의 이유와 바뀐 원소를 알려 준다
// (Docs/Design/GameNetworking 6.19–6.21·7.11절). OnReplicated 함수, Apply 함수, 필드 구독자가
// 읽는다.
//
// 사용 예:
//   void Door::OnOpen() noexcept {
//       // 처음 받은 값이면 이미 열린 문이다. 여는 애니메이션을 재생하지 않는다.
//       if (NetApplyContext::Current().kind == NetApplyKind::Initial) { SnapOpen(); return; }
//       PlayOpen();
//   }
namespace rocks {

enum class NetApplyKind : uint8 {
    None,      // 받은 값의 통지가 아니다
    Initial,   // 새로 생긴 객체의 첫 값이다
    Update,    // 있던 객체의 값이 바뀌었다. 레벨에 배치된 객체는 처음 받은 값도 이것이다
    Reconcile, // 예측을 고친 뒤의 묶음 통지다
};

// 원소 단위 컨테이너(NetArray·NetList·NetMap·NetSet)에서 바뀐 원소의 자리다. 자리는
// NetArray·NetList의 []나 NetMap·NetSet의 KeyAt·ValueAt에 넘기는 번호다. 같은 통지를 먼저 받은
// 코드가 컨테이너를 고쳤으면 맞지 않을 수 있다.
struct NetElementIndices {
    Span<const uint32> added;   // 지금 컨테이너의 자리
    Span<const uint32> changed; // 지금 컨테이너의 자리
    Span<const uint32> removed; // 이전 컨테이너의 자리
    // 앞 단계의 코드가 컨테이너를 바꿔 원소마다의 자리를 줄 수 없다. 위 셋은 비어 있다. 컨테이너
    // 전체를 다시 본다.
    bool wholeChanged = false;
};

// OnReplicated 함수가 원소별 변경을 받는 매개변수다. 함수가 도는 동안만 유효하다.
//
// 사용 예:
//   ROCKS_PROPERTY(Replicated, OnReplicated = "OnItems") NetArray<Item> items;
//   void OnItems(const NetElementChanges<NetArray<Item>>& changes) noexcept {
//       for (const uint32 index : changes.added) { ShowItem(items[index]); }
//       for (const uint32 index : changes.removed) { HideItem(changes.previous[index]); }
//   }
template <class C>
struct NetElementChanges {
    const C& previous;
    Span<const uint32> added;
    Span<const uint32> changed;
    Span<const uint32> removed;
    // 참이면 위 셋이 비어 있다. 컨테이너 전체를 다시 본다(NetElementIndices와 같다).
    bool wholeChanged = false;
};

struct NetApplyContext {
    NetApplyKind kind = NetApplyKind::None;
    // 객체가 아직 BeginPlay 전이다.
    bool beforeBeginPlay = false;
    // 지금 알리는 객체와 필드(안정 ID)다.
    ObjectHandle object;
    Guid field;
    // 이 필드의 이전 값이다. 받는 쪽이 없으면 복사하지 않으므로 null일 수 있다.
    const void* previous = nullptr;
    // 원소 단위 컨테이너의 통지에만 있다.
    const NetElementIndices* elements = nullptr;

    // 지금 도는 것이 이 객체 이 필드의 받은 값 통지인가. Apply 함수와 spawn hook은 다른 필드의 통지
    // 안에서 setter를 거쳐 불릴 수 있으므로, 거기서 문맥을 읽을 때는 이것으로 자기 것인지 먼저
    // 본다.
    bool IsFor(ObjectHandle target, const Guid& id) const noexcept {
        return kind != NetApplyKind::None && object == target && field == id;
    }

    // 이 스레드에서 지금 도는 통지의 값이다. 통지 밖이면 kind가 None이다.
    ROCKS_OBJECTRUNTIME_API static const NetApplyContext& Current() noexcept;
};

// 살아 있는 동안 Current()가 context를 돌려준다. 중첩할 수 있다. 받은 값을 넣는
// 쪽(NetReplication)만 쓴다. context는 이것보다 오래 살아야 하고, 만든 스레드에서 없앤다.
class NetApplyScope {
public:
    ROCKS_OBJECTRUNTIME_API explicit NetApplyScope(const NetApplyContext& context) noexcept;
    ROCKS_OBJECTRUNTIME_API ~NetApplyScope();
    NetApplyScope(const NetApplyScope&) = delete;
    NetApplyScope& operator=(const NetApplyScope&) = delete;

private:
    const NetApplyContext* outer_;
};

} // namespace rocks
