#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>
#include <Plume/ArrayPortBase.h>

namespace rocks {

// Vec3 값 배열 포트다(Docs/Design/Plume/09-DataPorts/09.13-Pu8f2ArrayPorts.ko.md 9.13.1·9.13.2절,
// UE UNiagaraDataInterfaceArrayPosition). Plume 타입은 position, 원소 기본값(빈 배열의 Get·Resize로
// 늘린 원소)은 (0, 0, 0)다. 함수는 9.13.2절 테이블이다(멤버 핀 "Array interface", 판 1). 스크립트
// 쓰기는 인스턴스마다 사본을 만들고 (copy-on-write — 이 객체와 실행 객체는 그대로), 게임 코드는
// EnginePlume EffectArrayPorts.h로 바꾼다. 값은 시뮬레이션 공간 float 위치다(UE FNiagaraPosition —
// LWC tile 원점 기준). 세계 위치는 게임 API SetEffectArrayPositions가 바꿔 넣는다(9.13.6절).
//
// 사용 예(효과 컴포넌트 override 객체의 값):
//   (void)port.values.TryPushBack(Vec3(0.0f, 0.0f, 100.0f));
//
// 스레드: 다른 Object처럼 소유 스레드에서 빌려 쓴다.
ROCKS_CLASS()
class ROCKS_PLUME_API PositionArrayPort final : public ArrayPortBase {
    ROCKS_GENERATED_BODY()

public:
    explicit PositionArrayPort(Allocator& allocator) noexcept
        : ArrayPortBase(allocator), values(allocator) {
    }

    // 두 칸이 같고 원소 수와 원소마다의 비트가 같은가(PUD292 — NaN 비트도 같으면 같다).
    bool Equals(const PlumeDataPort& other) const noexcept override;
    // 두 칸과 values를 복사한다. 오류: 할당 실패(OutOfMemory).
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;
    // values 사본을 가진 실행 객체다. 오류: maxElements < 0이면 InvalidArgument, 할당 실패.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;

    ROCKS_PROPERTY(MaxElements = 1048576) Array<Vec3> values;
};

} // namespace rocks
