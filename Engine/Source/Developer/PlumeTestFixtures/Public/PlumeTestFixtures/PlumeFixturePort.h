#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// 포트 기반 시험 포트다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.6절).
// 서술은 PlumeFixturePortDesc(멤버 핀 "Fixture", 함수 Scale·Emit·Tagged·Echo). PU8b–d 시험도 같은
// 포트를 쓴다. dependsOn은 비어 있지 않으면 이미터 의존 이름 하나다(EmitterDependencies — 9.10.8절
// 쿠킹 시험). loadAsset은 null이 아니면 로드 의존 하나다(CollectLoadDependencies — 09.20절 9.20.4
// 쿠킹 시험).
ROCKS_CLASS()
class ROCKS_PLUMETESTFIXTURES_API PlumeFixturePort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeFixturePort(Allocator& allocator) noexcept
        : PlumeDataPort(allocator), dependsOn(allocator), loadAsset(allocator) {
    }

    // scale·dependsOn·loadAsset이 같으면 참이다(other는 같은 class — 부르는 쪽이 class를 본다).
    bool Equals(const PlumeDataPort& other) const noexcept override;

    // scale·dependsOn·loadAsset을 복사한다. 오류: 할당 실패.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;

    // 시험 실행 객체를 만든다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md 9.10.9절 —
    // PlumeFixturePorts.h의 서술 주석이 함수별 값을 적는다).
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;

    // dependsOn이 비어 있지 않으면 그 이름을 더한다. 오류: 할당 실패.
    Result<void> EmitterDependencies(Array<String>& out) const noexcept override;

    // loadAsset이 null이 아니면 그것을 더한다. 오류: 할당 실패.
    Result<void> CollectLoadDependencies(Array<SoftObjectRef<Object>>& out) const noexcept override;

    ROCKS_PROPERTY() float scale = 1.0f;
    ROCKS_PROPERTY() String dependsOn;
    ROCKS_PROPERTY() SoftObjectRef<Object> loadAsset;
};

} // namespace rocks
