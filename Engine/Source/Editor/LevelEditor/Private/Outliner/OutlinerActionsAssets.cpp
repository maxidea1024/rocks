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

// 값 순회에서 null이 아닌 AssetId·Soft 참조의 asset을 처음 본 차례로 모은다. 유효 플래그가
// EditorOnly인 필드 아래 값은 뺀다. 순회 문법(TextVisit.h)상 값은 늘 그 값을 다스리는 필드
// 이벤트 뒤에 오고 그 필드의 유효 플래그는 바깥 필드 플래그를 담으므로, 마지막 필드의 플래그로
// 판정한다.
class OutlinerAssetReferenceVisitor final : public reflection_text::ValueVisitor {
public:
    explicit OutlinerAssetReferenceVisitor(Array<AssetId>& out) noexcept : out_(out) {
    }

    Result<void> BeginStruct() noexcept override {
        return Result<void>::Success();
    }

    Result<void> EndStruct() noexcept override {
        return Result<void>::Success();
    }

    Result<void> Field(StringView name, const FieldSchema& field, uint32 flags) noexcept override {
        (void)name;
        (void)field;
        editorOnly_ = HasFlag(flags, FieldFlags::EditorOnly);
        return Result<void>::Success();
    }

    Result<void> Value(const FieldValue& value) noexcept override {
        return Collect(value.kind, value.guid);
    }

    Result<void> Absent() noexcept override {
        return Result<void>::Success();
    }

    Result<void> Bytes(Span<const uint8> bytes) noexcept override {
        (void)bytes;
        return Result<void>::Success();
    }

    Result<void> BeginArray(usize count) noexcept override {
        (void)count;
        return Result<void>::Success();
    }

    Result<void> EndArray() noexcept override {
        return Result<void>::Success();
    }

    Result<void> BeginSet(usize count) noexcept override {
        (void)count;
        return Result<void>::Success();
    }

    Result<void> EndSet() noexcept override {
        return Result<void>::Success();
    }

    Result<void> BeginMap(usize count) noexcept override {
        (void)count;
        return Result<void>::Success();
    }

    // Map 키도 AssetId일 수 있다(같은 규칙으로 모은다).
    Result<void> MapKey(const FieldValue& key) noexcept override {
        return Collect(key.kind, key.guid);
    }

    Result<void> EndMap() noexcept override {
        return Result<void>::Success();
    }

    Result<void> Instanced(TypeId type, StringView toolName) noexcept override {
        (void)type;
        (void)toolName;
        return Result<void>::Success();
    }

private:
    Result<void> Collect(ValueKind kind, const Guid& guid) noexcept {
        if (editorOnly_ || (kind != ValueKind::AssetId && kind != ValueKind::SoftObjectReference) ||
            guid == Guid{}) {
            return Result<void>::Success();
        }

        const AssetId asset{guid};
        return out_.Contains(asset) ? Result<void>::Success() : out_.TryPushBack(asset);
    }

    Array<AssetId>& out_;
    bool editorOnly_ = false;
};

// object의 값에서 참조 에셋을 out에 더한다. EditorOnly 타입 객체(편집기 표시용 Component)는
// 건너뛴다.
Result<void> OutlinerCollectObjectAssets(World& world, ObjectHandle object,
                                         Array<AssetId>& out) noexcept {
    auto lease = world.Objects().AcquireType(world.Access(), object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    if (HasFlag(lease.Value().Schema().flags, TypeFlags::EditorOnly)) {
        return Result<void>::Success();
    }

    OutlinerAssetReferenceVisitor visitor(out);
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

            collected = OutlinerCollectObjectAssets(world, object, out);
        }

        if (!collected) {
            out.Clear();
            return collected;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor
