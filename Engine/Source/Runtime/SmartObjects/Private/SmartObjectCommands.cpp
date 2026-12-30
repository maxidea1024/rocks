#include "SmartObjectCommands.h"

#include "SmartObjectWorldState.h"
#include "SmartObjectsLog.h"

#include <Config/CVarCommand.h>
#include <Config/ConfigContext.h>
#include <Core/Move.h>
#include <Core/Text/StringBuilder.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <World/ObjectName.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

constexpr const char* NoRunningSmartObjects = "no world is running smart objects\n";

void AppendSmartObjectLine(SmartObjectSubsystem& objects, World& world, SmartObjectHandle object,
                           StringBuilderBase& out) noexcept {
    usize counts[3] = {};
    const auto slots = objects.SlotCount(object);
    const uint32 slotCount = slots ? slots.Value() : 0;
    for (uint32 slot = 0; slot < slotCount; ++slot) {
        SmartObjectSlotHandle handle;
        handle.object = object;
        handle.slot = static_cast<uint16>(slot);
        const auto state = objects.SlotState(handle);
        counts[0] += state && state.Value() == SmartObjectSlotState::Free ? 1 : 0;
        counts[1] += state && state.Value() == SmartObjectSlotState::Claimed ? 1 : 0;
        counts[2] += state && state.Value() == SmartObjectSlotState::Occupied ? 1 : 0;
    }

    const auto definition = objects.Definition(object);
    out.AppendFormat("{}:{} {} ", object.index, object.generation,
                     definition ? definition->Name() : StringView("unknown"));
    const ObjectHandle owner = objects.OwnerActor(object);
    if (owner.IsNull()) {
        out.Append(objects.IsInCollection(object) ? "in a collection" : "without an actor");
    } else {
        out.Append("on ");
        AppendObjectName(world, owner, out);
    }

    out.AppendFormat(", {}, slots: {} free, {} claimed, {} occupied\n",
                     objects.IsEnabled(object) ? "enabled" : "disabled", counts[0], counts[1],
                     counts[2]);
}

Result<void> RunDumpSmartObjects(cvar::CommandContext& context) noexcept {
    auto* const objects = context.Target<SmartObjectSubsystem>();
    if (objects == nullptr) {
        return context.Write(NoRunningSmartObjects);
    }

    Array<SmartObjectHandle> all(context.GetAllocator());
    if (auto listed = objects->AppendObjects(all); !listed) {
        return listed;
    }

    StringBuilder<> text(context.GetAllocator());
    for (const SmartObjectHandle object : all) {
        AppendSmartObjectLine(*objects, *objects->GetWorld(), object, text);
    }

    text.AppendFormat("{} smart objects\n", all.Size());
    auto written = text.Status();
    return written ? context.Write(text.View()) : Move(written);
}

// 바꾼 수를 쓰거나 오류를 알린다.
Result<void> WriteSmartObjectCount(cvar::CommandContext& context, const char* verb,
                                   const Result<usize>& count) noexcept {
    StringBuilder<> text(context.GetAllocator());
    if (count) {
        text.AppendFormat("{} {} smart objects\n", StringView(verb), count.Value());
    } else {
        text.AppendFormat("failed: {}\n", StringView(ErrorCodeName(count.Error())));
    }

    auto written = text.Status();
    return written ? context.Write(text.View()) : Move(written);
}

Result<void> RunUnregisterSmartObjects(cvar::CommandContext& context) noexcept {
    auto* const objects = context.Target<SmartObjectSubsystem>();
    return objects != nullptr
               ? WriteSmartObjectCount(context, "unregistered", objects->UnregisterAllComponents())
               : context.Write(NoRunningSmartObjects);
}

Result<void> RunRegisterSmartObjects(cvar::CommandContext& context) noexcept {
    auto* const objects = context.Target<SmartObjectSubsystem>();
    return objects != nullptr
               ? WriteSmartObjectCount(context, "registered", objects->RegisterReleasedComponents())
               : context.Write(NoRunningSmartObjects);
}

constinit cvar::ConsoleCommand DumpSmartObjectsCommand =
    cvar::Command<&RunDumpSmartObjects>("smart_object.dump")
        .Help("Print the smart objects of the world that started last");

constinit cvar::ConsoleCommand UnregisterSmartObjectsCommand =
    cvar::Command<&RunUnregisterSmartObjects>("smart_object.unregister_all")
        .Help("Take every smart object component out of the world that started last. "
              "smart_object.register_all puts them back")
        .Cheat();

constinit cvar::ConsoleCommand RegisterSmartObjectsCommand =
    cvar::Command<&RunRegisterSmartObjects>("smart_object.register_all")
        .Help("Put back the smart object components that smart_object.unregister_all took out")
        .Cheat();

const cvar::ConsoleCommand* const SmartObjectCommandList[] = {
    &DumpSmartObjectsCommand,
    &UnregisterSmartObjectsCommand,
    &RegisterSmartObjectsCommand,
};

// 마지막에 시작한 것이다. 설정 문맥은 스레드 하나가 쓰므로 목록도 스레드마다 둔다.
constinit thread_local SmartObjectCommandTarget* t_lastSmartObjectTarget = nullptr;

void PointSmartObjectCommandsAt(const SmartObjectCommandTarget& target) noexcept {
    for (const cvar::ConsoleCommand* const command : SmartObjectCommandList) {
        // 명령을 등록하지 않은 문맥일 수 있다. 명령이 없어도 게임은 된다.
        if (auto bound = target.settings->BindCommand(*command, *target.objects); !bound) {
            Log::Warning(LogSmartObjects, "The smart_object commands are not available: {Error}",
                         ErrorCodeName(bound.Error()));
            return;
        }
    }
}

} // namespace

Result<void> RegisterSmartObjectCommands(config::ConfigContext& context) noexcept {
    return context.Register(DumpSmartObjectsCommand, UnregisterSmartObjectsCommand,
                            RegisterSmartObjectsCommand);
}

void BindSmartObjectCommands(const World& world, SmartObjectCommandTarget& target) noexcept {
    target.settings = world.Settings();
    if (target.settings == nullptr) {
        return;
    }

    target.previous = t_lastSmartObjectTarget;
    t_lastSmartObjectTarget = &target;
    PointSmartObjectCommandsAt(target);
}

void UnbindSmartObjectCommands(SmartObjectCommandTarget& target) noexcept {
    if (target.settings == nullptr) {
        return;
    }

    config::ConfigContext& settings = *target.settings;
    SmartObjectCommandTarget** link = &t_lastSmartObjectTarget;
    while (*link != &target) {
        link = &(*link)->previous;
    }

    *link = target.previous;
    target.settings = nullptr;
    target.previous = nullptr;
    for (const cvar::ConsoleCommand* const command : SmartObjectCommandList) {
        (void)settings.UnbindCommand(*command, *target.objects);
    }

    for (const SmartObjectCommandTarget* left = t_lastSmartObjectTarget; left != nullptr;
         left = left->previous) {
        if (left->settings == &settings) {
            PointSmartObjectCommandsAt(*left);
            return;
        }
    }
}

} // namespace rocks::detail
