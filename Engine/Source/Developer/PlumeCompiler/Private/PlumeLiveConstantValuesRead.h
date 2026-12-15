#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Plume/PlumeCompiledSystemData.h>
#include <PlumeCompiler/PlumeCompileConstant.h>
#include <PlumeCompiler/PlumeCompileMessage.h>

// ApplyPlumeLiveConstantValues의 내부 판이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.11-Composition.ko.md PU4e5 리뷰 반영). compiled가 있으면 메시지 자리를 정할 때 형식을 다시
// 읽지 않고 그것을 쓴다(캐시 적중이 형식 전체를 이미 읽었다 — compiled는 format을 읽은 결과여야
// 한다). 모듈 밖에 보이지 않는다.
namespace rocks::detail {

Result<void> ApplyPlumeLiveConstantValuesRead(Span<uint8> format,
                                              Span<const PlumeCompileConstant> values,
                                              const PlumeCompiledSystemData* compiled,
                                              Array<PlumeCompileMessage>& messages) noexcept;

} // namespace rocks::detail
