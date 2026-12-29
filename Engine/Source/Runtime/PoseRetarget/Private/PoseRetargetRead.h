#pragma once

#include "RetargetProfileSet.h"
#include "RetargetStepCopy.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <PoseRetarget/PoseRetarget.h>
#include <PoseRetarget/PoseRetargetIssue.h>
#include <PoseRetarget/RetargetStepCreateContext.h>
#include <PoseRetarget/RetargetStepDrivers.h>

// 리타깃 에셋을 읽는 두 곳(검사와 실행 사본)이 함께 쓰는 것이다(Docs/Design/PoseRetarget 5.1절).
namespace rocks::retarget_detail {

// handle의 T를 빌려 fn(값)을 부른다. isRead는 빌렸는지다. 거짓이면 fn을 부르지 않았다. 오류: 빌리지
// 못함, fn의 오류.
template <class T, class Fn>
Result<void> ReadRetargetObject(ObjectRegistry& assets, const ObjectAccessContext& access,
                                ObjectHandle handle, bool& isRead, Fn&& fn) noexcept {
    isRead = false;
    auto borrowed = assets.Resolve<T>(access, handle);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    isRead = true;
    const T& value = *data.Value();
    return fn(value);
}

// 에셋의 칸을 비우거나 지워서 읽지 못한 것이 아니라, 이어 갈 수 없는 실패인지다.
inline bool IsReadFailure(const Result<void>& read, bool isRead) noexcept {
    return !read && (isRead || read.Error() == ErrorCode::OutOfMemory);
}

// name인 첫 pose다. 없거나 이름이 비었으면 nullptr이다.
const RetargetPose* FindRetargetPose(const Array<RetargetPose>& poses, Name name) noexcept;

Result<void> CheckPoseRetarget(ObjectRegistry& assets, const ObjectAccessContext& access,
                               ObjectHandle handle, const PoseRetarget& retarget,
                               Array<PoseRetargetIssue>& out) noexcept;

// 잘못이 있는 칸을 out 끝에 더한다. 예: steps[1].goalSteps[0].settings.chains[2].chain.
void AppendRetargetIssuePlace(const PoseRetargetIssue& issue, StringBuilderBase& out) noexcept;

// step을 만들지 못한 까닭을 경고한다. goalStep이 None이면 step 자신이다.
void WarnStepNotCreated(const RetargetStepCreateContext& context, uint32 goalStep,
                        ErrorCode error) noexcept;

// 켠 프로필의 값을 step에 쓰지 못해 에셋의 값으로 만든다고 경고한다. goalStep이 None이면 step
// 자신이다.
void WarnProfilesNotUsed(const RetargetStepCreateContext& context, uint32 goalStep,
                         ErrorCode error) noexcept;

// 켠 프로필이 definition에 값을 적었으면 그 값을 쓴 사본을, 아니면 definition을 use에 준다. 사본을
// 만들지 못하면 경고하고 definition을 준다. use의 둘째 인자는 매 프레임 바뀌는
// 칸(RetargetStepDrivers*) 이고, 없으면 nullptr이다. 오류: OutOfMemory, use의 오류.
template <class Definition, class Use>
Result<void> UseWithProfiles(RetargetStepCreateContext& context, ObjectHandle handle,
                             uint32 goalStep, const Definition& definition, Use&& use) noexcept {
    const RetargetProfileSet* const profiles = context.Profiles();
    if (profiles == nullptr || !profiles->HasOverrides(definition.name)) {
        return use(definition, nullptr);
    }

    RetargetStepCopy copy(context.Assets(), context.Access(), profiles->GameValues(),
                          context.GetAllocator());
    auto made = profiles->MakeCopy(copy, handle, definition.name, definition.DrivenFields());
    if (made) {
        auto changed = copy.Get<Definition>();
        if (changed) {
            RetargetStepDrivers& drivers = copy.Drivers();
            drivers.isEnabled = changed.Value()->isEnabled;
            return use(*changed.Value(), drivers.IsEmpty() ? nullptr : &drivers);
        }

        made = Result<void>::Failure(changed.Error());
    }

    if (made.Error() == ErrorCode::OutOfMemory) {
        return made;
    }

    WarnProfilesNotUsed(context, goalStep, made.Error());
    return use(definition, nullptr);
}

// 정의 하나로 step을 만들어 add(LOD, step, 매 프레임 바뀌는 칸)에 준다. Definition은 step이거나
// 목표 step이다. 만들지 못한 것과, 꺼져 있고 켜질 일도 없는 것은 건너뛴다. 오류: OutOfMemory, add의
// 오류.
template <class Definition, class Add>
Result<void> CreateFromDefinition(RetargetStepCreateContext& context, ObjectHandle handle,
                                  uint32 goalStep, Add&& add) noexcept {
    ErrorCode error = ErrorCode::None;
    bool isRead = false;
    const auto create = [&](const Definition& definition, RetargetStepDrivers* drivers) noexcept {
        if (!definition.isEnabled && (drivers == nullptr || !drivers->enabled.IsDriven())) {
            return Result<void>::Success();
        }

        auto made = definition.CreateStep(context);
        if (!made) {
            error = made.Error();
            return Result<void>::Success();
        }

        if (made.Value().Get() == nullptr) {
            error = ErrorCode::NotFound;
            return Result<void>::Success();
        }

        SharedPtr<const RetargetStepDrivers> shared;
        if (drivers != nullptr) {
            auto kept =
                SharedPtr<RetargetStepDrivers>::TryMake(context.GetAllocator(), Move(*drivers));
            if (!kept) {
                return Result<void>::Failure(kept.Error());
            }

            shared = Move(kept.Value());
        }

        return add(definition.lodLimit, Move(made.Value()), Move(shared));
    };
    auto read = ReadRetargetObject<Definition>(context.Assets(), context.Access(), handle, isRead,
                                               [&](const Definition& definition) noexcept {
                                                   return UseWithProfiles(context, handle, goalStep,
                                                                          definition, create);
                                               });
    if (error == ErrorCode::OutOfMemory) {
        return Result<void>::Failure(error);
    }

    if (error != ErrorCode::None) {
        WarnStepNotCreated(context, goalStep, error);
    }

    // 읽지 못한 칸은 검사가 알렸다.
    return IsReadFailure(read, isRead) ? Move(read) : Result<void>::Success();
}

} // namespace rocks::retarget_detail
