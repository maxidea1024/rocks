#include <EnginePlume/SkeletalMeshPortIssues.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumePortFieldCopy.h"

#include <Animation/BoneHierarchy.h>
#include <Animation/Skeleton.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/SkeletalMeshPort.generated.h>
#include <EnginePlume/SkeletalMeshPort.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRegionSampling.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSamplingRegion.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <Mesh/SkeletalMesh/SkinnedRenderLod.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>

// SkeletalMesh 포트의 편집기 문제 판정이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.9절 — UE GetFeedback 2843).
namespace rocks {

namespace {

using plume_port_fields::NameText;

// 이름 None의 표시 글이다(UE FName None).
constexpr StringView NoneText = "None";

// 판정 하나의 문맥이다: 포트 pool·메시 쪽 값·결과 목록.
struct IssueContext {
    NamePool* portNames;
    const SkeletalMeshPortIssueMesh& found;
    Array<SkeletalMeshPortIssue>& out;
};

Result<void> AddIssue(Array<SkeletalMeshPortIssue>& out, SkeletalMeshPortIssueKind kind,
                      StringView detail = StringView()) noexcept {
    auto added = out.TryEmplaceBack(out.GetAllocator());
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    added.Value()->kind = kind;
    if (auto copied = added.Value()->detail.TryAppend(detail); !copied) {
        (void)out.TryPopBack();
        return copied;
    }

    return Result<void>::Success();
}

// 포트 칸 이름 name의 글(None이면 "None")을 text에, 메시 pool의 같은 이름을 meshName에 둔다.
// 메시 pool에 없으면(None 포함) found가 거짓이다. 찾기의 NotFound 밖 오류(ShuttingDown 등)는
// 돌려준다(없음으로 바꾸지 않는다 — PUD350).
Result<void> PortNameInMesh(const IssueContext& context, Name name, String& text, Name& meshName,
                            bool& found) noexcept {
    text.Clear();
    if (auto copied = NameText(context.portNames, name, text); !copied) {
        return copied;
    }

    found = false;
    if (text.IsEmpty()) {
        return text.TryAppend(NoneText);
    }

    auto looked = context.found.names->TryFind(text.View());
    if (!looked) {
        return looked.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                     : Result<void>::Failure(looked.Error());
    }

    meshName = looked.Value();
    found = true;
    return Result<void>::Success();
}

// list 끝에 separator와 name을 더한다(list가 비었으면 separator 없이 — separator가 앞에 늘 붙는
// 꼴이면 always를 참으로).
Result<void> AppendListed(String& list, StringView separator, StringView name,
                          bool always = false) noexcept {
    if (always || !list.IsEmpty()) {
        if (auto added = list.TryAppend(separator); !added) {
            return added;
        }
    }

    return list.TryAppend(name);
}

// 1. 천 섹션: 편집 데이터면 어느 원본 LOD의 clothBindings, 아니면 렌더 LOD clothSections(UE
// HasActiveClothingAssets).
bool HasClothing(const SkeletalMesh& mesh) noexcept {
    if (!mesh.sourceLods.IsEmpty()) {
        for (const SkeletalMeshSourceLod& lod : mesh.sourceLods) {
            if (!lod.clothBindings.IsEmpty()) {
                return true;
            }
        }

        return false;
    }

    for (const SkinnedRenderLod& lod : mesh.renderData.lods) {
        if (!lod.clothSections.IsEmpty()) {
            return true;
        }
    }

    return false;
}

// 메시 영역 중 이름이 name인 첫 영역 번호다(없으면 −1).
int32 FindMeshRegion(const SkeletalMesh& mesh, Name name) noexcept {
    for (usize index = 0; index < mesh.samplingRegions.Size(); ++index) {
        if (mesh.samplingRegions[index].name == name) {
            return static_cast<int32>(index);
        }
    }

    return -1;
}

// 영역 region의 LOD와 쓸 수 있는지다(3번 항목): 쿠킹 영역 표가 메시 영역 표와 길이가 같으면 쿠킹
// lod(렌더 번호)와 삼각형 있음, 아니면(에디터 패키지·낡은 쿠킹 값) 원본 lodIndex(−1은 마지막 원본
// LOD — 편집 데이터가 없으면 마지막 렌더 LOD)다. 원본 lodIndex가 −1 미만이거나 LOD 수 이상이면
// 쓸 수 없다(쿠킹이 lod −1로 두어 초기화가 NoTriangles로 실패한다).
struct RegionUse {
    int32 lod = -1;
    bool empty = false;
};

RegionUse UseOf(const SkeletalMesh& mesh, usize region) noexcept {
    RegionUse use;
    if (mesh.renderData.samplingRegions.Size() == mesh.samplingRegions.Size()) {
        const SkeletalMeshRegionSampling& cooked = mesh.renderData.samplingRegions[region];
        use.lod = cooked.lod;
        use.empty = cooked.triangles.IsEmpty();
        return use;
    }

    const int32 lodIndex = mesh.samplingRegions[region].lodIndex;
    const usize count =
        !mesh.sourceLods.IsEmpty() ? mesh.sourceLods.Size() : mesh.renderData.lods.Size();
    use.lod = lodIndex == -1 ? static_cast<int32>(count) - 1 : lodIndex;
    use.empty = lodIndex < -1 || lodIndex >= static_cast<int32>(count);
    return use;
}

// 2·3. 표본 영역.
Result<void> CheckRegions(const IssueContext& context, const SkeletalMeshPort& settings) noexcept {
    const SkeletalMesh& mesh = *context.found.mesh;
    Allocator& allocator = context.out.GetAllocator();
    String missing(allocator);
    String usable(allocator);
    String text(allocator);
    bool unusable = false;
    bool any = false;
    RegionUse first;
    for (const Name name : settings.samplingRegions) {
        Name meshName;
        bool found = false;
        if (auto read = PortNameInMesh(context, name, text, meshName, found); !read) {
            return read;
        }

        const int32 region = found ? FindMeshRegion(mesh, meshName) : -1;
        if (region < 0) {
            if (auto added = AppendListed(missing, ", ", text.View()); !added) {
                return added;
            }

            continue;
        }

        if (auto added = AppendListed(usable, ", ", text.View()); !added) {
            return added;
        }

        const RegionUse use = UseOf(mesh, static_cast<usize>(region));
        unusable = unusable || use.empty || (any && use.lod != first.lod);
        if (!any) {
            first = use;
            any = true;
        }
    }

    if (!missing.IsEmpty()) {
        if (auto added = AddIssue(context.out, SkeletalMeshPortIssueKind::MissingSamplingRegions,
                                  missing.View());
            !added) {
            return added;
        }
    }

    if (unusable) {
        return AddIssue(context.out, SkeletalMeshPortIssueKind::SamplingRegionsUnusable,
                        usable.View());
    }

    return Result<void>::Success();
}

// 메시 뼈 bone이 원본 LOD lod에서 빠지는가다(그 뼈나 조상이 bonesToRemove에 있음 — UE
// BonesToRemove는 자식도 뺀다). 계층은 검증된 것이다(부모 번호가 자기보다 작음).
bool RemovedIn(const BoneHierarchy& bones, const SkeletalMeshSourceLod& lod, int32 bone) noexcept {
    for (int32 at = bone; at != NoParentBone;
         at = bones.bones[static_cast<usize>(at)].parentIndex) {
        const Name name = bones.bones[static_cast<usize>(at)].name;
        for (const Name removed : lod.bonesToRemove) {
            if (removed == name) {
                return true;
            }
        }
    }

    return false;
}

// 메시 뼈 bone이 모든 LOD에 남는가다(편집 데이터면 원본 LOD bonesToRemove, 아니면 렌더 LOD
// requiredBones — UE IsBoneRequiredInAllLODs).
bool RawBoneInAllLods(const SkeletalMesh& mesh, int32 bone) noexcept {
    if (!mesh.sourceLods.IsEmpty()) {
        for (const SkeletalMeshSourceLod& lod : mesh.sourceLods) {
            if (RemovedIn(mesh.bones, lod, bone)) {
                return false;
            }
        }

        return true;
    }

    for (const SkinnedRenderLod& lod : mesh.renderData.lods) {
        bool required = false;
        for (const uint16 index : lod.requiredBones) {
            required = required || index == static_cast<uint16>(bone);
        }

        if (!required) {
            return false;
        }
    }

    return true;
}

// 이름 name(메시 pool)의 뼈가 모든 LOD에 남는가다. 메시 뼈가 아니면 스켈레톤 가상 뼈 중 앞
// virtualOk.Size()개에서 같은 이름의 첫 가상 뼈의 virtualOk 값이다(PUD384 — 가상 뼈의 원본·대상은
// 앞 가상 뼈일 수 있다).
bool BoneInAllLods(const SkeletalMeshPortIssueMesh& found, Span<const bool> virtualOk,
                   Name name) noexcept {
    const SkeletalMesh& mesh = *found.mesh;
    const int32 bone = FindBoneIndex(mesh.bones, name);
    if (bone != NoParentBone) {
        return RawBoneInAllLods(mesh, bone);
    }

    if (found.skeleton == nullptr) {
        return false;
    }

    const Array<VirtualBone>& virtuals = found.skeleton->virtualBones;
    for (usize index = 0; index < virtualOk.Size(); ++index) {
        if (virtuals[index].name == name) {
            return virtualOk[index];
        }
    }

    return false;
}

// 6. 필터 뼈. 가상 뼈마다 남는지를 앞에서부터 한 번 채운다(가상 뼈 i는 앞 i개만 본다 — 사슬이
// 길어도 가상 뼈마다 두 번 찾는다).
Result<void> CheckFilteredBones(const IssueContext& context,
                                const SkeletalMeshPort& settings) noexcept {
    Allocator& allocator = context.out.GetAllocator();
    const SkeletalMesh& mesh = *context.found.mesh;
    // 원본 LOD 길은 부모를 따라간다: 빌린 메시의 계층이 불변식을 어기면 그 오류다.
    if (!mesh.sourceLods.IsEmpty()) {
        if (auto valid = ValidateBoneHierarchy(mesh.bones, allocator); !valid) {
            return valid;
        }
    }

    Array<bool> virtualOk(allocator);
    if (context.found.skeleton != nullptr) {
        const Array<VirtualBone>& virtuals = context.found.skeleton->virtualBones;
        if (auto reserved = virtualOk.TryReserve(virtuals.Size()); !reserved) {
            return reserved;
        }

        for (const VirtualBone& bone : virtuals) {
            const Span<const bool> earlier(virtualOk.Data(), virtualOk.Size());
            const bool ok = BoneInAllLods(context.found, earlier, bone.sourceBone) &&
                            BoneInAllLods(context.found, earlier, bone.targetBone);
            // 용량은 위에서 잡았다.
            (void)virtualOk.TryPushBack(ok);
        }
    }

    const Span<const bool> allVirtual(virtualOk.Data(), virtualOk.Size());
    String missing(allocator);
    String text(allocator);
    for (const Name name : settings.filteredBones) {
        Name meshName;
        bool found = false;
        if (auto read = PortNameInMesh(context, name, text, meshName, found); !read) {
            return read;
        }

        if (found && BoneInAllLods(context.found, allVirtual, meshName)) {
            continue;
        }

        if (auto added = AppendListed(missing, "\n", text.View(), true); !added) {
            return added;
        }
    }

    if (missing.IsEmpty()) {
        return Result<void>::Success();
    }

    return AddIssue(context.out, SkeletalMeshPortIssueKind::FilteredBonesLodOut, missing.View());
}

} // namespace

Result<void> SkeletalMeshPortIssues(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    ObjectHandle port, const SkeletalMeshPortIssueMesh& mesh,
                                    Array<SkeletalMeshPortIssue>& out) noexcept {
    if (port.IsNull() || (mesh.mesh != nullptr && mesh.names == nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto type = registry.AcquireType(access, port);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (type.Value().Id() != TypeIdOf<SkeletalMeshPort>()) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto borrowed = registry.Resolve<SkeletalMeshPort>(access, port);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto read = borrowed.Value().Get();
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const SkeletalMeshPort& settings = *read.Value();
    const IssueContext context{registry.Names(), mesh, out};
    if (mesh.mesh != nullptr) {
        if (HasClothing(*mesh.mesh)) {
            if (auto added = AddIssue(out, SkeletalMeshPortIssueKind::ClothingSampling); !added) {
                return added;
            }
        }

        if (!settings.samplingRegions.IsEmpty()) {
            if (auto checked = CheckRegions(context, settings); !checked) {
                return checked;
            }
        }
    }

    // UE는 로드된 Actor·미리보기 메시만 있음으로 본다. 판정은 로드하지 않으므로 빈 참조만
    // 본다(PUD361).
    if (settings.sourceActor.IsNull() && settings.defaultMesh.IsNull() &&
        settings.previewMesh.IsNull()) {
        if (auto added = AddIssue(out, SkeletalMeshPortIssueKind::NoMesh); !added) {
            return added;
        }
    }

    if (settings.sourceMode == PlumeSkeletalMeshSourceMode::Default &&
        !settings.defaultMesh.IsNull()) {
        if (auto added = AddIssue(out, SkeletalMeshPortIssueKind::DefaultMeshUnused); !added) {
            return added;
        }
    }

    if (mesh.mesh != nullptr && !settings.filteredBones.IsEmpty()) {
        return CheckFilteredBones(context, settings);
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif
