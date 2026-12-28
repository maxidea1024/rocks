#include <EnginePlume/EffectComponent.h>

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeMakePortRuntime.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumeSystemInstance.h>
#include <World/World.h>

#include "EnginePlumeLog.h"

// 효과 컴포넌트의 배열 포트 게임 API 본체다(Docs/Design/Plume/09-DataPorts/
// 09.13-Pu8f2ArrayPorts.ko.md 9.13.6절 — UE UNiagaraDataInterfaceArrayFunctionLibrary 아래의
// BeginSetArrayFromBP·GetArrayDataCopy). 검사·읽기 차례와 설정 한 길(ReplaceUserPortValues)이다.
namespace rocks {

Result<const PlumeSimUserParameter*>
EffectComponent::FindArrayUserPort(StringView name, TypeId portType, bool set) const noexcept {
    using FindResult = Result<const PlumeSimUserParameter*>;
    if (!HasWorld()) {
        return FindResult::Failure(ErrorCode::WrongContext);
    }

    // 편집기 World의 override는 레벨 영속 하위 객체라 undo 없이 레벨을 바꾸게 된다(편집 변형은
    // PU19).
    if (set && GetWorld().Kind() == WorldKind::Editor) {
        Log::Warning(LogEnginePlume, "Plume array port {Name} cannot be set in an editor world",
                     name);
        return FindResult::Failure(ErrorCode::WrongContext);
    }

    if (!data_) {
        return FindResult::Failure(ErrorCode::InvalidArgument);
    }

    const PlumeSimUserParameter* declared = FindDeclared(name);
    if (declared == nullptr) {
        return FindResult::Failure(ErrorCode::NotFound);
    }

    // DataPort가 아닌 선언은 포트 서술이 없다.
    const PlumePortClassDesc* desc = PlumePortRegistry::Find(declared->type);
    if (desc == nullptr || desc->objectType != portType) {
        return FindResult::Failure(ErrorCode::TypeMismatch);
    }

    if (UserPortIndex(declared->name) == IndexNone) {
        return FindResult::Failure(ErrorCode::NotFound);
    }

    return FindResult::Success(declared);
}

Result<PlumeUserPortView> EffectComponent::ArrayUserPortView(const PlumeSimUserParameter& declared,
                                                             TypeId portType) const noexcept {
    using ViewResult = Result<PlumeUserPortView>;
    const usize user = UserPortIndex(declared.name);
    if (user == IndexNone || user >= data_->userPorts.Size()) {
        return ViewResult::Failure(ErrorCode::NotFound);
    }

    // userIndex는 지금 실행 설정의 근원 차례라 CurrentInstance에만 맞는다(9.10.7절).
    if (const PlumeSystemInstance* instance = CurrentInstance()) {
        return instance->UserPortData(static_cast<uint32>(user));
    }

    PlumeUserPortView view;
    view.objectType = portType;
    const usize found = FindUserPortOverride(declared.name);
    if (found != IndexNone && found < userPortOverrideRuntimes_.Size() &&
        userPortOverrideRuntimes_[found].Get() != nullptr) {
        view.runtime = userPortOverrideRuntimes_[found].Get();
    } else {
        view.runtime = data_->userPorts[user];
    }

    return ViewResult::Success(view);
}

Result<void> EffectComponent::ReplaceUserPortValues(const PlumeSimUserParameter& declared,
                                                    TypeId portType, UserPortValueSwap swap,
                                                    void* context) noexcept {
    World& world = GetWorld();
    ObjectRegistry& objects = world.Objects();
    const usize count = UserPortOverrideCount();
    if (count != userPortOverrideNames_.Size() || count != userPortOverrideObjects_.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    // 3. override가 없으면 사본을 만든다(표에는 아직 넣지 않는다).
    ObjectHandle object;
    Name interned;
    const usize found = FindUserPortOverride(declared.name);
    const bool made = found == IndexNone;
    if (made) {
        auto copy = NewUserPortCopy(declared, portType, interned);
        if (!copy) {
            return Result<void>::Failure(copy.Error());
        }

        object = copy.Value();
    } else {
        // 시스템이 바뀌어 사본 class가 지금 선언의 포트 class와 다르면 바꾸지 않는다
        // (UserPortOverride와 같다).
        object = userPortOverrideObjects_[found];
        auto type = objects.AcquireType(world.Access(), object);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (type.Value().Id() != portType) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }
    }

    auto discard = [&](ErrorCode error) noexcept {
        if (made) {
            (void)objects.Discard(world.Access(), object);
        }

        return Result<void>::Failure(error);
    };

    // 4. 객체 값과 새 배열을 맞바꾼다(할당 없음).
    if (auto swapped = swap(world, object, context); !swapped) {
        return discard(swapped.Error());
    }

    // 5. 실행 객체를 만든다. 실패하면 맞바꿈을 되돌린다.
    auto runtime = PlumeMakePortRuntime(objects, world.Access(), object, declared.type);
    if (!runtime) {
        (void)swap(world, object, context);
        Log::Warning(LogEnginePlume, "Effect user port {Name} could not be refreshed ({Error})",
                     declared.name, ErrorCodeName(runtime.Error()));
        return discard(runtime.Error());
    }

    // 6. 표에 넣는다(새 사본은 더하고, 아니면 옛 실행 객체를 보류한 뒤 바꾼다).
    if (made) {
        if (auto added = AddUserPortCopy(object, interned, Move(runtime.Value())); !added) {
            return discard(added.Error());
        }
    } else {
        if (auto sized = userPortOverrideRuntimes_.TryResize(count); !sized) {
            (void)swap(world, object, context);
            return Result<void>::Failure(sized.Error());
        }

        RetirePortRuntime(Move(userPortOverrideRuntimes_[found]));
        userPortOverrideRuntimes_[found] = Move(runtime.Value());
    }

    // 제자리 초기화 실패(Error 로그·인스턴스 완료)는 오류가 아니다(9.13.5절).
    ApplyUserPorts(PlumeUserPortChange::ValuesOnly);
    return Result<void>::Success();
}

} // namespace rocks
