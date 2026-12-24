#pragma once

#include <Object/ObjectHandle.h>

// 복제 필드의 변경을 받는 쪽이다(Docs/Design/GameNetworking 6.4·6.16절). Registry는 네트워크 모듈을
// 모르고, 복제 등록부가 이것을 구현해 건다.
namespace rocks {

class ObjectRegistry;

// ObjectRegistry::WatchNetDirty로 켠 객체만 알린다. 세 함수 모두 Registry의 소유 스레드에서, 잠금
// 밖에서 불린다.
//
// 사용 예:
//   class Capture final : public NetDirtySink {
//       void OnNetFieldDirty(ObjectHandle object, uint32 field) noexcept override { ... }
//       void OnNetObjectReclaimed(ObjectHandle object) noexcept override { ... }
//       void OnNetTypeReplaced(ObjectHandle object) noexcept override { ... }
//   };
//
//   registry.SetNetDirtySink(access, &capture); // 켜기보다 먼저
//   registry.WatchNetDirty(access, actor);
//   ...
//   registry.UnwatchNetDirty(access, actor);
//   registry.SetNetDirtySink(access, nullptr);  // 모두 끈 뒤(아니면 Busy)
class ROCKS_OBJECTRUNTIME_API NetDirtySink {
public:
    NetDirtySink(const NetDirtySink&) = delete;
    NetDirtySink& operator=(const NetDirtySink&) = delete;

    // 복제 필드에 새 값을 썼다. field는 복제 번호(TypeLease::NetFieldIndex)다. 값이 정말
    // 달라졌는지는 보장하지 않는다. 쓰기의 한가운데서 불릴 수 있으므로 표시만 하고 객체를 읽거나
    // 바꾸지 않는다.
    virtual void OnNetFieldDirty(ObjectHandle object, uint32 field) noexcept = 0;

    // 켠 채로 객체가 회수된다. 이미 꺼졌고 handle로 객체를 찾을 수 없다.
    virtual void OnNetObjectReclaimed(ObjectHandle object) noexcept = 0;

    // 객체의 타입이 새 revision으로 바뀌었다(핫 리로드). 복제 번호가 달라졌을 수 있다. 여기서
    // UnwatchNetDirty를 불러도 된다.
    virtual void OnNetTypeReplaced(ObjectHandle object) noexcept = 0;

protected:
    NetDirtySink() noexcept = default;
    // Registry에 건 채 소멸하면 Fatal이다.
    ~NetDirtySink();

    bool IsAttached() const noexcept {
        return registry_ != nullptr;
    }

private:
    friend class ObjectRegistry;

    ObjectRegistry* registry_ = nullptr;
};

} // namespace rocks
