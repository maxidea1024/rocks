#pragma once

#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/SharedPtr.h>
#include <Object/FieldNotifications.h>
#include <Object/GeneratedFieldAccess.h>
#include <Object/PropertyPath.h>

namespace rocks::ui {

// 화면/컨트롤러가 소유하는 변경 통지 바인딩 묶음이다(Docs/Design/UiToolkit 40장 — UE UMG MVVM의
// FieldNotify 구독). 소스 객체의 Notify 필드 통지(ObjectRegistry::TrySubscribe — 변경 통지 CN1)를
// 구독해, 등록 때 한 번과 그 필드가 바뀌었을 수 있을 때 경로를 읽어 대상 setter에 넘긴다. 경로는
// 등록 때 FieldId·배열 인덱스·Map 키로 해석하고 구독은 경로의 첫 필드다. 첫 필드가 Notify가 아니면
// 묶을 수 없다(InvalidArgument). 소스 쪽 알림은 소스가 낸다: 생성 setter·NotifyChanged·
// SetAndNotify, 경로 쓰기(PathWrite — CN1b).
//
// 객체를 GC 루트로 만들지 않는다. ObjectRegistry가 이 묶음보다 오래 살아야 하며 소유 스레드의
// ObjectAccessScope 안에서 사용한다. 소멸하면 남은 구독을 모두 지운다. 통지 안에서 대상 적용이
// 실패하면 Warning을 남기고, 대상이 사라졌으면 그 구독을 지운다.
//
// 사용 예:
//   WidgetFieldBindings bindings(objects);
//   auto bound = bindings.Bind(model, "healthRatio", bar,
//                              WidgetSetter(&ProgressBarWidget::SetValue));
//   if (!bound) {
//       return Result<void>::Failure(bound.Error());
//   }
//
//   bindings.Unbind(bound.Value());
//
// 수명: 통지 안에서 setter가 이 묶음을 부숴도 된다(전달은 생존 마커를 보고 멈춘다). 소스가 파괴되면
// 그 구독은 Registry에서 사라지고(CN-D11), 연결은 다음 Bind·SubscribeField 때 목록에서 정리된다.
class ROCKS_UIWIDGET_API WidgetFieldBindings {
public:
    using Setter = Delegate<Result<void>(ObjectRegistry&, ObjectHandle, const FieldValue&)>;

    explicit WidgetFieldBindings(ObjectRegistry& objects) noexcept;
    ~WidgetFieldBindings() noexcept;
    WidgetFieldBindings(const WidgetFieldBindings&) = delete;
    WidgetFieldBindings& operator=(const WidgetFieldBindings&) = delete;
    WidgetFieldBindings(WidgetFieldBindings&&) = delete;
    WidgetFieldBindings& operator=(WidgetFieldBindings&&) = delete;

    // 첫 값을 바로 적용하고 구독한다. 경로 해석 오류, 구독 오류(첫 필드가 Notify가 아니면
    // InvalidArgument), 첫 적용 오류는 그대로다(실패하면 구독은 남지 않는다).
    Result<FieldNotifyHandle> Bind(ObjectHandle source, StringView path, ObjectHandle target,
                                   Setter setter) noexcept;
    // 구독 없이 한 번 적용한다.
    Result<void> ApplyOnce(ObjectHandle source, StringView path, ObjectHandle target,
                           Setter setter) noexcept;
    // 첫 값 없이 구독만 한다(초기값을 staged 객체에 적용한 템플릿 생성이 쓴다).
    Result<FieldNotifyHandle> SubscribeField(ObjectHandle source, Guid field, ObjectHandle target,
                                             Setter setter) noexcept;
    // 첫 값 없이 구독하고, 통지가 오면 값을 읽지 않고 빈 FieldValue(kind Opaque)로 setter를
    // 부른다(Docs/Design/UiToolkit/53-Ut6Completion/53.07-Uh3Design.ko.md 53.7.4절 6항 c —
    // FieldValue에 실을 수 없는 객체 배열 필드의 바뀜을 지연 실행에 알린다). 인자: source는 통지를
    // 내는 객체, field는 source의 Notify 필드 id, target은 setter에 넘길 객체다. 오류: setter가
    // 비었거나 field가 빈 id면 InvalidArgument, field가 Notify가 아니면 Registry 구독의 오류
    // (InvalidArgument 등), 할당 실패 OutOfMemory다. 수명: Unbind하거나 이 묶음이 소멸할 때까지
    // 산다(소스가 파괴되면 위 클래스 주석과 같이 정리된다).
    //
    // 사용 예:
    //   bindings.SubscribeChange(model, itemsField, list, Setter::CreateLambda(
    //       [state, key](ObjectRegistry&, ObjectHandle, const FieldValue&) noexcept {
    //           state->Queue(key);
    //           return Result<void>::Success();
    //       }));
    Result<FieldNotifyHandle> SubscribeChange(ObjectHandle source, Guid field, ObjectHandle target,
                                              Setter setter) noexcept;
    // 구독 하나를 지운다(없으면 아무것도 하지 않는다).
    void Unbind(const FieldNotifyHandle& handle) noexcept;
    // 소스가 살아 있는 구독 수다(시험·진단).
    usize BindingCount() const noexcept;
    // 이후 만드는 연결의 재진입 검사를 끈다. 기본은 적용 중 같은 연결이 다시 불리면
    // CycleDetected(Warning)다. setter가 스스로 재귀를 막고 알리는 묶음(ViewModel 결합 guard —
    // Docs/Design/UiToolkit/53-Ut6Completion/53.05-Uh1Design.ko.md 53.5.4절 8항)이 쓴다.
    void AllowReentrantSetters() noexcept;
    ObjectRegistry& Registry() const noexcept;

private:
    struct Connection;
    Result<FieldNotifyHandle> Connect(ObjectHandle source, const PropertyPathBuffer& path,
                                      ObjectHandle target, Setter setter, bool initial,
                                      bool readValue = true) noexcept;
    // 전달 실패를 처리한다(대상이 사라졌으면 구독을 지우고, 아니면 Warning).
    void HandleFailure(Connection& connection, ErrorCode error) noexcept;
    // 소스가 더 살아 있지 않은 연결을 목록에서 뺀다(Registry 구독은 이미 사라졌다 — CN-D11).
    void PruneDead() noexcept;
    bool IsAlive(ObjectHandle object) const noexcept;
    ObjectRegistry& objects_;
    Array<SharedPtr<Connection>> connections_;
    // 생존 마커다(통지 delegate가 약하게 잡는다 — 전달 중 묶음이 부서지면 멈춘다).
    SharedPtr<uint8> life_;
    bool reentrantSetters_ = false;
};

// 생성 중인 위젯과 이미 공개된 위젯 모두 같은 타입 검사와 setter를 거친다.
template <class Owner, class Return, class Value>
Result<void> ApplyWidgetSetter(Owner& owner, Return (Owner::*method)(Value) noexcept,
                               const FieldValue& input, Allocator& allocator) noexcept {
    using Stored = RemoveCvRefT<Value>;
    Stored value = [&]() noexcept {
        if constexpr (IsSameV<Stored, String>) {
            return String(allocator);
        } else {
            return Stored{};
        }
    }();
    if constexpr (IsSameV<Stored, StringView>) {
        if (input.kind != ValueKind::Utf8String || !input.present) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        value = input.string.View();
    } else {
        auto decoded = ::rocks::detail::WriteScalarField(value, input, &allocator);
        if (!decoded) {
            return decoded;
        }
    }

    if constexpr (IsSameV<Return, void>) {
        (owner.*method)(Forward<Value>(value));
        return Result<void>::Success();
    } else {
        return (owner.*method)(Forward<Value>(value));
    }
}

// 값 하나를 받는 C++ setter를 리플렉션 필드의 목적지로 지정한다. 형식이 일치해야 하며,
// 숫자·bool·enum 등은 생성 필드 접근자와 같은 검증을 거친다. StringView는 호출 동안 유효하다.
template <class Owner, class Return, class Value>
WidgetFieldBindings::Setter WidgetSetter(Return (Owner::*method)(Value) noexcept) noexcept {
    return WidgetFieldBindings::Setter::CreateLambda(
        [method](ObjectRegistry& objects, ObjectHandle handle,
                 const FieldValue& input) noexcept -> Result<void> {
            if (!method) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            auto borrowed = objects.ResolveForWrite<Owner>(objects.OwnerAccess(), handle);
            if (!borrowed) {
                return Result<void>::Failure(borrowed.Error());
            }

            auto owner = borrowed.Value().Get();
            if (!owner) {
                return Result<void>::Failure(owner.Error());
            }

            return ApplyWidgetSetter(*owner.Value(), method, input, objects.ObjectAllocator());
        });
}

// 네이티브 위젯 이벤트를 Object의 C++ 멤버 함수에 연결한다. 매 호출 시 handle의
// 세대와 타입을 검사한다. 대상이 먼저 파괴되면 호출을 건너뛴다. 저장소 수명 안에서 사용한다.
// ex) (void)toggle.OnChanged().TryAdd(WidgetMethod(objects, label.Handle(), &Widget::SetEnabled))
template <class Owner, class... Args>
Delegate<void(Args...)> WidgetMethod(ObjectRegistry& objects, ObjectHandle target,
                                     void (Owner::*method)(Args...) noexcept) noexcept {
    return Delegate<void(Args...)>::CreateLambda([&objects, target, method](Args... args) noexcept {
        if (method) {
            auto borrowed = objects.ResolveForWrite<Owner>(objects.OwnerAccess(), target);
            if (borrowed) {
                auto owner = borrowed.Value().Get();
                if (owner) {
                    (owner.Value()->*method)(Forward<Args>(args)...);
                }
            }
        }
    });
}

} // namespace rocks::ui
