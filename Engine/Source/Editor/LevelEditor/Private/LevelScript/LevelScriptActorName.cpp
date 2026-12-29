#include "LevelScriptActorName.h"

#include "LevelScriptSources.h"

#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks::editor {

namespace level_script_actor_name_file {

namespace {

constexpr char ToolNameSeparator = '.';

} // namespace

} // namespace level_script_actor_name_file

using namespace level_script_actor_name_file;

Result<void> ReadActorName(World& world, ObjectHandle actor, String& out) noexcept {
    Result<void> named = Result<void>::Success();
    auto read = world.With<Actor>(
        actor, [&](Actor& value) noexcept { named = out.TryAssign(value.Label()); });
    if (!read || !named || !out.IsEmpty()) {
        return read ? Move(named) : Move(read);
    }

    auto lease = world.Objects().AcquireType(world.Access(), actor);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    // Sparks 클래스의 도구 이름은 모듈 경로가 앞에 붙는다.
    const StringView name = LevelScriptTypeName(lease.Value().Schema());
    usize begin = name.ByteCount();
    while (begin > 0 && name.Data()[begin - 1] != ToolNameSeparator) {
        --begin;
    }

    return out.TryAssign(name.SliceBytes(begin, name.ByteCount() - begin));
}

} // namespace rocks::editor
