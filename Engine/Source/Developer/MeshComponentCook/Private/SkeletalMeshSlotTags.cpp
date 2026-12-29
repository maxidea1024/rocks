// 슬롯 레이어의 색인 태그 hook이다(Docs/Design/AnimationComposition 13.17.5절).
#include <MeshComponentCook/SkeletalMeshSlotTags.h>

#include <AnimationTools/AnimationSlotTag.h>
#include <Core/Containers/Span.h>
#include <Core/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <LevelAssetsEditor/LevelRecordTags.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Serialization/Record.h>
#include <WorldIntegration/Components/AnimationSlotLayer.generated.h>
#include <WorldIntegration/Components/AnimationSlotLayer.h>

namespace rocks {

namespace skeletal_mesh_slot_tags {

Guid SlotField() noexcept {
    for (const FieldSchema& field : GeneratedType<AnimationSlotLayer>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "slot") {
            return field.id;
        }
    }

    return Guid{};
}

Result<bool> ReadSlot(Allocator& allocator, Span<const uint8> record,
                      Array<String>& values) noexcept {
    const auto header = ReadRecordHeader(record);
    if (!header) {
        return Result<bool>::Failure(header.Error());
    }

    // 버전은 가리지 않는다. 보관한 배치의 기록은 지금보다 옛것일 수 있다.
    const uint32 version = header.Value().schemaVersion;
    auto reader = RecordReader::Open(allocator, record, header.Value().schema, version, version);
    if (!reader) {
        return Result<bool>::Failure(reader.Error());
    }

    const auto field = reader.Value().Find(SlotField());
    if (!field) {
        return field.Error() == ErrorCode::NotFound ? Result<bool>::Success(false)
                                                    : Result<bool>::Failure(field.Error());
    }

    if (field.Value().wireType != static_cast<uint32>(WireType::String)) {
        return Result<bool>::Success(false);
    }

    auto value = reader.Value().OpenValue(field.Value());
    const auto text =
        value ? value.Value().ReadStringView() : Result<StringView>::Failure(value.Error());
    if (!text) {
        return Result<bool>::Failure(text.Error());
    }

    // 이름을 정하지 않은 레이어다.
    if (text.Value().IsEmpty()) {
        return Result<bool>::Success(true);
    }

    String slot(allocator);
    auto added = slot.TryAssign(text.Value());
    added = added ? values.TryPushBack(Move(slot)) : Move(added);
    return added ? Result<bool>::Success(true) : Result<bool>::Failure(added.Error());
}

constexpr LevelRecordTagsHook SlotTagsHook{AnimationSlotLayerTagKey, NoAnimationSlotTagValue,
                                           AnimationSlotUnreadableTagKey, &ReadSlot};

} // namespace skeletal_mesh_slot_tags

Result<void> RegisterSkeletalMeshSlotTags(AssetTypeHookTable& table,
                                          Array<AssetTypeHookRegistration>& tokens) noexcept {
    auto registered = RegisterLevelRecordTags(table, GeneratedType<AnimationSlotLayer>::Id(),
                                              skeletal_mesh_slot_tags::SlotTagsHook);
    return registered ? tokens.TryPushBack(Move(registered.Value()))
                      : Result<void>::Failure(registered.Error());
}

} // namespace rocks
