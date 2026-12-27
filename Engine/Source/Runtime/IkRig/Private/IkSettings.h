#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <IkRig/BodyMoverIkSettings.h>
#include <IkRig/FullBodyIkSettings.h>
#include <IkRig/IkSolver.h>
#include <IkRig/LimbIkSettings.h>
#include <IkRig/PoleIkSettings.h>
#include <IkRig/SetTransformIkSettings.h>
#include <IkRig/StretchLimbIkSettings.h>

// 설정에서 솔버를 만드는 함수다.
namespace rocks::ik_detail {

// settings를 복사한 솔버를 만든다. 아직 메시에 연결하지 않은 것이다. 오류: OutOfMemory.
Result<UniquePtr<IkSolver>> MakeIkSolver(const LimbIkSettings& settings,
                                         Allocator& allocator) noexcept;
Result<UniquePtr<IkSolver>> MakeIkSolver(const StretchLimbIkSettings& settings,
                                         Allocator& allocator) noexcept;
Result<UniquePtr<IkSolver>> MakeIkSolver(const PoleIkSettings& settings,
                                         Allocator& allocator) noexcept;
Result<UniquePtr<IkSolver>> MakeIkSolver(const BodyMoverIkSettings& settings,
                                         Allocator& allocator) noexcept;
Result<UniquePtr<IkSolver>> MakeIkSolver(const SetTransformIkSettings& settings,
                                         Allocator& allocator) noexcept;
Result<UniquePtr<IkSolver>> MakeIkSolver(const FullBodyIkSettings& settings,
                                         Allocator& allocator) noexcept;

} // namespace rocks::ik_detail
