#include "NetObjectLookup.h"

#include "NetRosterText.h"
#include "NetWorldReceiver.h"
#include "NetWorldReplication.h"

#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Text/NumberText.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::net {

namespace net_lookup_detail {

// 이름에 맞는 Actor를 이만큼만 보인다.
constexpr usize MaxListedActors = 16;

// ASCII 대소문자를 가리지 않는다.
bool IsSameName(StringView left, StringView right) noexcept {
    return left.ByteCount() == right.ByteCount() && left.StartsWith(right);
}

bool HasName(World& world, ObjectHandle actor, StringView name) noexcept {
    const auto type = world.Objects().AcquireType(world.Access(), actor);
    if (type && IsSameName(NetTypeName(type.Value()), name)) {
        return true;
    }

#if ROCKS_WITH_EDITOR_DATA
    const auto labelled = world.With<Actor>(
        actor, [name](Actor& value) noexcept { return IsSameName(value.Label(), name); });
    return labelled && labelled.Value();
#else
    return false;
#endif
}

// "#12.3", "12.3", "12"다. generation이 없으면 -1이다.
bool ParseObjectId(StringView text, uint32& index, int32& generation) noexcept {
    const usize start = text.StartsWith("#") ? 1 : 0;
    const StringView digits = text.SliceBytes(start, text.ByteCount() - start);
    const usize dot = digits.Find(".");
    const auto number = TryParseUInt64(dot == IndexNone ? digits : digits.SliceBytes(0, dot));
    if (!number || number.Value() > NetObjectId::MaxIndex) {
        return false;
    }

    index = static_cast<uint32>(number.Value());
    generation = -1;
    if (dot == IndexNone) {
        return true;
    }

    const auto after = TryParseUInt64(digits.SliceBytes(dot + 1, digits.ByteCount() - dot - 1));
    if (!after || after.Value() > NumericLimits<uint8>::Max()) {
        return false;
    }

    generation = static_cast<int32>(after.Value());
    return true;
}

// 번호와 클래스, 표시 이름을 한 줄에 쓴다. 줄은 끝내지 않는다.
Result<void> AppendActor(World& world, ObjectHandle actor, NetObjectId id,
                         StringBuilderBase& out) noexcept {
    String label(NetAllocator());
    if (auto read = ReadActorLabel(world, actor, label); !read) {
        return read;
    }

    if (id.IsNull()) {
        out.Append("-");
    } else {
        AppendObjectId(out, id);
    }

    const auto type = world.Objects().AcquireType(world.Access(), actor);
    out.AppendFormat(" {}", type ? NetTypeName(type.Value()) : StringView("(gone)"));
    if (!label.IsEmpty()) {
        AppendQuoted(out.Append(" "), label.View());
    }

    return out.Status();
}

} // namespace net_lookup_detail

NetObjectId NetObjectSide::IdAt(uint32 index) const noexcept {
    return server != nullptr ? server->Replication().IdAt(index)
                             : client->Replication().IdAt(index);
}

NetObjectId NetObjectSide::Find(ObjectHandle actor) const noexcept {
    return server != nullptr ? server->Replication().Find(actor) : client->Find(actor);
}

ObjectHandle NetObjectSide::RootOf(NetObjectId id) const noexcept {
    if (server == nullptr) {
        return client->Replication().Find(id);
    }

    const Span<const NetObjectPart> parts = server->Replication().Parts(id);
    return parts.IsEmpty() ? ObjectHandle{} : parts[0].object;
}

void NetObjectSide::WhyNotReplicated(ObjectHandle actor, StringBuilderBase& out) const noexcept {
    if (server != nullptr) {
        server->WhyNotReplicated(actor, out);
    } else {
        client->WhyNotReplicated(actor, out);
    }
}

void NetActorLabels::AppendLabel(ObjectHandle root, StringBuilderBase& out) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    (void)world_.With<Actor>(root, [&out](Actor& actor) noexcept {
        if (!actor.Label().IsEmpty()) {
            AppendQuoted(out.Append(" "), actor.Label());
        }
    });
#else
    (void)world_;
    (void)root;
    (void)out;
#endif
}

Result<void> FindNetObject(World& world, const NetObjectSide& side, StringView target,
                           NetObjectId& id, StringBuilderBase& out) noexcept {
    using namespace net_lookup_detail;
    id = {};
    uint32 index = 0;
    int32 generation = -1;
    // 묶은 것은 수로 보여도 이름이다.
    const bool quoted = target.ByteCount() >= 2 && target.StartsWith("\"") && target.EndsWith("\"");
    const StringView name = quoted ? target.SliceBytes(1, target.ByteCount() - 2) : target;
    if (!quoted && ParseObjectId(target, index, generation)) {
        id = side.IdAt(index);
        if (id.IsNull()) {
            return out.TryAppendFormat("no object uses number {}\n", index);
        }

        if (generation >= 0 && generation != id.Generation()) {
            out.AppendFormat("#{}.{} is gone; the number is used again\n", index, generation);
        }
    } else {
        Array<ObjectHandle> found(NetAllocator());
        usize count = 0;
        auto failed = ErrorCode::None;
        world.ForEachActor([&](ObjectHandle actor) noexcept {
            if (!HasName(world, actor, name)) {
                return;
            }

            ++count;
            if (count <= MaxListedActors) {
                if (auto pushed = found.TryPushBack(actor); !pushed) {
                    failed = pushed.Error();
                }
            }
        });

        if (failed != ErrorCode::None) {
            return Result<void>::Failure(failed);
        }

        if (count == 0) {
            out.Append("no actor has the name or the class ");
            AppendQuoted(out, name);
            out.Append("\n");
            return out.Status();
        }

        if (count > 1) {
            for (const ObjectHandle actor : found) {
                if (auto written = AppendActor(world, actor, side.Find(actor), out); !written) {
                    return written;
                }

                out.Append("\n");
            }

            if (count > found.Size()) {
                out.AppendFormat("{} more\n", count - found.Size());
            }

            return out.Status();
        }

        id = side.Find(found[0]);
        if (id.IsNull()) {
            if (auto written = AppendActor(world, found[0], id, out); !written) {
                return written;
            }

            side.WhyNotReplicated(found[0], out.Append(" is not replicated: "));
            out.Append("\n");
            return out.Status();
        }
    }

    return out.Status();
}

} // namespace rocks::net
