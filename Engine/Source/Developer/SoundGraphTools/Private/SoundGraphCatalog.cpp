#include <Core/Assert.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <Meta/GeneratedType.h>
#include <NodeGraph/NodePropertyReader.h>
#include <SoundGraph/SoundGraphRecords.generated.h>
#include <SoundGraph/SoundGraphRecords.h>
#include <SoundGraphTools/SoundGraphCatalog.h>

// SoundGraph 문서 도메인의 등록과 종류 조회다(Docs/Design/AudioSystem 3.57.17절).
namespace rocks::soundgraph {

namespace {

// 값 편집이 없는 입력이다(Audio·Trigger, WaveTable — 표는 연결·그래프 입력으로만 받는다,
// 3.57.47절).
bool HasHiddenValue(SoundPinType type) noexcept {
    return type == SoundPinType::Audio || type == SoundPinType::Trigger ||
           type == SoundPinType::WaveTable;
}

nodegraph::PinDescriptor CatalogInputPin(Name key, SoundPinType type,
                                         StringView displayName) noexcept {
    nodegraph::PinDescriptor pin =
        nodegraph::InputPin(key, static_cast<nodegraph::PinTypeId>(type), displayName);
    pin.valuePolicy = HasHiddenValue(type) ? nodegraph::PinValuePolicy::Hidden
                                           : nodegraph::PinValuePolicy::Editable;
    return pin;
}

nodegraph::PinDescriptor CatalogOutputPin(Name key, SoundPinType type,
                                          StringView displayName) noexcept {
    return nodegraph::OutputPin(key, static_cast<nodegraph::PinTypeId>(type), displayName);
}

// 종류 하나의 핀 표를 out에 채운다(런타임 노드는 고정 설정의 설명에서).
Result<void> BuildCatalogPins(const SoundDocumentNodeType& type, NamePool& names,
                              Array<nodegraph::PinDescriptor>& out) noexcept {
    out.Clear();
    const auto add = [&](bool input, StringView name, SoundPinType pinType) noexcept {
        auto key = names.TryIntern(name);
        if (!key) {
            return Result<void>::Failure(key.Error());
        }

        return out.TryPushBack(input ? CatalogInputPin(key.Value(), pinType, name)
                                     : CatalogOutputPin(key.Value(), pinType, name));
    };

    switch (type.role) {
    case SoundDocumentRole::OnPlay:
        return add(false, SoundOnPlayPinName, SoundPinType::Trigger);
    case SoundDocumentRole::StartTime:
        return add(false, SoundStartTimePinName, SoundPinType::Time);
    case SoundDocumentRole::Input:
        return add(false, SoundInputValuePinName, type.valueType);
    case SoundDocumentRole::Constant:
        return add(false, SoundConstantValuePinName, type.valueType);
    case SoundDocumentRole::VariableGet:
    case SoundDocumentRole::VariableGetDelayed:
        return add(false, SoundVariableValuePinName, type.valueType);
    case SoundDocumentRole::VariableSet:
        return add(true, SoundVariableValuePinName, type.valueType);
    case SoundDocumentRole::ValueOutput:
        return add(true, SoundValueOutputPinName, type.valueType);
    case SoundDocumentRole::Output: {
        for (uint32 channel = 0; channel < audio::ChannelCount(type.format); ++channel) {
            if (auto added = add(true, SoundOutputChannelPinNames[channel], SoundPinType::Audio);
                !added) {
                return added;
            }
        }

        return add(true, SoundOutputFinishedPinName, SoundPinType::Trigger);
    }
    case SoundDocumentRole::InputFormat: {
        for (uint32 channel = 0; channel < audio::ChannelCount(type.format); ++channel) {
            if (auto added = add(false, SoundInputChannelPinNames[channel], SoundPinType::Audio);
                !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }
    case SoundDocumentRole::Patch:
        // 핀은 interface 사본의 동적 핀이다(PatchDynamicPins).
        return Result<void>::Success();
    case SoundDocumentRole::Runtime:
        break;
    }

    const SoundNodeType* runtime = FindSoundNodeType(type.runtimeId);
    SoundNodeLayout layout;
    if (runtime == nullptr || !runtime->describe(type.settings, layout)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (uint32 pin = 0; pin < layout.inputCount; ++pin) {
        if (auto added = add(true, layout.inputs[pin].name, layout.inputs[pin].type); !added) {
            return added;
        }
    }

    for (uint32 pin = 0; pin < layout.outputCount; ++pin) {
        if (auto added = add(false, layout.outputs[pin].name, layout.outputs[pin].type); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// Patch 호출 노드의 핀을 interface 사본(SoundPatchProperties inputs·outputs)에서 만든다(3.57.46절 —
// 입력 다음 출력, 사본 순서, 키 = 이름, Audio·Trigger 입력은 값 편집 숨김). 표시 이름은 노드 속성
// byte 안 이름이다. 속성이 없으면 핀도 없다. 이름이 비었거나 겹침·모르는 타입·읽을 수 없는 속성은
// InvalidArgument다.
Result<void> PatchDynamicPins(const nodegraph::DynamicPinsInput& input,
                              nodegraph::PinList& out) noexcept {
    const Span<const uint8> bytes = input.node.properties.bytes.View();
    if (bytes.IsEmpty()) {
        return Result<void>::Success();
    }

    SystemAllocator scratch;
    auto reader = nodegraph::NodePropertyReader::Open(
        scratch, bytes, GeneratedType<SoundPatchProperties>::Schema());
    if (!reader) {
        return Result<void>::Failure(reader.Error() == ErrorCode::OutOfMemory
                                         ? ErrorCode::OutOfMemory
                                         : ErrorCode::InvalidArgument);
    }

    constexpr StringView Lists[] = {"inputs", "outputs"};
    for (usize list = 0; list < 2; ++list) {
        const bool inputs = list == 0;
        auto pins =
            reader.Value().OpenStructArray(Lists[list], GeneratedType<SoundPatchPin>::Schema());
        if (!pins) {
            return Result<void>::Failure(pins.Error());
        }

        for (usize index = 0; index < pins.Value().Count(); ++index) {
            auto element = pins.Value().Element(index);
            if (!element) {
                return Result<void>::Failure(element.Error());
            }

            auto name = element.Value().ReadText("name");
            auto type = element.Value().ReadInteger("type", 0);
            if (!name || !type) {
                return Result<void>::Failure(!name ? name.Error() : type.Error());
            }

            if (name.Value().IsEmpty() || type.Value() < 0 ||
                type.Value() >= static_cast<int64>(SoundPinTypeCount)) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            auto key = input.names.TryIntern(name.Value());
            if (!key) {
                return Result<void>::Failure(key.Error());
            }

            const auto pinType = static_cast<SoundPinType>(type.Value());
            if (auto added = out.Add(inputs ? CatalogInputPin(key.Value(), pinType, name.Value())
                                            : CatalogOutputPin(key.Value(), pinType, name.Value()));
                !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

Guid CatalogPropertiesStruct(const SoundDocumentNodeType& type) noexcept {
    if (type.properties == SoundDocumentProperties::Delay) {
        return GeneratedType<SoundDelayProperties>::Id();
    }

    if (type.properties == SoundDocumentProperties::ArrayRandom) {
        return GeneratedType<SoundArrayRandomProperties>::Id();
    }

    if (type.properties == SoundDocumentProperties::SuperOscillator) {
        return GeneratedType<SoundSuperOscillatorProperties>::Id();
    }

    if (type.properties == SoundDocumentProperties::StereoDelay) {
        return GeneratedType<SoundStereoDelayProperties>::Id();
    }

    if (type.properties == SoundDocumentProperties::GrainDelay) {
        return GeneratedType<SoundGrainDelayProperties>::Id();
    }

    if (type.properties == SoundDocumentProperties::Transmit) {
        return GeneratedType<SoundTransmitProperties>::Id();
    }

    if (type.properties == SoundDocumentProperties::Modulator) {
        return GeneratedType<SoundModulatorProperties>::Id();
    }

    if (type.properties == SoundDocumentProperties::MixModulators) {
        return GeneratedType<SoundMixModulatorsProperties>::Id();
    }

    if (type.properties == SoundDocumentProperties::SignalBus) {
        return GeneratedType<SoundSignalBusProperties>::Id();
    }

    if (type.properties == SoundDocumentProperties::BeatClock) {
        return GeneratedType<SoundBeatClockProperties>::Id();
    }

    switch (type.role) {
    case SoundDocumentRole::Patch:
        return GeneratedType<SoundPatchProperties>::Id();
    case SoundDocumentRole::Constant:
        return GeneratedType<SoundConstantProperties>::Id();
    case SoundDocumentRole::Input:
        return GeneratedType<SoundGraphInputProperties>::Id();
    case SoundDocumentRole::ValueOutput:
        return GeneratedType<SoundGraphOutputProperties>::Id();
    case SoundDocumentRole::VariableGet:
    case SoundDocumentRole::VariableSet:
    case SoundDocumentRole::VariableGetDelayed:
        return GeneratedType<SoundVariableProperties>::Id();
    default:
        return Guid{};
    }
}

} // namespace

SoundGraphCatalog::SoundGraphCatalog(Allocator& allocator) noexcept
    : allocator_(allocator), schema_(*this, allocator), entries_(allocator) {
}

SoundGraphCatalog::~SoundGraphCatalog() noexcept {
    ROCKS_ASSERT(!registered_ && !schemaRegistered_);
}

Result<void> SoundGraphCatalog::Register(nodegraph::NodeTypeRegistry& registry,
                                         ModuleLease lease) noexcept {
    if (registered_ || schemaRegistered_) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    auto domain = registry.Names().TryIntern(SoundGraphDomainName);
    if (!domain) {
        return Result<void>::Failure(domain.Error());
    }

    domain_ = domain.Value();
    auto schema = registry.RegisterSchema(schema_, lease);
    if (!schema) {
        domain_ = Name();
        return Result<void>::Failure(schema.Error());
    }

    schemaId_ = schema.Value();
    schemaRegistered_ = true;
    if (auto types = RegisterTypes(registry, Move(lease)); !types) {
        Rollback(registry);
        return types;
    }

    registered_ = true;
    return Result<void>::Success();
}

Result<void> SoundGraphCatalog::RegisterTypes(nodegraph::NodeTypeRegistry& registry,
                                              ModuleLease lease) noexcept {
    NamePool& names = registry.Names();
    Array<nodegraph::PinDescriptor> pins(allocator_);
    const Span<const SoundDocumentNodeType> types = SoundDocumentNodeTypes();
    if (auto reserved = entries_.TryReserve(types.Size()); !reserved) {
        return reserved;
    }

    for (const SoundDocumentNodeType& type : types) {
        auto name = names.TryIntern(type.type);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (auto built = BuildCatalogPins(type, names, pins); !built) {
            return built;
        }

        nodegraph::NodeTypeDescriptor descriptor;
        descriptor.type = name.Value();
        descriptor.schemaVersion = SoundDocumentNodeVersion;
        descriptor.propertiesStruct = CatalogPropertiesStruct(type);
        descriptor.staticPins = pins.View();
        descriptor.menu.displayName = type.displayName;
        descriptor.menu.category = type.category;
        if (type.role == SoundDocumentRole::Output || type.role == SoundDocumentRole::InputFormat) {
            descriptor.capabilities = nodegraph::NodeCapabilities::CanDelete |
                                      nodegraph::NodeCapabilities::SinglePerDocument;
        }

        if (type.role == SoundDocumentRole::Patch) {
            descriptor.dynamicPins = &PatchDynamicPins;
        }

        auto registered = registry.RegisterNodeType(domain_, descriptor, lease);
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }

        (void)entries_.TryPushBack(Entry{name.Value(), &type, registered.Value()});
        if (type.role == SoundDocumentRole::OnPlay) {
            onPlayType_ = name.Value();
        } else if (type.role == SoundDocumentRole::Output &&
                   type.format == audio::ChannelLayout::Mono) {
            defaultOutputType_ = name.Value();
        } else if (type.runtimeId == SoundConvertRuntimeId) {
            convertTypes_[type.settings.ints[0]][type.settings.ints[1]] = name.Value();
        }
    }

    return Result<void>::Success();
}

void SoundGraphCatalog::Rollback(nodegraph::NodeTypeRegistry& registry) noexcept {
    while (!entries_.IsEmpty()) {
        (void)registry.UnregisterNodeType(entries_[entries_.Size() - 1].id);
        (void)entries_.TryPopBack();
    }

    if (schemaRegistered_) {
        (void)registry.UnregisterSchema(schemaId_);
        schemaRegistered_ = false;
    }

    onPlayType_ = Name();
    defaultOutputType_ = Name();
    for (auto& row : convertTypes_) {
        for (Name& name : row) {
            name = Name();
        }
    }
}

Result<void> SoundGraphCatalog::Unregister(nodegraph::NodeTypeRegistry& registry) noexcept {
    if (!registered_) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    while (!entries_.IsEmpty()) {
        auto removed = registry.UnregisterNodeType(entries_[entries_.Size() - 1].id);
        if (!removed && removed.Error() != ErrorCode::NotFound) {
            return removed;
        }

        (void)entries_.TryPopBack();
    }

    auto schema = registry.UnregisterSchema(schemaId_);
    if (!schema && schema.Error() != ErrorCode::NotFound) {
        return schema;
    }

    schemaRegistered_ = false;
    registered_ = false;
    Rollback(registry);
    return Result<void>::Success();
}

const SoundDocumentNodeType* SoundGraphCatalog::Find(Name type) const noexcept {
    for (const Entry& entry : entries_) {
        if (entry.type == type) {
            return entry.document;
        }
    }

    return nullptr;
}

Name SoundGraphCatalog::ConvertType(SoundPinType from, SoundPinType to) const noexcept {
    const auto fromIndex = static_cast<uint32>(from);
    const auto toIndex = static_cast<uint32>(to);
    return fromIndex < SoundPinTypeCount && toIndex < SoundPinTypeCount
               ? convertTypes_[fromIndex][toIndex]
               : Name();
}

} // namespace rocks::soundgraph
