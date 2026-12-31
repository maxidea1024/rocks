#include <MeshTools/SkeletalMeshImport.h>

#include <Animation/Skeleton.generated.h>
#include <Animation/SkeletonMerge.h>
#include <AnimationTools/CurveInfoImport.h>
#include <AnimationTools/SkeletonMergeApply.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Core/Text/NamePool.h>
#include <Material/Material.generated.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingData.generated.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingDataCopy.h>
#include <Mesh/SkeletalMesh/Clothing/SkeletalMeshClothingValidation.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMeshLodSettings.generated.h>
#include <MeshSource/MeshSourceValidation.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicsAsset/PhysicsAsset.generated.h>

#include "Clothing/ClothingEditorCopy.h"
#include "MeshImportCommon.h"
#include "SkeletalBoneRemap.h"
#include "SkeletalMeshKeptLods.h"
#include "SkeletalMeshKeptMorphs.h"

// 스킨 메시 임포트 서비스다(Docs/Design/MeshAnimationAssets 6.7.3절 — MA5b3). 정적 메시 임포트와
// 같은 단계는 MeshImportCommon.h다.
namespace rocks {
// 유니티 빌드에서 정적 임포트(StaticMeshImport.cpp)의 같은 이름 도우미와 겹치지 않게 파일 전용
// namespace에 둔다.
namespace skeletal_mesh_import {

using mesh_import::InternChecked;
using mesh_import::InternProfiles;
using mesh_import::Invalid;
using mesh_import::KeptLods;
using mesh_import::KeptSlots;
using mesh_import::OpenTyped;
using mesh_import::PreservedSlot;
using mesh_import::ReferencesPerSlot;

// 보조 출력 스켈레톤의 key다(6.7.3절 2 (c) — 출력 경로 <메시 경로>_Skeleton).
constexpr StringView SkeletonOutputKey = "Skeleton";

// 검증을 마친 이름들이다(Borrow 밖에서 intern).
struct InternedNames {
    explicit InternedNames(Allocator& allocator) noexcept
        : slots(allocator), imported(allocator), sockets(allocator), socketBones(allocator),
          screens(allocator), removes(allocator), prioritizes(allocator), profiles(allocator),
          curves(allocator), regions(allocator) {
    }

    Array<Name> slots;
    Array<Name> imported;
    Array<Name> sockets;
    Array<Name> socketBones;
    // LOD마다 화면 크기(PerPlatformFloat)·본 목록이다.
    Array<PerPlatformFloat> screens;
    Array<Array<Name>> removes;
    Array<Array<Name>> prioritizes;
    Array<SkinWeightProfileInfo> profiles;
    Array<SkeletonCurveInfo> curves;
    Array<SkeletalMeshSamplingRegion> regions;
};

// 열린 머티리얼 참조다(null id면 비움).
struct OpenedSlots {
    explicit OpenedSlots(Allocator& allocator) noexcept
        : materials(allocator), overlays(allocator), densities(allocator) {
    }

    Array<ObjectHandle> materials;
    Array<ObjectHandle> overlays;
    Array<MeshUvDensity> densities;
};

Result<void> OutOfMemory(AssetImportContext& context) noexcept {
    return context.Fail(AssetDiagnosticCode::None, ErrorCode::OutOfMemory);
}

// 스켈레톤 진단을 문맥 실패로 옮긴다(할당 실패는 진단 코드 없이 — detail은 본 번호, 없으면 0).
Result<void> SkeletonFail(AssetImportContext& context, const SkeletonDiagnostic& diagnostic,
                          ErrorCode error, SkeletonDiagnostic* out) noexcept {
    if (out != nullptr) {
        *out = diagnostic;
    }

    const uint64 detail = diagnostic.index == SkeletonNoIndex ? 0 : diagnostic.index;
    return context.Fail(error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None
                                                        : diagnostic.code,
                        error, detail);
}

// 메시 본 계층을 만든다(이름 intern — 실패는 InvalidSetting·detail = 본, 정규화, 검증 — 위반은
// InvalidSkeletonData·detail = 본).
Result<void> BuildBones(AssetImportContext& context, NamePool& names,
                        const SkeletalMeshImportSpec& spec, Allocator& allocator,
                        BoneHierarchy& out, SkeletonDiagnostic* skeletonFailure) noexcept {
    if (spec.bones.IsEmpty()) {
        SkeletonDiagnostic empty;
        empty.code = AssetDiagnosticCode::SkeletonMismatch;
        empty.error = ErrorCode::InvalidArgument;
        empty.issue = SkeletonIssue::EmptyMeshHierarchy;
        empty.role = BoneHierarchyRole::Mesh;
        return SkeletonFail(context, empty, ErrorCode::InvalidArgument, skeletonFailure);
    }

    SkeletonDiagnostic diagnostic;
    if (auto built = InternBones(names, spec.bones, allocator, out, diagnostic); !built) {
        // 진단 코드가 없으면 이름 intern 실패(본 번호가 있음)이거나 할당 실패다.
        if (diagnostic.code == AssetDiagnosticCode::None) {
            return diagnostic.index == SkeletonNoIndex
                       ? context.Fail(AssetDiagnosticCode::None, built.Error())
                       : Invalid(context, diagnostic.index, built.Error());
        }

        return SkeletonFail(context, diagnostic, built.Error(), skeletonFailure);
    }

    return Result<void>::Success();
}

// 1단계 검증(6.7.3절 5 — LOD·원본·섹션·슬롯·머티리얼 맵). 메시 데이터 진단은 meshFailure에도 둔다.
Result<void> ValidateMeshes(AssetImportContext& context, const SkeletalMeshImportSpec& spec,
                            uint32 boneCount, MeshDiagnostic* meshFailure) noexcept {
    for (usize index = 0; index < spec.lods.Size(); ++index) {
        const MeshSource* meshes[] = {spec.lods[index].source, spec.lods[index].bakedSource};
        for (const MeshSource* mesh : meshes) {
            if (mesh == nullptr) {
                continue;
            }

            MeshValidateOptions options;
            options.boneCount = boneCount;
            MeshDiagnostic failure;
            if (auto valid = ValidateMeshSource(*mesh, options, &failure); !valid) {
                if (meshFailure != nullptr) {
                    *meshFailure = failure;
                }

                return context.Fail(failure.code, valid.Error(), index);
            }
        }
    }

    if (auto valid = mesh_import::ValidateSectionInfo(context, spec.sectionInfo, spec.lods.Size());
        !valid) {
        return valid;
    }

    if (spec.slots.Size() > SkeletalMeshMaxMaterialSlots) {
        return Invalid(context, spec.slots.Size());
    }

    for (usize index = 0; index < spec.lods.Size(); ++index) {
        for (const int32 remap : spec.lods[index].lodMaterialMap) {
            if (remap < SkeletalMeshNoMaterialRemap) {
                return Invalid(context, index);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> InternList(AssetImportContext& context, NamePool& names, Span<const StringView> texts,
                        uint64 detail, Array<Name>& out) noexcept {
    for (const StringView text : texts) {
        auto name = InternChecked(context, names, text, detail);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        if (!out.TryPushBack(name.Value())) {
            return OutOfMemory(context);
        }
    }

    return Result<void>::Success();
}

// 커브 정보다. 이름이 비었거나 겹치면 InvalidSetting(detail = 커브)이다. 스켈레톤에 없는 연결 본은
// 그대로 둔다.
Result<void> InternCurves(AssetImportContext& context, NamePool& names,
                          Span<const SkeletonImportCurve> source,
                          Array<SkeletonCurveInfo>& out) noexcept {
    usize failed = CurveInfoNoIndex;
    if (auto made = InternCurveInfos(names, source, out, failed); !made) {
        return failed == CurveInfoNoIndex ? context.Fail(AssetDiagnosticCode::None, made.Error())
                                          : Invalid(context, failed, made.Error());
    }

    for (usize index = 0; index < out.Size(); ++index) {
        bool usable = !out[index].name.IsNone();
        for (usize previous = 0; previous < index && usable; ++previous) {
            usable = out[previous].name != out[index].name;
        }

        if (!usable) {
            return Invalid(context, index);
        }
    }

    return Result<void>::Success();
}

// 빈 text는 None이고 나머지는 intern한다(실패는 InvalidSetting — detail).
Result<Name> InternOptional(AssetImportContext& context, NamePool& names, StringView text,
                            uint64 detail) noexcept {
    if (text.IsEmpty()) {
        return Result<Name>::Success(Name{});
    }

    return InternChecked(context, names, text, detail);
}

// 표본 영역을 만든다(Plume 9.21.7절 — 이름·필터 이름 intern, detail = 영역 번호). 뼈·슬롯 이름이
// 메시에 없어도 받는다(쿠킹이 영역 경고로 알린다 — UE도 편집기에서 받는다).
Result<void> InternRegions(AssetImportContext& context, NamePool& names,
                           Span<const SkeletalMeshImportRegion> regions, Allocator& allocator,
                           Array<SkeletalMeshSamplingRegion>& out) noexcept {
    if (!out.TryReserve(regions.Size())) {
        return OutOfMemory(context);
    }

    for (usize index = 0; index < regions.Size(); ++index) {
        const SkeletalMeshImportRegion& source = regions[index];
        SkeletalMeshSamplingRegion region(allocator);
        auto name = InternOptional(context, names, source.name, index);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        region.name = name.Value();
        region.lodIndex = source.lodIndex;
        region.supportUniformlyDistributedSampling = source.supportUniformlyDistributedSampling;
        if (!region.materialFilters.TryReserve(source.materialFilters.Size()) ||
            !region.boneFilters.TryReserve(source.boneFilters.Size())) {
            return OutOfMemory(context);
        }

        for (const StringView material : source.materialFilters) {
            auto slot = InternOptional(context, names, material, index);
            if (!slot) {
                return Result<void>::Failure(slot.Error());
            }

            SkeletalMeshSamplingMaterialFilter filter;
            filter.materialName = slot.Value();
            (void)region.materialFilters.TryPushBack(filter);
        }

        for (const SkeletalMeshImportBoneFilter& bone : source.boneFilters) {
            auto boneName = InternOptional(context, names, bone.boneName, index);
            if (!boneName) {
                return Result<void>::Failure(boneName.Error());
            }

            SkeletalMeshSamplingBoneFilter filter;
            filter.boneName = boneName.Value();
            filter.includeOrExclude = bone.includeOrExclude;
            filter.applyToChildren = bone.applyToChildren;
            (void)region.boneFilters.TryPushBack(filter);
        }

        (void)out.TryPushBack(Move(region));
    }

    return Result<void>::Success();
}

// 이름 검증과 intern(6.7.3절 5 — 슬롯·소켓(본은 메시 본)·LOD 본 목록·프로필·프로파일 키).
Result<void> InternNames(AssetImportContext& context, NamePool& names,
                         const SkeletalMeshImportSpec& spec, const BoneHierarchy& bones,
                         Allocator& allocator, PerPlatformInt32& minLod,
                         InternedNames& out) noexcept {
    for (usize index = 0; index < spec.slots.Size(); ++index) {
        auto name = InternChecked(context, names, spec.slots[index].slotName, index);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        auto imported = InternChecked(context, names, spec.slots[index].importedSlotName, index);
        if (!imported) {
            return Result<void>::Failure(imported.Error());
        }

        if (!out.slots.TryPushBack(name.Value()) || !out.imported.TryPushBack(imported.Value())) {
            return OutOfMemory(context);
        }
    }

    for (usize index = 0; index < spec.sockets.Size(); ++index) {
        auto name = InternChecked(context, names, spec.sockets[index].name, index);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        auto bone = InternChecked(context, names, spec.sockets[index].boneName, index);
        if (!bone) {
            return Result<void>::Failure(bone.Error());
        }

        // 소켓은 메시 본에 붙고(UE USkeletalMeshSocket::BoneName — 없는 본은 거부) 이름이 겹치지
        // 않는다(UE FindSocket은 첫 이름만 찾는다).
        bool duplicate = false;
        for (const Name previous : out.sockets) {
            duplicate = duplicate || previous == name.Value();
        }

        if (duplicate || FindBoneIndex(bones, bone.Value()) == NoParentBone) {
            return Invalid(context, index);
        }

        if (!out.sockets.TryPushBack(name.Value()) || !out.socketBones.TryPushBack(bone.Value())) {
            return OutOfMemory(context);
        }
    }

    for (usize index = 0; index < spec.lods.Size(); ++index) {
        const SkeletalMeshImportLod& lod = spec.lods[index];
        PerPlatformFloat screen(allocator);
        screen.defaultValue = lod.screenSize;
        if (auto made = InternProfiles(context, names, lod.screenSizePerPlatform,
                                       screen.perPlatform, index);
            !made) {
            return made;
        }

        Array<Name> removes(allocator);
        Array<Name> prioritizes(allocator);
        if (auto made = InternList(context, names, lod.bonesToRemove, index, removes); !made) {
            return made;
        }

        if (auto made = InternList(context, names, lod.bonesToPrioritize, index, prioritizes);
            !made) {
            return made;
        }

        if (!out.screens.TryPushBack(Move(screen)) || !out.removes.TryPushBack(Move(removes)) ||
            !out.prioritizes.TryPushBack(Move(prioritizes))) {
            return OutOfMemory(context);
        }
    }

    for (usize index = 0; index < spec.skinWeightProfiles.Size(); ++index) {
        const SkeletalMeshImportProfile& source = spec.skinWeightProfiles[index];
        auto name = InternChecked(context, names, source.name, index);
        if (!name) {
            return Result<void>::Failure(name.Error());
        }

        for (const SkinWeightProfileInfo& previous : out.profiles) {
            if (previous.name == name.Value()) {
                return Invalid(context, index);
            }
        }

        SkinWeightProfileInfo profile(allocator);
        profile.name = name.Value();
        profile.defaultProfile.defaultValue = source.defaultProfile;
        profile.defaultProfileFromLod.defaultValue = source.defaultProfileFromLod;
        if (auto made = InternProfiles(context, names, source.defaultProfilePerPlatform,
                                       profile.defaultProfile.perPlatform, index);
            !made) {
            return made;
        }

        if (auto made = InternProfiles(context, names, source.defaultProfileFromLodPerPlatform,
                                       profile.defaultProfileFromLod.perPlatform, index);
            !made) {
            return made;
        }

        if (!out.profiles.TryPushBack(Move(profile))) {
            return OutOfMemory(context);
        }
    }

    if (auto made = InternProfiles(context, names, spec.minLodPerPlatform, minLod.perPlatform, 0);
        !made) {
        return made;
    }

    if (auto made = InternRegions(context, names, spec.samplingRegions, allocator, out.regions);
        !made) {
        return made;
    }

    return InternCurves(context, names, spec.curves, out.curves);
}

Result<void> OpenSlots(AssetImportContext& context, const SkeletalMeshImportSpec& spec,
                       OpenedSlots& out) noexcept {
    for (usize index = 0; index < spec.slots.Size(); ++index) {
        const uint64 position = index * ReferencesPerSlot;
        auto material = OpenTyped(context, spec.slots[index].material, TypeIdOf<MaterialBase>(),
                                  position, spec.slots[index].materialOutput);
        if (!material) {
            return Result<void>::Failure(material.Error());
        }

        auto overlay = OpenTyped(context, spec.slots[index].overlayMaterial,
                                 TypeIdOf<MaterialBase>(), position + 1);
        if (!overlay) {
            return Result<void>::Failure(overlay.Error());
        }

        if (!out.materials.TryPushBack(material.Value()) ||
            !out.overlays.TryPushBack(overlay.Value()) ||
            !out.densities.TryPushBack(spec.slots[index].uvDensity)) {
            return OutOfMemory(context);
        }
    }

    return Result<void>::Success();
}

// 검증을 마친 천이다(명세 순서 — physics는 열린 physics asset, null id면 비움).
struct OpenedCloths {
    explicit OpenedCloths(Allocator& allocator) noexcept : data(allocator), physics(allocator) {
    }

    Array<const ClothingData*> data;
    Array<ObjectHandle> physics;
};

// 천 명세를 보고 physics asset을 연다(6.7.3절 6 — 저장 전). 위반은 InvalidSetting(null data·참조가
// 든 data, detail = 천 번호) 또는 InvalidMeshData(천 검증 진단 — meshFailure에 그대로)다.
Result<void> OpenCloths(AssetImportContext& context, const SkeletalMeshImportSpec& spec,
                        uint32 boneCount, MeshDiagnostic* meshFailure, OpenedCloths& out) noexcept {
    for (usize index = 0; index < spec.clothing.Size(); ++index) {
        const ClothingData* data = spec.clothing[index].data;
        if (data == nullptr || !data->physicsAsset.Handle().IsNull()) {
            return Invalid(context, index);
        }

        if (!out.data.TryPushBack(data)) {
            return OutOfMemory(context);
        }
    }

    MeshDiagnostic failure;
    Result<void> valid = ValidateClothingSet(out.data.View(), &failure);
    for (usize index = 0; valid && index < out.data.Size(); ++index) {
        valid = ValidateClothingData(*out.data[index], static_cast<uint32>(index), boneCount,
                                     spec.lods.Size(), &failure);
    }

    for (usize lod = 0; valid && lod < spec.lods.Size(); ++lod) {
        valid = ValidateClothBindings(spec.lods[lod].clothBindings, static_cast<uint32>(lod),
                                      out.data.View(), &failure);
    }

    if (!valid) {
        if (meshFailure != nullptr) {
            *meshFailure = failure;
        }

        return context.Fail(AssetDiagnosticCode::InvalidMeshData, valid.Error(), failure.index);
    }

    for (usize index = 0; index < spec.clothing.Size(); ++index) {
        auto opened =
            OpenTyped(context, spec.clothing[index].physicsAsset, TypeIdOf<PhysicsAsset>(), index);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        if (!out.physics.TryPushBack(opened.Value())) {
            return OutOfMemory(context);
        }
    }

    return Result<void>::Success();
}

// 메시 천을 명세 값으로 다시 만든다(6.7.3절 6 — 비우고 천마다 더해 복사한 뒤 physics asset을
// 건다).
Result<void> WriteCloths(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle output, StructRefArray<ClothingData>& target,
                         const OpenedCloths& cloths) noexcept {
    if (auto cleared = registry.ClearElements(access, output, target); !cleared) {
        return cleared;
    }

    for (usize index = 0; index < cloths.data.Size(); ++index) {
        auto added = registry.AddElement(access, output, target);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        ClothingData& cloth = target[added.Value()];
        if (auto copied = CopyClothingDataWithMasks(*cloths.data[index], cloth); !copied) {
            return copied;
        }

        if (auto set = registry.SetElementReference(access, output, target, added.Value(),
                                                    cloth.physicsAsset, cloths.physics[index]);
            !set) {
            return set;
        }
    }

    return Result<void>::Success();
}

// 재임포트 보존: 옛 천의 lodMap을 새 LOD에 맞춘다(남는 LOD의 칸은 새 번호로 옮기고 새 칸은
// ClothNoLod, 쓰던 칸을 버리면 Warning ClothLodMapTrimmed — detail = 천 번호, 6.7.3절 6).
Result<void> FitClothLodMaps(AssetImportContext& context, StructRefArray<ClothingData>& clothing,
                             const KeptLods& kept) noexcept {
    const usize lodCount = kept.importedCount + kept.lods.Size();
    for (usize index = 0; index < clothing.Size(); ++index) {
        Array<int32>& lodMap = clothing[index].lodMap;
        const usize oldCount = lodMap.Size();
        while (lodMap.Size() < lodCount) {
            if (auto pushed = lodMap.TryPushBack(ClothNoLod); !pushed) {
                return context.Fail(AssetDiagnosticCode::None, pushed.Error());
            }
        }

        // 새 번호는 옛 번호보다 크지 않으므로 앞에서부터 제자리에서 옮긴다.
        bool trimmed = false;
        for (usize old = kept.importedCount; old < oldCount; ++old) {
            const int32 clothLod = lodMap[old];
            const int32 target = kept.NewLodOf(static_cast<int32>(old));
            lodMap[old] = ClothNoLod;
            if (target != mesh_import::NotKept) {
                lodMap[static_cast<usize>(target)] = clothLod;
            } else {
                trimmed = trimmed || clothLod != ClothNoLod;
            }
        }

        while (lodMap.Size() > lodCount) {
            (void)lodMap.TryPopBack();
        }

        if (trimmed) {
            if (auto warned = context.Warn(AssetDiagnosticCode::ClothLodMapTrimmed, index);
                !warned) {
                return warned;
            }
        }
    }

    return Result<void>::Success();
}

// 스켈레톤을 정한다(6.7.3절 2·3): null이면 보조 출력, 아니면 기존·구성원 스켈레톤에 메시 본을
// 맞출 수 있는지 판정한다. out은 메시가 참조할 스켈레톤 대표 객체, needsMerge는 기존 스켈레톤에
// 본을 더해야 하는지다(고치기는 다른 단계가 모두 끝난 뒤 MergeIntoSkeleton — 실패해도 이미 열려
// 있던 스켈레톤에 반쯤 고친 값이 남지 않게).
Result<void> ResolveSkeleton(AssetImportContext& context, const SkeletalMeshImportSpec& spec,
                             const BoneHierarchy& meshBones, Allocator& allocator,
                             SkeletonDiagnostic* skeletonFailure, ObjectHandle& out,
                             bool& needsMerge) noexcept {
    needsMerge = false;
    ObjectRegistry& registry = context.Registry();
    if (spec.skeleton.IsNull()) {
        auto made = context.Output(SkeletonOutputKey, TypeIdOf<Skeleton>());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        SkeletonImportSpec skeleton;
        skeleton.bones = spec.bones;
        if (auto imported = ImportSkeleton(context, made.Value(), skeleton, skeletonFailure);
            !imported) {
            return imported;
        }

        out = made.Value();
        return Result<void>::Success();
    }

    const uint64 position = spec.slots.Size() * ReferencesPerSlot;
    auto opened = OpenTyped(context, spec.skeleton, TypeIdOf<Skeleton>(), position);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    // 판정(읽기 Borrow 안 — 고치기 전에 놓는다).
    uint32 added = 0;
    uint32 firstMissing = SkeletonNoIndex;
    {
        auto borrowed = registry.Resolve<Skeleton>(context.Access(), opened.Value());
        if (!borrowed) {
            return context.Fail(AssetDiagnosticCode::None, borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return context.Fail(AssetDiagnosticCode::None, value.Error());
        }

        const Skeleton& skeleton = *value.Value();
        BoneMergeResult merged(allocator);
        SkeletonDiagnostic diagnostic;
        if (auto result = MergeBoneHierarchy(skeleton.bones, meshBones, merged, &diagnostic);
            !result) {
            return SkeletonFail(context, diagnostic, result.Error(), skeletonFailure);
        }

        added = merged.addedBones;
        const usize existing = skeleton.bones.bones.Size();
        for (usize bone = 0; bone < merged.meshToMerged.Size(); ++bone) {
            if (static_cast<usize>(merged.meshToMerged[bone]) >= existing) {
                firstMissing = static_cast<uint32>(bone);
                break;
            }
        }
    }

    out = opened.Value();
    if (added == 0) {
        return Result<void>::Success();
    }

    // 묶음 구성원 스켈레톤은 고치지 않는다(그 구성원의 임포터가 만든다 — 6.7.3절 3 (b)).
    for (usize index = 0; index < context.GroupSize(); ++index) {
        if (context.MemberAsset(index) == spec.skeleton) {
            SkeletonDiagnostic missing;
            missing.code = AssetDiagnosticCode::SkeletonMismatch;
            missing.error = ErrorCode::InvalidArgument;
            missing.issue = SkeletonIssue::MissingSkeletonBones;
            missing.role = BoneHierarchyRole::Mesh;
            missing.index = firstMissing;
            return SkeletonFail(context, missing, ErrorCode::InvalidArgument, skeletonFailure);
        }
    }

    needsMerge = true;
    return Result<void>::Success();
}

// skeleton의 가상 본 이름을 out에 더한다.
Result<void> CollectVirtualBones(AssetImportContext& context, ObjectHandle skeleton,
                                 Array<Name>& out) noexcept {
    auto borrowed = context.Registry().Resolve<Skeleton>(context.Access(), skeleton);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    for (const VirtualBone& bone : value.Value()->virtualBones) {
        if (auto added = out.TryPushBack(bone.name); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 기존 스켈레톤에 모자란 본을 더한다(UE MergeAllBonesToBoneTree — 함께 저장, A2f4). 병합 뒤
// ValidateSkeleton으로 본다(병합은 본 계층만 보므로 가상 본·소켓과의 겹침은 여기서 잡는다 —
// 위반이면 InvalidSkeletonData, 이미 열려 있던 스켈레톤이면 고친 값이 메모리에 dirty로 남는다: A2f4
// 계약).
Result<void> MergeIntoSkeleton(AssetImportContext& context, const SkeletalMeshImportSpec& spec,
                               const BoneHierarchy& meshBones, NamePool& names,
                               Allocator& allocator, SkeletonDiagnostic* skeletonFailure) noexcept {
    ObjectRegistry& registry = context.Registry();
    auto editable = context.EditAsset(spec.skeleton);
    if (!editable) {
        return Result<void>::Failure(editable.Error());
    }

    auto borrowed = registry.ResolveForWrite<Skeleton>(context.Access(), editable.Value());
    if (!borrowed) {
        return context.Fail(AssetDiagnosticCode::None, borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return context.Fail(AssetDiagnosticCode::None, value.Error());
    }

    BoneMergeResult merged(allocator);
    SkeletonDiagnostic diagnostic;
    if (auto applied = MergeBonesIntoSkeleton(*value.Value(), meshBones, {}, merged, &diagnostic);
        !applied) {
        return SkeletonFail(context, diagnostic, applied.Error(), skeletonFailure);
    }

    if (auto valid = ValidateSkeleton(*value.Value(), names, allocator, &diagnostic); !valid) {
        return SkeletonFail(context, diagnostic, valid.Error(), skeletonFailure);
    }

    return Result<void>::Success();
}

} // namespace skeletal_mesh_import

Result<void> ImportSkeletalMesh(AssetImportContext& context, ObjectHandle output,
                                const SkeletalMeshImportSpec& spec, MeshDiagnostic* meshFailure,
                                SkeletonDiagnostic* skeletonFailure) noexcept {
    using namespace skeletal_mesh_import;
    ObjectRegistry& registry = context.Registry();
    const ObjectAccessContext& access = context.Access();
    NamePool* names = registry.Names();
    if (names == nullptr) {
        return context.Fail(AssetDiagnosticCode::None, ErrorCode::InvalidArgument);
    }

    auto outputType = registry.AcquireType(access, output);
    if (!outputType) {
        return context.Fail(AssetDiagnosticCode::None, outputType.Error());
    }

    if (outputType.Value().Id() != TypeIdOf<SkeletalMesh>()) {
        return context.Fail(AssetDiagnosticCode::TypeMismatch, ErrorCode::TypeMismatch);
    }

    Allocator& allocator = registry.ObjectAllocator();

    // 1. 검증(저장 전에 모두 — 6.7.3절 5).
    if (spec.lods.IsEmpty() || spec.lods.Size() > SkeletalMeshMaxLods) {
        return Invalid(context, spec.lods.Size());
    }

    for (usize index = 0; index < spec.lods.Size(); ++index) {
        if (spec.lods[index].source == nullptr && spec.lods[index].bakedSource == nullptr) {
            return Invalid(context, index);
        }
    }

    BoneHierarchy bones(allocator);
    if (auto built = BuildBones(context, *names, spec, allocator, bones, skeletonFailure); !built) {
        return built;
    }

    if (auto valid =
            ValidateMeshes(context, spec, static_cast<uint32>(bones.bones.Size()), meshFailure);
        !valid) {
        return valid;
    }

    InternedNames interned(allocator);
    PerPlatformInt32 minLod(allocator);
    if (auto named = InternNames(context, *names, spec, bones, allocator, minLod, interned);
        !named) {
        return named;
    }

    OpenedSlots slots(allocator);
    if (auto opened = OpenSlots(context, spec, slots); !opened) {
        return opened;
    }

    // 천(6.7.3절 6): 보존 재임포트면 명세 천·바인딩을 버리고 옛 천을 둔다.
    const bool reimport = context.IsExistingOutput(output);
    const bool keepSettings = reimport && !spec.replaceSettingsOnReimport;
    OpenedCloths cloths(allocator);
    if (!keepSettings) {
        if (auto opened = OpenCloths(context, spec, static_cast<uint32>(bones.bones.Size()),
                                     meshFailure, cloths);
            !opened) {
            return opened;
        }
    }

    // 메시 물리 에셋과 LOD 설정 에셋이다(보존 재임포트면 옛 참조를 둔다).
    ObjectHandle physics{};
    ObjectHandle lodSettings{};
    if (!keepSettings) {
        auto opened = OpenTyped(context, spec.physicsAsset, TypeIdOf<PhysicsAsset>(),
                                spec.slots.Size() * ReferencesPerSlot + 1);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        physics = opened.Value();
        auto settings = OpenTyped(context, spec.lodSettings, TypeIdOf<SkeletalMeshLodSettings>(),
                                  spec.slots.Size() * ReferencesPerSlot + 2);
        if (!settings) {
            return Result<void>::Failure(settings.Error());
        }

        lodSettings = settings.Value();
    }

    // 2. 스켈레톤(보조 출력·참조·본 더하기).
    ObjectHandle skeleton{};
    bool needsMerge = false;
    if (auto resolved =
            ResolveSkeleton(context, spec, bones, allocator, skeletonFailure, skeleton, needsMerge);
        !resolved) {
        return resolved;
    }

    // 남길 소켓의 부모가 될 수 있는 가상 본이다.
    Array<Name> virtualBones(allocator);
    if (keepSettings) {
        if (auto collected = CollectVirtualBones(context, skeleton, virtualBones); !collected) {
            return context.Fail(AssetDiagnosticCode::None, collected.Error());
        }
    }

    // 파일로 따로 넣은 morph target을 새 원본으로 옮긴다(Docs/Design/MeshEditor 17.10절 MX9f3 4).
    Array<KeptLodMorphs> keptMorphs(allocator);
    if (keepSettings) {
        if (auto kept =
                KeepImportedMorphs(context, output, *names, spec.lods, allocator, keptMorphs);
            !kept) {
            return kept;
        }
    }

    // 3. 원본 → 출력 패키지 bulk.
    Array<SkeletalMeshSourceLod> lods(allocator);
    if (auto reserved = lods.TryReserve(spec.lods.Size()); !reserved) {
        return context.Fail(AssetDiagnosticCode::None, reserved.Error());
    }

    for (usize index = 0; index < spec.lods.Size(); ++index) {
        const SkeletalMeshImportLod& source = spec.lods[index];
        SkeletalMeshSourceLod lod(allocator);
        const MeshSource* lodSource = source.source;
        const MeshSource* lodBaked = source.bakedSource;
        for (KeptLodMorphs& kept : keptMorphs) {
            if (kept.lod == index) {
                (kept.baked ? lodBaked : lodSource) = &kept.source;
                lod.morphFiles = Move(kept.files);
            }
        }

        lod.hasSource = source.source != nullptr;
        lod.hasBakedSource = source.bakedSource != nullptr;
        lod.importedWithBase = true;
        if (lod.hasSource) {
            if (auto stored = mesh_import::StoreMesh(context, output, *names, *lodSource,
                                                     lod.source, allocator);
                !stored) {
                return context.Fail(AssetDiagnosticCode::None, stored.Error(), index);
            }
        }

        if (lod.hasBakedSource) {
            if (auto stored = mesh_import::StoreMesh(context, output, *names, *lodBaked,
                                                     lod.bakedSource, allocator);
                !stored) {
                return context.Fail(AssetDiagnosticCode::None, stored.Error(), index);
            }
        }

        lod.build = source.build;
        lod.reduction = source.reduction;
        lod.screenSize = Move(interned.screens[index]);
        lod.lodHysteresis = source.lodHysteresis;
        lod.weightOfPrioritization = source.weightOfPrioritization;
        lod.supportUniformlyDistributedSampling = source.supportUniformlyDistributedSampling;
        lod.bonesToRemove = Move(interned.removes[index]);
        lod.bonesToPrioritize = Move(interned.prioritizes[index]);
        if (!lod.lodMaterialMap.TryAppend(source.lodMaterialMap) ||
            !lod.sectionsToPrioritize.TryAppend(source.sectionsToPrioritize) ||
            !lod.bakePose.TryAssign(source.bakePose, {}) ||
            !lod.bakePoseOverride.TryAssign(source.bakePoseOverride, {}) ||
            (!keepSettings && !lod.clothBindings.TryAppend(source.clothBindings))) {
            return OutOfMemory(context);
        }

        (void)lods.TryPushBack(Move(lod));
    }

    // 파일 LOD 뒤에 있던 따로 넣은 LOD·생성 LOD를 남긴다(Docs/Design/MeshEditor 10장 MXD19).
    KeptLods keptLods(allocator);
    Array<RemappedLodSource> remapped(allocator);
    if (keepSettings) {
        if (auto kept = KeepSkeletalLods(context, output, *names, bones, lods.Size(), allocator,
                                         keptLods, remapped);
            !kept) {
            return kept;
        }
    }

    // 4. 필드 쓰기(재임포트는 사용자 편집을 보존 — 6.7.3절 5).
    auto borrowed = registry.ResolveForWrite<SkeletalMesh>(access, output);
    if (!borrowed) {
        return context.Fail(AssetDiagnosticCode::None, borrowed.Error());
    }

    auto value = borrowed.Value().Get();
    if (!value) {
        return context.Fail(AssetDiagnosticCode::None, value.Error());
    }

    SkeletalMesh& mesh = *value.Value();
    Array<PreservedSlot> oldSlots(allocator);
    if (reimport) {
        if (auto collected = mesh_import::CollectSlots(mesh.materialSlots, oldSlots); !collected) {
            return context.Fail(AssetDiagnosticCode::None, collected.Error());
        }
    }

    // 남는 LOD와 섹션 정보가 쓰는 옛 슬롯도 남기고, 슬롯 번호를 새 번호로 고친다.
    Result<void> step = Result<void>::Success();
    KeptSlots keptSlots(allocator);
    Array<MeshSectionInfoEntry> sections(allocator);
    if (keepSettings) {
        step = mesh_import::MatchKeptSlots(oldSlots.View(), interned.imported.View(), keptLods,
                                           allocator, keptSlots);
        if (step) {
            step = mesh_import::KeepSectionInfo(mesh.sectionInfo.View(), spec.sectionInfo, keptLods,
                                                keptSlots, sections);
        }
    }

    const auto keepMap = [&keptSlots](Array<int32>& map) noexcept {
        for (int32& slot : map) {
            auto kept = keptSlots.Keep(slot);
            if (!kept) {
                return Result<void>::Failure(kept.Error());
            }

            slot = kept.Value();
        }

        return Result<void>::Success();
    };

    // 원본 LOD: 데이터는 새 값, 설정은 옛 LOD가 있으면 보존.
    for (usize index = 0;
         keepSettings && step && index < lods.Size() && index < mesh.sourceLods.Size(); ++index) {
        const SkeletalMeshSourceLod& old = mesh.sourceLods[index];
        SkeletalMeshSourceLod& lod = lods[index];
        lod.build = old.build;
        if (mesh_import::KeepsReduction(old, index)) {
            lod.reduction = old.reduction;
        }

        lod.lodHysteresis = old.lodHysteresis;
        lod.weightOfPrioritization = old.weightOfPrioritization;
        lod.supportUniformlyDistributedSampling = old.supportUniformlyDistributedSampling;
        step = mesh_import::CopyPerPlatform(old.screenSize, lod.screenSize);
        lod.lodMaterialMap.Clear();
        lod.bonesToRemove.Clear();
        lod.bonesToPrioritize.Clear();
        lod.sectionsToPrioritize.Clear();
        if (step) {
            step = lod.lodMaterialMap.TryAppend(old.lodMaterialMap.View());
        }

        if (step) {
            step = keepMap(lod.lodMaterialMap);
        }

        if (step) {
            step = lod.bonesToRemove.TryAppend(old.bonesToRemove.View());
        }

        if (step) {
            step = lod.bonesToPrioritize.TryAppend(old.bonesToPrioritize.View());
        }

        if (step) {
            step = lod.sectionsToPrioritize.TryAppend(old.sectionsToPrioritize.View());
        }

        if (step) {
            step = lod.bakePose.TryAssign(old.bakePose);
        }

        if (step) {
            step = lod.bakePoseOverride.TryAssign(old.bakePoseOverride);
        }

        // 옛 천 바인딩(같은 원본 LOD 번호 — UE RestoreClothingFromBackup).
        if (step) {
            step = lod.clothBindings.TryAppend(old.clothBindings.View());
        }
    }

    // 남는 LOD가 쓰는 슬롯까지 모두 정한 뒤, 메시를 고치기 전에 수를 본다.
    for (usize index = 0; step && index < keptLods.lods.Size(); ++index) {
        for (const int32 slot : mesh.sourceLods[keptLods.lods[index]].lodMaterialMap) {
            if (auto kept = keptSlots.Keep(slot); !kept) {
                step = Result<void>::Failure(kept.Error());
                break;
            }
        }
    }

    if (step && spec.slots.Size() + keptSlots.appended.Size() > SkeletalMeshMaxMaterialSlots) {
        return Invalid(context, spec.slots.Size() + keptSlots.appended.Size());
    }

    // 남는 LOD: 옛 값을 옮기고 번호(축소 기준 LOD·슬롯)와, 본이 바뀌었으면 원본을 고친다.
    if (step) {
        step = lods.TryReserve(lods.Size() + keptLods.lods.Size());
    }

    for (usize index = 0; step && index < keptLods.lods.Size(); ++index) {
        SkeletalMeshSourceLod& lod = mesh.sourceLods[keptLods.lods[index]];
        lod.reduction.baseLod = keptLods.NewBaseLodOf(lod.reduction.baseLod);
        if (!remapped.IsEmpty()) {
            lod.source = Move(remapped[index].source);
            lod.bakedSource = Move(remapped[index].bakedSource);
        }

        step = keepMap(lod.lodMaterialMap);
        (void)lods.TryPushBack(Move(lod));
    }

    // 가중치 프로필: 목록은 명세(원본의 데이터), 같은 이름의 옛 기본 프로필 설정은 보존.
    for (usize index = 0; keepSettings && step && index < interned.profiles.Size(); ++index) {
        SkinWeightProfileInfo& profile = interned.profiles[index];
        for (const SkinWeightProfileInfo& old : mesh.skinWeightProfiles) {
            if (old.name == profile.name) {
                step = mesh_import::CopyPerPlatform(old.defaultProfile, profile.defaultProfile);
                if (step) {
                    step = mesh_import::CopyPerPlatform(old.defaultProfileFromLod,
                                                        profile.defaultProfileFromLod);
                }

                break;
            }
        }
    }

    // 소켓: 보존이면 부모가 새 메시의 본이나 스켈레톤의 가상 본인 옛 소켓을 두고 명세의 새 이름만
    // 더한다(BoneSocket에 임포트 표시가 없다 — UE SkeletalMeshImportUtils의 소켓 복원도 본이 남은
    // 소켓만 되살린다).
    Array<BoneSocket> sockets(allocator);
    for (usize index = 0; step && keepSettings && index < mesh.sockets.Size(); ++index) {
        const BoneSocket& old = mesh.sockets[index];
        bool holds = FindBoneIndex(bones, old.boneName) != NoParentBone;
        for (const Name& bone : virtualBones) {
            holds = holds || bone == old.boneName;
        }

        if (holds) {
            step = sockets.TryPushBack(old);
        }
    }

    for (usize index = 0; step && index < spec.sockets.Size(); ++index) {
        bool present = false;
        for (const BoneSocket& socket : sockets) {
            present = present || socket.name == interned.sockets[index];
        }

        if (present) {
            continue;
        }

        const SkeletonImportSocket& source = spec.sockets[index];
        BoneSocket socket;
        socket.name = interned.sockets[index];
        socket.boneName = interned.socketBones[index];
        socket.relativeLocation = source.relativeLocation;
        socket.relativeRotation = source.relativeRotation;
        socket.relativeScale = source.relativeScale;
        socket.forceAlwaysAnimated = source.forceAlwaysAnimated;
        step = sockets.TryPushBack(socket);
    }

    // 커브 정보: 보존이면 스켈레톤과 같은 규칙으로 합친다(6.7.3절 5).
    if (step && keepSettings) {
        step = MergeCurveInfos(mesh.curves, interned.curves);
    }

    if (step && keepSettings) {
        step = RemapClothBones(mesh.clothing, mesh.bones, bones);
    }

    if (!step) {
        return context.Fail(AssetDiagnosticCode::None, step.Error());
    }

    mesh.bones = Move(bones);
    mesh.sourceLods = Move(lods);
    if (keepSettings) {
        mesh.sectionInfo = Move(sections);
    } else if (!reimport || !spec.sectionInfo.IsEmpty()) {
        mesh.sectionInfo.Clear();
        step = mesh.sectionInfo.TryAppend(spec.sectionInfo);
    }

    if (step) {
        step = mesh_import::WriteSlots(
            registry, access, output, mesh.materialSlots, oldSlots.View(), interned.imported.View(),
            interned.slots.View(), slots.materials.View(), slots.overlays.View(),
            slots.densities.View(), keepSettings, keptSlots.appended.View());
    }

    if (step) {
        step = registry.SetReference(access, output, mesh.skeleton, skeleton);
    }

    if (step && !keepSettings) {
        step = registry.SetReference(access, output, mesh.physicsAsset, physics);
    }

    if (step && !keepSettings) {
        step = registry.SetReference(access, output, mesh.lodSettings, lodSettings);
    }

    if (step && !keepSettings) {
        step = WriteCloths(registry, access, output, mesh.clothing, cloths);
    }

    if (!step) {
        return context.Fail(AssetDiagnosticCode::None, step.Error());
    }

    if (keepSettings) {
        if (auto fitted = FitClothLodMaps(context, mesh.clothing, keptLods); !fitted) {
            return fitted;
        }
    }

    // 두 파일의 기록은 남는다(Docs/Design/MeshEditor 11장 MXD22).
    mesh.contentSources.last = SkeletalMeshContent::All;
    mesh.sockets = Move(sockets);
    mesh.skinWeightProfiles = Move(interned.profiles);
    if (!keepSettings) {
        mesh.curves = Move(interned.curves);
        mesh.samplingRegions = Move(interned.regions);
        mesh.positiveBoundsExtension = spec.positiveBoundsExtension;
        mesh.negativeBoundsExtension = spec.negativeBoundsExtension;
        minLod.defaultValue = spec.minLod;
        mesh.minLod = Move(minLod);
        mesh.virtualGeometry = spec.virtualGeometry;
    }

    SkeletalMeshRenderData empty(allocator);
    mesh.renderData = Move(empty);

    // 5. 기존 스켈레톤 고치기(마지막 — 6.7.3절 3).
    if (needsMerge) {
        return MergeIntoSkeleton(context, spec, mesh.bones, *names, allocator, skeletonFailure);
    }

    return Result<void>::Success();
}

} // namespace rocks
