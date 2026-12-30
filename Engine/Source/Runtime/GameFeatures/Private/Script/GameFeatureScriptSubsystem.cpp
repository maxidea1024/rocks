#include <GameFeatures/GameFeatureScriptSubsystem.h>
#include <GameFeatures/Script/GameFeatureScript.generated.h>
#include <Object/NativeClass.h>
#include <Object/TypeRegistry.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <World/ScriptObjectPrepare.h>

namespace rocks {
namespace {

// 재정의하지 않았으면 기반의 빈 본문이 돈다. 스크립트 안의 오류는 runtime이 남긴다.
void Notify(World& world, ObjectHandle script,
            void (GameFeatureScript::*function)() noexcept) noexcept {
    (void)world.With<GameFeatureScript>(
        script, [function](GameFeatureScript& value) noexcept { (value.*function)(); });
}

} // namespace

WorldSubsystemType GameFeatureScriptSubsystem::Type() noexcept {
    // 스크립트 World보다 늦게 시작하므로 먼저 끝난다. 스크립트가 없는 게임에도 있다. 그래야 항목을
    // 만들지 못한 까닭을 말할 수 있다.
    static const SubsystemKey optional[] = {SubsystemKeyOf<ScriptWorldSubsystem>()};
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<GameFeatureScriptSubsystem>();
    type.name = "GameFeatureScripts";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<GameFeatureScriptSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };
    type.optionalDependencies = optional;
    type.shouldCreate = &WorldSubsystemGameOnly;
    return type;
}

GameFeatureScriptSubsystem::GameFeatureScriptSubsystem(Allocator& allocator) noexcept
    : scripts_(allocator) {
}

Result<ObjectHandle> GameFeatureScriptSubsystem::Add(World& world, TypeId scriptClass) noexcept {
    // 스크립트는 다시 읽힐 수 있어 에셋을 읽을 때와 다를 수 있다.
    auto type = world.Objects().Types().AcquireDerivedClass(scriptClass,
                                                            ObjectTypeIdOf<GameFeatureScript>());
    if (!type) {
        return Result<ObjectHandle>::Failure(type.Error());
    }

    // 만들고 나서 쥐지 못하는 일이 없게 자리를 먼저 잡는다.
    if (auto reserved = scripts_.TryReserve(scripts_.Size() + 1); !reserved) {
        return Result<ObjectHandle>::Failure(reserved.Error());
    }

    auto made = world.CreateScriptObject(scriptClass, ObjectHandle{}, ScriptObjectPrepare{});
    if (!made) {
        return Result<ObjectHandle>::Failure(made.Error());
    }

    const ObjectHandle script = made.Value().Handle();
    (void)scripts_.TryPushBack(Move(made.Value()));
    Notify(world, script, &GameFeatureScript::ReceiveActivation);
    return Result<ObjectHandle>::Success(script);
}

void GameFeatureScriptSubsystem::Remove(World& world, ObjectHandle script) noexcept {
    for (usize index = scripts_.Size(); index-- > 0;) {
        if (scripts_[index].Handle() == script) {
            RemoveAt(world, index);
            return;
        }
    }
}

void GameFeatureScriptSubsystem::OnWorldEndPlay(World& world) noexcept {
    RemoveAll(world);
}

void GameFeatureScriptSubsystem::PreDeinitialize(World& world) noexcept {
    RemoveAll(world);
}

void GameFeatureScriptSubsystem::RemoveAll(World& world) noexcept {
    while (!scripts_.IsEmpty()) {
        RemoveAt(world, scripts_.Size() - 1);
    }
}

void GameFeatureScriptSubsystem::RemoveAt(World& world, usize index) noexcept {
    // hook이 이 목록을 보지 않게 먼저 뺀다.
    const RootRef<Object> script = Move(scripts_[index]);
    (void)scripts_.TryRemoveAt(index);
    Notify(world, script.Handle(), &GameFeatureScript::ReceiveDeactivation);
    world.DestroyScriptObject(script.Handle());
}

} // namespace rocks

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::GameFeatureScriptSubsystem)
