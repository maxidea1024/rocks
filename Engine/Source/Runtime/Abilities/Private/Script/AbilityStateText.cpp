#include "AbilityStateText.h"

#include <Abilities/Save/AbilitySaveState.generated.h>
#include <Core/Containers/Array.h>
#include <Core/Encoding/Base64.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/StructRecord.h>
#include <World/World.h>

namespace rocks::detail {

Result<void> AbilityStateText::Write(World& world, const AbilitySaveState& state,
                                     String& out) noexcept {
    ObjectRegistry& objects = world.Objects();
    Allocator& allocator = objects.ObjectAllocator();
    const auto type =
        objects.Types().AcquireValueType(TypeIdOf<AbilitySaveState>(), TypeKind::Struct);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    const auto record = SaveStructRecord(allocator, objects, world.Access(), type.Value(), &state);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    const auto size = Base64EncodedSize(record.Value().Size());
    if (!size) {
        return Result<void>::Failure(size.Error());
    }

    Array<char> text(allocator);
    if (auto sized = text.TryResize(size.Value()); !sized) {
        return sized;
    }

    const auto written =
        TryBase64Encode(record.Value().View(), Span<char>(text.Data(), text.Size()));
    return written ? out.TryAssign(StringView(text.Data(), written.Value()))
                   : Result<void>::Failure(written.Error());
}

Result<AbilitySaveState> AbilityStateText::Read(World& world, StringView text) noexcept {
    using Out = Result<AbilitySaveState>;
    ObjectRegistry& objects = world.Objects();
    Allocator& allocator = objects.ObjectAllocator();
    const auto type =
        objects.Types().AcquireValueType(TypeIdOf<AbilitySaveState>(), TypeKind::Struct);
    if (!type) {
        return Out::Failure(type.Error());
    }

    Array<uint8> record(allocator);
    if (auto sized = record.TryResize(text.ByteCount() / 4 * 3); !sized) {
        return Out::Failure(sized.Error());
    }

    const auto size = TryBase64Decode(text, Span<uint8>(record.Data(), record.Size()));
    AbilitySaveState state(allocator);
    const auto loaded = size ? LoadStructRecord(allocator, objects, world.Access(),
                                                Span<const uint8>(record.Data(), size.Value()),
                                                type.Value(), &state)
                             : Result<void>::Failure(size.Error());
    if (loaded) {
        return Out::Success(Move(state));
    }

    // 글의 잘못인 것만 CorruptData다. 한도와 부르는 때의 오류는 멀쩡한 글에도 난다.
    switch (loaded.Error()) {
    case ErrorCode::OutOfMemory:
    case ErrorCode::Unsupported:
    case ErrorCode::CapacityExceeded:
    case ErrorCode::WrongContext:
    case ErrorCode::Busy:
        return Out::Failure(loaded.Error());
    default:
        return Out::Failure(ErrorCode::CorruptData);
    }
}

} // namespace rocks::detail
