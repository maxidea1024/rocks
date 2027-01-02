#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <Plume/PlumePortCookCheckContext.h>
#include <Plume/PlumePortCookWarning.h>

namespace rocks {

class ObjectRegistry;
struct ObjectAccessContext;
struct PlumeCompiledSystemData;

// 시스템 쿠킹의 포트 쿠킹 검사 입력이다(Docs/Design/Plume/12-GameplayIntegration/
// 12.15-Pu11c1ChannelPorts.ko.md 12.15.9절 — PUD600).
// - sources: 근원 차례(compiled.portSources)의 포트 객체다(빈 handle이면 그 근원은 건너뛴다).
// - localSpace: 이미터 slot 차례의 로컬 공간 여부다(compiled.emitters와 같은 수).
// - find·findUser: 연 로드 의존 찾기다(PlumePortCookCheckContext).
struct PlumeCookPortCheckInput {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    const PlumeCompiledSystemData& compiled;
    Span<const ObjectHandle> sources;
    Span<const bool> localSpace;
    PlumePortCookFindFunction find = nullptr;
    void* findUser = nullptr;
};

// cookCheck가 있는 근원 포트마다 그 근원을 부르는 호출을 모아 검사를 부르고 Warning을 out 뒤에
// 더한다(근원 차례). 오류: 검사 함수의 오류, 서술이 없는 근원 타입 InvalidArgument, OutOfMemory.
Result<void> PlumeCookRunPortChecks(const PlumeCookPortCheckInput& input,
                                    Array<PlumePortCookWarning>& out) noexcept;

} // namespace rocks
