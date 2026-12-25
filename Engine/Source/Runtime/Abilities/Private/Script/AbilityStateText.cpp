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
    const auto type = objects.Types().Acquire(TypeIdOf<AbilitySaveState>());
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
    const auto type = objects.Types().Acquire(TypeIdOf<AbilitySaveState>());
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

    // 나머지는 모두 글이 이 엔진이 쓴 것이 아니라는 뜻이다.
    const ErrorCode error = loaded.Error();
    return Out::Failure(error == ErrorCode::OutOfMemory || error == ErrorCode::Unsupported
                            ? error
                            : ErrorCode::CorruptData);
}

} // namespace rocks::detail
