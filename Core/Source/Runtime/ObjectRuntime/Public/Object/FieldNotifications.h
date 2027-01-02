#pragma once

#include <Base/Guid.h>
#include <Base/NumericLimits.h>
#include <Core/Delegate.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

// 실행 중 필드 변경 통지의 공개 형식이다(Docs/Design/ChangeNotification.ko.md 3.1절 — CN1, UE
// INotifyFieldValueChanged·FFieldId 대응). 구독·통지 API는 ObjectRegistry 멤버다(TrySubscribe·
// TrySubscribeAll·Unsubscribe·UnsubscribeAll·Notify·NotifyIndex·NotifyIfTarget·BeginNotifyGroup).
//
// 사용 예(UI 바인딩이 체력 필드를 구독한다):
//   auto handle = registry.TrySubscribe(access, actor, NotifyTarget{healthId},
//                                       FieldChangeDelegate::CreateLambda(
//                                           [&](ObjectHandle, Guid) noexcept { bar.Refresh(); }));
//   ...
//   registry.Unsubscribe(access, handle.Value());
namespace rocks {

// 통지 대상이다(필드는 FieldId, ROCKS_FUNCTION(Notify) 계산 값 함수는 FunctionId — CN-D3).
struct NotifyTarget {
    Guid id;
};

// 통지를 받는 delegate다: (바뀌었을 수 있는 객체, 통지 대상 ID). 통지의 뜻은 "바뀌었을 수 있음"이고
// 놓침은 없다 — 같은 값을 쓴 경우에도 올 수 있고 옛 값은 싣지 않는다(CN-D3).
using FieldChangeDelegate = Delegate<void(ObjectHandle, Guid)>;

// 구독 하나의 해제 key다. 기본값은 무효다. 객체가 파괴 요청·회수되면 그 구독은 사라지고 handle은
// 무효가 된다(Unsubscribe는 false — CN-D11).
struct FieldNotifyHandle {
    // 모든 대상 구독(TrySubscribeAll)의 target 표지다.
    static constexpr uint32 AllTargets = NumericLimits<uint32>::Max();

    ObjectHandle object{};
    uint32 target = AllTargets;
    DelegateHandle delegate{};
    // 구독 목록의 일련번호다(목록이 사라졌다 다시 생기면 다르다 — 옛 handle이 새 구독을 지우지
    // 않는다).
    uint64 serial = 0;

    bool IsValid() const noexcept {
        return !object.IsNull() && delegate.IsValid();
    }
};

// 통지 중첩 깊이 상한이다(Registry 단위 — 다른 객체로 이어지는 연쇄 포함, CN-D6). 넘는 통지는
// 구독자를 부르지 않고 버리며 ObjectStats::droppedNotifications에 센다. SL 5.4 연쇄 상한과 같은
// 수다.
inline constexpr uint32 MaxNotifyDepth = 16;

class ObjectRegistry;

// 통지 묶음이다(ObjectRegistry::BeginNotifyGroup — CN-D10). 열려 있는 동안의 통지를 (객체,
// 대상)마다 한 번으로 모았다가 가장 바깥 묶음을 닫을 때 낸다. 이동 전용이고 End나 소멸이 닫는다. 연
// Registry의 소유 스레드에서 닫고(다른 스레드에서 닫으면 Fatal) Registry보다 먼저 닫는다. 기본값은
// 열려 있지 않다.
class ROCKS_OBJECTRUNTIME_API NotifyGroup {
public:
    NotifyGroup() noexcept = default;

    NotifyGroup(NotifyGroup&& other) noexcept : registry_(other.registry_), access_(other.access_) {
        other.registry_ = nullptr;
    }

    NotifyGroup& operator=(NotifyGroup&& other) noexcept {
        if (this != &other) {
            End();
            registry_ = other.registry_;
            access_ = other.access_;
            other.registry_ = nullptr;
        }

        return *this;
    }

    NotifyGroup(const NotifyGroup&) = delete;
    NotifyGroup& operator=(const NotifyGroup&) = delete;

    ~NotifyGroup() {
        End();
    }

    bool IsActive() const noexcept {
        return registry_ != nullptr;
    }

    // 묶음을 닫는다(가장 바깥 묶음이면 모은 통지를 모은 순서대로 낸다). 두 번째부터는 아무것도
    // 하지 않는다.
    void End() noexcept;

private:
    friend class ObjectRegistry;

    NotifyGroup(ObjectRegistry* registry, ObjectAccessContext access) noexcept
        : registry_(registry), access_(access) {
    }

    ObjectRegistry* registry_ = nullptr;
    ObjectAccessContext access_{};
};

// 일부 통지를 막는다(ObjectRegistry::SetNotifyFilter). 막은 쪽이 나중에 스스로 알린다. 예측을
// 고치며 같은 값을 여러 번 쓰는 동안 쓴다(Docs/Design/GameNetworking 9.23절).
class NotifyFilter {
public:
    // field는 통지 대상의 ID다. 통지마다 불리므로 가벼워야 하고 registry를 바꾸지 않는다.
    virtual bool IsMuted(ObjectHandle object, const Guid& field) const noexcept = 0;

protected:
    ~NotifyFilter() = default;
};

// 살아 있는 동안 통지를 막는다(ObjectRegistry::SuppressNotifications). 만든 스레드에서 없앤다.
class ROCKS_OBJECTRUNTIME_API NotifySuppression {
public:
    ~NotifySuppression();
    NotifySuppression(const NotifySuppression&) = delete;
    NotifySuppression& operator=(const NotifySuppression&) = delete;

    // 쓰고 있는 필드가 아닌 통지를 막은 수다. 0이 아니면 값을 쓰는 동안 돈 코드가 객체를 고쳤다.
    uint32 Unexpected() const noexcept {
        return unexpected_;
    }

    // 그 가운데 처음 것이다. Unexpected()가 0이면 비어 있다.
    ObjectHandle UnexpectedObject() const noexcept {
        return unexpectedObject_;
    }

    Guid UnexpectedField() const noexcept {
        return unexpectedField_;
    }

private:
    friend class ObjectRegistry;

    NotifySuppression(ObjectRegistry& registry, ObjectHandle object, Guid field) noexcept;
    void Note(ObjectHandle object, Guid field) noexcept;

    ObjectRegistry& registry_;
    ObjectHandle object_;
    Guid field_;
    ObjectHandle unexpectedObject_{};
    Guid unexpectedField_{};
    uint32 unexpected_ = 0;
};

} // namespace rocks
