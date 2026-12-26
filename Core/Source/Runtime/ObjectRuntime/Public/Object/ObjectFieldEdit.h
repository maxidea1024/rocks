#pragma once

#include <Object/DetachedPath.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class ObjectRegistry;
struct ObjectFieldShape;

// 객체 필드 하나를 통째로 바꾼다(Docs/Design/StateTree 13.4절). 지금 값의 사본을 열어 C++ 형식으로
// 고친 뒤 Commit으로 넣는다. FieldValue로 나를 수 없는 값(struct·배열·Sparks struct)을 미리 풀어 둔
// 값 자리로 거듭 쓰는 쪽이 쓴다. 한 번 쓰기는 PathWrite가 쉽다. 읽기만 하면 ObjectFieldView다.
//
// 사용 예:
//   ObjectFieldEdit edit(allocator);
//   if (auto opened = edit.Open(registry, access, object, classType, field, &shape); !opened) {
//       return opened;
//   }
//   *static_cast<Vec3d*>(edit.Value()) = target;
//   return edit.Commit();
//
// 수명: allocator와 연 registry는 이 값보다 오래 산다. 스레드: registry를 가진 쪽 스레드 전용이다.
class ROCKS_OBJECTRUNTIME_API ObjectFieldEdit {
public:
    // allocator는 값의 사본에 쓴다. 넣은 뒤 그 값이 객체의 것이 되므로 registry의
    // ObjectAllocator여야 한다.
    explicit ObjectFieldEdit(Allocator& allocator) noexcept : box_(allocator) {
    }

    ObjectFieldEdit(const ObjectFieldEdit&) = delete;
    ObjectFieldEdit& operator=(const ObjectFieldEdit&) = delete;

    // object의 field 값의 사본을 연다. 앞에 연 것은 버린다. classType은 field를 찾은 클래스다.
    // expected를 주면 지금 필드의 형식이 그것과 같은지 본다(ObjectFieldView::Open과 같다). 오류:
    // 객체가 없으면 StaleHandle·Destroyed, classType이나 그 파생이 아니면 TypeMismatch, 없는 필드면
    // NotFound, 형식이 다르거나 통째로 옮길 수 없는 필드(강한 참조 등)면 Unsupported, getter·host·
    // 할당의 오류.
    Result<void> Open(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle object, TypeId classType, const Guid& field,
                      const ObjectFieldShape* expected = nullptr) noexcept;

    // 연 사본이다. 열지 않았으면 null이다.
    void* Value() noexcept {
        return box_.Value();
    }

    // 사본을 객체에 넣고 닫는다. setter가 있는 필드는 setter로 넣는다. 구독자에게 알린다. 실패하면
    // 객체는 그대로다. 오류: 열지 않았으면 NotReady, 연 뒤 객체가 바뀌었거나 필드가 열려 있으면
    // Busy, setter 없는 ReadOnly 필드면 Unsupported, 검증 hook이 거부하면 InvalidArgument,
    // setter·host의 오류.
    Result<void> Commit() noexcept;

private:
    Result<void> Publish(PropertyPath path) noexcept;

    DetachedValue box_;
    ObjectRegistry* registry_ = nullptr;
    ObjectAccessContext access_{};
    ObjectHandle object_{};
    Guid field_{};
    uint64 stamp_ = 0;
    bool setter_ = false;
};

} // namespace rocks
