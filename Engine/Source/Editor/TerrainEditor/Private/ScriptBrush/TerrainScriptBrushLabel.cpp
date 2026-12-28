// 스크립트 brush의 화면 이름(Docs/Design/Terrain 18.10절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainScriptBrushLabel.h"

#include <Core/Error.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks {

StringView TerrainShortTypeName(const TypeSchema& schema) noexcept {
    if (schema.toolName.Size() != 0) {
        return StringView(schema.toolName.Data(), schema.toolName.Size());
    }

    const StringView name(schema.name.Data(), schema.name.Size());
    usize start = 0;
    for (usize index = 0; index < name.ByteCount(); ++index) {
        const char letter = name.Data()[index];
        start = letter == ':' || letter == '.' ? index + 1 : start;
    }

    return StringView(name.Data() + start, name.ByteCount() - start);
}

Result<void> ReadTerrainActorLabel(World& world, ObjectHandle actor, String& out) noexcept {
    out.Clear();
    Result<void> copied = Result<void>::Success();
    auto read = world.With<Actor>(
        actor, [&](Actor& value) noexcept { copied = out.TryAssign(value.Label()); });
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    if (!copied || !out.IsEmpty()) {
        return copied;
    }

    auto type = world.Objects().AcquireType(world.Access(), actor);
    return type ? out.TryAssign(TerrainShortTypeName(type.Value().Schema()))
                : Result<void>::Failure(type.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
