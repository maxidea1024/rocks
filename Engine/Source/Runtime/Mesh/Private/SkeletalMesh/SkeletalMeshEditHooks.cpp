#include <Base/Compiler.h>
#include <Mesh/SkeletalMesh/Clothing/ClothSharedConfig.generated.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>

#include <Core/Math/MathUtility.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>

// SkeletalMesh 편집 hook이다(Docs/Design/ClothSimulation 15.3절 CX9b — 공유 설정 퍼뜨리기).
namespace rocks {

#if ROCKS_WITH_EDITOR_DATA

namespace {

// 경로 단계 수: clothing[i]·sharedConfig·그 아래 멤버 단계다.
constexpr usize SkeletalMeshClothMemberSteps = 3;

// 구조 편집(원소 추가·삭제·복제·이동·비우기)의 kind 묶음이다.
constexpr EditChangeKind SkeletalMeshClothStructuralKinds =
    EditChangeKind::ElementAdded | EditChangeKind::ElementRemoved |
    EditChangeKind::ElementDuplicated | EditChangeKind::ElementMoved | EditChangeKind::Cleared;

// 이름이 name인 스키마 필드 ID다(없으면 빈 Guid).
Guid SkeletalMeshFieldIdByName(Span<const FieldSchema> fields, StringView name) noexcept {
    Guid found{};
    for (const FieldSchema& schema : fields) {
        if (StringView(schema.name.Data(), schema.name.Size()) == name) {
            found = schema.id;
        }
    }

    return found;
}

struct SkeletalMeshClothFieldIds {
    Guid clothing{};
    Guid sharedConfig{};
    Guid iterationCount{};
    Guid maxIterationCount{};
};

const SkeletalMeshClothFieldIds& SkeletalMeshClothFields() noexcept {
    static const SkeletalMeshClothFieldIds ids{
        SkeletalMeshFieldIdByName(GeneratedType<SkeletalMesh>::Schema().fields, "clothing"),
        SkeletalMeshFieldIdByName(GeneratedType<ClothingData>::Schema().fields, "sharedConfig"),
        SkeletalMeshFieldIdByName(GeneratedType<ClothSharedConfig>::Schema().fields,
                                  "iterationCount"),
        SkeletalMeshFieldIdByName(GeneratedType<ClothSharedConfig>::Schema().fields,
                                  "maxIterationCount")};
    return ids;
}

// 멤버 하나를 고른다: 후보 순서(first, 그다음 0번부터)로 기준값과 다른 첫 천의 값, 없으면
// 기준값이다.
template <class T>
void SkeletalMeshPickSharedMember(const StructRefArray<ClothingData>& clothing, usize first,
                                  const ClothSharedConfig& baseline, T ClothSharedConfig::* member,
                                  ClothSharedConfig& out) noexcept {
    out.*member = baseline.*member;
    bool found = false;
    if (first < clothing.Size() && clothing[first].sharedConfig.*member != baseline.*member) {
        out.*member = clothing[first].sharedConfig.*member;
        found = true;
    }

    for (usize index = 0; index < clothing.Size() && !found; ++index) {
        if (clothing[index].sharedConfig.*member != baseline.*member) {
            out.*member = clothing[index].sharedConfig.*member;
            found = true;
        }
    }
}

} // namespace

Result<void> SkeletalMesh::BeforeEdit(const EditChange& change) noexcept {
    // 편집의 첫 항목에서만 둔다(Interactive는 Begin에서 한 번 — 드래그 동안 시작 값이다).
    if (change.pathIndex == 0) {
        hasEditSharedBaseline_ = !clothing.IsEmpty();
        if (hasEditSharedBaseline_) {
            editSharedBaseline_ = clothing[0].sharedConfig;
        }
    }

    return Result<void>::Success();
}

void SkeletalMesh::AfterEdit(const EditChange& change) noexcept {
    // 취소는 이미 시작 값으로 되돌아왔고(다른 천도), 쓰지 않은 편집은 값이 그대로다(15.3절).
    const bool written = change.write != EditWriteState::NotWritten && !change.cancelled;
    const SkeletalMeshClothFieldIds& ids = SkeletalMeshClothFields();
    const Span<const PathStep> steps = change.path.steps;
    if (!written || clothing.Size() < 2 || steps.IsEmpty() || steps[0].fieldId != ids.clothing) {
        return;
    }

    const ClothSharedConfig baseline =
        hasEditSharedBaseline_ ? editSharedBaseline_ : clothing[0].sharedConfig;
    ClothSharedConfig shared = baseline;
    const bool structural = steps.Size() == 1 && steps[0].selector == PathSelector::None &&
                            HasEditKind(change.kind, SkeletalMeshClothStructuralKinds);
    if (!structural) {
        // 값 편집: 멤버마다 공통값과 다른 천의 값을 고른다(경로의 천 먼저).
        const usize first =
            steps[0].selector == PathSelector::Index ? steps[0].index : clothing.Size();
        SkeletalMeshPickSharedMember(clothing, first, baseline, &ClothSharedConfig::iterationCount,
                                     shared);
        SkeletalMeshPickSharedMember(clothing, first, baseline,
                                     &ClothSharedConfig::maxIterationCount, shared);
        SkeletalMeshPickSharedMember(clothing, first, baseline,
                                     &ClothSharedConfig::subdivisionCount, shared);
        SkeletalMeshPickSharedMember(clothing, first, baseline,
                                     &ClothSharedConfig::useLocalSpaceSimulation, shared);
        SkeletalMeshPickSharedMember(clothing, first, baseline,
                                     &ClothSharedConfig::useXpbdConstraints, shared);

        // 반복 수 연동이다(UE UChaosClothSharedSimConfig::PostEditChangeChainProperty).
        const bool member = steps.Size() == SkeletalMeshClothMemberSteps &&
                            steps[0].selector == PathSelector::Index &&
                            steps[1].fieldId == ids.sharedConfig;
        if (member && steps[2].fieldId == ids.maxIterationCount) {
            shared.iterationCount = math::Min(shared.iterationCount, shared.maxIterationCount);
        } else if (member && steps[2].fieldId == ids.iterationCount) {
            shared.maxIterationCount = math::Max(shared.maxIterationCount, shared.iterationCount);
        }
    }

    for (usize index = 0; index < clothing.Size(); ++index) {
        clothing[index].sharedConfig = shared;
    }
}

#endif

} // namespace rocks
