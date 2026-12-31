#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// 첫 로컬 플레이어의 마우스 커서를 읽는 외부 포트 예제다(UE UNiagaraDataInterfaceMousePosition
// "MousePosition Query" — Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md
// 9.23.4절). 멤버 핀은 "MousePosition interface"이고 함수는 GetMousePosition 하나다(CPU).
// - GetMousePosition(Normalized): 커서의 PosX·PosY. Normalized면 화면 크기로 나눈 값(0–1, 화면
//   밖이면 그 범위를 넘는다), 아니면 픽셀이다. 화면 크기가 0이면 정규화 값은 0이다.
// 커서는 효과 World의 컨트롤러 가운데 등록 차례로 첫 로컬 PlayerController의 GetMousePosition·
// GetViewportSize다(시뮬레이션 앞 tick — 그 프레임 시작 값). 컨트롤러나 커서가 없으면 0이다(보통
// 상태라 경고가 없다). 칸이 없다. User 매개변수가 될 수 있다. 플러그인 모듈이 시작할 때 엔진 포트로
// 등록된다(RegisterPlumeMousePositionPort).
//
// 사용 예(입자 위치를 커서를 따라 화면 비율로):
//   // 그래프: GetMousePosition(MousePosition interface = User.Mouse, Normalized = true)
//   //        → PosX·PosY → Particles.ScreenUV
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다.
ROCKS_CLASS(DisplayName = "MousePosition Query", Category = "Mouse")
class ROCKS_PLUMEMOUSEPOSITIONSAMPLE_API MousePositionPort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit MousePositionPort(Allocator& allocator) noexcept;

    // 칸이 없어 같은 class면 늘 같다(UE도 칸이 없다).
    bool Equals(const PlumeDataPort& other) const noexcept override;
    // 복사할 칸이 없다. 오류: 없음(늘 성공).
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;
    // 실행 객체다. 오류: 할당 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;
};

} // namespace rocks
