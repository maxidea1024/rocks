#pragma once

#include <NetReplication/NetPartialReferences.h>

namespace rocks::net {

class NetServerReplication;

// 이쪽 객체의 값을 견주려고 양자화할 때 쓴다(NetSchema::QuantizeForCompare). 객체를 번호로 바꾸지
// 않고 handle 그대로 담으므로 복제하지 않는 객체도 서로 구별된다. 사용 기록을 적지 않는다. 글자를
// 읽을 수 없는 이름만 거절한다.
//
// sender를 주면 그 서버가 가리키지 못하는 객체를 보았는지도 답한다(SawUnnamed).
//
// 이렇게 만든 값은 상태가 아니다. handle의 slot이 객체 번호의 자리에 들어 있어
// NetObjectReference::IsNull이나 HasObject로 물으면 안 된다. 같은지만 본다.
class ROCKS_NETREPLICATION_API NetCompareReferences final : public NetPartialReferences {
public:
    explicit NetCompareReferences(NamePool* names,
                                  const NetServerReplication* sender = nullptr) noexcept
        : NetPartialReferences(names), sender_(sender) {
    }

    // 지금까지 양자화한 값에 sender가 null로 보낼 객체가 있었는지다. 번호로도 레벨에 저장된
    // 이름으로도 가리킬 수 없는 객체이거나 이미 없어진 객체다.
    bool SawUnnamed() const noexcept {
        return sawUnnamed_;
    }

    Result<NetObjectReference> FindObject(ObjectHandle object, bool allowPlaced) noexcept override;

    // 이쪽 코드가 다른 이름 표의 이름을 넣어 두었을 수 있다. 키로 늘어놓을 때 글자를
    // 읽는다(TextOf).
    Result<void> CheckName(Name name) noexcept override;

    Result<void> CheckClass(TypeId, TypeId) noexcept override {
        return Result<void>::Success();
    }

private:
    const NetServerReplication* sender_ = nullptr;
    bool sawUnnamed_ = false;
};

} // namespace rocks::net
