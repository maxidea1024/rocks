#pragma once

#include "NetPartialReferences.h"

namespace rocks::net {

// 이쪽 객체의 값을 견주려고 양자화할 때 쓴다(NetSchema::QuantizeForCompare). 객체를 번호로 바꾸지
// 않고 handle 그대로 담으므로 복제하지 않는 객체도 서로 구별된다. 아무것도 거절하지 않고 적지도
// 않는다.
//
// 이렇게 만든 값은 상태가 아니다. handle의 slot이 객체 번호의 자리에 들어 있어
// NetObjectReference::IsNull이나 HasObject로 물으면 안 된다. 같은지만 본다.
class NetCompareReferences final : public NetPartialReferences {
public:
    explicit NetCompareReferences(NamePool* names) noexcept : NetPartialReferences(names) {
    }

    NetObjectReference FindObject(ObjectHandle object) noexcept override;

    Result<void> CheckName(Name) noexcept override {
        return Result<void>::Success();
    }

    Result<void> CheckClass(TypeId, TypeId) noexcept override {
        return Result<void>::Success();
    }
};

} // namespace rocks::net
