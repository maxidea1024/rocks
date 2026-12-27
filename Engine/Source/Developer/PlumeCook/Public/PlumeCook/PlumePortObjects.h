#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Object/ObjectRefs.h>
#include <Plume/PlumeDataPort.h>
#include <PlumeCook/PlumePortOwnerIssue.h>
#include <PlumeCook/PlumePortRendererIssue.h>

namespace rocks {

// PlumeMakePortObjects의 결과다(Docs/Design/Plume/09-DataPorts/09.9-Pu8cPortCook.ko.md 9.9.6절).
// - objects: 근원 차례(compiled.portSources)의 포트 객체다. Object 근원은 outer 아래 새 사본
//   ("PlumePort_<번호>"), User 근원은 빈 RootRef다.
// - issues: 검사한 주인들의 portDefaults 진단이다(주인 차례 — 시스템, 활성 slot 이미터, 근원이
//   가리킨 스크립트 판 — 안에서는 원소 차례).
// - rendererIssues: 렌더러 정보 포트 사본이 이 시스템 활성 slot 고른 판의 렌더러가 아닌 렌더러를
//   가리킨다(근원 차례 — 09.14-Pu8f3RendererInfoPorts.ko.md 9.14.6절, 쿠킹 Error).
//
// 수명: objects의 RootRef가 사본을 붙잡는다. 사본을 버리려면 Registry.Discard로 이름까지 비운다
// (같은 Registry의 다음 사본이 같은 이름을 쓴다). 값 타입이다(옮길 수 있고 복사할 수 없다).
struct PlumePortObjects {
    explicit PlumePortObjects(Allocator& allocator) noexcept
        : objects(allocator), issues(allocator), rendererIssues(allocator) {
    }

    Array<RootRef<PlumeDataPort>> objects;
    Array<PlumePortOwnerIssue> issues;
    Array<PlumePortRendererIssue> rendererIssues;
};

} // namespace rocks
