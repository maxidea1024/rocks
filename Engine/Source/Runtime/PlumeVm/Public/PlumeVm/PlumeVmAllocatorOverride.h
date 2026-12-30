#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks {

// 이 범위 동안 호출 스레드에서 PlumeVm 모듈 할당기(프로그램 load·실행 계획)를 바꾼다. 할당 실패를
// 넣는 시험이 쓴다(Docs/Design/Plume/09-DataPorts/09.20-Pu8g3StaticMeshPort.ko.md 9.20.13절). 다른
// 스레드(병렬 chunk worker)는 기본 할당기를 그대로 쓰므로, 실패를 넣는 시험은 scheduler 없이 호출
// 스레드 혼자 실행한다.
//
// 범위 안에서 만든 객체(PlumeVmProgram 등)는 만들 때의 할당기를 기억하므로 allocator가 파괴되기
// 전에 모두 없앤다. 중첩할 수 있고 다른 스레드로 넘기지 않는다.
//
// 사용 예:
//   NFailAllocator failing(system);
//   failing.FailOnAttempt(1);
//   ScopedPlumeVmAllocatorOverride scope(failing);
//   CHECK(ExecutePlumeVm(program, args).Error() == ErrorCode::OutOfMemory);
class ROCKS_PLUMEVM_API ScopedPlumeVmAllocatorOverride {
public:
    explicit ScopedPlumeVmAllocatorOverride(Allocator& allocator) noexcept;
    ~ScopedPlumeVmAllocatorOverride() noexcept;

    ScopedPlumeVmAllocatorOverride(const ScopedPlumeVmAllocatorOverride&) = delete;
    ScopedPlumeVmAllocatorOverride& operator=(const ScopedPlumeVmAllocatorOverride&) = delete;

private:
    Allocator* previous_ = nullptr;
};

} // namespace rocks
