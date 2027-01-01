#pragma once

#include "PlumeSimplexNoise.h"

#include <Base/Types.h>
#include <Plume/PlumePortRuntime.h>

namespace rocks {

// curl noise 포트 실행 객체다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.2절).
// seed에서 만든 offset 하나를 가진다. 인스턴스 데이터는 없다. 함수 SampleNoiseField(판 0,
// specifier 없음, 입력 3·출력 3)만 결합한다. VM 함수는 worker가 동시에 부른다(읽기만).
class PlumeCurlNoisePortRuntime final : public PlumePortRuntime {
public:
    explicit PlumeCurlNoisePortRuntime(uint32 seed) noexcept;

    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override;

    // word 0–2는 offset xyz bit다(08.28.4절 — data는 더하지 않는다).
    Result<void> WriteGpuWords(const void* instanceData, Span<uint32> words,
                               Array<uint32>& data) const noexcept override;

    // 표본 점에 더하는 offset이다(UE OffsetFromSeed — x·y·z 세 칸).
    const float* Offset() const noexcept {
        return offset_;
    }

private:
    float offset_[detail::PlumeSimplexAxes] = {};
};

} // namespace rocks
