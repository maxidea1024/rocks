#include <Core/Text/NamePool.h>
#include <Core/Text/NumberText.h>
#include <Object/Object.h>
#include <World/ObjectName.h>
#include <World/World.h>

namespace rocks {

StringView ShortTypeName(StringView name) noexcept {
    StringView space;
    StringView last;
    return name.Split("::", space, last, StringComparison::CaseSensitive,
                      StringSearchDirection::FromEnd)
               ? last
               : name;
}

void AppendObjectName(World& world, ObjectHandle object, StringBuilderBase& out) noexcept {
    if (object.IsNull()) {
        out.Append("none");
        return;
    }

    const auto named = world.With<Object>(object, [&](Object& value) noexcept {
        const TypeLease type = value.GetType();
        out.AppendFormat("{}#{}", ShortTypeName(type.Name()), object.slot);
    });
    if (!named) {
        out.AppendFormat("gone#{}", object.slot);
    }
}

void AppendNameText(World& world, Name name, StringBuilderBase& out) noexcept {
    if (name.IsNone()) {
        out.Append("None");
        return;
    }

    NamePool* const names = world.Objects().Names();
    if (names == nullptr) {
        out.Append("?");
        return;
    }

    const auto lease = names->Acquire(name);
    out.Append(lease ? lease.Value().View() : StringView("?"));
}

Optional<ActorName> ActorName::Parse(StringView text) noexcept {
    ActorName name;
    StringView digits;
    if (!text.Split("#", name.type, digits)) {
        return ActorName{.type = text};
    }

    const auto slot = TryParseUInt32(digits);
    if (!slot) {
        return {};
    }

    name.slot = slot.Value();
    return name;
}

bool ActorName::Matches(World& world, ObjectHandle actor) const noexcept {
    if ((slot.HasValue() && actor.slot != slot.Value()) || world.IsDestroyRequested(actor)) {
        return false;
    }

    const auto matches = world.With<Object>(actor, [&](Object& object) noexcept {
        const TypeLease found = object.GetType();
        return type.IsEmpty() || EqualsIgnoringAsciiCase(found.Name(), type) ||
               EqualsIgnoringAsciiCase(ShortTypeName(found.Name()), type);
    });
    return matches && matches.Value();
}

Result<void> FindNamedActors(World& world, const ActorName& name,
                             Array<ObjectHandle>& out) noexcept {
    Result<void> result = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle candidate) noexcept {
        if (result && name.Matches(world, candidate)) {
            result = out.TryPushBack(candidate);
        }
    });
    return result;
}

void AppendActorChoices(World& world, StringView text, Span<const ObjectHandle> actors,
                        StringBuilderBase& out) noexcept {
    out.AppendFormat("more than one Actor matches \"{}\", so choose one of these:\n", text);
    for (const ObjectHandle actor : actors) {
        out.Append("  ");
        AppendObjectName(world, actor, out);
        out.Append("\n");
    }
}

} // namespace rocks
