#pragma once

#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <IgnisCore/Backend/BakeBackend.h>
#include <IgnisCpu/CpuBackendOptions.h>

namespace rocks::ignis {

// CPU 백엔드를 만든다(Docs/Design/Ignis 8.2·14.10.11절). 광선 질의는 Embree가 한다. 결과 bit는
// 스레드 수와 x64 CPU 종류를 바꿔도 같다.
//
// 예:
//   BakeMemoryBudget budget(limitBytes);
//   BakeBudgetAllocator allocator(system, budget);
//   auto backend = MakeCpuBackend({.scheduler = &scheduler, .budget = &budget}, allocator);
//   if (!backend) { return Result<void>::Failure(backend.Error()); }
//   auto prepared = backend.Value()->Prepare(scene, cancel);
//
// 인자: allocator는 백엔드와 광원·하늘 테이블을 할당한다. 여러 스레드의 해제를 지원하고 백엔드보다
// 오래 살아야 한다.
//
// 실패: InvalidArgument(options의 포인터가 없음), OutOfMemory.
ROCKS_IGNISCPU_API Result<UniquePtr<BakeBackend>> MakeCpuBackend(const CpuBackendOptions& options,
                                                                 Allocator& allocator) noexcept;

} // namespace rocks::ignis
