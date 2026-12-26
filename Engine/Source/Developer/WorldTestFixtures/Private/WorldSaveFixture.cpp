#include <Object/SubobjectDefaultsContext.h>
#include <Serialization/Record.h>
#include <WorldTestFixtures/WorldSaveFixture.generated.h>
#include <WorldTestFixtures/WorldSaveFixture.h>

namespace rocks::world_fixture {

namespace {

WorldSaveDrop::AwakeHook dropHook = nullptr;
void* dropHookUser = nullptr;

} // namespace

Result<void> WorldSaveCrate::OnAwake() noexcept {
    coinsAtAwake = coins;
    ++awakeCount;
    return Result<void>::Success();
}

Result<void> WorldSaveBattery::OnRegister() noexcept {
    chargeAtRegister = charge;
    return SceneComponent::OnRegister();
}

Result<void> WorldSaveMeter::OnRegister() noexcept {
    readingAtRegister = reading;
    serialAtRegister = serial;
    live = reading;
    reading = 0;
    return SceneComponent::OnRegister();
}

bool WorldSaveMeter::SavesField(const Guid& field) const noexcept {
    using Type = GeneratedType<WorldSaveMeter>;
    if (field == Type::NotifyId<&WorldSaveMeter::reading>()) {
        return savesReading;
    }

    return field == Type::NotifyId<&WorldSaveMeter::serial>() ? savesSerial
                                                              : SceneComponent::SavesField(field);
}

Result<void> WorldSaveMeter::OnSavingWorldState() noexcept {
    ++savingCalls;
    reading = live;
    return failsToSave ? Result<void>::Failure(ErrorCode::Busy) : Result<void>::Success();
}

void WorldSaveMeter::OnWorldStateSaved() noexcept {
    ++savedCalls;
    reading = 0;
}

Result<Array<uint8>> WorldSaveVersionedActor::Migrate(Allocator& allocator, TypeId type,
                                                      uint32 from, uint32 to,
                                                      Span<const uint8> source) noexcept {
    using Out = Result<Array<uint8>>;
    auto reader = RecordReader::Open(allocator, source, type, from, from);
    if (!reader) {
        return Out::Failure(reader.Error());
    }

    Guid coins{};
    for (const FieldSchema& field : GeneratedType<WorldSaveVersionedActor>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "coins") {
            coins = field.id;
        }
    }

    RecordBuilder builder(allocator, type, to);
    for (usize index = 0; index < reader.Value().FieldCount(); ++index) {
        auto field = reader.Value().Next();
        if (!field) {
            return Out::Failure(field.Error());
        }

        const Guid id = field.Value().id == LegacyCoinsFieldId ? coins : field.Value().id;
        if (auto added = builder.AddField(id, field.Value().wireType, field.Value().payload);
            !added) {
            return Out::Failure(added.Error());
        }
    }

    return builder.Build();
}

void WorldSaveDrop::SetAwakeHook(AwakeHook hook, void* user) noexcept {
    dropHook = hook;
    dropHookUser = user;
}

Result<void> WorldSaveDrop::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&WorldSaveDrop::battery, [](WorldSaveBattery& value) noexcept {
        value.charge = DefaultCharge;
        return value.SetRelativeTransform(
            Transform(Quatd::Identity(), Vec3d(DefaultRootX, 0.0, 0.0), Vec3d::One()));
    });
}

Result<void> WorldSaveDrop::OnAwake() noexcept {
    coinsAtAwake = coins;
    return dropHook != nullptr ? dropHook(*this, dropHookUser) : Result<void>::Success();
}

} // namespace rocks::world_fixture
