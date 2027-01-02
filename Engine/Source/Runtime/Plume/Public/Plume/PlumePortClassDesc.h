#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Plume/PlumePortClassFlags.h>
#include <Plume/PlumePortCookCheckFunction.h>
#include <Plume/PlumePortFunction.h>
#include <Plume/PlumePortGpuDesc.h>
#include <Plume/PlumePortIssueFunction.h>
#include <Plume/PlumePortIssueKindDesc.h>
#include <Plume/PlumePortRuntimeFlags.h>
#include <Plume/PlumePortTargets.h>
#include <Plume/PlumePortUpgradeFunction.h>

namespace rocks {

// 포트 클래스 하나의 서술이다(Docs/Design/Plume/09-DataPorts/09.7-Pu8aPortFoundation.ko.md 9.7.3절
// — PUD243). 포트 함수 서명·대상·판 올림은 포트 객체가 아니라 이 서술이 가진다(UE는 CDO의
// GetFunctionSignatures·CanExecuteOnTarget·UpgradeFunctionCall).
// - objectType: PlumeDataPort 하위 리플렉션 클래스(Abstract 아님). 타입 이름은 그 클래스 이름이다.
// - memberPinName: 호출 노드의 멤버 포트 핀 이름이다(UE DI마다 정한 글자 — 예 "Curve").
// - upgrade: null이면 판 올림 없음(판이 다른 노드는 진단).
// - instanceDataSize: 실행 인스턴스 데이터 크기(byte, PlumePortMaxInstanceDataSize 이하 — 0이면
//   데이터 없음). runtime: 묶음이 부르는 실행 호출 bit(Docs/Design/Plume/09-DataPorts/
//   09.10-Pu8dPortRuntime.ko.md 9.10.2절 — 둘 다 class마다 정해지고 객체 값에 기대지 않는다,
//   PUD268).
// - classFlags: 선언 제한 bit(09.14-Pu8f3RendererInfoPorts.ko.md 9.14.4절 — 켠 bit의 User 선언·
//   System 이름공간을 시스템 컴파일이 오류로 막는다, PUD298).
// - issueKinds·collectIssues: 편집기 문제 종류 테이블과 수집 함수(Docs/Design/Plume/09-DataPorts/
//   09.23-Pu8hExternalPortAndIssues.ko.md 9.23.2절 — PUD413). 둘 다 비거나 둘 다 있다. 칸은 모든
//   빌드에 있고, 편집 데이터가 없는 빌드는 비워 둔다(수집 함수 몸은 편집 데이터 빌드에만).
// - gpu: GPU 서술(Docs/Design/Plume/08-Simulation/08.28-Pu9g1PortGpuFunctions.ko.md 8.28.1절).
//   targets에 Gpu가 있는 함수가 있으면 반드시 있고 그 함수들과 이름이 맞는다. 없으면 null.
// - cookCheck: 시스템 쿠킹이 근원마다 부르는 검사다(Docs/Design/Plume/12-GameplayIntegration/
//   12.15-Pu11c1ChannelPorts.ko.md 12.15.9절 — PUD600). null이면 검사 없음.
// 수명: 등록표는 이 struct를 값으로 복사하지만 functions 테이블과 모든 문자열(StringView)은 주소를
// 쥐므로 프로세스 끝까지 살아야 한다(정적 저장소). gpu 서술도 같다.
struct PlumePortClassDesc {
    TypeId objectType;
    StringView memberPinName;
    Span<const PlumePortFunction> functions;
    PlumePortTargets targets = PlumePortTargets::None;
    PlumePortUpgradeFunction upgrade = nullptr;
    uint32 instanceDataSize = 0;
    PlumePortRuntimeFlags runtime = PlumePortRuntimeFlags::None;
    PlumePortClassFlags classFlags = PlumePortClassFlags::None;
    Span<const PlumePortIssueKindDesc> issueKinds;
    PlumePortIssueFunction collectIssues = nullptr;
    const PlumePortGpuDesc* gpu = nullptr;
    PlumePortCookCheckFunction cookCheck = nullptr;
};

} // namespace rocks
