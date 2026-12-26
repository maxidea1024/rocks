#pragma once

#include <Object/DetachedPath.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>
#include <Object/PropertyPath.h>

namespace rocks {

class ObjectRegistry;
struct ObjectFieldShape;

// 객체 필드 하나의 값을 읽는 동안 빌린다(Docs/Design/StateTree 12.10절). 컴파일한 경로로 같은
// 필드를 거듭 읽는 쪽이 쓴다. 한 번 읽기는 PathRead가 쉽다. 쓰기 주소는 주지 않는다. 필드 쓰기는
// 통지와 참조 추적이 있는 API(PathWrite·ObjectRegistry)로 한다.
//
// getter가 있는 필드는 getter가 준 값의 사본을, 객체 밖 필드(Sparks 필드)는 host가 준 값의 사본을
// 보여 준다. 열려 있는 동안 객체는 빌려져 있고 필드
// 쓰기는 Busy다. 그래서 오래 쥐지 않는다.
//
// 사용 예:
//   ObjectFieldView view(allocator);
//   auto opened = view.Open(registry, access, actor, characterType, HealthField);
//   if (!opened) { return opened; }
//   const float health = *static_cast<const float*>(view.Value());
//
// 수명: allocator와 연 registry는 이 값보다 오래 산다. 스레드: registry를 가진 쪽 스레드 전용이다.
class ROCKS_OBJECTRUNTIME_API ObjectFieldView {
public:
    // allocator는 getter·host가 준 값의 사본에 쓴다.
    explicit ObjectFieldView(Allocator& allocator) noexcept : box_(allocator) {
    }

    ObjectFieldView(const ObjectFieldView&) = delete;
    ObjectFieldView& operator=(const ObjectFieldView&) = delete;

    // registry에 든 object의 field를 연다. 앞에 연 것은 닫는다. 열 때마다 registry가 달라도 된다.
    // 여는 동안 access를 실행 문맥으로 쓰므로 다른 registry의 문맥 안에서 불러도 된다(World Tick
    // 안에서 에셋 읽기). classType은 field를 찾은 클래스다. 오류(닫힌
    // 채로): 객체가 없으면 StaleHandle·Destroyed, classType이나 그 파생이 아니면 TypeMismatch, 없는
    // 필드면 NotFound, 값 자리를 주지 않는 필드면 Unsupported, getter·host·할당의 오류.
    //
    // expected는 미리 풀어 둔 값 자리로 읽을 때 준다(그 필드를 풀 때의 ObjectFieldShape). 지금
    // 필드가 그 형식이 아니면 값을 열지 않고 Unsupported다.
    Result<void> Open(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle object, TypeId classType, const Guid& field,
                      const ObjectFieldShape* expected = nullptr) noexcept;

    void Close() noexcept;

    // 필드 값의 주소다. bit 필드면 ValueLocation::ReadBit가 받는 주소다. 닫혔으면 null이다.
    const void* Value() const noexcept {
        return value_;
    }

private:
    Borrow<Object> borrow_;
    EncodePin pin_;
    DetachedValue box_;
    const void* value_ = nullptr;
};

} // namespace rocks
