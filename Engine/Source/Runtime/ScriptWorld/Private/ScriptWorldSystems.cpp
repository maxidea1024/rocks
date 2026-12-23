// `World.System<T>()`의 객체를 만들고 놓는다(Docs/Design/ScriptRuntime/15-EI3f.ko.md 19.16절).
#include "ScriptWorldLog.h"

#include <Core/Error.h>
#include <ScriptWorld/ScriptWorldContext.generated.h>
#include <ScriptWorld/ScriptWorldSubsystem.h>
#include <ScriptWorld/ScriptWorldSystem.generated.h>
#include <World/World.h>

namespace rocks {

ObjectHandle ScriptWorldSubsystem::FindOrCreateSystem(TypeId type) noexcept {
    for (const SystemState& state : systems_) {
        if (state.type == type) {
            return state.object.Handle();
        }
    }

    if (world_ == nullptr || systemsClosed_) {
        return ObjectHandle{};
    }

    World& world = *world_;
    auto made = world.Objects().NewObject<ScriptWorldSystem>(world.Access(), type);
    if (!made) {
        Log::Error(LogScriptWorld,
                   "World {World} could not create the script world system {Type} ({Error})",
                   world.Name(), type, ErrorCodeName(made.Error()));
        return ObjectHandle{};
    }

    const ObjectHandle object = made.Value().Handle();
    if (auto pushed = systems_.TryEmplaceBack(type, Move(made.Value())); !pushed) {
        Log::Error(LogScriptWorld,
                   "World {World} could not keep the script world system {Type} ({Error})",
                   world.Name(), type, ErrorCodeName(pushed.Error()));
        return ObjectHandle{};
    }

    // 방금 만들어 root로 쥔 객체라 빌리기는 실패하지 않는다. With는 안쪽 Result를 편다.
    const auto bound =
        world.With<ScriptWorldSystem>(object, [&world](ScriptWorldSystem& system) noexcept {
            system.world_ = &world;
            auto ready = system.OnBound();
            if (!ready) {
                system.OnReleased();
                system.world_ = nullptr;
            }

            return ready;
        });
    if (!bound) {
        Log::Error(LogScriptWorld,
                   "World {World} could not start the script world system {Type} ({Error})",
                   world.Name(), type, ErrorCodeName(bound.Error()));
        DropSystem(type);
        return ObjectHandle{};
    }

    return object;
}

void ScriptWorldSubsystem::DropSystem(TypeId type) noexcept {
    // 묶는 동안 다른 객체가 뒤에 생겼을 수 있다.
    for (usize index = 0; index < systems_.Size(); ++index) {
        if (systems_[index].type == type) {
            static_cast<void>(systems_.TryRemoveAt(index));
            return;
        }
    }
}

void ScriptWorldSubsystem::RunSystemFrames(World& world) noexcept {
    // 부르는 동안 새로 생긴 것은 다음 프레임부터다.
    const usize count = systems_.Size();
    for (usize index = 0; index < count; ++index) {
        static_cast<void>(world.With<ScriptWorldSystem>(
            systems_[index].object.Handle(),
            [](const ScriptWorldSystem& system) noexcept { system.OnFrame(); }));
    }
}

void ScriptWorldSubsystem::ReleaseSystems() noexcept {
    if (world_ == nullptr) {
        return;
    }

    World& world = *world_;
    // 놓는 동안의 호출이 새 객체를 만들지 않게 한다. 스크립트의 길은 문맥에서 뗀다.
    systemsClosed_ = true;
    if (context_.IsValid()) {
        static_cast<void>(world.With<ScriptWorldContext>(
            context_.Handle(),
            [](ScriptWorldContext& context) noexcept { context.host = nullptr; }));
    }

    while (!systems_.IsEmpty()) {
        static_cast<void>(world.With<ScriptWorldSystem>(
            systems_[systems_.Size() - 1].object.Handle(), [](ScriptWorldSystem& system) noexcept {
                system.OnReleased();
                system.world_ = nullptr;
            }));
        // 비어 있지 않아 실패하지 않는다.
        static_cast<void>(systems_.TryPopBack());
    }
}

} // namespace rocks
