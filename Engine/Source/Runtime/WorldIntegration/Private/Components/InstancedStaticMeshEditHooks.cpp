#include <Base/Compiler.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>

#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>

// 인스턴스 정적 메시 편집 hook이다(Docs/Design/EngineRuntime 43.2절 — 원소 편집 번호·동반 필드).
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

namespace {

// 경로 이름(Name 지정 — toolName)이 name인 스키마 필드 ID다(없으면 빈 Guid).
Guid InstancedStaticMeshFieldIdByName(Span<const FieldSchema> fields, StringView name) noexcept {
    Guid found{};
    for (const FieldSchema& schema : fields) {
        if (StringView(schema.toolName.Data(), schema.toolName.Size()) == name) {
            found = schema.id;
        }
    }

    return found;
}

struct InstancedStaticMeshFieldIds {
    Guid instances{};
    Guid floatCount{};
    Guid customData{};
};

const InstancedStaticMeshFieldIds& InstancedStaticMeshFields() noexcept {
    static const InstancedStaticMeshFieldIds ids{
        InstancedStaticMeshFieldIdByName(
            GeneratedType<InstancedStaticMeshComponent>::Schema().fields, "perInstanceSmData"),
        InstancedStaticMeshFieldIdByName(
            GeneratedType<InstancedStaticMeshComponent>::Schema().fields, "numCustomDataFloats"),
        InstancedStaticMeshFieldIdByName(
            GeneratedType<InstancedStaticMeshComponent>::Schema().fields,
            "perInstanceSmCustomData")};
    return ids;
}

} // namespace

Result<void> InstancedStaticMeshComponent::BeforeEdit(const EditChange& change) noexcept {
    // 맞는 항목에서만 둔다(한 객체에 항목마다 BeforeEdit가 먼저 다 온 뒤 쓰기 — 다른 항목이 지우지
    // 않게). 지우기는 AfterEdit가 맡는다.
    const Span<const PathStep> steps = change.path.steps;
    const bool container = steps.Size() == 1 && steps[0].selector == PathSelector::None &&
                           change.memberField == InstancedStaticMeshFields().instances;
    if (!container) {
        return Result<void>::Success();
    }

    // 새 원소·지운 원소의 번호다(CN-D16 개정 27 — 끝에 더하기는 번호 없이 끝, 복제는 원본 바로
    // 뒤).
    const uint32 count = static_cast<uint32>(perInstanceSmData_.Size());
    if (HasEditKind(change.kind, EditChangeKind::ElementRemoved)) {
        if (change.elementIndex != NoEditElement) {
            pendingElementKind_ = EditChangeKind::ElementRemoved;
            pendingElementIndex_ = change.elementIndex;
        }
    } else if (HasEditKind(change.kind, EditChangeKind::ElementDuplicated)) {
        if (change.elementIndex != NoEditElement) {
            pendingElementKind_ = EditChangeKind::ElementAdded;
            pendingElementIndex_ = change.elementIndex + 1;
        }
    } else if (HasEditKind(change.kind, EditChangeKind::ElementAdded)) {
        pendingElementKind_ = EditChangeKind::ElementAdded;
        pendingElementIndex_ = change.elementIndex == NoEditElement ? count : change.elementIndex;
    }

    return Result<void>::Success();
}

void InstancedStaticMeshComponent::AfterEdit(const EditChange& change) noexcept {
    StaticMeshComponent::AfterEdit(change);
    // 쓰지 않았거나 취소된 편집은 Apply가 둔 번호를 쓰지 않았다.
    pendingElementKind_ = EditChangeKind::General;
    pendingElementIndex_ = NoEditElement;
}

Result<void>
InstancedStaticMeshComponent::CollectEditCompanions(EditCompanions& out) const noexcept {
    if (auto collected = StaticMeshComponent::CollectEditCompanions(out); !collected) {
        return collected;
    }

    const InstancedStaticMeshFieldIds& ids = InstancedStaticMeshFields();
    const Guid member = out.Change().memberField;
    if (member != ids.instances && member != ids.floatCount) {
        return Result<void>::Success();
    }

    // Apply가 custom data도 바꾼다 — Transaction이 함께 기록해 undo가 둘을 같이 되돌린다.
    return out.Add(ids.customData);
}

#endif

} // namespace rocks
