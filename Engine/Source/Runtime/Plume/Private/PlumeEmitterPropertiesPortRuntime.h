#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/String.h>
#include <Plume/PlumeEmitterBindingMode.h>
#include <Plume/PlumePortRuntime.h>

namespace rocks {

// 이미터 속성 포트 실행 객체다(Docs/Design/Plume/09-DataPorts/09.12-Pu8fDataPorts.ko.md 9.12.3절).
// 결합 설정(mode·이름 사본)을 가지고, 인스턴스 데이터(PlumeEmitterPropertiesInstance)에 풀린
// 이미터를 둔다. 읽기 함수 셋은 worker가 동시에 불러도 된다. SetFixedBounds는 flag
// RequiresSerial이다(인스턴스 데이터·이미터 실행 칸을 쓴다).
class PlumeEmitterPropertiesPortRuntime final : public PlumePortRuntime {
public:
    PlumeEmitterPropertiesPortRuntime(PlumeEmitterBindingMode mode, String emitterName) noexcept;

    // 결합을 풀어 data를 채운다. 못 풀면 Warning 한 번과 함께 성공한다(함수는 기본값 — PUD283).
    Result<void> InitInstance(void* data,
                              const PlumePortInstanceContext& context) const noexcept override;

    // 함수 넷(판 0, specifier 없음, 성분 수 0/1·0/7·0/7·8/0)을 결합한다. 그 밖은 NotFound다.
    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override;

    // GPU 포트 word 열다섯(Docs/Design/Plume/08-Simulation/08.31-Pu9g4EmitterPropertiesGpu.ko.md
    // 8.31.2절): IsLocalSpace, 경계, 고정 경계 — VM 읽기 함수 셋이 같은 instanceData로 내는 출력과
    // 같은 bit다(같은 변환 함수). 포트 데이터는 쓰지 않는다. 오류: InvalidArgument(instanceData가
    // null·words 길이가 15가 아님 — Error 로그).
    Result<void> WriteGpuWords(const void* instanceData, Span<uint32> words,
                               Array<uint32>& data) const noexcept override;

private:
    PlumeEmitterBindingMode mode_;
    String emitterName_;
};

} // namespace rocks
