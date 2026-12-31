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
};

} // namespace rocks
