#include "SoundPatchPinDefault.h"

#include "SoundValueRecord.h"

#include <Core/Move.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>

namespace rocks::soundgraph {

namespace {

// 입력 노드의 기본값을 SoundPinValue Record로 옮긴다. 읽을 수 없거나 zero와 같으면 out은 빈다.
Result<void> CopyDefault(const SoundPatchInterfacePin& pin, Span<const uint8> zero,
                         ObjectRegistry& registry, const ObjectAccessContext& access,
                         Allocator& allocator, Array<uint8>& out) noexcept {
    SoundGraphInputProperties properties(registry.ObjectAllocator());
    if (auto loaded = LoadSoundRecord(registry, access, allocator, pin.properties, properties);
        !loaded) {
        return loaded.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(loaded.Error())
                                                        : Result<void>::Success();
    }

    SoundPinValue value(registry.ObjectAllocator());
    MoveSoundValue(pin.type, properties, value);
    auto saved = SaveSoundRecord(registry, access, allocator, value);
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    if (!SameSoundRecord(saved.Value().View(), zero)) {
        out = Move(saved.Value());
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CollectPatchPinDefaults(Span<const SoundPatchInterfacePin> pins,
                                     ObjectRegistry& registry, const ObjectAccessContext& access,
                                     Allocator& allocator, Array<Array<uint8>>& out) noexcept {
    out.Clear();
    auto zero =
        SaveSoundRecord(registry, access, allocator, SoundPinValue(registry.ObjectAllocator()));
    if (!zero) {
        return Result<void>::Failure(zero.Error());
    }

    for (const SoundPatchInterfacePin& pin : pins) {
        Array<uint8> bytes(allocator);
        const bool hasValue = !pin.output && pin.named && pin.type != SoundPinType::Audio &&
                              pin.type != SoundPinType::Trigger;
        if (hasValue) {
            if (auto copied =
                    CopyDefault(pin, zero.Value().View(), registry, access, allocator, bytes);
                !copied) {
                return copied;
            }
        }

        if (auto pushed = out.TryPushBack(Move(bytes)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<Array<uint8>> SavePatchCallProperties(Guid patch, Span<const SoundPatchInterfacePin> pins,
                                             Span<const Array<uint8>> defaults,
                                             ObjectRegistry& registry,
                                             const ObjectAccessContext& access,
                                             Allocator& allocator) noexcept {
    Allocator& objects = registry.ObjectAllocator();
    SoundPatchProperties properties(objects);
    properties.patch = AssetId{patch};
    for (usize index = 0; index < pins.Size(); ++index) {
        const SoundPatchInterfacePin& pin = pins[index];
        SoundPatchPin copy(objects);
        copy.type = static_cast<int32>(pin.type);
        if (auto assigned = copy.name.TryAssign(pin.name); !assigned) {
            return Result<Array<uint8>>::Failure(assigned.Error());
        }

        if (auto assigned = copy.defaultValue.TryAppend(defaults[index].View()); !assigned) {
            return Result<Array<uint8>>::Failure(assigned.Error());
        }

        Array<SoundPatchPin>& out = pin.output ? properties.outputs : properties.inputs;
        if (auto pushed = out.TryPushBack(Move(copy)); !pushed) {
            return Result<Array<uint8>>::Failure(pushed.Error());
        }
    }

    return SaveSoundRecord(registry, access, allocator, properties);
}

Result<Span<const uint8>> FindPatchPinDefault(const nodegraph::GraphNode& node, StringView pin,
                                              Allocator& allocator) noexcept {
    using Found = Result<Span<const uint8>>;
    auto reader = nodegraph::NodePropertyReader::Open(
        allocator, node.properties.bytes.View(), GeneratedType<SoundPatchProperties>::Schema());
    if (!reader) {
        return Found::Failure(reader.Error());
    }

    auto pins = reader.Value().OpenStructArray("inputs", GeneratedType<SoundPatchPin>::Schema());
    if (!pins) {
        return Found::Failure(pins.Error());
    }

    for (usize at = 0; at < pins.Value().Count(); ++at) {
        auto element = pins.Value().Element(at);
        if (!element) {
            return Found::Failure(element.Error());
        }

        auto name = element.Value().ReadText("name");
        if (!name) {
            return Found::Failure(name.Error());
        }

        if (name.Value() == pin) {
            return element.Value().ReadBytes("defaultValue");
        }
    }

    return Found::Success(Span<const uint8>());
}

} // namespace rocks::soundgraph
