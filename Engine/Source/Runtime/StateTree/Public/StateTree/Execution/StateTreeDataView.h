#pragma once

#include <Object/ObjectHandle.h>
#include <Object/TypeLease.h>
#include <StateTree/StateTreeDataDesc.h>

namespace rocks {

// 문맥·외부 data 하나의 view다(UE FStateTreeDataView — Docs/Design/StateTree 6.5절, SRD43).
// 형식 lease와 값(struct는 주소, 객체는 handle)을 빌린다. 만든 쪽이 lease·값을 그 view를 쓰는 실행
// 문맥보다 오래 살게 한다. 문맥은 객체 주소를 쥐지 않는다 — 노드가 handle로 Registry에서 빌린다.
//
// 사용 예(컴포넌트가 문맥 data를 넘긴다):
//   context.SetContextDataByName("Actor", StateTreeDataView::Object(actorType, actor));
//   context.SetContextDataByName("Settings", StateTreeDataView::Struct(settingsType, &settings));
class ROCKS_STATETREE_API StateTreeDataView {
public:
    // 빈 view다(IsValid 거짓 — 선택 data가 없음, 설정 지우기).
    StateTreeDataView() noexcept = default;

    // 리플렉션 struct 값 하나다. type이 struct lease가 아니거나 memory가 null이면 Fatal이다.
    static StateTreeDataView Struct(const TypeLease& type, void* memory) noexcept;

    // 객체 하나다. type은 그 객체의 클래스 lease다. 클래스 lease가 아니거나 object가 null이면
    // Fatal이다.
    static StateTreeDataView Object(const TypeLease& type, ObjectHandle object) noexcept;

    bool IsValid() const noexcept {
        return type_ != nullptr;
    }

    bool IsObject() const noexcept {
        return !object_.IsNull();
    }

    // 빈 view면 nullptr다.
    const TypeLease* Type() const noexcept {
        return type_;
    }

    // struct 값 주소다(객체 view·빈 view는 nullptr).
    void* Memory() const noexcept {
        return memory_;
    }

    // 객체 handle이다(struct view·빈 view는 빈 handle).
    ObjectHandle Handle() const noexcept {
        return object_;
    }

    // desc 형식과 호환인지다(UE IsCompatibleWith): struct view는 struct 서술에 IsA, 객체 view는
    // 클래스 서술에 IsA이거나 interface 서술을 구현한다. 빈 view는 거짓이다.
    bool IsCompatibleWith(const StateTreeDataDesc& desc) const noexcept;

private:
    const TypeLease* type_ = nullptr;
    void* memory_ = nullptr;
    ObjectHandle object_;
};

} // namespace rocks
