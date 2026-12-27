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

// 솔버와 에셋이 함께 쓰는 설정의 검사와 복사다.
namespace rocks::ik_detail {

// 값이 모두 유한한지 본다. 목록(goals, bones)의 항목은 따로 본다.
bool IsFiniteSetting(const LimbIkSettings& settings) noexcept;
bool IsFiniteSetting(const StretchLimbIkSettings& settings) noexcept;
bool IsFiniteSetting(const PoleIkSettings& settings) noexcept;
bool IsFiniteSetting(const BodyMoverIkSettings& settings) noexcept;
bool IsFiniteSetting(const SetTransformIkSettings& settings) noexcept;
bool IsFiniteSetting(const FullBodyIkSettings& settings) noexcept;
bool IsFiniteSetting(const FullBodyIkGoal& goal) noexcept;
bool IsFiniteSetting(const FullBodyIkBone& bone) noexcept;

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
