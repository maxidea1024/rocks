#include "AbilityScriptTestSupport.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <Platform/Fatal.h>
#include <ScriptRuntime/Tests/EngineSchemaTestSupport.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>

// AbilityScripts와 ScriptAbilityScene의 정의다.
namespace rocks::ability_test {

namespace {

using test::script_runtime::FailWith;

constexpr usize ReasonBytes = 256;

void* FindForScripts(const void* context, SubsystemKey key) noexcept {
    const AbilityScripts& scripts = *static_cast<const AbilityScripts*>(context);
    if (key == SubsystemKeyOf<ScriptSession>()) {
        return const_cast<ScriptSession*>(&scripts.session);
    }

    return key == SubsystemKeyOf<AssetManager>() ? scripts.assetManager : nullptr;
}

const WorldSubsystemType AbilityScriptSubsystems[] = {ScriptWorldSubsystem::Type()};

void EndScripts(void* context, World& world) noexcept {
    CHECK(static_cast<ScriptSession*>(context)->EndWorld(world));
}

// 시험 프로그램이 쓰는 엔진 모듈이다.
constexpr StringView AbilityScriptModules[] = {"CoreTypeBindings",
                                               "AssetRuntime",
                                               "Collision",
                                               "CurveAssets",
                                               "GameplayTasks",
                                               "Gameplay",
                                               "ScriptWorld",
                                               "Tags",
                                               "World",
                                               "Abilities",
                                               "AbilitiesTestFixtures",
                                               "AbilityCues"};

// program을 컴파일한 모듈이다. 실패하면 까닭을 출력하고 null이다.
const sparks::BytecodeModule* CompileAbilities(Allocator& allocator,
                                               test::script_runtime::Compiled& compiled,
                                               const NamedProgram& program) noexcept {
    return test::script_runtime::CompileWithEngine(allocator, compiled, program,
                                                   AbilityScriptModules);
}

} // namespace

OuterSubsystemLookup AbilityScripts::Outer() const noexcept {
    return {&FindForScripts, this};
}

Span<const WorldSubsystemType> AbilityScripts::Subsystems() noexcept {
    return AbilityScriptSubsystems;
}

bool AbilityScripts::AttachTo(AbilityScene& target) noexcept {
    attached = &target;
    target.onEnded = &EndScripts;
    target.endedContext = &session;
    loaded = CompileAbilities(allocator, compiled, program);
    if (loaded == nullptr) {
        return false;
    }

    StringBuilder<ReasonBytes> reason(allocator);
    return session.AddModule(*loaded, reason) || FailWith("module", reason.View());
}

bool AbilityScripts::Reload(const NamedProgram& next) noexcept {
    auto made = UniquePtr<test::script_runtime::Compiled>::TryMake(allocator, allocator);
    if (!made || !reloaded.TryPushBack(Move(made.Value()))) {
        platform::Fatal("Test program could not be reloaded");
    }

    const sparks::BytecodeModule* const module =
        CompileAbilities(allocator, *reloaded.Last(), next);
    if (module == nullptr) {
        return false;
    }

    const sparks::BytecodeModule* const modules[] = {module};
    return session.RequestReload(modules, sparks::VmReloadExecutions::Cancel).IsOk();
}

ObjectHandle AbilityScripts::SpawnScript(StringView className) noexcept {
    const auto made = Used().SpawnActor(program.ClassId(className));
    if (!made) {
        platform::Fatal("Test script actor could not be spawned");
    }

    return made.Value();
}

int64 AbilityScripts::ReadInt(ObjectHandle object, StringView name) noexcept {
    const PathStep step{program.IdOf(name)};
    FieldValue value(allocator);
    if (!PathRead(Used().Objects(), Used().Access(), object,
                  PropertyPath{Span<const PathStep>(&step, 1)}, value)) {
        platform::Fatal("Test script field could not be read");
    }

    return value.signedInteger;
}

void AbilityScripts::SetInt(ObjectHandle object, StringView name, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    Set(object, name, value);
}

void AbilityScripts::SetBool(ObjectHandle object, StringView name, bool state) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Bool;
    value.boolean = state;
    Set(object, name, value);
}

void AbilityScripts::SetObject(ObjectHandle object, StringView name, ObjectHandle target) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::WeakObjectReference;
    value.reference = target;
    Set(object, name, value);
}

void AbilityScripts::SetClass(ObjectHandle object, StringView name, TypeId type) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::ClassReference;
    value.guid = Guid{type.high, type.low};
    Set(object, name, value);
}

void AbilityScripts::SetAsset(ObjectHandle object, StringView name, AssetId asset) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::SoftObjectReference;
    value.guid = asset.value;
    Set(object, name, value);
}

void AbilityScripts::Set(ObjectHandle object, StringView name, const FieldValue& value) noexcept {
    if (!test::script_runtime::SetFieldValue(Used().Objects(), Used().Access(), object,
                                             program.IdOf(name), value)) {
        platform::Fatal("Test script field could not be set");
    }
}

ScriptAbilityScene::ScriptAbilityScene(const NamedProgram& used, bool withPhysics) noexcept
    : AbilityScripts(used), AbilityListScene(WorldKind::Game, withPhysics, Outer(), Subsystems()) {
    ready = Attach();
}

ScriptAbilityScene::~ScriptAbilityScene() {
    recording.Reset();
    world.End();
    if (assetSession.BoundRegistry() == nullptr) {
        return;
    }

    // Registry가 비어야 스크립트 클래스를 등록에서 뺄 수 있다.
    assets.packages.Clear();
    CHECK(assets.assets.Shutdown(assets.access));
    CHECK(assetSession.ReleaseRegistry(assets.assets));
}

bool ScriptAbilityScene::Attach() noexcept {
    if (!AttachTo(world)) {
        return false;
    }

    StringBuilder<ReasonBytes> reason(allocator);
    if (!assetSession.AddModule(*loaded, reason) ||
        !assetSession.BindRegistry(assets.assets, assets.access,
                                   ScriptRegistryContext{nullptr, &world.dictionary}, reason)) {
        return FailWith("asset module", reason.View());
    }

    return true;
}

} // namespace rocks::ability_test
