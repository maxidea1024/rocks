#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Object/Event.h>
#include <Object/FunctionBinding.h>
#include <Object/RuntimeTypeOps.h>

// 형식 지운 이벤트 상태다(Docs/Design/ScriptRuntime/13-EI3c-EI3d.ko.md d2-D3 — host가 컴파일 때
// 형식을 모르는 이벤트, Sparks 클래스 이벤트를 엔진 이벤트 필드로 노출할 때). Event<Args...>와
// 같은 의미(EventReflection ED2·ED4·ED6–ED8·ED13·ED24)를 발행 frame 위에서 한다:
// - native 구독은 형식 지움 구독자(EventSubscriber — 저장하지 않는다)이고 발행 frame을 그대로
//   받는다(deliver의 frame — 바꾸지 않는다).
// - 리플렉션 바인딩은 (대상 handle, FunctionId)이고 배치(layout)가 같은 함수만 받는다
//   (FunctionBinding::CreateWithLayout). 발행 frame으로 부른다.
// - 미해결 레코드(ED24)는 바인딩과 같은 번호 순서로 나열·저장된다.
// - 호출 순서는 섞인 등록 순서, 발행 중 추가·제거는 Core MulticastDelegate 규칙이다.
// - 구독이 생길 때 상태를 할당한다(구독 없는 객체 비용 없음 — ED13).
//
// 사용 예(host 연산표 thunk):
//   FrameEvent& event = StateOf(publisher, eventIndex);   // host가 찾는다
//   auto added = event.TrySubscribe(subscriber);
//   ...
//   // 발행: layout 배치의 frame을 만들어 칸을 채운 뒤
//   auto sent = event.TryBroadcast({registry, access, publisher}, frame);
//
// 계약:
// - layout은 이 상태보다 오래 산다(host는 클래스 레코드에 둔다).
// - frame은 layout 배치이고 칸이 모두 만들어져 있으며 ErrorCode 칸은 ErrorCode::None이다.
// - 바인딩·발행은 발행자 소유 스레드·접근 문맥에서만 한다. 발행은 발행자를 root로 붙잡는다
//   (파괴 요청된 발행자와 생성 중 발행자는 발행하지 않는다 — 논리 파괴가 Clear한다).
// - 이동·복사 금지(항목이 상태 주소를 쥔다). 발행 중 파괴는 Fatal이다(Core).
namespace rocks {

class ROCKS_OBJECTRUNTIME_API FrameEvent {
public:
    FrameEvent(Allocator& allocator, const FrameLayout& layout) noexcept;
    ~FrameEvent() noexcept;

    FrameEvent(const FrameEvent&) = delete;
    FrameEvent& operator=(const FrameEvent&) = delete;
    FrameEvent(FrameEvent&&) = delete;
    FrameEvent& operator=(FrameEvent&&) = delete;

    // native 구독을 더한다(ScriptRuntime 13장 d1-D1 — RuntimeEventOps::subscribe와 같은 release
    // 계약: 성공이면 항목이 없어질 때, 실패면 돌아오기 전에 정확히 한 번). 실패: ops나 그 함수가
    // null이면 InvalidArgument(이때만 release가 없다), alive가 이미 거짓이면 InvalidArgument, 할당
    // 실패.
    Result<DelegateHandle> TrySubscribe(EventSubscriber subscriber) noexcept;

    // 대상 객체의 리플렉션 함수 functionId를 바인딩한다(Event::TryBind와 같다 — AlreadyExists,
    // FunctionBinding::CreateWithLayout의 실패, 할당 실패). 죽은 바인딩을 분할 상환으로 정리한다.
    Result<DelegateHandle> TryBind(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   ObjectHandle target, Guid functionId) noexcept;

    // 풀리지 않은 바인딩을 미해결 레코드로 보존한다(Event::TryKeepUnresolved와 같다).
    Result<void> TryKeepUnresolved(ObjectHandle target, Guid functionId) noexcept;

    usize UnresolvedCount() const noexcept;

    // native 구독·리플렉션 바인딩 하나를 지운다(Event::Remove). 없으면 false다.
    bool Remove(DelegateHandle handle) noexcept;

    // 리플렉션 바인딩 handle 하나를 지운다(native 구독 handle이면 false — Event::Unbind).
    bool Unbind(DelegateHandle handle) noexcept;

    // target의 functionId 바인딩과 같은 쌍의 미해결 레코드를 지운다. 둘 다 없으면 false다.
    bool Unbind(ObjectHandle target, Guid functionId) noexcept;

    // target을 대상으로 하는 리플렉션 바인딩과 미해결 레코드를 지우고 그 수를 돌려준다.
    usize UnbindAll(ObjectHandle target) noexcept;

    // 모든 구독·바인딩·미해결 레코드를 지운다(발행자 논리 파괴 — ED8).
    void Clear() noexcept;

    // 대상이 사라졌거나 살아 있지 않은 바인딩과 미해결 레코드를 지우고 그 수를 돌려준다.
    usize Compact(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept;

    // 살아 있는 리플렉션 바인딩(resolved 참)과 미해결 레코드(거짓)를 등록 번호 순서로 visitor에
    // 넘긴다(Event::ForEachBinding — native 구독은 빼고). visitor의 실패는 그대로 돌려준다.
    Result<void> ForEachBinding(EventBindingVisitor visitor, void* user) const noexcept;

    bool IsBound() const noexcept;

    // 리플렉션 바인딩 레코드 수다(Event::BindingCount와 같다).
    usize BindingCount() const noexcept;

    // 발행한다(Event::TryBroadcast와 같다 — 발행자를 붙잡지 못하면 아무것도 부르지 않고 그 오류,
    // 리플렉션 바인딩의 첫 실패 코드, 구독이 없으면 성공). frame이 null이면 InvalidArgument다.
    Result<void> TryBroadcast(const EventContext& context, const void* frame) noexcept;

    const FrameLayout& Layout() const noexcept {
        return *layout_;
    }

    // source의 상태(native 구독·리플렉션 바인딩·미해결 레코드 — 등록 순서·handle 그대로)를 이
    // 이벤트로 옮긴다(ScriptRuntime 28장 32.11절 b3-D3 — 클래스 revision이 바뀐 instance의 이벤트
    // 상태를 새 배치의 이벤트로 넘긴다). 옮긴 뒤 source는 빈 이벤트이고 상태는 이 이벤트의 배치를
    // 쓴다. source에 상태가 없으면 할 일이 없다(성공).
    //   auto moved = next.TakeState(previous);
    // 실패: 이 이벤트에 상태가 있음·allocator가 다름·배치가 다름(크기·정렬·칸 수·오류 칸 offset·
    // digest — 바인딩이 digest로 frame을 대조한다) InvalidArgument, source가 발행 중 Busy.
    Result<void> TakeState(FrameEvent& source) noexcept;

private:
    struct State;

    Result<void> EnsureState() noexcept;

    Allocator* allocator_;
    const FrameLayout* layout_;
    State* state_ = nullptr;
};

} // namespace rocks
