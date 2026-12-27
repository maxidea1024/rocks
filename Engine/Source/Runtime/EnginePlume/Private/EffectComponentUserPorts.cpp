#include <EnginePlume/EffectComponent.h>

#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <EngineAssets/ComponentAssetSlots.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/PlumeUserPortObject.h>
#include <Object/ObjectRegistry.h>
#include <Plume/PlumeDataPort.generated.h>
#include <Plume/PlumeMakePortRuntime.h>
#include <Plume/PlumePortClassDesc.h>
#include <Plume/PlumePortCopy.h>
#include <Plume/PlumePortCopySource.h>
#include <Plume/PlumePortCopyTarget.h>
#include <Plume/PlumePortRegistry.h>
#include <Plume/PlumePortSourceKind.h>
#include <Plume/PlumeSystem.generated.h>
#include <Plume/PlumeSystemInstance.h>
#include <Plume/PlumeTypeClass.h>
#include <Plume/PlumeTypeRegistry.h>
#include <World/World.h>

#include "EnginePlumeLog.h"

// 효과 컴포넌트의 User 포트 override다(Docs/Design/Plume/09-DataPorts/09.10-Pu8dPortRuntime.ko.md
// 9.10.7절 개정 150 — UE OverrideParameters의 DI 사본·GetDataInterface). override는 이 컴포넌트의
// 하위 포트 객체이고(시스템 기본 User 포트 객체의 사본), 실행 객체는 그 객체로 만든다.
namespace rocks {

namespace {

// User 포트 override 사본 객체 이름의 앞부분이다(뒤에 아직 없는 가장 작은 번호 — 매개변수
// 이름에는 객체 이름에 쓸 수 없는 '.'·공백이 있을 수 있다).
constexpr StringView UserPortCopyPrefix = "UserPort_";
// 매개변수 이름의 User 앞부분이다(비교에서 뺀다 — Set*·Get*의 이름 규칙과 같다).
constexpr StringView UserPortPrefix = "User.";

StringView WithoutUserPortPrefix(StringView name) noexcept {
    if (!name.StartsWith(UserPortPrefix)) {
        return name;
    }

    auto rest = name.TryMidBytes(UserPortPrefix.ByteCount());
    return rest ? rest.Value() : name;
}

bool SameUserPortName(StringView left, StringView right) noexcept {
    return EqualsIgnoringAsciiCase(WithoutUserPortPrefix(left), WithoutUserPortPrefix(right));
}

bool IsDataPortClass(PlumeTypeId type) noexcept {
    const PlumeTypeLayout* layout = PlumeTypeRegistry::Layout(type);
    return layout != nullptr && layout->typeClass == PlumeTypeClass::DataPort;
}

} // namespace

Result<ObjectHandle> EffectComponent::UserPortOverride(StringView name) noexcept {
    using HandleResult = Result<ObjectHandle>;
    auto fail = [&](ErrorCode error) noexcept {
        Log::Warning(LogEnginePlume, "Effect user port {Name} could not be overridden ({Error})",
                     name, ErrorCodeName(error));
        return HandleResult::Failure(error);
    };

    if (!HasWorld()) {
        return fail(ErrorCode::WrongContext);
    }

    if (!data_) {
        return fail(ErrorCode::InvalidArgument);
    }

    const PlumeSimUserParameter* declared = FindDeclared(name);
    if (declared == nullptr) {
        return fail(ErrorCode::NotFound);
    }

    if (!IsDataPortClass(declared->type)) {
        return fail(ErrorCode::TypeMismatch);
    }

    if (UserPortIndex(declared->name) == IndexNone) {
        return fail(ErrorCode::NotFound);
    }

    const usize count = UserPortOverrideCount();
    if (count != userPortOverrideNames_.Size() || count != userPortOverrideObjects_.Size()) {
        return fail(ErrorCode::CorruptData);
    }

    const PlumePortClassDesc* desc = PlumePortRegistry::Find(declared->type);
    if (desc == nullptr) {
        return fail(ErrorCode::NotFound);
    }

    World& world = GetWorld();
    ObjectRegistry& objects = world.Objects();
    if (const usize found = FindUserPortOverride(declared->name); found != IndexNone) {
        // 시스템이 바뀌어 사본 class가 지금 선언의 포트 class와 다르면 돌려주지 않는다(쓰는 쪽이 그
        // class로 고칠 수 없다 — ClearUserPortOverride 뒤 다시 부른다).
        const ObjectHandle existing = userPortOverrideObjects_[found];
        auto type = objects.AcquireType(world.Access(), existing);
        if (!type) {
            return fail(type.Error());
        }

        if (type.Value().Id() != desc->objectType) {
            return fail(ErrorCode::TypeMismatch);
        }

        return HandleResult::Success(existing);
    }

    Name interned;
    auto copy = NewUserPortCopy(*declared, desc->objectType, interned);
    if (!copy) {
        return fail(copy.Error());
    }

    // 실패하면 만든 사본을 버린다(표·테이블은 그대로).
    const ObjectHandle made = copy.Value();
    auto discard = [&](ErrorCode error) noexcept {
        (void)objects.Discard(world.Access(), made);
        return fail(error);
    };

    auto runtime = PlumeMakePortRuntime(objects, world.Access(), made, declared->type);
    if (!runtime) {
        return discard(runtime.Error());
    }

    if (auto added = AddUserPortCopy(made, interned, Move(runtime.Value())); !added) {
        return discard(added.Error());
    }

    // 처음 얻는 사본은 교체가 아니다(값은 기본과 같다 — UE override DI는 컴포넌트가 처음부터
    // 가진다, 9.13.5절).
    ApplyUserPorts(PlumeUserPortChange::ValuesOnly);
    return HandleResult::Success(made);
}

Result<ObjectHandle> EffectComponent::NewUserPortCopy(const PlumeSimUserParameter& declared,
                                                      TypeId objectType, Name& interned) noexcept {
    World& world = GetWorld();
    ObjectRegistry& objects = world.Objects();
    NamePool* names = objects.Names();
    if (names == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::WrongContext);
    }

    auto name = names->TryIntern(declared.name);
    if (!name) {
        return Result<ObjectHandle>::Failure(name.Error());
    }

    auto copy = CopyDefaultUserPort(declared, objectType);
    if (!copy) {
        return Result<ObjectHandle>::Failure(copy.Error());
    }

    const ObjectHandle made = copy.Value().Handle();
    const usize count = userPortOverrideNames_.Size();
    auto reserved = userPortOverrideNames_.TryReserve(count + 1);
    if (reserved) {
        reserved = userPortOverrideRuntimes_.TryReserve(count + 1);
    }

    if (!reserved) {
        (void)objects.Discard(world.Access(), made);
        return Result<ObjectHandle>::Failure(reserved.Error());
    }

    interned = name.Value();
    return Result<ObjectHandle>::Success(made);
}

Result<void> EffectComponent::AddUserPortCopy(ObjectHandle made, Name name,
                                              UniquePtr<PlumePortRuntime> runtime) noexcept {
    World& world = GetWorld();
    const usize count = userPortOverrideNames_.Size();
    if (auto added =
            world.Objects().AddReference(world.Access(), Handle(), userPortOverrideObjects_, made);
        !added) {
        return added;
    }

    (void)userPortOverrideNames_.TryPushBack(name); // NewUserPortCopy가 자리를 잡았다
    while (userPortOverrideRuntimes_.Size() < count) {
        (void)userPortOverrideRuntimes_.TryEmplaceBack(); // NewUserPortCopy가 자리를 잡았다
    }

    (void)userPortOverrideRuntimes_.TryPushBack(Move(runtime)); // NewUserPortCopy가 자리를 잡았다
    return Result<void>::Success();
}

Result<void> EffectComponent::RefreshUserPort(StringView name) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // 실행 설정이 없으면(준비 전·다시 로드 대기) 실행 객체를 만들 선언이 없다(준비 뒤 다시 맞춘다).
    if (!data_) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const usize found = FindUserPortOverride(name);
    if (found == IndexNone || found >= UserPortOverrideCount()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto runtime = MakeUserPortRuntime(found);
    if (!runtime) {
        Log::Warning(LogEnginePlume, "Effect user port {Name} could not be refreshed ({Error})",
                     name, ErrorCodeName(runtime.Error()));
        return Result<void>::Failure(runtime.Error());
    }

    if (auto sized = userPortOverrideRuntimes_.TryResize(UserPortOverrideCount()); !sized) {
        Log::Warning(LogEnginePlume, "Effect user port {Name} could not be refreshed ({Error})",
                     name, ErrorCodeName(sized.Error()));
        return sized;
    }

    // 옛 실행 객체는 도는 인스턴스가 새 테이블로 바꾼 뒤에 놓는다.
    RetirePortRuntime(Move(userPortOverrideRuntimes_[found]));
    userPortOverrideRuntimes_[found] = Move(runtime.Value());
    ApplyUserPorts(PlumeUserPortChange::ValuesOnly);
    return Result<void>::Success();
}

Result<void> EffectComponent::ClearUserPortOverride(StringView name) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    const usize found = FindUserPortOverride(name);
    if (found == IndexNone || found >= userPortOverrideObjects_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    World& world = GetWorld();
    const ObjectHandle object = userPortOverrideObjects_[found];
    if (auto removed = world.Objects().RemoveReferenceAt(world.Access(), Handle(),
                                                         userPortOverrideObjects_, found);
        !removed) {
        return removed;
    }

    (void)userPortOverrideNames_.TryRemoveAt(found);
    if (found < userPortOverrideRuntimes_.Size()) {
        RetirePortRuntime(Move(userPortOverrideRuntimes_[found]));
        (void)userPortOverrideRuntimes_.TryRemoveAt(found);
    }

    ApplyUserPorts();
    if (auto discarded = world.Objects().Discard(world.Access(), object); !discarded) {
        Log::Warning(LogEnginePlume, "Effect user port {Name} copy was not discarded ({Error})",
                     name, ErrorCodeName(discarded.Error()));
    }

    return Result<void>::Success();
}

Span<const PlumePortRuntime* const> EffectComponent::UserPorts() const noexcept {
    return userPortTable_.View();
}

usize EffectComponent::FindUserPortOverride(StringView name) const noexcept {
    NamePool* names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
    if (names == nullptr) {
        return IndexNone;
    }

    for (usize order = 0; order < userPortOverrideNames_.Size(); ++order) {
        auto stored = names->Acquire(userPortOverrideNames_[order]);
        if (stored && SameUserPortName(stored.Value().View(), name)) {
            return order;
        }
    }

    return IndexNone;
}

usize EffectComponent::UserPortOverrideCount() noexcept {
    const usize names = userPortOverrideNames_.Size();
    const usize objects = userPortOverrideObjects_.Size();
    const bool mismatch = names != objects;
    if (mismatch && !userPortCountWarned_) {
        Log::Warning(LogEnginePlume,
                     "Effect has {Names} user port override names for {Objects} "
                     "objects",
                     names, objects);
    }

    userPortCountWarned_ = mismatch;
    return names < objects ? names : objects;
}

PlumeTypeId EffectComponent::UserPortSourceType(StringView name) const noexcept {
    if (!data_) {
        return PlumeTypeId{};
    }

    for (const PlumeCompiledPortSourceData& source : data_->compiled.portSources) {
        if (source.kind == PlumePortSourceKind::User &&
            SameUserPortName(source.name.View(), name)) {
            return source.type;
        }
    }

    return PlumeTypeId{};
}

Result<UniquePtr<PlumePortRuntime>>
EffectComponent::MakeUserPortRuntime(usize order) const noexcept {
    using RuntimeResult = Result<UniquePtr<PlumePortRuntime>>;
    NamePool* names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
    if (names == nullptr) {
        return RuntimeResult::Failure(ErrorCode::WrongContext);
    }

    auto name = names->Acquire(userPortOverrideNames_[order]);
    if (!name) {
        return RuntimeResult::Failure(name.Error());
    }

    const PlumeTypeId type = UserPortSourceType(name.Value().View());
    if (type == PlumeTypeId{}) {
        return RuntimeResult::Failure(ErrorCode::NotFound);
    }

    World& world = GetWorld();
    return PlumeMakePortRuntime(world.Objects(), world.Access(), userPortOverrideObjects_[order],
                                type);
}

Result<RootRef<PlumeDataPort>>
EffectComponent::CopyDefaultUserPort(const PlumeSimUserParameter& declared,
                                     TypeId objectType) noexcept {
    using CopyResult = Result<RootRef<PlumeDataPort>>;
    World& world = GetWorld();
    ObjectRegistry& objects = world.Objects();
    ComponentAssetLoader* loader = world.GetSubsystem<ComponentAssetLoader>();
    AssetManager* manager = loader != nullptr ? loader->Manager() : nullptr;
    const AssetLease* lease =
        loader != nullptr ? loader->FindLease(Handle(), ComponentPlumeSystemAssetSlot) : nullptr;
    if (manager == nullptr || lease == nullptr || !lease->IsValid()) {
        return CopyResult::Failure(ErrorCode::InvalidArgument);
    }

    // 아직 없는 가장 작은 번호의 이름이다.
    StringBuilder objectName(userPortOverrideNames_.GetAllocator());
    for (uint32 number = 0;; ++number) {
        objectName.Clear();
        if (auto written = objectName.TryAppendFormat("{}{}", UserPortCopyPrefix, number);
            !written) {
            return CopyResult::Failure(written.Error());
        }

        if (!objects.FindChild(world.Access(), Handle(), objectName.View())) {
            break;
        }
    }

    auto made =
        objects.NewObject<PlumeDataPort>(world.Access(), objectType, Handle(), objectName.View());
    if (!made) {
        return CopyResult::Failure(made.Error());
    }

    // 시스템은 에셋 Registry에 있다: 에셋 문맥 범위에서 기본 객체를 찾아 두 Registry 사이로
    // 복사한다(PlumeCopyPort가 문맥마다 범위를 연다).
    ErrorCode error = ErrorCode::None;
    auto opened = manager->With(*lease, [&](ObjectHandle systemObject) noexcept {
        ObjectRegistry& assets = manager->Registry();
        const ObjectAccessContext assetAccess = assets.OwnerAccess();
        auto system = assets.Resolve<PlumeSystem>(assetAccess, systemObject);
        auto value = system ? system.Value().Get() : Result<PlumeSystem*>::Failure(system.Error());
        NamePool* assetNames = assets.Names();
        if (!value || assetNames == nullptr) {
            error = !value ? value.Error() : ErrorCode::WrongContext;
            return;
        }

        auto source = PlumeUserPortObject(*value.Value(), *assetNames, declared.name);
        if (!source || source.Value().IsNull()) {
            error = !source ? source.Error() : ErrorCode::CorruptData;
            return;
        }

        const PlumePortCopySource from{assets, assetAccess, source.Value()};
        const PlumePortCopyTarget to{objects, world.Access(), made.Value().Handle(), nullptr};
        if (auto copied = PlumeCopyPort(from, to); !copied) {
            error = copied.Error();
        }
    });
    if (!opened) {
        error = opened.Error();
    }

    if (error != ErrorCode::None) {
        (void)objects.Discard(world.Access(), made.Value().Handle());
        return CopyResult::Failure(error);
    }

    return made;
}

void EffectComponent::RebuildUserPortRuntimes() noexcept {
    // 옛 실행 객체를 모두 뗀다(도는 인스턴스가 새 테이블로 바꾼 뒤 놓는다).
    Array<UniquePtr<PlumePortRuntime>> previous = Move(userPortOverrideRuntimes_);
    userPortOverrideRuntimes_ = Array<UniquePtr<PlumePortRuntime>>(previous.GetAllocator());
    const usize count = data_ ? UserPortOverrideCount() : 0;
    NamePool* names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
    if (count != 0) {
        if (auto sized = userPortOverrideRuntimes_.TryResize(count); !sized) {
            Log::Warning(LogEnginePlume, "Effect user port overrides are not applied ({Error})",
                         ErrorCodeName(sized.Error()));
        }
    }

    for (usize order = 0; order < userPortOverrideRuntimes_.Size(); ++order) {
        auto runtime = MakeUserPortRuntime(order);
        if (runtime) {
            userPortOverrideRuntimes_[order] = Move(runtime.Value());
            continue;
        }

        auto name = names != nullptr ? names->Acquire(userPortOverrideNames_[order])
                                     : Result<NameLease>::Failure(ErrorCode::WrongContext);
        Log::Warning(LogEnginePlume,
                     "Effect user port override {Name} does not match the system ({Error}); the "
                     "default user port is used",
                     name ? name.Value().View() : StringView("?"), ErrorCodeName(runtime.Error()));
    }

    for (UniquePtr<PlumePortRuntime>& runtime : previous) {
        RetirePortRuntime(Move(runtime));
    }

    ApplyUserPorts();
}

void EffectComponent::RestartUserPorts() noexcept {
    // 리플렉션 쓰기·undo다: 모든 override 실행 객체를 다시 만든다.
    RebuildUserPortRuntimes();
}

void EffectComponent::ClearUserPortOverrides() noexcept {
    if (!HasWorld()) {
        if (!userPortOverrideNames_.IsEmpty() || !userPortOverrideObjects_.IsEmpty()) {
            Log::Warning(LogEnginePlume, "Effect user port overrides were not cleared ({Error})",
                         ErrorCodeName(ErrorCode::WrongContext));
        }

        return;
    }

    World& world = GetWorld();
    Array<ObjectHandle> discarded(userPortOverrideNames_.GetAllocator());
    if (auto reserved = discarded.TryReserve(userPortOverrideObjects_.Size()); !reserved) {
        Log::Warning(LogEnginePlume, "Effect user port overrides were not cleared ({Error})",
                     ErrorCodeName(reserved.Error()));
        return;
    }

    // 뒤에서부터 차례마다 객체·이름·실행 객체를 같은 자리에서 뺀다(중간에 실패해도 세 표가 맞다).
    for (usize order = userPortOverrideObjects_.Size(); order > 0; --order) {
        const usize at = order - 1;
        const ObjectHandle object = userPortOverrideObjects_[at];
        if (auto removed = world.Objects().RemoveReferenceAt(world.Access(), Handle(),
                                                             userPortOverrideObjects_, at);
            !removed) {
            Log::Warning(LogEnginePlume, "Effect user port overrides were not cleared ({Error})",
                         ErrorCodeName(removed.Error()));
            break;
        }

        (void)discarded.TryPushBack(object); // 위에서 자리를 잡았다
        if (at < userPortOverrideNames_.Size()) {
            (void)userPortOverrideNames_.TryRemoveAt(at);
        }

        if (at < userPortOverrideRuntimes_.Size()) {
            RetirePortRuntime(Move(userPortOverrideRuntimes_[at]));
            (void)userPortOverrideRuntimes_.TryRemoveAt(at);
        }
    }

    // 객체 표보다 긴 이름 표의 남은 이름(리플렉션으로 어긋난 표)도 뺀다.
    if (userPortOverrideObjects_.IsEmpty()) {
        userPortOverrideNames_.Clear();
        for (UniquePtr<PlumePortRuntime>& runtime : userPortOverrideRuntimes_) {
            RetirePortRuntime(Move(runtime));
        }

        userPortOverrideRuntimes_.Clear();
        userPortCountWarned_ = false;
    }

    ApplyUserPorts();
    for (ObjectHandle object : discarded) {
        if (auto gone = world.Objects().Discard(world.Access(), object); !gone) {
            Log::Warning(LogEnginePlume, "Effect user port copy was not discarded ({Error})",
                         ErrorCodeName(gone.Error()));
        }
    }
}

usize EffectComponent::UserPortIndex(StringView name) const noexcept {
    if (!data_) {
        return IndexNone;
    }

    usize user = 0;
    for (const PlumeCompiledPortSourceData& source : data_->compiled.portSources) {
        if (source.kind != PlumePortSourceKind::User) {
            continue;
        }

        if (SameUserPortName(source.name.View(), name)) {
            return user;
        }

        ++user;
    }

    return IndexNone;
}

void EffectComponent::RetirePortRuntime(UniquePtr<PlumePortRuntime> runtime) noexcept {
    // 쓰는 인스턴스가 없으면 바로 놓는다(테이블은 다음 ApplyUserPorts가 다시 만든다).
    if (runtime.Get() == nullptr || Instance() == nullptr) {
        return;
    }

    if (auto reserved = retiredUserPorts_.TryReserve(retiredUserPorts_.Size() + 1); !reserved) {
        // 보류하지 못하면 그 실행 객체를 쓸 수 있는 인스턴스를 먼저 지운다(해제 뒤 사용 막기).
        Log::Warning(LogEnginePlume,
                     "Effect user port could not be kept until the ports change ({Error}); the "
                     "effect instance is destroyed",
                     ErrorCodeName(reserved.Error()));
        DestroyInstance();
        return;
    }

    (void)retiredUserPorts_.TryPushBack(Move(runtime)); // 위에서 자리를 잡았다
}

void EffectComponent::ApplyUserPorts(PlumeUserPortChange change) noexcept {
    // 적용 중(SetUserPorts 안의 완료 알림 처리기)이면 다시 맞춤만 표시한다(PUD297).
    if (applyingUserPorts_) {
        reapplyUserPorts_ = true;
        if (change == PlumeUserPortChange::Replace) {
            reapplyUserPortChange_ = PlumeUserPortChange::Replace;
        }

        return;
    }

    applyingUserPorts_ = true;
    PlumeUserPortChange current = change;
    for (;;) {
        reapplyUserPorts_ = false;
        reapplyUserPortChange_ = PlumeUserPortChange::ValuesOnly;
        const bool release = ApplyUserPortTable(current);
        if (!reapplyUserPorts_) {
            // 보류한 실행 객체는 이제 어느 테이블에도 없다.
            if (release) {
                retiredUserPorts_.Clear();
            }

            break;
        }

        current = reapplyUserPortChange_;
    }

    applyingUserPorts_ = false;
}

bool EffectComponent::ApplyUserPortTable(PlumeUserPortChange change) noexcept {
    // 옛 실행 설정의 인스턴스가 아직 있으면(새 판 통지 — 활성이 다시 만든다) 그 테이블과 보류한
    // 실행 객체를 그대로 둔다.
    if (Instance() != nullptr && effectData_ != data_.Get()) {
        return false;
    }

    if (!data_) {
        userPortTable_.Clear();
        return true;
    }

    const usize count = data_->userPorts.Size();
    Array<const PlumePortRuntime*> table(userPortTable_.GetAllocator());
    if (auto sized = table.TryResize(count); !sized) {
        Log::Warning(LogEnginePlume, "Effect user port overrides are not applied ({Error})",
                     ErrorCodeName(sized.Error()));
        // 인스턴스가 있으면 옛 테이블 그대로라 보류한 실행 객체를 놓지 않는다. 없으면 옛 테이블이
        // 이미 놓은 실행 객체를 가리킬 수 있어 비운다(활성은 실행 설정 기본값을 쓴다).
        if (Instance() == nullptr) {
            userPortTable_.Clear();
        }

        return false;
    }

    // User 근원마다 같은 이름의 override 실행 객체(첫 override), 없으면 기본값이다.
    for (usize user = 0; user < count; ++user) {
        table[user] = data_->userPorts[user];
    }

    NamePool* names = HasWorld() ? GetWorld().Objects().Names() : nullptr;
    for (usize order = 0; names != nullptr && order < userPortOverrideRuntimes_.Size() &&
                          order < userPortOverrideNames_.Size();
         ++order) {
        const PlumePortRuntime* runtime = userPortOverrideRuntimes_[order].Get();
        auto name = runtime != nullptr ? names->Acquire(userPortOverrideNames_[order])
                                       : Result<NameLease>::Failure(ErrorCode::NotFound);
        if (!name) {
            continue;
        }

        const usize user = UserPortIndex(name.Value().View());
        if (user < count && table[user] == data_->userPorts[user]) {
            table[user] = runtime;
        }
    }

    bool same = table.Size() == userPortTable_.Size();
    for (usize user = 0; same && user < count; ++user) {
        same = table[user] == userPortTable_[user];
    }

    if (!same) {
        // 현재 인스턴스에 준다. 수·null 오류(InvalidArgument)는 바꾸지 않은 것이라 옛 테이블과
        // 보류를 그대로 둔다. 그 밖 오류(ReInit 실패)는 옛 객체로 해제한 뒤 인스턴스를 끝낸 것이다.
        if (PlumeSystemInstance* instance = CurrentInstance()) {
            if (auto set = instance->SetUserPorts(table.View(), change); !set) {
                Log::Warning(LogEnginePlume, "Effect user ports were not applied ({Error})",
                             ErrorCodeName(set.Error()));
                if (set.Error() == ErrorCode::InvalidArgument) {
                    return false;
                }
            }
        }

        userPortTable_ = Move(table);
    }

    return true;
}

} // namespace rocks
