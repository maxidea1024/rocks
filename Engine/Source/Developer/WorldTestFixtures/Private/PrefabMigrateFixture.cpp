#include <Serialization/Record.h>
#include <WorldTestFixtures/PrefabMigrateFixture.generated.h>

// 프리팹 override 마이그레이션 시험 대상의 Migrate다(Docs/Design/Prefab/
// 28-Pf7gOverrideMigration.ko.md 16.36.4절).
namespace rocks::world_fixture {

namespace {

// count payload 크기다(U32).
constexpr usize MigrateCountBytes = 4;

// 실효 이름(도구 이름, 없으면 C++ 이름)이 name인 PrefabMigrateActor 자기 필드 ID다.
Guid PrefabMigrateFieldId(StringView name) noexcept {
    for (const FieldSchema& field : GeneratedType<PrefabMigrateActor>::Schema().fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    return Guid{};
}

} // namespace

uint32 PrefabMigrateActor::migrations = 0;

Result<Array<uint8>> PrefabMigrateActor::Migrate(Allocator& allocator, TypeId type, uint32 from,
                                                 uint32 to, Span<const uint8> source) noexcept {
    using Out = Result<Array<uint8>>;
    ++migrations;
    auto reader = RecordReader::Open(allocator, source, type, from, from);
    if (!reader) {
        return Out::Failure(reader.Error());
    }

    const Guid count = PrefabMigrateFieldId("count");
    const Guid markers = PrefabMigrateFieldId("markers");
    RecordBuilder builder(allocator, type, to);
    for (usize index = 0; index < reader.Value().FieldCount(); ++index) {
        auto field = reader.Value().Next();
        if (!field) {
            return Out::Failure(field.Error());
        }

        Guid id = field.Value().id;
        if (from == 1 && id == LegacyCountFieldId) {
            id = count;
        } else if (from == 1 && id == LegacyMarkersFieldId) {
            id = markers;
        }

        if (id == count && field.Value().payload.Size() != MigrateCountBytes) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        if (auto added = builder.AddField(id, field.Value().wireType, field.Value().payload);
            !added) {
            return Out::Failure(added.Error());
        }
    }

    return builder.Build();
}

} // namespace rocks::world_fixture
