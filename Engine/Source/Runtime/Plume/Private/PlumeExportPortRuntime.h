#pragma once

#include <Base/Types.h>
#include <Core/Text/String.h>
#include <Plume/PlumePortRuntime.h>

namespace rocks {

// Export 포트 실행 객체다(Docs/Design/Plume/09-DataPorts/09.15-Pu8f4ExportPort.ko.md 9.15.4절).
// binding 이름 사본 하나를 가지고(GPU 칸은 갖지 않는다), 인스턴스 데이터
// (PlumeExportInstanceData)에 handler와 모음을 둔다. VM 함수 둘은 flag RequiresSerial이다(모음을
// 쓴다).
class PlumeExportPortRuntime final : public PlumePortRuntime {
public:
    explicit PlumeExportPortRuntime(String handlerName) noexcept;

    // 리더를 만들고 User 번호를 푼다(이름이 없거나 타입이 다르면 Warning 한 번). 오류: OutOfMemory.
    Result<void> InitInstance(void* data,
                              const PlumePortInstanceContext& context) const noexcept override;
    void DestroyInstance(void* data,
                         const PlumePortInstanceContext& context) const noexcept override;
    // 앞 tick: layout이 바뀌었으면 번호를 다시 풀고 handler를 다시 읽는다. 거짓을 돌려준다.
    bool TickInstance(void* data, const PlumePortInstanceContext& context,
                      float deltaSeconds) const noexcept override;
    // 뒤 tick: 모음이 있으면 미룬 호출 하나를 context.deferred에 넣는다. 거짓을 돌려준다.
    bool TickInstancePostSimulate(void* data, const PlumePortInstanceContext& context,
                                  float deltaSeconds) const noexcept override;
    // 함수 둘(판 0, specifier 없음, 성분 수 8/1)을 결합한다. 그 밖은 NotFound다.
    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override;

private:
    String handlerName_;
};

} // namespace rocks
