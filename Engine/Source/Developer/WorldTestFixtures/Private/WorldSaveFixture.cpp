#include <Serialization/Record.h>
#include <WorldTestFixtures/WorldSaveFixture.generated.h>
#include <WorldTestFixtures/WorldSaveFixture.h>

namespace rocks::world_fixture {

Result<void> WorldSaveCrate::OnAwake() noexcept {
    coinsAtAwake = coins;
    ++awakeCount;
    return Result<void>::Success();
}

Result<void> WorldSaveBattery::OnRegister() noexcept {
    chargeAtRegister = charge;
    return SceneComponent::OnRegister();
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

} // namespace rocks::world_fixture
