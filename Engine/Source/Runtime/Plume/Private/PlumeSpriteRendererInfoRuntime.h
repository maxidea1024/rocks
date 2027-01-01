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

    // GPU 포트 word 일곱(Docs/Design/Plume/08-Simulation/08.29-Pu9g2InfoPortsGpu.ko.md 8.29.2절):
    // subImageBlend, SubImageSize x·y, IsValid, SourceMode, Alignment, FacingMode — VM 출력과 같은
    // bit. 포트 데이터는 쓰지 않는다. 오류: InvalidArgument(words 길이가 7이 아님 — Error 로그).
    Result<void> WriteGpuWords(const void* instanceData, Span<uint32> words,
                               Array<uint32>& data) const noexcept override;

    const PlumeSpriteRendererInfoValues& Values() const noexcept {
        return values_;
    }

private:
    PlumeSpriteRendererInfoValues values_;
};

} // namespace rocks
