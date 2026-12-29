#pragma once

#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Plume/PlumeDataPort.h>

namespace rocks {

// 포트 문제 수집 시험 포트다(Docs/Design/Plume/09-DataPorts/09.23-Pu8hExternalPortAndIssues.ko.md
// 9.23.7절 — PlumePortIssue_* 시험만 등록한다). 서술(PlumeFixtureIssuePortDesc)의 수집 함수가 칸
// 값대로 문제를 낸다.
ROCKS_CLASS()
class ROCKS_PLUMETESTFIXTURES_API PlumeFixtureIssuePort final : public PlumeDataPort {
    ROCKS_GENERATED_BODY()

public:
    explicit PlumeFixtureIssuePort(Allocator& allocator) noexcept : PlumeDataPort(allocator) {
    }

    // 칸이 같으면 참이다.
    bool Equals(const PlumeDataPort& other) const noexcept override;

    // 칸을 복사한다.
    Result<void> CopyToInternal(const PlumePortCopyTarget& target,
                                PlumeDataPort& destination) const noexcept override;

    // 결합할 함수가 없는 실행 객체를 만든다.
    Result<UniquePtr<PlumePortRuntime>>
    MakeRuntime(const PlumePortRuntimeSource& source) const noexcept override;

    // 0 이상이면 그 kind 문제 하나를 낸다(detail은 근원이 없으면 "none", 있으면 "source").
    ROCKS_PROPERTY() int32 reportKind = -1;
    // 참이면 서술에 없는 kind(PlumeFixtureIssueUnknownKind) 문제도 낸다.
    ROCKS_PROPERTY() bool reportUnknown = false;
    // 참이면 문제를 낸 뒤 Busy로 실패한다.
    ROCKS_PROPERTY() bool failCollect = false;
    // 고침(kind 0)을 부른 수다.
    ROCKS_PROPERTY() int32 fixCount = 0;
};

} // namespace rocks
