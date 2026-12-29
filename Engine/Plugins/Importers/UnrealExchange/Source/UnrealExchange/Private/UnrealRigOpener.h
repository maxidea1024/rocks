#pragma once

#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRegistry.h>

namespace rocks::exchange_detail {

// 프로젝트의 rig 에셋을 여는 길이다(Docs/Design/UnrealExchange 27.5절, 27.11절). 임포트하는 동안과
// 임포트를 마친 뒤에 여는 방법이 다르다.
class UnrealRigOpener {
public:
    virtual ObjectRegistry& Registry() noexcept = 0;
    virtual ObjectAccessContext Access() const noexcept = 0;
    // id의 대표 에셋이다. 타입은 부르는 쪽이 확인한다.
    virtual Result<ObjectHandle> Open(AssetId id) noexcept = 0;

protected:
    ~UnrealRigOpener() = default;
};

} // namespace rocks::exchange_detail
