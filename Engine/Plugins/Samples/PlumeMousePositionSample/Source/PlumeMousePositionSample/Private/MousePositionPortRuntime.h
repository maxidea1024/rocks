#pragma once

#include <Plume/PlumePortRuntime.h>

namespace rocks {

// MousePositionPort 실행
// 객체다(Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md 9.23.4절 "실행"·"VM
// 함수"). 인스턴스 데이터(MousePositionInstance)에 커서와 화면 크기를 둔다. tick(시뮬레이션 앞,
// 게임 스레드)이 첫 로컬 PlayerController 값을 읽고, GetMousePosition은 worker가 동시에 불러도
// 된다(읽기만). 시험이 직접 만들므로 export한다(EnginePlume CameraPortRuntime과 같은 까닭 — Modular
// 링크).
class ROCKS_PLUMEMOUSEPOSITIONSAMPLE_API MousePositionPortRuntime final : public PlumePortRuntime {
public:
    // 인스턴스 데이터를 0으로 만든다(늘 성공).
    Result<void> InitInstance(void* data,
                              const PlumePortInstanceContext& context) const noexcept override;
    void DestroyInstance(void* data,
                         const PlumePortInstanceContext& context) const noexcept override;
    // 커서와 화면 크기를 0으로 두고 첫 로컬 PlayerController 값을 읽는다(늘 거짓 — 재초기화 요청
    // 없음).
    bool TickInstance(void* data, const PlumePortInstanceContext& context,
                      float deltaSeconds) const noexcept override;
    // GetMousePosition(판 0, specifier 없음, 입력 1·출력 2)을 결합한다. 그 밖은 NotFound다.
    Result<PlumeVmBoundExternal> Bind(const PlumePortBindInfo& info,
                                      void* data) const noexcept override;
    // GPU 포트 word 넷(Docs/Design/Plume/08-Simulation/08.29-Pu9g2InfoPortsGpu.ko.md 8.29.3절):
    // 커서 x·y 픽셀, 정규화 x·y(VM 함수와 같은 계산 — 화면 크기가 0 이하면 0). instanceData는
    // tick이 채운 MousePositionInstance다. 포트 데이터는 쓰지 않는다. 오류: InvalidArgument
    // (instanceData가 null·words 길이가 4가 아님 — Error 로그).
    Result<void> WriteGpuWords(const void* instanceData, Span<uint32> words,
                               Array<uint32>& data) const noexcept override;
};

} // namespace rocks
