#pragma once

#include <Base/Types.h>
#include <Plume/PlumePortRuntime.h>

#include "PlumeSpriteRendererInfoValues.h"

namespace rocks {

// sprite 렌더러 정보 포트 실행 객체다(9.14.2·9.14.3절). 인스턴스 데이터는 없다. 함수 다섯(판 0,
// specifier 없음)을 결합한다. VM 함수는 worker가 동시에 부른다(읽기만).
class PlumeSpriteRendererInfoRuntime final : public PlumePortRuntime {
public:
    explicit PlumeSpriteRendererInfoRuntime(const PlumeSpriteRendererInfoValues& values) noexcept;

    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override;

    const PlumeSpriteRendererInfoValues& Values() const noexcept {
        return values_;
    }

private:
    PlumeSpriteRendererInfoValues values_;
};

} // namespace rocks
