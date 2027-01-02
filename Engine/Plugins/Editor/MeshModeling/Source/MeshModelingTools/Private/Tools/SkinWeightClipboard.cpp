#include "SkinWeightClipboard.h"

#include <Animation/BoneHierarchy.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Text/Json.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>

namespace rocks::editor {

namespace skin_weight_clipboard_file {

constexpr StringView Header = "ROCKS_VERTEX_WEIGHTS:";
constexpr StringView BoneKey = "BoneName";
constexpr StringView WeightKey = "Weight";

// 읽을 수 있는 항목이면 참이다.
bool ReadItem(const JsonValue& item, StringView& bone, double& weight) noexcept {
    const JsonValue name = item.Find(BoneKey);
    const JsonValue amount = item.Find(WeightKey);
    if (!name.IsValid() || !name.IsString() || !amount.IsValid()) {
        return false;
    }

    const auto number = amount.TryGetDouble();
    if (!number || !math::IsFinite(number.Value()) || number.Value() < 0.0) {
        return false;
    }

    bone = name.GetString();
    weight = number.Value();
    return true;
}

} // namespace skin_weight_clipboard_file

using namespace skin_weight_clipboard_file;

Result<void> WriteSkinWeights(Allocator& allocator, const EditedBoneWeights& weights,
                              const BoneHierarchy& bones, NamePool& names, String& text) noexcept {
    StringBuilder<1024> out(allocator);
    auto done = out.TryAppend(Header);
    JsonWriterOptions options;
    options.compact = true;
    JsonWriter writer(out, options);
    if (done) {
        done = writer.BeginArray();
    }

    for (const EditedBoneWeight& item : weights.Items()) {
        if (!done || item.weight <= 0.0f || item.bone >= bones.bones.Size()) {
            continue;
        }

        const auto name = names.Acquire(bones.bones[item.bone].name);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        // writer는 첫 오류를 기억하므로 Finish만 본다.
        (void)writer.BeginObject();
        (void)writer.Key(BoneKey);
        (void)writer.String(name.Value().View());
        (void)writer.Key(WeightKey);
        (void)writer.Float(item.weight);
        (void)writer.EndObject();
    }

    if (done) {
        (void)writer.EndArray();
        done = writer.Finish();
    }

    if (!done) {
        return done;
    }

    return text.TryAssign(out.View());
}

Result<SkinWeightPaste> ReadSkinWeights(Allocator& allocator, StringView text,
                                        const BoneHierarchy& bones,
                                        const NamePool& names) noexcept {
    using Read = Result<SkinWeightPaste>;
    SkinWeightPaste paste;
    if (!text.StartsWith(Header)) {
        return Read::Success(paste);
    }

    paste.state = SkinWeightPasteState::BadFormat;
    JsonDocument document(allocator);
    const JsonError parsed = document.Parse(
        StringView(text.Data() + Header.ByteCount(), text.ByteCount() - Header.ByteCount()));
    if (parsed.code == JsonErrorCode::OutOfMemory) {
        return Read::Failure(ErrorCode::OutOfMemory);
    }

    if (!parsed.Succeeded() || !document.Root().IsArray()) {
        return Read::Success(paste);
    }

    Array<EditedBoneWeight> items(allocator);
    double total = 0.0;
    for (usize index = 0; index < document.Root().Size(); ++index) {
        StringView boneName;
        double weight = 0.0;
        if (!ReadItem(document.Root().At(index), boneName, weight)) {
            return Read::Success(paste);
        }

        const auto name = names.TryFind(boneName);
        const int32 bone = name ? FindBoneIndex(bones, name.Value()) : NoParentBone;
        if (bone < 0) {
            ++paste.missingBones;
            continue;
        }

        // 같은 본이 또 나오면 뒤의 것이다.
        EditedBoneWeight* kept = nullptr;
        for (EditedBoneWeight& item : items) {
            if (item.bone == static_cast<uint32>(bone)) {
                kept = &item;
            }
        }

        if (kept != nullptr) {
            kept->weight = static_cast<float>(weight);
        } else if (auto added = items.TryPushBack(
                       {.bone = static_cast<uint32>(bone), .weight = static_cast<float>(weight)});
                   !added) {
            return Read::Failure(added.Error());
        }
    }

    for (const EditedBoneWeight& item : items) {
        total += item.weight;
    }

    if (!(total > 0.0) || !math::IsFinite(static_cast<float>(total))) {
        paste.state = SkinWeightPasteState::NothingUsable;
        return Read::Success(paste);
    }

    paste.state = SkinWeightPasteState::Ready;
    paste.weights = EditedBoneWeights::FromItems(items.View());
    return Read::Success(paste);
}

} // namespace rocks::editor
