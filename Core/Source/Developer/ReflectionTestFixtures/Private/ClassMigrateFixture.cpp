#include <ReflectionTestFixtures/ClassMigrateFixture.generated.h>
#include <Serialization/Record.h>

namespace rocks::reflection_fixture {

namespace {

// Record의 필드를 옮겨 버전만 올린다. from이 v1이면 legacy 필드를 current로 바꾼다.
Result<Array<uint8>> CopyMigrateRecord(Allocator& allocator, TypeId type, uint32 from, uint32 to,
                                       Span<const uint8> source, const Guid& legacy,
                                       const Guid& current) noexcept {
    auto reader = RecordReader::Open(allocator, source, type, from, from);
    if (!reader) {
        return Result<Array<uint8>>::Failure(reader.Error());
    }

    RecordBuilder builder(allocator, type, to);
    for (usize index = 0; index < reader.Value().FieldCount(); ++index) {
        auto field = reader.Value().Next();
        if (!field) {
            return Result<Array<uint8>>::Failure(field.Error());
        }

        const Guid id = from == 1 && field.Value().id == legacy ? current : field.Value().id;
        if (auto added = builder.AddField(id, field.Value().wireType, field.Value().payload);
            !added) {
            return Result<Array<uint8>>::Failure(added.Error());
        }
    }

    return builder.Build();
}

// MigrateNode의 count 필드 ID다(Object에는 필드가 없고 MigrateNode의 필드는 count 하나다).
Guid MigrateNodeCountFieldId() noexcept {
    return GeneratedType<MigrateNode>::Schema().fields[0].id;
}

} // namespace

Result<Array<uint8>> MigrateNode::Migrate(Allocator& allocator, TypeId type, uint32 from, uint32 to,
                                          Span<const uint8> source) noexcept {
    ++migrations;
    lastType = type;
    return CopyMigrateRecord(allocator, type, from, to, source, LegacyCountFieldId,
                             MigrateNodeCountFieldId());
}

RecordMigration MigrateHidden::MigrateAddress() noexcept {
    return &MigrateHidden::Migrate;
}

Result<Array<uint8>> MigrateHidden::Migrate(Allocator& allocator, TypeId type, uint32 from,
                                            uint32 to, Span<const uint8> source) noexcept {
    return CopyMigrateRecord(allocator, type, from, to, source, Guid{}, Guid{});
}

} // namespace rocks::reflection_fixture
