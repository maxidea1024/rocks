#include "AgentObjectText.h"

#include <Core/Math/MathUtility.h>
#include <Core/Text/String.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

namespace rocks::editor {

namespace {

// 위치는 0.01 cm까지만 쓴다.
constexpr double LocationSteps = 100.0;
constexpr usize MaxWordBytes = 80;

} // namespace

double AgentShortNumber(double value) noexcept {
    const double rounded = math::Round(value * LocationSteps) / LocationSteps;
    return rounded == 0.0 ? 0.0 : rounded; // -0을 없앤다
}

void WriteAgentWord(StringView text, StringBuilderBase& out) noexcept {
    constexpr uint8 FirstVisible = 0x20;
    constexpr uint8 Delete = 0x7F;
    const StringView shown = text.LeftBytesAtCodePoint(MaxWordBytes);
    usize written = 0;
    const auto flush = [&](usize end) noexcept {
        static_cast<void>(out.TryAppend(shown.SliceBytes(written, end - written)));
        written = end + 1;
    };
    for (usize index = 0; index < shown.ByteCount(); ++index) {
        const uint8 letter = static_cast<uint8>(shown.Data()[index]);
        if (letter < FirstVisible || letter == Delete || letter == '<' || letter == '>') {
            flush(index);
            static_cast<void>(out.TryAppend(letter == '<' ? "(" : letter == '>' ? ")" : " "));
        }
    }

    if (written < shown.ByteCount()) {
        flush(shown.ByteCount());
    }

    if (shown.ByteCount() < text.ByteCount()) {
        static_cast<void>(out.TryAppend("..."));
    }
}

uint32 AgentActorId(World& world, AgentObjectIds& ids, ObjectHandle actor) noexcept {
    const auto entity =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
    return ids.IdOf(actor, entity ? entity.Value() : Guid{});
}

void WriteAgentTypeName(World& world, ObjectHandle object, StringBuilderBase& out) noexcept {
    const auto lease = world.Objects().AcquireType(world.Access(), object);
    if (!lease) {
        static_cast<void>(out.TryAppend("?"));
        return;
    }

    const TypeSchema& schema = lease.Value().Schema();
    const Span<const char> name = schema.toolName.IsEmpty() ? schema.name : schema.toolName;
    static_cast<void>(out.TryAppend(StringView(name.Data(), name.Size())));
}

void WriteAgentLabel(World& world, ObjectHandle object, StringBuilderBase& out) noexcept {
    const auto labelled = world.With<Actor>(
        object, [&](Actor& actor) noexcept { WriteAgentWord(actor.Label(), out); });
    if (!labelled) {
        String name(out.GetAllocator());
        if (world.Objects().GetName(world.Access(), object, name)) {
            WriteAgentWord(name.View(), out);
        }
    }
}

void WriteAgentName(World& world, ObjectHandle object, StringBuilderBase& out) noexcept {
    const usize start = out.ByteCount();
    WriteAgentLabel(world, object, out);
    StringBuilder<128> type(out.GetAllocator());
    WriteAgentTypeName(world, object, type);
    const StringView name = out.View().SliceBytes(start, out.ByteCount() - start);
    if (name == type.View()) {
        return;
    }

    static_cast<void>(out.TryAppend(":"));
    static_cast<void>(out.TryAppend(type.View()));
}

void WriteAgentActorLine(World& world, AgentObjectIds& ids, ObjectHandle actor,
                         StringBuilderBase& out) noexcept {
    static_cast<void>(out.TryAppendFormat("#{} ", AgentActorId(world, ids, actor)));
    WriteAgentName(world, actor, out);
    const auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (root && !root.Value().IsNull()) {
        const auto location = world.With<SceneComponent>(
            root.Value(), [](SceneComponent& scene) noexcept { return scene.WorldLocation(); });
        if (location) {
            const Vec3d& at = location.Value();
            static_cast<void>(out.TryAppendFormat(" @{},{},{}", AgentShortNumber(at.x),
                                                  AgentShortNumber(at.y), AgentShortNumber(at.z)));
        }
    }

    const ObjectHandle parent = AttachParentActor(world, actor);
    if (!parent.IsNull()) {
        static_cast<void>(out.TryAppendFormat(" ^#{}", AgentActorId(world, ids, parent)));
    }
}

} // namespace rocks::editor
