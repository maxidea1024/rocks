#include "OutlinerActions.h"

#include <Core/Containers/Array.h>
#include <Meta/TypeSchema.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <ReflectionText/TextVisit.h>
#include <World/Actor.generated.h>

// Outliner Asset Options의 참조 에셋 모으기다(Docs/Design/RocksStrata/36-PlacementAndMenus.ko.md
// 36.3절 20 — UE GetReferencedAssetsForEditorSelection).

namespace rocks::editor {

namespace {

// 경로의 필드 한 단계다: 그 필드가 EditorOnly(유효 플래그)인지, 그 필드 값 안에서 열린
// 묶음(struct·배열·집합·사전) 수다. 묶음이 모두 닫히거나 단일 값이 끝나면 단계를 내린다(에셋
// bundle 태그 수집 BundleFrame과 같은 규칙).
struct OutlinerAssetReferenceFrame {
    bool editorOnly = false;
    uint32 open = 0;
};

// 값 순회에서 null이 아닌 AssetId·Soft 참조의 asset을 처음 본 차례로 모은다. 경로의 어느 필드든
// EditorOnly면 그 아래 값(Map 키 포함)은 뺀다.
class OutlinerAssetReferenceVisitor final : public reflection_text::ValueVisitor {
public:
    OutlinerAssetReferenceVisitor(Allocator& allocator, Array<AssetId>& out) noexcept
        : out_(out), frames_(allocator) {
    }

    Result<void> BeginStruct() noexcept override {
        Open();
        return Result<void>::Success();
    }

    Result<void> EndStruct() noexcept override {
        Close();
        return Result<void>::Success();
    }

    Result<void> Field(StringView name, const FieldSchema& field, uint32 flags) noexcept override {
        (void)name;
        (void)field;
        return frames_.TryPushBack(
            OutlinerAssetReferenceFrame{HasFlag(flags, FieldFlags::EditorOnly), 0});
    }

    Result<void> Value(const FieldValue& value) noexcept override {
        Result<void> collected = Collect(value.kind, value.guid);
        Complete();
        return collected;
    }

    Result<void> Absent() noexcept override {
        Complete();
        return Result<void>::Success();
    }

    Result<void> Bytes(Span<const uint8> bytes) noexcept override {
        (void)bytes;
        Complete();
        return Result<void>::Success();
    }

    Result<void> BeginArray(usize count) noexcept override {
        (void)count;
        Open();
        return Result<void>::Success();
    }

    Result<void> EndArray() noexcept override {
        Close();
        return Result<void>::Success();
    }

    Result<void> BeginSet(usize count) noexcept override {
        (void)count;
        Open();
        return Result<void>::Success();
    }

    Result<void> EndSet() noexcept override {
        Close();
        return Result<void>::Success();
    }

    Result<void> BeginMap(usize count) noexcept override {
        (void)count;
        Open();
        return Result<void>::Success();
    }

    // Map 키도 AssetId일 수 있다(같은 규칙으로 모은다). 키 뒤에 그 항목의 값이 오므로 단계를
    // 내리지 않는다.
    Result<void> MapKey(const FieldValue& key) noexcept override {
        return Collect(key.kind, key.guid);
    }

    Result<void> EndMap() noexcept override {
        Close();
        return Result<void>::Success();
    }

    // 내용 struct가 뒤따른다(BeginStruct가 단계를 연다).
    Result<void> Instanced(TypeId type, StringView toolName) noexcept override {
        (void)type;
        (void)toolName;
        return Result<void>::Success();
    }

private:
    // 대상 뿌리 struct(단계 없음)는 세지 않는다.
    void Open() noexcept {
        if (!frames_.IsEmpty()) {
            ++frames_[frames_.Size() - 1].open;
        }
    }

    void Close() noexcept {
        if (!frames_.IsEmpty() && --frames_[frames_.Size() - 1].open == 0) {
            (void)frames_.TryPopBack();
        }
    }

    // 단일 값이 끝났다 — 그 값이 필드 값 자체(열린 묶음 없음)면 단계를 내린다.
    void Complete() noexcept {
        if (!frames_.IsEmpty() && frames_[frames_.Size() - 1].open == 0) {
            (void)frames_.TryPopBack();
        }
    }

    Result<void> Collect(ValueKind kind, const Guid& guid) noexcept {
        if ((kind != ValueKind::AssetId && kind != ValueKind::SoftObjectReference) ||
            guid == Guid{}) {
            return Result<void>::Success();
        }

        for (const OutlinerAssetReferenceFrame& frame : frames_) {
            if (frame.editorOnly) {
                return Result<void>::Success();
            }
        }

        const AssetId asset{guid};
        return out_.Contains(asset) ? Result<void>::Success() : out_.TryPushBack(asset);
    }

    Array<AssetId>& out_;
    Array<OutlinerAssetReferenceFrame> frames_;
};

// object의 값에서 참조 에셋을 out에 더한다. EditorOnly 타입 객체(편집기 표시용 Component)는
// 건너뛴다.
Result<void> OutlinerCollectObjectAssets(Allocator& allocator, World& world, ObjectHandle object,
                                         Array<AssetId>& out) noexcept {
    auto lease = world.Objects().AcquireType(world.Access(), object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    if (HasFlag(lease.Value().Schema().flags, TypeFlags::EditorOnly)) {
        return Result<void>::Success();
    }

    OutlinerAssetReferenceVisitor visitor(allocator, out);
    reflection_text::TextCodecOptions options;
    // 저장되는 값만 본다(Report는 Transient만 뺀다 — EditorOnly는 방문자가 거른다). 텍스트 꼴이
    // 없는 필드(접근기 없는 Opaque)는 에셋 참조를 담지 않아 건너뛴다(에셋 bundle 태그 수집과 같다).
    options.use = reflection_text::TextUse::Report;
    options.skipFieldsWithoutText = true;
    const auto target =
        reflection_text::AssignmentTarget::Live(world.Objects(), world.Access(), object);
    return reflection_text::VisitValues(target, visitor, options);
}

} // namespace

Result<void> OutlinerActions::ReferencedAssets(Allocator& allocator, World& world,
                                               ObjectHandle level,
                                               Span<const ObjectHandle> selected,
                                               Array<AssetId>& out) noexcept {
    out.Clear();
    Array<ObjectHandle> objects(allocator);
    Result<void> collected = Result<void>::Success();
    for (const ObjectHandle actor : selected) {
        if (!IsLevelActor(world, level, actor)) {
            continue;
        }

        // 루트 → 나머지 Component → Actor 자신 차례다. 빌림 안에서는 handle만 복사한다.
        objects.Clear();
        auto read = world.With<Actor>(actor, [&](Actor& value) noexcept {
            const ObjectHandle root = value.RootComponent();
            if (!root.IsNull()) {
                collected = objects.TryPushBack(root);
            }

            for (const ObjectHandle component : value.Components()) {
                if (collected && component != root) {
                    collected = objects.TryPushBack(component);
                }
            }

            if (collected) {
                collected = objects.TryPushBack(actor);
            }
        });
        if (!read) {
            out.Clear();
            return read;
        }

        for (const ObjectHandle object : objects) {
            if (!collected) {
                break;
            }

            collected = OutlinerCollectObjectAssets(allocator, world, object, out);
        }

        if (!collected) {
            out.Clear();
            return collected;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
