#pragma once

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Plume/PlumePortCookCheckContext.h>
#include <Plume/PlumePortCookWarning.h>

namespace rocks {

// 포트 class의 쿠킹 검사다(Docs/Design/Plume/12-GameplayIntegration/12.15-Pu11c1ChannelPorts.ko.md
// 12.15.9절 — PUD600, UE DI GetFeedback의 쿠킹 몫). 찾은 Warning을 out 뒤에 더한다. 오류(빌림
// 실패·OutOfMemory)는 쿠킹 실패다. Warning만으로는 쿠킹이 실패하지 않는다.
using PlumePortCookCheckFunction = Result<void> (*)(const PlumePortCookCheckContext& context,
                                                    Array<PlumePortCookWarning>& out) noexcept;

} // namespace rocks
