#pragma once

#include "RetargetStepCopy.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>
#include <PoseRetarget/PoseRetarget.h>
#include <PoseRetarget/RetargetProfile.h>
#include <PoseRetarget/RetargetSide.h>

namespace rocks {

// 켠 프로필을 켜는 차례로 담은 것이다(Docs/Design/PoseRetarget 5.2절). 에셋을 빌린 동안만 쓴다.
//
//   RetargetProfileSet profiles(retarget, asset, allocator);
//   if (auto active = profiles.ActivateDefaults(); !active) { return active; }
//   if (profiles.HasOverrides(definition.name)) { ... profiles.MakeCopy(copy, step, name) ... }
class RetargetProfileSet {
public:
    static constexpr uint32 NoProfile = NumericLimits<uint32>::Max();

    RetargetProfileSet(const PoseRetarget& retarget, ObjectHandle asset,
                       Allocator& allocator) noexcept
        : retarget_(retarget), asset_(asset), active_(allocator) {
    }

    // name인 첫 프로필의 번호다. 없거나 이름이 비었으면 NoProfile이다.
    static uint32 Find(Span<const RetargetProfile> profiles, Name name) noexcept;

    // profile의 parent를 먼 것부터 켜고 profile을 켠다. 이미 켠 것은 다시 켜지 않는다.
    Result<void> Activate(uint32 profile) noexcept;
    Result<void> ActivateDefaults() noexcept;
    // 전에 Active()로 받은 것을 그 차례대로 켠다. parent는 다시 보지 않는다. 비어 있을 때만 부른다.
    Result<void> Restore(Span<const uint32> active) noexcept;

    // 켠 프로필의 번호다.
    Span<const uint32> Active() const noexcept {
        return active_.View();
    }

    // side에서 쓸 리타깃 pose의 이름이다. 없는 pose를 적은 프로필은 건너뛴다.
    Name PoseName(RetargetSide side) const noexcept;

    // 켠 프로필 가운데 하나라도 name인 step에 값을 적었는지다.
    bool HasOverrides(Name step) const noexcept;
    // profile이 스스로 적었는지다. 켜지 않은 프로필도 된다.
    bool HasOverrides(uint32 profile, Name step) const noexcept;

    // name인 step의 사본을 만들고 켠 프로필의 값을 모두 쓴다. 쓰지 못하는 값은 건너뛴다. 검사가
    // 알린다. drivable은 정의의 DrivenFields다. 오류: RetargetStepCopy의 것.
    Result<void> MakeCopy(RetargetStepCopy& copy, ObjectHandle step, Name name,
                          const RetargetDrivenFieldList& drivable) const noexcept;

    // profile이 name인 step에 적은 값을 copy에 차례로 쓴다. 값마다 written(번호, 까닭)을 부른다.
    template <class Written>
    Result<void> Apply(RetargetStepCopy& copy, uint32 profile, Name name,
                       Written&& written) const noexcept {
        const Array<RetargetOverride>& overrides = retarget_.profiles[profile].overrides;
        for (usize index = 0; index < overrides.Size(); ++index) {
            if (overrides[index].step != name || name == Name{}) {
                continue;
            }

            auto applied = copy.Apply(overrides[index]);
            if (!applied) {
                return Result<void>::Failure(applied.Error());
            }

            written(index, applied.Value());
        }

        return Result<void>::Success();
    }

    Span<const RetargetGameValueInfo> GameValues() const noexcept {
        return retarget_.gameValues.View();
    }

    ObjectHandle Asset() const noexcept {
        return asset_;
    }

private:
    bool IsActive(uint32 profile) const noexcept;

    const PoseRetarget& retarget_;
    ObjectHandle asset_;
    Array<uint32> active_;
};

} // namespace rocks
