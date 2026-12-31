#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <LevelAssetsEditor/LevelRecordTags.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Serialization/Record.h>
#include <WorldTestFixtures/CommandContainerFixture.generated.h>
#include <WorldTestFixtures/PrefabOverrideFixture.generated.h>

// 저장 기록 태그 시험의 hook이다(Docs/Design/Prefab 16.44절): struct의 int32 필드 하나를 글로 낸다.
namespace rocks::record_tags_test {

inline constexpr StringView NumberTagKey = "Fixture.Number";
inline constexpr StringView NumberUnreadableKey = "Fixture.NumberUnreadable";
inline constexpr StringView NoNumberValue = "None";
// 이 수를 만나면 hook이 Cancelled로 실패한다.
inline constexpr int64 FailingNumber = -77;

// 태그로 내는 필드의 이름이다.
template <class Struct>
inline constexpr StringView NumberFieldName{};
template <>
inline constexpr StringView NumberFieldName<world_fixture::CommandContainerEntry> = "weight";
template <>
inline constexpr StringView NumberFieldName<world_fixture::PrefabOverridePoint> = "x";

template <class Struct>
Guid NumberField() noexcept {
    for (const FieldSchema& field : GeneratedType<Struct>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == NumberFieldName<Struct>) {
            return field.id;
        }
    }

    return Guid{};
}

template <class Struct>
Result<bool> ReadNumber(Allocator& allocator, Span<const uint8> record,
                        Array<String>& values) noexcept {
    const auto header = ReadRecordHeader(record);
    if (!header) {
        return Result<bool>::Failure(header.Error());
    }

    const uint32 version = header.Value().schemaVersion;
    auto reader = RecordReader::Open(allocator, record, header.Value().schema, version, version);
    if (!reader) {
        return Result<bool>::Failure(reader.Error());
    }

    const auto field = reader.Value().Find(NumberField<Struct>());
    if (!field || field.Value().wireType != static_cast<uint32>(WireType::I64)) {
        return Result<bool>::Success(false);
    }

    auto value = reader.Value().OpenValue(field.Value());
    const auto number = value ? value.Value().ReadI64() : Result<int64>::Failure(value.Error());
    if (!number) {
        return Result<bool>::Failure(number.Error());
    }

    if (number.Value() == FailingNumber) {
        return Result<bool>::Failure(ErrorCode::Cancelled);
    }

    char storage[24];
    FixedStringBuilder text{Span<char>(storage)};
    String stored(allocator);
    if (!text.TryAppendFormat("{}", number.Value()) || !stored.TryAssign(text.View()) ||
        !values.TryPushBack(Move(stored))) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<bool>::Success(true);
}

template <class Struct>
inline constexpr LevelRecordTagsHook NumberTagsHook{NumberTagKey, NoNumberValue,
                                                    NumberUnreadableKey, &ReadNumber<Struct>};

// NumberTagsHook<Struct>를 Struct에 등록한다.
template <class Struct>
Result<AssetTypeHookRegistration> RegisterNumberTags(AssetTypeHookTable& table) noexcept {
    return RegisterLevelRecordTags(table, GeneratedType<Struct>::Id(), NumberTagsHook<Struct>);
}

} // namespace rocks::record_tags_test
