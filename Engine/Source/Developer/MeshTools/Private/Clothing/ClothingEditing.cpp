#include <MeshTools/Clothing/ClothingEditing.h>

#include <Animation/AnimationDiagnostic.h>
#include <Animation/BoneHierarchy.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <MeshSource/MeshSource.h>
#include <MeshTools/Clothing/ClothBoneCook.h>
#include <MeshTools/Clothing/ClothSectionExtract.h>
#include <MeshTools/Clothing/ClothMaskRemap.h>
#include <MeshTools/Clothing/ClothWeightMapPush.h>
#include <MeshTools/SkinnedMeshBuilder.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>

#include "../MeshCookCommon.h"
#include "../SkeletalMeshLodBuild.h"
#include "ClothingEditorCopy.h"

namespace rocks {
// 유니티 빌드에서 다른 파일의 도우미와 겹치지 않게 파일 전용 namespace에 둔다.
namespace clothing_editing {

// 이름 겹침 검사에서 뺄 천이 없음을 나타낸다.
constexpr usize NoCloth = MaxSize;
// 새 마스크 이름이다(UE FPointWeightMap 기본 — AddNewMask).
constexpr StringView NewMaskName("New Mask");
// 이름 뒤 "_N" 접미사의 최대 byte 수다('_' + uint32 십진 10자리).
constexpr usize NameSuffixBytes = 11;

// 실패 진단을 채운다(code InvalidSetting·error InvalidArgument).
ErrorCode Reject(MeshDiagnostic* failure, MeshIssue issue, uint32 index) noexcept {
    if (failure != nullptr) {
        *failure = MeshDiagnostic{};
        failure->code = AssetDiagnosticCode::InvalidSetting;
        failure->error = ErrorCode::InvalidArgument;
        failure->issue = issue;
        failure->index = index;
    }

    return ErrorCode::InvalidArgument;
}

// 할당·Registry·Name pool 실패 진단을 채운다(code None·issue None).
ErrorCode FailWith(MeshDiagnostic* failure, ErrorCode error) noexcept {
    if (failure != nullptr) {
        *failure = MeshDiagnostic{};
        failure->error = error;
    }

    return error;
}

bool HasRegistry(const ClothEditContext& context) noexcept {
    return context.registry != nullptr && context.access != nullptr;
}

bool HasSource(const ClothEditContext& context) noexcept {
    return HasRegistry(context) && context.package != nullptr && context.names != nullptr;
}

bool IsSectionBound(const SkeletalMeshSourceLod& lod, uint32 section) noexcept {
    for (const SkeletalMeshClothBinding& binding : lod.clothBindings) {
        if (binding.section == section) {
            return true;
        }
    }

    return false;
}

// UE INVALID_OBJECTNAME_CHARACTERS다.
bool IsInvalidNameByte(char value) noexcept {
    switch (value) {
    case '"':
    case '\'':
    case ' ':
    case ',':
    case '/':
    case '.':
    case ':':
    case '|':
    case '&':
    case '!':
    case '~':
    case '\n':
    case '\r':
    case '\t':
    case '@':
    case '#':
    case '(':
    case ')':
    case '{':
    case '}':
    case '[':
    case ']':
    case '=':
    case ';':
    case '^':
    case '%':
    case '$':
    case '`':
        return true;
    default:
        return false;
    }
}

bool IsClothNameTaken(const SkeletalMesh& mesh, Name name, usize self) noexcept {
    for (usize index = 0; index < mesh.clothing.Size(); ++index) {
        if (index != self && mesh.clothing[index].name == name) {
            return true;
        }
    }

    return false;
}

// 천 이름 규칙(MeshEditor 5.4절 8)이다: 잘못된 글자를 '_'로 바꾸고, 비거나 None이면 실패, 다른 천과
// 겹치면 가장 작은 빈 "_N"을 붙인다. self번 천은 겹침에서 뺀다.
Result<Name> MakeClothName(const SkeletalMesh& mesh, NamePool& names, StringView requested,
                           usize self, Allocator& allocator, MeshDiagnostic* failure) noexcept {
    Array<char> text(allocator);
    if (auto reserved = text.TryReserve(requested.ByteCount() + NameSuffixBytes); !reserved) {
        return Result<Name>::Failure(FailWith(failure, reserved.Error()));
    }

    for (usize index = 0; index < requested.ByteCount(); ++index) {
        const char value = requested.Data()[index];
        (void)text.TryPushBack(IsInvalidNameByte(value) ? '_' : value);
    }

    if (text.IsEmpty()) {
        return Result<Name>::Failure(Reject(failure, MeshIssue::ClothEditName, MeshNoIndex));
    }

    const usize baseBytes = text.Size();
    for (uint32 suffix = 0;; ++suffix) {
        (void)text.TryResize(baseBytes);
        if (suffix > 0) {
            char digits[10];
            usize digitCount = 0;
            for (uint32 rest = suffix; rest > 0; rest /= 10) {
                digits[digitCount++] = static_cast<char>('0' + rest % 10);
            }

            (void)text.TryPushBack('_');
            while (digitCount > 0) {
                (void)text.TryPushBack(digits[--digitCount]);
            }
        }

        auto name = names.TryIntern(StringView(text.Data(), text.Size()));
        if (!name) {
            return Result<Name>::Failure(FailWith(failure, name.Error()));
        }

        if (name.Value().IsNone()) {
            return Result<Name>::Failure(Reject(failure, MeshIssue::ClothEditName, MeshNoIndex));
        }

        // 겹치는 이름은 서로 다른 천의 것이라 천 수 + 1번 안에 빈 이름을 찾는다.
        if (!IsClothNameTaken(mesh, name.Value(), self)) {
            return name;
        }
    }
}

// mesh의 lod를 쿠킹과 같은 방법으로 만든다(6.8.3절 7 — 앞 LOD를 줄이는 LOD면 그 앞 LOD부터 만든다).
// 천은 정밀도를 잃지 않게 늘 16비트 가중치를 읽는다.
Result<void> BuildClothLod(const SkeletalMesh& mesh, const SkeletalMeshBakePoses* bakePoses,
                           uint32 lod, const MeshSource& source, Span<const StringView> slots,
                           SkinnedMeshBuildResult& out, MeshDiagnostic* failure) noexcept {
    Allocator& allocator = out.influences.GetAllocator();
    mesh_cook::SkeletalLodPlan plan(allocator);
    if (auto read = mesh_cook::ReadSkeletalLodPlan(mesh, lod, plan); !read) {
        return Result<void>::Failure(FailWith(failure, read.Error()));
    }

    if (SkeletalMeshLodBakesPose(mesh, lod)) {
        if (bakePoses == nullptr || lod >= bakePoses->lods.Size() || !bakePoses->lods[lod].read) {
            return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditBakePose, lod));
        }

        if (auto copied = plan.bakePose.TryAppend(bakePoses->PoseOf(lod)); !copied) {
            return Result<void>::Failure(FailWith(failure, copied.Error()));
        }
    }

    plan.choice.settings.useHighPrecisionSkinWeights = true;
    SkinnedMeshBuildResult base(allocator);
    if (plan.choice.reduceFrom != MeshNoIndex) {
        // 기준은 앞 LOD라 끝난다.
        if (auto built = BuildClothLod(mesh, bakePoses, plan.choice.reduceFrom, source, slots, base,
                                       failure);
            !built) {
            return built;
        }
    }

    Array<MeshBuildSectionInfo> sections(allocator);
    Array<MeshSectionInfo> pack(allocator);
    if (auto chosen =
            mesh_cook::ChooseSections(mesh.sectionInfo.View(), plan.choice.sectionLod,
                                      plan.choice.data->polygonGroupCount, sections, pack);
        !chosen) {
        return Result<void>::Failure(FailWith(failure, chosen.Error()));
    }

    mesh_cook::SkeletalLodBuildArgs args;
    args.plan = &plan;
    args.bones = &mesh.bones;
    args.source = &source;
    args.base = &base;
    args.slotNames = slots;
    args.sectionInfo = sections.View();
    args.scratch = &allocator;
    return mesh_cook::BuildSkeletalLod(args, out, failure);
}

// lod번 원본 LOD를 쿠킹과 같은 입력 고르기·고정밀 영향으로 빌드해 section번 섹션을 out으로 뽑는다
// (MeshEditor 5.2절·5.4절). usedBoneNames에 이어 붙인다.
Result<void> BuildClothSection(const SkeletalMesh& mesh, const ClothEditContext& context,
                               uint32 lod, uint32 section, Array<Name>& usedBoneNames,
                               ClothSimMesh& out, MeshDiagnostic* failure) noexcept {
    if (lod >= mesh.sourceLods.Size()) {
        return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditSection, section));
    }

    const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, lod);
    if (!choice.hasInput || section >= choice.data->polygonGroupCount) {
        return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditSection, section));
    }

    Allocator& allocator = out.positions.GetAllocator();
    MeshSource source(allocator);
    if (auto loaded = source.Load(*choice.data, *context.package, *context.names, failure);
        !loaded) {
        return loaded;
    }

    Array<NameLease> slotLeases(allocator);
    Array<StringView> slots(allocator);
    if (auto acquired =
            mesh_cook::AcquireSlotNames(*context.names, mesh.materialSlots, slotLeases, slots);
        !acquired) {
        return Result<void>::Failure(FailWith(failure, acquired.Error()));
    }

    SkinnedMeshBuildResult built(allocator);
    if (auto done =
            BuildClothLod(mesh, context.bakePoses, lod, source, slots.View(), built, failure);
        !done) {
        return done;
    }

    return ExtractClothSection(built, section, mesh.bones, usedBoneNames, out, failure);
}

// 새 천 LOD의 칠한 map과 그 push 결과다(MeshEditor 5.4절 9): {None, MaxDistance, 켬, 0} 하나.
Result<void> SetupNewLodMasks(ClothingLod& lod, MeshDiagnostic* failure) noexcept {
    const usize vertexCount = lod.simMesh.positions.Size();
    ClothWeightMap map(lod.weightMaps.GetAllocator());
    map.target = ClothWeightTarget::MaxDistance;
    map.enabled = true;
    if (auto resized = map.values.TryResize(vertexCount); !resized) {
        return Result<void>::Failure(FailWith(failure, resized.Error()));
    }

    lod.weightMaps.Clear();
    if (auto pushed = lod.weightMaps.TryPushBack(Move(map)); !pushed) {
        return Result<void>::Failure(FailWith(failure, pushed.Error()));
    }

    if (auto pushed = PushClothWeightMaps(lod.weightMaps.View(), static_cast<uint32>(vertexCount),
                                          lod.simMesh.weightMaps);
        !pushed) {
        return Result<void>::Failure(FailWith(failure, pushed.Error()));
    }

    lod.simMesh.fixedVertexCount = CountClothFixedVertices(lod.simMesh.weightMaps.View());
    return Result<void>::Success();
}

// 섹션 disabled 켜기 계획이다(MeshEditor 5.6절 3 — 고치기 전에 용량을 잡는다).
struct SectionDisablePlan {
    bool apply = false;
};

Result<void> PrepareSectionDisable(SkeletalMesh& mesh, uint32 lod, bool removeFromMesh,
                                   SectionDisablePlan& plan, MeshDiagnostic* failure) noexcept {
    if (!removeFromMesh) {
        return Result<void>::Success();
    }

    plan.apply = true;
    // 항목을 넣을 수 있는 용량이다(CommitSectionDisable이 실패하지 않는다). 섹션 값을 이어받던
    // LOD는 섹션을 모두 적는다.
    const MeshSourceData* const data = SectionSourceOf(mesh, lod);
    const usize groups = data != nullptr ? data->polygonGroupCount : 0;
    if (auto reserved = mesh.sectionInfo.TryReserve(mesh.sectionInfo.Size() + groups + 1);
        !reserved) {
        return Result<void>::Failure(FailWith(failure, reserved.Error()));
    }

    return Result<void>::Success();
}

void CommitSectionDisable(SkeletalMesh& mesh, uint32 lod, uint32 section,
                          const SectionDisablePlan& plan) noexcept {
    if (!plan.apply) {
        return;
    }

    // 항목이 없으면 유효 정보(LOD 0 항목 사본 — disabled 거짓, 또는 슬롯 대응 -1)로 넣는다
    // (MeshEditor 8.5절 SetSkeletalMeshSectionInfo).
    MeshSectionInfo info = SkeletalMeshSectionInfoForEdit(mesh, lod, section);
    info.disabled = true;
    // 용량을 PrepareSectionDisable에서 잡았다.
    (void)SetSkeletalMeshSectionInfo(mesh, lod, section, info);
}

bool IsOverBudget(int32 budget, usize vertexCount) noexcept {
    return budget > 0 && vertexCount > static_cast<usize>(budget);
}

Result<void> PrepareBudgetWarning(const ClothEditContext& context, int32 budget, usize vertexCount,
                                  MeshDiagnostic* failure) noexcept {
    if (context.warnings == nullptr || !IsOverBudget(budget, vertexCount)) {
        return Result<void>::Success();
    }

    if (auto reserved = context.warnings->TryReserve(context.warnings->Size() + 1); !reserved) {
        return Result<void>::Failure(FailWith(failure, reserved.Error()));
    }

    return Result<void>::Success();
}

void CommitBudgetWarning(const ClothEditContext& context, int32 budget,
                         usize vertexCount) noexcept {
    if (context.warnings == nullptr || !IsOverBudget(budget, vertexCount)) {
        return;
    }

    MeshDiagnostic warning;
    warning.issue = MeshIssue::ClothLodVertexBudget;
    warning.index = static_cast<uint32>(vertexCount);
    warning.count = static_cast<uint64>(budget);
    // 용량을 PrepareBudgetWarning에서 잡았다.
    (void)context.warnings->TryPushBack(warning);
}

// 고른 클립의 스켈레톤이 메시와 달라 굽지 못한 LOD마다 visit(번호)를 부른다. lod와 그것이 줄이는 앞
// LOD들을 본다.
template <class Fn>
void ForEachUnbakedLod(const SkeletalMesh& mesh, const ClothEditContext& context, uint32 lod,
                       Fn&& visit) noexcept {
    for (; lod != MeshNoIndex; lod = ChooseSkeletalLodBuild(mesh, lod).reduceFrom) {
        if (SkeletalMeshLodBakesPose(mesh, lod) && context.bakePoses->lods[lod].mismatched) {
            visit(lod);
        }
    }
}

// 섹션을 지은 뒤에 부른다(굽는 LOD의 pose가 있음을 BuildClothLod가 보았다).
Result<void> PrepareBakeWarning(const SkeletalMesh& mesh, const ClothEditContext& context,
                                uint32 lod, MeshDiagnostic* failure) noexcept {
    if (context.warnings == nullptr) {
        return Result<void>::Success();
    }

    // 예산 경고 하나의 자리를 함께 둔다.
    usize count = context.warnings->Size() + 1;
    ForEachUnbakedLod(mesh, context, lod, [&count](uint32) noexcept { ++count; });
    if (auto reserved = context.warnings->TryReserve(count); !reserved) {
        return Result<void>::Failure(FailWith(failure, reserved.Error()));
    }

    return Result<void>::Success();
}

void CommitBakeWarning(const SkeletalMesh& mesh, const ClothEditContext& context,
                       uint32 lod) noexcept {
    if (context.warnings == nullptr) {
        return;
    }

    ForEachUnbakedLod(mesh, context, lod, [&context](uint32 unbaked) noexcept {
        MeshDiagnostic warning;
        warning.code = AssetDiagnosticCode::SkeletonMismatch;
        warning.issue = MeshIssue::ClothEditBakePose;
        warning.index = unbaked;
        // 용량을 PrepareBakeWarning에서 잡았다.
        (void)context.warnings->TryPushBack(warning);
    });
}

void ClearTransitions(ClothingData& cloth) noexcept {
    for (ClothingLod& lod : cloth.lods) {
        lod.transitionUpSkinData.Clear();
        lod.transitionDownSkinData.Clear();
    }
}

// 천 LOD를 찾는다(번호 밖이면 ClothEditTarget — index = 걸린 번호).
Result<ClothingLod*> FindClothLod(SkeletalMesh& mesh, uint32 dataIndex, uint32 clothLod,
                                  MeshDiagnostic* failure) noexcept {
    if (dataIndex >= mesh.clothing.Size()) {
        return Result<ClothingLod*>::Failure(
            Reject(failure, MeshIssue::ClothEditTarget, dataIndex));
    }

    ClothingData& cloth = mesh.clothing[dataIndex];
    if (clothLod >= cloth.lods.Size()) {
        return Result<ClothingLod*>::Failure(Reject(failure, MeshIssue::ClothEditTarget, clothLod));
    }

    return Result<ClothingLod*>::Success(&cloth.lods[clothLod]);
}

Result<ClothWeightMap*> FindClothMask(SkeletalMesh& mesh, uint32 dataIndex, uint32 clothLod,
                                      uint32 mask, ClothingLod*& lod,
                                      MeshDiagnostic* failure) noexcept {
    auto found = FindClothLod(mesh, dataIndex, clothLod, failure);
    if (!found) {
        return Result<ClothWeightMap*>::Failure(found.Error());
    }

    lod = found.Value();
    if (mask >= lod->weightMaps.Size()) {
        return Result<ClothWeightMap*>::Failure(Reject(failure, MeshIssue::ClothEditTarget, mask));
    }

    return Result<ClothWeightMap*>::Success(&lod->weightMaps[mask]);
}

// 마스크의 대상·켬 상태다(push 실패 때 되돌린다).
struct MaskState {
    ClothWeightTarget target = ClothWeightTarget::None;
    bool enabled = false;
};

Result<void> TakeMaskStates(const ClothingLod& lod, Array<MaskState>& out,
                            MeshDiagnostic* failure) noexcept {
    if (auto reserved = out.TryReserve(lod.weightMaps.Size()); !reserved) {
        return Result<void>::Failure(FailWith(failure, reserved.Error()));
    }

    for (const ClothWeightMap& map : lod.weightMaps) {
        (void)out.TryPushBack(MaskState{map.target, map.enabled});
    }

    return Result<void>::Success();
}

// 칠한 map을 시뮬레이션 메시 map과 고정 정점 수로 다시 맞춘다(UE ApplyParameterMasks). 실패하면
// 시뮬레이션 메시는 그대로다.
Result<void> RepushMasks(ClothingLod& lod, MeshDiagnostic* failure) noexcept {
    Array<ClothTargetWeights> pushed(lod.simMesh.weightMaps.GetAllocator());
    if (auto done = PushClothWeightMaps(lod.weightMaps.View(),
                                        static_cast<uint32>(lod.simMesh.positions.Size()), pushed);
        !done) {
        return Result<void>::Failure(FailWith(failure, done.Error()));
    }

    lod.simMesh.weightMaps = Move(pushed);
    lod.simMesh.fixedVertexCount = CountClothFixedVertices(lod.simMesh.weightMaps.View());
    return Result<void>::Success();
}

// sourceMasks를 sourceMesh에서 target으로 옮겨 out과 pushed(시뮬레이션 map)에 쓴다(MeshEditor
// 15.2절). sourceLod는 진단의 번호다.
Result<void> RemapMasks(const ClothSimMesh& sourceMesh, Span<const ClothWeightMap> sourceMasks,
                        uint32 sourceLod, const ClothSimMesh& target, Array<ClothWeightMap>& out,
                        Array<ClothTargetWeights>& pushed, MeshDiagnostic* failure) noexcept {
    const auto fail = [failure, sourceLod](ErrorCode error) noexcept {
        return Result<void>::Failure(error == ErrorCode::InvalidArgument
                                         ? Reject(failure, MeshIssue::ClothEditRemap, sourceLod)
                                         : FailWith(failure, error));
    };
    Allocator& allocator = out.GetAllocator();
    Array<ClothMaskAnchor> anchors(allocator);
    if (auto found = FindClothMaskAnchors(target, sourceMesh, anchors); !found) {
        return fail(found.Error());
    }

    out.Clear();
    for (const ClothWeightMap& source : sourceMasks) {
        ClothWeightMap map(allocator);
        map.name = source.name;
        map.target = source.target;
        map.enabled = source.enabled;
        if (source.values.Size() != sourceMesh.positions.Size()) {
            return fail(ErrorCode::InvalidArgument);
        }

        if (auto moved = RemapClothMaskValues(anchors.View(), source.values.View(), map.values);
            !moved) {
            return fail(moved.Error());
        }

        if (auto added = out.TryPushBack(Move(map)); !added) {
            return fail(added.Error());
        }
    }

    auto done =
        PushClothWeightMaps(out.View(), static_cast<uint32>(target.positions.Size()), pushed);
    return done ? Result<void>::Success() : fail(done.Error());
}

// 마스크 값을 values로 바꾸고 다시 맞춘다. 실패하면 앞선 값이 남는다.
Result<void> ReplaceMaskValues(ClothingLod& lod, ClothWeightMap& map, Span<const float> values,
                               MeshDiagnostic* failure) noexcept {
    Array<float> copied(map.values.GetAllocator());
    if (auto appended = copied.TryAppend(values); !appended) {
        return Result<void>::Failure(FailWith(failure, appended.Error()));
    }

    Array<float> previous = Move(map.values);
    map.values = Move(copied);
    if (auto done = RepushMasks(lod, failure); !done) {
        map.values = Move(previous);
        return done;
    }

    return Result<void>::Success();
}

bool SameMaskValues(Span<const float> left, Span<const float> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

uint8 ChannelOf(const Color& color, ClothColorChannel channel) noexcept {
    switch (channel) {
    case ClothColorChannel::Red:
        return color.r;
    case ClothColorChannel::Green:
        return color.g;
    case ClothColorChannel::Blue:
        return color.b;
    case ClothColorChannel::Alpha:
        return color.a;
    }

    return 0;
}

// 다시 맞추고, 실패하면 마스크 상태를 before로 되돌린다.
Result<void> RepushOrRestore(ClothingLod& lod, Span<const MaskState> before,
                             MeshDiagnostic* failure) noexcept {
    if (auto done = RepushMasks(lod, failure); !done) {
        for (usize index = 0; index < before.Size(); ++index) {
            lod.weightMaps[index].target = before[index].target;
            lod.weightMaps[index].enabled = before[index].enabled;
        }

        return done;
    }

    return Result<void>::Success();
}

void RemoveClothBindings(SkeletalMesh& mesh, uint32 dataIndex, bool anyLod,
                         uint32 clothLod) noexcept {
    for (SkeletalMeshSourceLod& lod : mesh.sourceLods) {
        Array<SkeletalMeshClothBinding>& bindings = lod.clothBindings;
        for (usize index = bindings.Size(); index > 0; --index) {
            const SkeletalMeshClothBinding& binding = bindings[index - 1];
            if (binding.dataIndex == dataIndex && (anyLod || binding.clothLod == clothLod)) {
                (void)bindings.TryRemoveAt(index - 1);
            }
        }
    }
}

// source를 clothing의 index번 새 원소에 복사하고 mesh에 맞춘다(MeshEditor 15.4절 1). missing은
// mesh에 없는 본의 수다. 실패하면 원소는 일부만 찬 상태다(호출자가 지운다).
Result<void> FillCopiedCloth(SkeletalMesh& mesh, const ClothEditContext& context,
                             const ClothingData& source, usize index, uint32& missing,
                             MeshDiagnostic* failure) noexcept {
    ClothingData& cloth = mesh.clothing[index];
    const auto fail = [failure](ErrorCode error) noexcept {
        return Result<void>::Failure(FailWith(failure, error));
    };
    if (auto copied = CopyClothingDataWithMasks(source, cloth); !copied) {
        return fail(copied.Error());
    }

    // 복사한 원본 이름은 이 메시의 이름이 아니다. 자기 자신은 겹침에서 뺀다.
    auto text = context.names->Acquire(source.name);
    if (!text) {
        return fail(text.Error());
    }

    auto name = MakeClothName(mesh, *context.names, text.Value().View(), index,
                              context.registry->ObjectAllocator(), failure);
    if (!name) {
        return Result<void>::Failure(name.Error());
    }

    cloth.name = name.Value();
    if (index > 0) {
        cloth.sharedConfig = mesh.clothing[0].sharedConfig;
    }

    if (auto resized = cloth.lodMap.TryResize(mesh.sourceLods.Size()); !resized) {
        return fail(resized.Error());
    }

    for (int32& value : cloth.lodMap) {
        value = ClothNoLod;
    }

    auto resolved =
        ResolveClothUsedBones(cloth.usedBoneNames.View(), mesh.bones, cloth.usedBoneIndices);
    if (!resolved) {
        return fail(resolved.Error());
    }

    missing = resolved.Value();
    cloth.referenceBoneIndex = 0;
    if (source.physicsAsset.Handle().IsNull()) {
        return Result<void>::Success();
    }

    auto set =
        context.registry->SetElementReference(*context.access, context.mesh, mesh.clothing, index,
                                              cloth.physicsAsset, source.physicsAsset.Handle());
    return set ? Result<void>::Success() : fail(set.Error());
}

} // namespace clothing_editing

Result<uint32> CreateClothFromSection(SkeletalMesh& mesh, const ClothEditContext& context,
                                      uint32 lod, uint32 section,
                                      const ClothFromSectionSettings& settings,
                                      MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    if (!HasSource(context)) {
        return Result<uint32>::Failure(Reject(failure, MeshIssue::None, MeshNoIndex));
    }

    // 이미 묶인 섹션에서는 만들지 않는다(UE CreateFromSkeletalMesh — HasClothingData).
    if (lod < mesh.sourceLods.Size() && IsSectionBound(mesh.sourceLods[lod], section)) {
        return Result<uint32>::Failure(Reject(failure, MeshIssue::ClothEditSection, section));
    }

    // 1. 지역 천을 완성한다(메시는 아직 그대로다).
    Allocator& allocator = context.registry->ObjectAllocator();
    ClothingData cloth(allocator);
    auto first = cloth.lods.TryEmplaceBack(allocator);
    if (!first) {
        return Result<uint32>::Failure(FailWith(failure, first.Error()));
    }

    ClothingLod& firstLod = *first.Value();
    if (auto built = BuildClothSection(mesh, context, lod, section, cloth.usedBoneNames,
                                       firstLod.simMesh, failure);
        !built) {
        return Result<uint32>::Failure(built.Error());
    }

    if (auto masks = SetupNewLodMasks(firstLod, failure); !masks) {
        return Result<uint32>::Failure(masks.Error());
    }

    auto name = MakeClothName(mesh, *context.names, settings.name, NoCloth, allocator, failure);
    if (!name) {
        return Result<uint32>::Failure(name.Error());
    }

    cloth.name = name.Value();
    if (!mesh.clothing.IsEmpty()) {
        cloth.sharedConfig = mesh.clothing[0].sharedConfig;
    }

    if (auto resized = cloth.lodMap.TryResize(mesh.sourceLods.Size()); !resized) {
        return Result<uint32>::Failure(FailWith(failure, resized.Error()));
    }

    for (int32& value : cloth.lodMap) {
        value = ClothNoLod;
    }

    if (auto resolved =
            ResolveClothUsedBones(cloth.usedBoneNames.View(), mesh.bones, cloth.usedBoneIndices);
        !resolved) {
        return Result<uint32>::Failure(FailWith(failure, resolved.Error()));
    }

    cloth.referenceBoneIndex = 0;
    const usize vertexCount = firstLod.simMesh.positions.Size();
    SectionDisablePlan plan;
    if (auto prepared = PrepareSectionDisable(mesh, lod, settings.removeFromMesh, plan, failure);
        !prepared) {
        return Result<uint32>::Failure(prepared.Error());
    }

    if (auto prepared = PrepareBudgetWarning(context, settings.vertexBudget, vertexCount, failure);
        !prepared) {
        return Result<uint32>::Failure(prepared.Error());
    }

    if (auto prepared = PrepareBakeWarning(mesh, context, lod, failure); !prepared) {
        return Result<uint32>::Failure(prepared.Error());
    }

    // 2. 메시에 넣는다. 넣은 뒤 단계가 실패하면 원소를 지운다.
    ObjectRegistry& registry = *context.registry;
    auto added = registry.AddElement(*context.access, context.mesh, mesh.clothing);
    if (!added) {
        return Result<uint32>::Failure(FailWith(failure, added.Error()));
    }

    const usize index = added.Value();
    ErrorCode error = ErrorCode::None;
    if (auto copied = CopyClothingDataWithMasks(cloth, mesh.clothing[index]); !copied) {
        error = copied.Error();
    } else if (!settings.physicsAsset.IsNull()) {
        if (auto set = registry.SetElementReference(*context.access, context.mesh, mesh.clothing,
                                                    index, mesh.clothing[index].physicsAsset,
                                                    settings.physicsAsset);
            !set) {
            error = set.Error();
        }
    }

    if (error != ErrorCode::None) {
        // 방금 끝에 더한 원소 지우기다. 실패하면 메시가 반쯤 채운 천을 쥐므로 실패하지 않아야 한다.
        [[maybe_unused]] const auto removed =
            registry.RemoveElementAt(*context.access, context.mesh, mesh.clothing, index);
        ROCKS_ASSERT(removed.IsOk());
        return Result<uint32>::Failure(FailWith(failure, error));
    }

    // 3. 실패하지 않는 마무리다.
    CommitSectionDisable(mesh, lod, section, plan);
    CommitBakeWarning(mesh, context, lod);
    CommitBudgetWarning(context, settings.vertexBudget, vertexCount);
    return Result<uint32>::Success(static_cast<uint32>(index));
}

Result<uint32> CreateClothLodFromSection(SkeletalMesh& mesh, const ClothEditContext& context,
                                         uint32 lod, uint32 section,
                                         const ClothLodFromSectionSettings& settings,
                                         MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    const uint32 dataIndex = settings.dataIndex;
    const uint32 clothLod = settings.clothLod;
    if (!HasSource(context)) {
        return Result<uint32>::Failure(Reject(failure, MeshIssue::None, MeshNoIndex));
    }

    if (dataIndex >= mesh.clothing.Size()) {
        return Result<uint32>::Failure(Reject(failure, MeshIssue::ClothEditTarget, dataIndex));
    }

    ClothingData& cloth = mesh.clothing[dataIndex];
    if (clothLod > cloth.lods.Size()) {
        return Result<uint32>::Failure(Reject(failure, MeshIssue::ClothEditTarget, clothLod));
    }

    if (lod < mesh.sourceLods.Size() && IsSectionBound(mesh.sourceLods[lod], section)) {
        return Result<uint32>::Failure(Reject(failure, MeshIssue::ClothEditSection, section));
    }

    // 1. 새 시뮬레이션 메시·마스크·쓰는 본을 지역 값으로 만든다.
    ClothingLod fresh(cloth.lods.GetAllocator());
    Array<Name> boneNames(cloth.usedBoneNames.GetAllocator());
    if (auto copied = boneNames.TryAppend(cloth.usedBoneNames.View()); !copied) {
        return Result<uint32>::Failure(FailWith(failure, copied.Error()));
    }

    if (auto built =
            BuildClothSection(mesh, context, lod, section, boneNames, fresh.simMesh, failure);
        !built) {
        return Result<uint32>::Failure(built.Error());
    }

    if (settings.remapMasks) {
        const uint32 sourceLod = clothLod > 0 ? clothLod - 1 : 0;
        const ClothingLod& source = cloth.lods[sourceLod];
        if (auto moved =
                RemapMasks(source.simMesh, source.weightMaps.View(), sourceLod, fresh.simMesh,
                           fresh.weightMaps, fresh.simMesh.weightMaps, failure);
            !moved) {
            return Result<uint32>::Failure(moved.Error());
        }

        fresh.simMesh.fixedVertexCount = CountClothFixedVertices(fresh.simMesh.weightMaps.View());
    } else if (auto masks = SetupNewLodMasks(fresh, failure); !masks) {
        return Result<uint32>::Failure(masks.Error());
    }

    Array<int32> boneIndices(cloth.usedBoneIndices.GetAllocator());
    if (auto resolved = ResolveClothUsedBones(boneNames.View(), mesh.bones, boneIndices);
        !resolved) {
        return Result<uint32>::Failure(FailWith(failure, resolved.Error()));
    }

    const usize vertexCount = fresh.simMesh.positions.Size();
    SectionDisablePlan plan;
    if (auto prepared = PrepareSectionDisable(mesh, lod, settings.removeFromMesh, plan, failure);
        !prepared) {
        return Result<uint32>::Failure(prepared.Error());
    }

    if (auto prepared = PrepareBudgetWarning(context, settings.vertexBudget, vertexCount, failure);
        !prepared) {
        return Result<uint32>::Failure(prepared.Error());
    }

    if (auto prepared = PrepareBakeWarning(mesh, context, lod, failure); !prepared) {
        return Result<uint32>::Failure(prepared.Error());
    }

    // 2. 끝에 더하기는 마지막 실패 가능 단계다. 바꾸기는 LOD 설정을 두고 메시·마스크만 바꾼다.
    if (clothLod == cloth.lods.Size()) {
        if (auto pushed = cloth.lods.TryPushBack(Move(fresh)); !pushed) {
            return Result<uint32>::Failure(FailWith(failure, pushed.Error()));
        }
    } else {
        ClothingLod& target = cloth.lods[clothLod];
        target.simMesh = Move(fresh.simMesh);
        target.weightMaps = Move(fresh.weightMaps);
    }

    cloth.usedBoneNames = Move(boneNames);
    cloth.usedBoneIndices = Move(boneIndices);
    ClearTransitions(cloth);
    CommitSectionDisable(mesh, lod, section, plan);
    CommitBakeWarning(mesh, context, lod);
    CommitBudgetWarning(context, settings.vertexBudget, vertexCount);
    return Result<uint32>::Success(clothLod);
}

Result<uint32> CopyClothFrom(SkeletalMesh& mesh, const ClothEditContext& context,
                             const SkeletalMesh& source, MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    if (!HasRegistry(context) || context.names == nullptr) {
        return Result<uint32>::Failure(Reject(failure, MeshIssue::None, MeshNoIndex));
    }

    if (&source == &mesh) {
        return Result<uint32>::Failure(Reject(failure, MeshIssue::ClothEditTarget, MeshNoIndex));
    }

    if (source.clothing.IsEmpty()) {
        return Result<uint32>::Success(0u);
    }

    if (mesh.bones.bones.IsEmpty()) {
        return Result<uint32>::Failure(Reject(failure, MeshIssue::InvalidBoneHierarchy, 0));
    }

    ObjectRegistry& registry = *context.registry;
    const usize first = mesh.clothing.Size();
    const usize firstWarning = context.warnings != nullptr ? context.warnings->Size() : 0;
    ErrorCode error = ErrorCode::None;
    for (usize from = 0; from < source.clothing.Size() && error == ErrorCode::None; ++from) {
        auto added = registry.AddElement(*context.access, context.mesh, mesh.clothing);
        if (!added) {
            error = FailWith(failure, added.Error());
            break;
        }

        uint32 missing = 0;
        if (auto filled = FillCopiedCloth(mesh, context, source.clothing[from], added.Value(),
                                          missing, failure);
            !filled) {
            error = filled.Error();
            break;
        }

        if (missing > 0 && context.warnings != nullptr) {
            MeshDiagnostic warning;
            warning.issue = MeshIssue::ClothEditBone;
            warning.index = static_cast<uint32>(added.Value());
            warning.count = missing;
            if (auto pushed = context.warnings->TryPushBack(warning); !pushed) {
                error = FailWith(failure, pushed.Error());
            }
        }
    }

    if (error == ErrorCode::None) {
        return Result<uint32>::Success(static_cast<uint32>(mesh.clothing.Size() - first));
    }

    // 더한 천을 끝에서부터 지운다. 방금 더한 원소라 지우기는 실패하지 않아야 한다.
    while (mesh.clothing.Size() > first) {
        [[maybe_unused]] const auto removed = registry.RemoveElementAt(
            *context.access, context.mesh, mesh.clothing, mesh.clothing.Size() - 1);
        ROCKS_ASSERT(removed.IsOk());
        if (!removed) {
            break;
        }
    }

    while (context.warnings != nullptr && context.warnings->Size() > firstWarning) {
        (void)context.warnings->TryPopBack();
    }

    return Result<uint32>::Failure(error);
}

Result<void> BindCloth(SkeletalMesh& mesh, const ClothEditContext& context, uint32 lod,
                       uint32 section, uint32 dataIndex, uint32 clothLod,
                       MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    (void)context;
    if (lod >= mesh.sourceLods.Size()) {
        return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditSection, section));
    }

    const SkeletalLodBuildChoice choice = ChooseSkeletalLodBuild(mesh, lod);
    SkeletalMeshSourceLod& sourceLod = mesh.sourceLods[lod];
    if (!choice.hasInput || section >= choice.data->polygonGroupCount ||
        IsSectionBound(sourceLod, section)) {
        return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditSection, section));
    }

    if (dataIndex >= mesh.clothing.Size()) {
        return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditTarget, dataIndex));
    }

    // UE BindToSkeletalMesh 순서: 천 LOD 없음(번호 밖 — Error_NoClothingLod) → 천 LOD가 이미
    // 매핑됨 → 메시 LOD가 다른 천 LOD.
    ClothingData& cloth = mesh.clothing[dataIndex];
    if (clothLod >= cloth.lods.Size()) {
        return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditBind, lod));
    }

    if (lod >= cloth.lodMap.Size()) {
        return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditBind, lod));
    }

    for (const int32 mapped : cloth.lodMap) {
        if (mapped == static_cast<int32>(clothLod)) {
            return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditBind, lod));
        }
    }

    if (cloth.lodMap[lod] != ClothNoLod) {
        return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditBind, lod));
    }

    // 기준 본은 검증한 본 계층과 지금 본 번호로 구한다(쿠킹과 같다 — 저장된 usedBoneIndices는 낡을
    // 수 있다).
    Allocator& scratch = cloth.lods.GetAllocator();
    SkeletonDiagnostic skeleton;
    if (auto valid = ValidateBoneHierarchy(mesh.bones, scratch, &skeleton); !valid) {
        return Result<void>::Failure(
            valid.Error() == ErrorCode::OutOfMemory
                ? FailWith(failure, valid.Error())
                : Reject(failure, MeshIssue::InvalidBoneHierarchy, skeleton.index));
    }

    Array<int32> boneIndices(scratch);
    if (auto resolved = ResolveClothUsedBones(cloth.usedBoneNames.View(), mesh.bones, boneIndices);
        !resolved) {
        return Result<void>::Failure(FailWith(failure, resolved.Error()));
    }

    auto reference = ClothReferenceBone(cloth.lods.View(), boneIndices.View(), mesh.bones, scratch);
    if (!reference) {
        return Result<void>::Failure(FailWith(failure, reference.Error()));
    }

    Array<SkeletalMeshClothBinding>& bindings = sourceLod.clothBindings;
    usize position = bindings.Size();
    for (usize index = 0; index < bindings.Size(); ++index) {
        if (bindings[index].section > section) {
            position = index;
            break;
        }
    }

    SkeletalMeshClothBinding binding;
    binding.section = section;
    binding.dataIndex = dataIndex;
    binding.clothLod = clothLod;
    if (auto inserted = bindings.TryInsert(binding, position); !inserted) {
        return Result<void>::Failure(FailWith(failure, inserted.Error()));
    }

    cloth.lodMap[lod] = static_cast<int32>(clothLod);
    cloth.referenceBoneIndex = reference.Value();
    return Result<void>::Success();
}

Result<bool> UnbindCloth(SkeletalMesh& mesh, const ClothEditContext& context, uint32 lod,
                         uint32 section, MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    (void)context;
    if (lod >= mesh.sourceLods.Size()) {
        return Result<bool>::Failure(Reject(failure, MeshIssue::ClothEditSection, section));
    }

    Array<SkeletalMeshClothBinding>& bindings = mesh.sourceLods[lod].clothBindings;
    for (usize index = 0; index < bindings.Size(); ++index) {
        if (bindings[index].section != section) {
            continue;
        }

        const uint32 dataIndex = bindings[index].dataIndex;
        (void)bindings.TryRemoveAt(index);
        if (dataIndex < mesh.clothing.Size() && lod < mesh.clothing[dataIndex].lodMap.Size()) {
            mesh.clothing[dataIndex].lodMap[lod] = ClothNoLod;
        }

        return Result<bool>::Success(true);
    }

    return Result<bool>::Success(false);
}

Result<void> DeleteCloth(SkeletalMesh& mesh, const ClothEditContext& context, uint32 dataIndex,
                         MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    if (!HasRegistry(context)) {
        return Result<void>::Failure(Reject(failure, MeshIssue::None, MeshNoIndex));
    }

    if (dataIndex >= mesh.clothing.Size()) {
        return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditTarget, dataIndex));
    }

    if (auto removed = context.registry->RemoveElementAt(*context.access, context.mesh,
                                                         mesh.clothing, dataIndex);
        !removed) {
        return Result<void>::Failure(FailWith(failure, removed.Error()));
    }

    RemoveClothBindings(mesh, dataIndex, true, 0);
    for (SkeletalMeshSourceLod& lod : mesh.sourceLods) {
        for (SkeletalMeshClothBinding& binding : lod.clothBindings) {
            if (binding.dataIndex > dataIndex) {
                --binding.dataIndex;
            }
        }
    }

    return Result<void>::Success();
}

Result<Name> RenameCloth(SkeletalMesh& mesh, const ClothEditContext& context, uint32 dataIndex,
                         StringView name, MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    if (!HasRegistry(context) || context.names == nullptr) {
        return Result<Name>::Failure(Reject(failure, MeshIssue::None, MeshNoIndex));
    }

    if (dataIndex >= mesh.clothing.Size()) {
        return Result<Name>::Failure(Reject(failure, MeshIssue::ClothEditTarget, dataIndex));
    }

    auto made = MakeClothName(mesh, *context.names, name.TrimAscii(), dataIndex,
                              context.registry->ObjectAllocator(), failure);
    if (!made) {
        return made;
    }

    mesh.clothing[dataIndex].name = made.Value();
    return made;
}

Result<void> DeleteLastClothLod(SkeletalMesh& mesh, const ClothEditContext& context,
                                uint32 dataIndex, MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    (void)context;
    if (dataIndex >= mesh.clothing.Size() || mesh.clothing[dataIndex].lods.Size() <= 1) {
        return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditTarget, dataIndex));
    }

    ClothingData& cloth = mesh.clothing[dataIndex];
    const uint32 last = static_cast<uint32>(cloth.lods.Size() - 1);
    for (int32& mapped : cloth.lodMap) {
        if (mapped == static_cast<int32>(last)) {
            mapped = ClothNoLod;
        }
    }

    RemoveClothBindings(mesh, dataIndex, false, last);
    (void)cloth.lods.TryPopBack();
    ClearTransitions(cloth);
    return Result<void>::Success();
}

Result<void> RebuildClothMasks(SkeletalMesh& mesh, const ClothEditContext& context,
                               uint32 dataIndex, MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    (void)context;
    if (dataIndex >= mesh.clothing.Size() || mesh.clothing[dataIndex].lods.Size() < 2) {
        return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditTarget, dataIndex));
    }

    // 모든 LOD를 지역 값으로 만든 뒤 한꺼번에 넣는다(중간에 실패하면 메시가 그대로다).
    struct LodMasks {
        explicit LodMasks(Allocator& allocator) noexcept : masks(allocator), pushed(allocator) {
        }

        Array<ClothWeightMap> masks;
        Array<ClothTargetWeights> pushed;
    };
    ClothingData& cloth = mesh.clothing[dataIndex];
    Allocator& allocator = cloth.lods.GetAllocator();
    Array<LodMasks> made(allocator);
    if (auto reserved = made.TryReserve(cloth.lods.Size() - 1); !reserved) {
        return Result<void>::Failure(FailWith(failure, reserved.Error()));
    }

    for (uint32 lod = 0; lod + 1 < cloth.lods.Size(); ++lod) {
        const Span<const ClothWeightMap> source =
            lod == 0 ? cloth.lods[0].weightMaps.View() : made[lod - 1].masks.View();
        LodMasks next(allocator);
        if (auto moved = RemapMasks(cloth.lods[lod].simMesh, source, lod,
                                    cloth.lods[lod + 1].simMesh, next.masks, next.pushed, failure);
            !moved) {
            return moved;
        }

        // 용량을 앞에서 잡았다.
        (void)made.TryPushBack(Move(next));
    }

    for (usize index = 0; index < made.Size(); ++index) {
        ClothingLod& lod = cloth.lods[index + 1];
        lod.weightMaps = Move(made[index].masks);
        lod.simMesh.weightMaps = Move(made[index].pushed);
        lod.simMesh.fixedVertexCount = CountClothFixedVertices(lod.simMesh.weightMaps.View());
    }

    return Result<void>::Success();
}

Result<uint32> AddClothMask(SkeletalMesh& mesh, const ClothEditContext& context, uint32 dataIndex,
                            uint32 clothLod, MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    if (context.names == nullptr) {
        return Result<uint32>::Failure(Reject(failure, MeshIssue::None, MeshNoIndex));
    }

    auto found = FindClothLod(mesh, dataIndex, clothLod, failure);
    if (!found) {
        return Result<uint32>::Failure(found.Error());
    }

    ClothingLod& lod = *found.Value();
    auto name = context.names->TryIntern(NewMaskName);
    if (!name) {
        return Result<uint32>::Failure(FailWith(failure, name.Error()));
    }

    ClothWeightMap map(lod.weightMaps.GetAllocator());
    map.name = name.Value();
    if (auto resized = map.values.TryResize(lod.simMesh.positions.Size()); !resized) {
        return Result<uint32>::Failure(FailWith(failure, resized.Error()));
    }

    // 꺼진 마스크라 시뮬레이션 메시 map은 바뀌지 않는다.
    if (auto pushed = lod.weightMaps.TryPushBack(Move(map)); !pushed) {
        return Result<uint32>::Failure(FailWith(failure, pushed.Error()));
    }

    return Result<uint32>::Success(static_cast<uint32>(lod.weightMaps.Size() - 1));
}

Result<void> DeleteClothMask(SkeletalMesh& mesh, const ClothEditContext& context, uint32 dataIndex,
                             uint32 clothLod, uint32 mask, MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    (void)context;
    ClothingLod* lod = nullptr;
    auto found = FindClothMask(mesh, dataIndex, clothLod, mask, lod, failure);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    // 끈 상태로 먼저 다시 맞춘 뒤 지운다(push 결과가 지운 뒤와 같다).
    Array<MaskState> before(lod->weightMaps.GetAllocator());
    if (auto taken = TakeMaskStates(*lod, before, failure); !taken) {
        return taken;
    }

    found.Value()->enabled = false;
    if (auto done = RepushOrRestore(*lod, before.View(), failure); !done) {
        return done;
    }

    (void)lod->weightMaps.TryRemoveAt(mask);
    return Result<void>::Success();
}

Result<void> RenameClothMask(SkeletalMesh& mesh, const ClothEditContext& context, uint32 dataIndex,
                             uint32 clothLod, uint32 mask, StringView name,
                             MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    if (context.names == nullptr) {
        return Result<void>::Failure(Reject(failure, MeshIssue::None, MeshNoIndex));
    }

    ClothingLod* lod = nullptr;
    auto found = FindClothMask(mesh, dataIndex, clothLod, mask, lod, failure);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (name.IsEmpty()) {
        return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditName, mask));
    }

    auto interned = context.names->TryIntern(name);
    if (!interned) {
        return Result<void>::Failure(FailWith(failure, interned.Error()));
    }

    if (interned.Value().IsNone()) {
        return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditName, mask));
    }

    found.Value()->name = interned.Value();
    return Result<void>::Success();
}

Result<void> SetClothMaskTarget(SkeletalMesh& mesh, const ClothEditContext& context,
                                uint32 dataIndex, uint32 clothLod, uint32 mask,
                                ClothWeightTarget target, MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    (void)context;
    ClothingLod* lod = nullptr;
    auto found = FindClothMask(mesh, dataIndex, clothLod, mask, lod, failure);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    Array<MaskState> before(lod->weightMaps.GetAllocator());
    if (auto taken = TakeMaskStates(*lod, before, failure); !taken) {
        return taken;
    }

    ClothWeightMap& map = *found.Value();
    map.target = target;
    if (target == ClothWeightTarget::None) {
        map.enabled = false;
    }

    return RepushOrRestore(*lod, before.View(), failure);
}

Result<void> SetClothMaskEnabled(SkeletalMesh& mesh, const ClothEditContext& context,
                                 uint32 dataIndex, uint32 clothLod, uint32 mask, bool enabled,
                                 MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    (void)context;
    ClothingLod* lod = nullptr;
    auto found = FindClothMask(mesh, dataIndex, clothLod, mask, lod, failure);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    ClothWeightMap& map = *found.Value();
    if (enabled && map.target == ClothWeightTarget::None) {
        return Result<void>::Failure(Reject(failure, MeshIssue::ClothEditTarget, mask));
    }

    Array<MaskState> before(lod->weightMaps.GetAllocator());
    if (auto taken = TakeMaskStates(*lod, before, failure); !taken) {
        return taken;
    }

    if (enabled) {
        for (usize index = 0; index < lod->weightMaps.Size(); ++index) {
            if (index != mask && lod->weightMaps[index].target == map.target) {
                lod->weightMaps[index].enabled = false;
            }
        }
    }

    map.enabled = enabled;
    return RepushOrRestore(*lod, before.View(), failure);
}

Result<void> CopyClothMask(SkeletalMesh& mesh, const ClothEditContext& context, uint32 dataIndex,
                           uint32 clothLod, uint32 from, uint32 to,
                           MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    (void)context;
    ClothingLod* lod = nullptr;
    auto source = FindClothMask(mesh, dataIndex, clothLod, from, lod, failure);
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    auto target = FindClothMask(mesh, dataIndex, clothLod, to, lod, failure);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    if (from == to) {
        return Result<void>::Success();
    }

    return ReplaceMaskValues(*lod, *target.Value(), source.Value()->values.View(), failure);
}

Result<void> CopyClothMaskFromVertexColor(SkeletalMesh& mesh, const ClothEditContext& context,
                                          uint32 dataIndex, uint32 clothLod, uint32 mask,
                                          ClothColorChannel channel, float scale,
                                          MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    ClothingLod* lod = nullptr;
    auto found = FindClothMask(mesh, dataIndex, clothLod, mask, lod, failure);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    const Array<Color>& colors = lod->simMesh.colors;
    if (colors.IsEmpty() || colors.Size() != lod->simMesh.positions.Size()) {
        return Result<void>::Failure(
            Reject(failure, MeshIssue::ClothEditVertexCount, static_cast<uint32>(colors.Size())));
    }

    Array<float> values(found.Value()->values.GetAllocator());
    if (auto reserved = values.TryReserve(colors.Size()); !reserved) {
        return Result<void>::Failure(FailWith(failure, reserved.Error()));
    }

    for (const Color& color : colors) {
        // 용량을 앞에서 잡았다.
        (void)values.TryPushBack(static_cast<float>(ChannelOf(color, channel)) / 255.0f * scale);
    }

    // 이미 그 값이면 시뮬레이션 map도 다시 만들지 않는다(부른 쪽은 바뀐 것이 없다고 본다).
    if (SameMaskValues(found.Value()->values.View(), values.View())) {
        return Result<void>::Success();
    }

    return SetClothMaskValues(mesh, context, dataIndex, clothLod, mask, values.View(), failure);
}

Result<void> SetClothMaskValues(SkeletalMesh& mesh, const ClothEditContext& context,
                                uint32 dataIndex, uint32 clothLod, uint32 mask,
                                Span<const float> values, MeshDiagnostic* failure) noexcept {
    using namespace clothing_editing;
    (void)context;
    ClothingLod* lod = nullptr;
    auto found = FindClothMask(mesh, dataIndex, clothLod, mask, lod, failure);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    if (values.Size() != lod->simMesh.positions.Size()) {
        return Result<void>::Failure(
            Reject(failure, MeshIssue::ClothEditVertexCount, static_cast<uint32>(values.Size())));
    }

    for (usize vertex = 0; vertex < values.Size(); ++vertex) {
        if (!math::IsFinite(values[vertex])) {
            return Result<void>::Failure(
                Reject(failure, MeshIssue::ClothNonFinite, static_cast<uint32>(vertex)));
        }
    }

    return ReplaceMaskValues(*lod, *found.Value(), values, failure);
}

} // namespace rocks
