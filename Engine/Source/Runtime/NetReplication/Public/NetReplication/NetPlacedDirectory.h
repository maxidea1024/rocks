#pragma once

#include <Core/Guid.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks::net {

// 복제하지 않지만 두 쪽의 레벨에 똑같이 저장된 객체 하나의 이름이다
// (Docs/Design/GameNetworking 6.58절).
struct NetPlacedName {
    // 저장된 Actor의 ID다. 비었으면 이름이 없는 것이다.
    Guid entity{};
    // 그 Actor가 저장한 component의 배치 번호다. 0이면 Actor 자신이다.
    uint32 index = 0;
    // 그 번호까지 저장된 타입의 해시다. 두 쪽의 구성이 어긋나 번호가 다른 것을 가리키면 다르다.
    uint32 layout = 0;

    // 배치 번호의 상한이다. 넘는 번호는 받지 않는다.
    static constexpr uint32 MaxIndex = 65'535;

    bool IsNull() const noexcept {
        return entity == Guid{};
    }

    friend bool operator==(const NetPlacedName&, const NetPlacedName&) noexcept = default;
};

// 이름으로 찾은 것이다. 둘 다 비었으면 이쪽에 없다.
struct NetPlacedLookup {
    ObjectHandle object{};
    // 그 자리에 저장된 것이 있지만 구성이 다르다. 이때 object는 null이다.
    bool layoutDiffers = false;
};

// 레벨에 저장된 객체와 그 이름을 잇는다. World를 아는 쪽이 구현한다. 복제는 이것으로, 번호가 없는
// 대상을 가리키는 필드를 주고받는다.
//
// 두 물음의 오류는 OutOfMemory뿐이다. 지금 답할 수 없으니 다음 패스에 다시 물으라는 뜻이다. 어느
// 함수에서도 객체나 복제를 바꾸지 않는다.
//
// 사용 예:
//   auto name = directory.Describe(door);       // 서버
//   ...
//   auto found = directory.Find(received);      // 클라이언트
//   if (found && !found.Value().object.IsNull()) { ... }
class NetPlacedDirectory {
public:
    virtual ~NetPlacedDirectory() = default;

    // 상대가 찾을 수 있는 객체면 그 이름이고, 아니면 빈 이름이다. 가리킬 수 있는지의 규칙은 모두
    // 여기에 있다. 복제하는 객체도 저장된 것이면 이름이 있다.
    virtual Result<NetPlacedName> Describe(ObjectHandle object) noexcept = 0;

    // 이쪽에서 그 이름의 객체다. 파괴를 요청했으면 없는 것이다.
    virtual Result<NetPlacedLookup> Find(const NetPlacedName& name) noexcept = 0;

    // 이름이 없는 까닭이 이쪽에서 없어지는 중이거나 상대에게서 없앤 것인지다. 그것을 가리키는
    // 필드가 null로 가는 것은 잘못이 아니므로 알리지 않는다.
    virtual bool IsEnded(ObjectHandle object) const noexcept = 0;

    // 객체가 저장된 레벨의 key다(NetServerLevels). 레벨에 저장된 것이 아니면 비어 있다. 상대가 그
    // 레벨을 올렸는지 볼 때 쓴다.
    virtual Guid LevelKeyOf(ObjectHandle object) const noexcept = 0;

    // Describe와 Find의 답이 하나라도 달라질 수 있으면 커진다. 같으면 앞의 답이 그대로다.
    virtual uint64 Revision() const noexcept = 0;
};

} // namespace rocks::net
