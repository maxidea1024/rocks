#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/Object.h>
#include <Object/TypeLease.h>

namespace rocks {

// 생성자만 실행한 클래스 인스턴스 하나다. ObjectRegistry에 넣지 않으며 handle이 없다. 클래스의
// 기본값을 객체를 게시하지 않고 읽을 때 쓴다. UE는 클래스마다 살아 있는 기본 객체(CDO)를 두지만
// Rocks는 두지 않는다(Docs/Design/RuntimeClassMetadata.ko.md '클래스 기본값 구현 명세').
//
// 값은 native 생성자가 정한 것뿐이다. 스크립트 필드는 host 저장소에 있어 없고, 런타임 참조 칸은
// null이다. lease는 이 객체보다 오래 살아야 한다.
//
// 사용 예(filter 클래스의 기본값을 읽는다):
//   auto type = filterClass.Resolve(types);
//   ClassDefaultInstance defaults;
//   if (type && defaults.Create(allocator, type.Value())) {
//       const auto& filter = static_cast<const SlotFilter&>(defaults.Get());
//   }
//
// 스레드: 한 스레드에서 쓴다. 생성자가 순수하면 어느 스레드든 된다.
class ROCKS_OBJECTRUNTIME_API ClassDefaultInstance {
public:
    ClassDefaultInstance() noexcept = default;

    ~ClassDefaultInstance() noexcept {
        Reset();
    }

    ClassDefaultInstance(const ClassDefaultInstance&) = delete;
    ClassDefaultInstance& operator=(const ClassDefaultInstance&) = delete;

    // lease 클래스의 인스턴스를 만든다. 앞의 것은 없앤다. 오류(빈 채): Unsupported(추상 클래스),
    // 할당 실패.
    Result<void> Create(Allocator& allocator, const TypeLease& lease) noexcept;

    // 인스턴스를 없앤다. 비었으면 아무 일도 없다.
    void Reset() noexcept;

    bool IsEmpty() const noexcept {
        return object_ == nullptr;
    }

    // 비었으면 Fatal이다.
    const Object& Get() const noexcept;
    Object& GetMutable() noexcept;

private:
    Allocator* allocator_ = nullptr;
    const TypeLease* lease_ = nullptr;
    // 저장소의 시작이다. 가상 함수표 때문에 object_와 다를 수 있다.
    void* memory_ = nullptr;
    Object* object_ = nullptr;
};

} // namespace rocks
