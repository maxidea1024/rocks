#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Animation/BoneHierarchy.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/DebugDrawPort.generated.h>
#include <EnginePlume/DebugDrawPort.h>
#include <EnginePlume/EnginePlumePorts.h>
#include <EnginePlume/SkeletalMeshPort.generated.h>
#include <EnginePlume/SkeletalMeshPort.h>
#include <EnginePlume/SkeletalMeshPortIssues.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.generated.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <Mesh/SkeletalMesh/SkeletalMeshClothBinding.h>
#include <Mesh/SkeletalMesh/SkeletalMeshRegionSampling.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSamplingRegion.h>
#include <Mesh/SkeletalMesh/SkeletalMeshSourceLod.h>
#include <Mesh/SkeletalMesh/SkinnedClothSection.h>
#include <Mesh/SkeletalMesh/SkinnedRenderLod.h>
#include <Meta/GeneratedType.h>
#include <Plume/PlumeCollectPortIssues.h>
#include <Plume/PlumePortIssue.h>
#include <Plume/PlumePortIssueContext.h>
#include <Plume/PlumePortIssueKindDesc.h>
#include <Plume/PlumePortRegistry.h>
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "EnginePlumeSkeletalMeshWorld.h"

// PU8g4e SkeletalMesh 포트 문제 판정 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.9절): 여섯 종류의 조건·차례·detail·고정 값, 편집
// 데이터(원본 LOD)와 쿠킹 렌더 데이터 두 길과 그 우선 규칙, 원본 LOD 범위 밖 영역, 포트 pool과 다른
// 메시 pool의 이름 비교(대소문자 무시), 가상 뼈(PUD384 — 두 길), 메시 없음은 내용 항목을 건너뜀,
// 오류(null·names 없음·다른 class·손상된 뼈 계층·모든 할당 실패 자리).
namespace engine_plume_skeletal_mesh_issue_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_skeletal_mesh_world_test;
using namespace rocks::skeletal_mesh_package_test;
using Kind = SkeletalMeshPortIssueKind;

constexpr uint64 IssueContextHigh = 0x504c534953535545ull;
constexpr uint64 IssueMeshPackage = 81;
constexpr uint64 IssueSkeletonPackage = 82;

// 메시 뼈다: root → spine → arm, root → leg. 원본 LOD 1이 spine(과 자식 arm)을 뺀다. 기준 pose는
// 단위 변환이다(판정이 원본 LOD 길에서 ValidateBoneHierarchy로 계층을 검증한다).
constexpr StringView IssueBones[] = {"root", "spine", "arm", "leg"};
constexpr int32 IssueParents[] = {NoParentBone, 0, 1, 0};
// 영역(이름, 원본 lodIndex)이다. Far는 −1(마지막 원본 LOD = 2)이다. Beyond(3)·Below(−2)는 원본
// LOD 범위 밖이다(쿠킹이 lod −1로 둔다).
struct IssueRegion {
    StringView name;
    int32 lodIndex;
};
constexpr IssueRegion IssueRegions[] = {{"Body", 0}, {"Arms", 0},   {"Mid", 1},   {"Far", -1},
                                        {"Last", 2}, {"Beyond", 3}, {"Below", -2}};
constexpr usize IssueSourceLods = 3;
constexpr usize IssueBoneCount = sizeof(IssueBones) / sizeof(IssueBones[0]);
constexpr usize IssueRegionCount = sizeof(IssueRegions) / sizeof(IssueRegions[0]);

// 포트(World Registry — 이름표 rig.names)와 다른 이름표·Registry의 메시·스켈레톤이다.
struct IssueScene {
    IssueScene() noexcept : meshNames(rig.allocator) {
        ready = rig.ready && meshNames.Initialize().IsOk();
        if (!ready) {
            return;
        }

        registry = static_mesh_package_test::MakeMeshSourceRegistry(
            rig.allocator, rig.types, meshNames, ContextId{IssueContextHigh, 1});
        ready = static_cast<bool>(registry) && MakeAsset<SkeletalMesh>(IssueMeshPackage, 0, mesh) &&
                MakeAsset<Skeleton>(IssueSkeletonPackage, 1, skeleton) && FillBones();
    }

    template <class T>
    bool MakeAsset(uint64 id, usize slot, ObjectHandle& out) noexcept {
        auto package =
            NewPackage(*registry, registry->OwnerAccess(), FixedId(id), PackageKind::Editor);
        if (!package) {
            return false;
        }

        packages[slot] = Move(package.Value());
        out = Make<T>(*registry, GeneratedType<T>::Id(), packages[slot].Handle(), "");
        return !out.IsNull();
    }

    Name MeshName(StringView text) noexcept {
        auto name = meshNames.TryIntern(text);
        return name ? name.Value() : Name();
    }

    bool FillBones() noexcept {
        return EditMesh([&](SkeletalMesh& value) noexcept {
            for (usize index = 0; index < IssueBoneCount; ++index) {
                BoneInfo bone(rig.allocator);
                bone.name = MeshName(IssueBones[index]);
                bone.parentIndex = IssueParents[index];
                if (bone.name.IsNone() || !value.bones.bones.TryPushBack(Move(bone)) ||
                    !value.bones.referencePose.TryPushBack(Transform())) {
                    return false;
                }
            }

            return true;
        });
    }

    template <class Fn>
    bool EditMesh(Fn&& fn) noexcept {
        return WithBorrow<SkeletalMesh>(*registry, mesh, fn);
    }

    template <class Fn>
    bool EditSkeleton(Fn&& fn) noexcept {
        return WithBorrow<Skeleton>(*registry, skeleton, fn);
    }

    // 편집 데이터: 원본 LOD 셋(1이 spine을 뺌)과 영역 다섯(쿠킹 값 없음).
    bool UseEditorData() noexcept {
        return EditMesh([&](SkeletalMesh& value) noexcept {
            for (usize index = 0; index < IssueSourceLods; ++index) {
                if (!value.sourceLods.TryPushBack(SkeletalMeshSourceLod(rig.allocator))) {
                    return false;
                }
            }

            return value.sourceLods[1].bonesToRemove.TryPushBack(MeshName("spine")).IsOk() &&
                   AddRegions(value);
        });
    }

    bool AddRegions(SkeletalMesh& value) noexcept {
        for (const IssueRegion& item : IssueRegions) {
            SkeletalMeshSamplingRegion region(rig.allocator);
            region.name = MeshName(item.name);
            region.lodIndex = item.lodIndex;
            if (!value.samplingRegions.TryPushBack(Move(region))) {
                return false;
            }
        }

        return true;
    }

    // 쿠킹 데이터: 렌더 LOD 둘(requiredBones {root, spine, arm, leg}·{root, leg})과 영역 일곱의
    // 쿠킹 값이다. 원본 LOD 1이 빠지면 쿠킹 MapLodWith가 원본 1·2를 렌더 1로 옮긴다(Mid·Far·Last가
    // 렌더 LOD 1 — 원본 번호로는 다른 Mid·Last를 함께 씀). Arms는 삼각형 없음, Beyond·Below는 lod
    // −1.
    bool UseCookedData() noexcept {
        return EditMesh([&](SkeletalMesh& value) noexcept {
            const uint16 required[2][4] = {{0, 1, 2, 3}, {0, 3, 0, 0}};
            const usize requiredCount[2] = {4, 2};
            for (usize lod = 0; lod < 2; ++lod) {
                auto added = value.renderData.lods.TryEmplaceBack(rig.allocator);
                if (!added) {
                    return false;
                }

                for (usize index = 0; index < requiredCount[lod]; ++index) {
                    if (!added.Value()->requiredBones.TryPushBack(required[lod][index])) {
                        return false;
                    }
                }
            }

            const int32 cookedLods[IssueRegionCount] = {0, 0, 1, 1, 1, -1, -1};
            const bool hasTriangles[IssueRegionCount] = {true, false, true, true,
                                                         true, false, false};
            for (usize index = 0; index < IssueRegionCount; ++index) {
                SkeletalMeshRegionSampling cooked(rig.allocator);
                cooked.lod = cookedLods[index];
                if ((hasTriangles[index] && !cooked.triangles.TryPushBack(0)) ||
                    !value.renderData.samplingRegions.TryPushBack(Move(cooked))) {
                    return false;
                }
            }

            return AddRegions(value);
        });
    }

    SkeletalMeshPortIssueMesh Found(bool withSkeleton = true) noexcept {
        SkeletalMeshPortIssueMesh found;
        found.mesh = Pointer<SkeletalMesh>(*registry, mesh);
        found.skeleton = withSkeleton ? Pointer<Skeleton>(*registry, skeleton) : nullptr;
        found.names = &meshNames;
        return found;
    }

    SkeletalMeshWorldRig rig;
    NamePool meshNames;
    UniquePtr<ObjectRegistry> registry;
    RootRef<Package> packages[2];
    ObjectHandle mesh;
    ObjectHandle skeleton;
    bool ready = false;
};

// 포트 칸 값이다(이름은 포트 이름표 rig.names로 넣는다).
struct PortInput {
    PlumeSkeletalMeshSourceMode mode = PlumeSkeletalMeshSourceMode::Source;
    bool defaultMesh = false;
    bool previewMesh = true;
    std::initializer_list<StringView> regions = {};
    std::initializer_list<StringView> bones = {};
};

// 판정 결과다(ok 거짓이면 포트 만들기·판정 실패).
struct Judged {
    explicit Judged(Allocator& allocator) noexcept : issues(allocator) {
    }

    bool ok = false;
    Array<SkeletalMeshPortIssue> issues;

    bool Is(usize index, Kind kind, StringView detail = StringView()) const noexcept {
        return index < issues.Size() && issues[index].kind == kind &&
               issues[index].detail.View() == detail;
    }
};

bool PortNames(SkeletalMeshWorldRig& rig, std::initializer_list<StringView> texts,
               Array<Name>& out) noexcept {
    for (const StringView text : texts) {
        auto name = rig.names.TryIntern(text);
        if (!name || !out.TryPushBack(name.Value())) {
            return false;
        }
    }

    return true;
}

Judged Judge(IssueScene& scene, const PortInput& input,
             const SkeletalMeshPortIssueMesh& found) noexcept {
    SkeletalMeshWorldRig& rig = scene.rig;
    Judged result(rig.allocator);
    ObjectRegistry& registry = rig.world->Objects();
    auto created =
        registry.NewObject<SkeletalMeshPort>(rig.world->Access(), TypeIdOf<SkeletalMeshPort>());
    if (!created) {
        return result;
    }

    RootRef<SkeletalMeshPort> root = Move(created.Value());
    {
        auto writable =
            registry.ResolveForWrite<SkeletalMeshPort>(rig.world->Access(), root.Handle());
        if (!writable) {
            return result;
        }

        auto pointer = writable.Value().Get();
        if (!pointer) {
            return result;
        }

        SkeletalMeshPort& port = *pointer.Value();
        const AssetId asset = FixedId(IssueMeshPackage);
        port.sourceMode = input.mode;
        if ((input.defaultMesh && !port.defaultMesh.TryAssign(asset, StringView())) ||
            (input.previewMesh && !port.previewMesh.TryAssign(asset, StringView())) ||
            !PortNames(rig, input.regions, port.samplingRegions) ||
            !PortNames(rig, input.bones, port.filteredBones)) {
            return result;
        }
    }

    result.ok = static_cast<bool>(
        SkeletalMeshPortIssues(registry, rig.world->Access(), root.Handle(), found, result.issues));
    if (!result.ok || found.mesh != nullptr) {
        return result;
    }

    // 메시 없는 판정은 편집기 문제 수집(9.23.3절 — 설정 항목만)과 종류·차례·detail이 같아야 한다.
    if (!RegisterEnginePlumePorts()) {
        result.ok = false;
        return result;
    }

    const PlumePortIssueContext context{.registry = registry,
                                        .access = rig.world->Access(),
                                        .port = root.Handle(),
                                        .system = ObjectHandle(),
                                        .compiled = nullptr,
                                        .source = PlumePortIssueNoSource};
    Array<PlumePortIssue> collected(rig.allocator);
    if (!PlumeCollectPortIssues(context, collected) || collected.Size() != result.issues.Size()) {
        result.ok = false;
        return result;
    }

    for (usize index = 0; index < collected.Size(); ++index) {
        if (collected[index].kind != static_cast<uint32>(result.issues[index].kind) ||
            collected[index].detail.View() != result.issues[index].detail.View()) {
            result.ok = false;
        }
    }

    return result;
}

// 메시가 없으면(null) 내용 항목을 건너뛰고 NoMesh·DefaultMeshUnused만 본다(영역·필터 뼈가 있어도).
// 둘의 조건은 StaticMesh 포트와 같다.
TEST(EnginePlumeSkeletalMeshIssue_NoMeshSkipsContent) {
    IssueScene scene;
    REQUIRE(scene.ready);
    const SkeletalMeshPortIssueMesh none;
    const Judged empty =
        Judge(scene, {.previewMesh = false, .regions = {"Gone"}, .bones = {"x"}}, none);
    REQUIRE(empty.ok);
    REQUIRE(empty.issues.Size() == 1);
    CHECK(empty.Is(0, Kind::NoMesh));

    const Judged unused =
        Judge(scene, {.mode = PlumeSkeletalMeshSourceMode::Default, .defaultMesh = true}, none);
    REQUIRE(unused.ok);
    REQUIRE(unused.issues.Size() == 1);
    CHECK(unused.Is(0, Kind::DefaultMeshUnused));

    const Judged other = Judge(
        scene, {.mode = PlumeSkeletalMeshSourceMode::DefaultMeshOnly, .defaultMesh = true}, none);
    REQUIRE(other.ok);
    CHECK(other.issues.IsEmpty());
}

// 영역(편집 데이터): 메시에 없는 이름(메시 이름표에 없는 글·None 포함)은 ", "로 이어 하나, 찾은
// 영역의 원본 LOD가 다르면(−1은 마지막 원본 LOD) 찾은 이름을 ", "로 이어 하나다. 같은 LOD면 없다.
TEST(EnginePlumeSkeletalMeshIssue_RegionsEditorData) {
    IssueScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.UseEditorData());
    const SkeletalMeshPortIssueMesh found = scene.Found();

    const Judged missing = Judge(scene, {.regions = {"Body", "Nowhere", "Arms", "None"}}, found);
    REQUIRE(missing.ok);
    REQUIRE(missing.issues.Size() == 1);
    CHECK(missing.Is(0, Kind::MissingSamplingRegions, "Nowhere, None"));

    const Judged mixed = Judge(scene, {.regions = {"Body", "Mid"}}, found);
    REQUIRE(mixed.ok);
    REQUIRE(mixed.issues.Size() == 1);
    CHECK(mixed.Is(0, Kind::SamplingRegionsUnusable, "Body, Mid"));

    const Judged last = Judge(scene, {.regions = {"Far", "Last"}}, found);
    REQUIRE(last.ok);
    CHECK(last.issues.IsEmpty());

    const Judged lastAndMid = Judge(scene, {.regions = {"Far", "Mid"}}, found);
    REQUIRE(lastAndMid.ok);
    REQUIRE(lastAndMid.issues.Size() == 1);
    CHECK(lastAndMid.Is(0, Kind::SamplingRegionsUnusable, "Far, Mid"));

    const Judged midAndLast = Judge(scene, {.regions = {"Mid", "Last"}}, found);
    REQUIRE(midAndLast.ok);
    REQUIRE(midAndLast.issues.Size() == 1);
    CHECK(midAndLast.Is(0, Kind::SamplingRegionsUnusable, "Mid, Last"));

    // 원본 LOD 범위 밖 lodIndex는 하나만 있어도 쓸 수 없다(초기화가 NoTriangles로 실패).
    for (const StringView outside : {StringView("Beyond"), StringView("Below")}) {
        const Judged alone = Judge(scene, {.regions = {outside}}, found);
        REQUIRE(alone.ok);
        REQUIRE(alone.issues.Size() == 1);
        CHECK(alone.Is(0, Kind::SamplingRegionsUnusable, outside));
    }
}

// 영역(쿠킹 데이터): 쿠킹 lod(렌더 번호)로 비교하고(원본 LOD가 달라도 렌더 LOD가 같으면 함께
// 씀), 쿠킹 삼각형이 없는 영역은 하나만 있어도 쓸 수 없다. 쿠킹 영역 표가 메시 영역 표와 길이가
// 다르면(낡은 쿠킹 값) 모든 영역을 원본 lodIndex로 본다(전부 아니면 전무).
TEST(EnginePlumeSkeletalMeshIssue_RegionsCookedData) {
    IssueScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.UseCookedData());
    const SkeletalMeshPortIssueMesh found = scene.Found();

    const Judged together = Judge(scene, {.regions = {"Mid", "Last"}}, found);
    REQUIRE(together.ok);
    CHECK(together.issues.IsEmpty());

    const Judged empty = Judge(scene, {.regions = {"Arms"}}, found);
    REQUIRE(empty.ok);
    REQUIRE(empty.issues.Size() == 1);
    CHECK(empty.Is(0, Kind::SamplingRegionsUnusable, "Arms"));

    const Judged apart = Judge(scene, {.regions = {"Body", "Mid"}}, found);
    REQUIRE(apart.ok);
    REQUIRE(apart.issues.Size() == 1);
    CHECK(apart.Is(0, Kind::SamplingRegionsUnusable, "Body, Mid"));

    const Judged beyond = Judge(scene, {.regions = {"Beyond"}}, found);
    REQUIRE(beyond.ok);
    REQUIRE(beyond.issues.Size() == 1);
    CHECK(beyond.Is(0, Kind::SamplingRegionsUnusable, "Beyond"));

    // 영역을 하나 더해 쿠킹 표가 짧아지면 원본 lodIndex 길이다: Arms(원본 0)도 Body와 함께 쓴다.
    const Judged cookedEmpty = Judge(scene, {.regions = {"Body", "Arms"}}, found);
    REQUIRE(cookedEmpty.ok);
    REQUIRE(cookedEmpty.issues.Size() == 1);
    CHECK(cookedEmpty.Is(0, Kind::SamplingRegionsUnusable, "Body, Arms"));
    REQUIRE(scene.EditMesh([&](SkeletalMesh& value) noexcept {
        SkeletalMeshSamplingRegion extra(scene.rig.allocator);
        extra.name = scene.MeshName("Extra");
        return value.samplingRegions.TryPushBack(Move(extra)).IsOk();
    }));
    const Judged stale = Judge(scene, {.regions = {"Body", "Arms"}}, found);
    REQUIRE(stale.ok);
    CHECK(stale.issues.IsEmpty());
}

// 천: 편집 데이터면 어느 원본 LOD의 clothBindings, 쿠킹 데이터면 렌더 LOD clothSections다.
TEST(EnginePlumeSkeletalMeshIssue_Clothing) {
    IssueScene editor;
    REQUIRE(editor.ready);
    REQUIRE(editor.UseEditorData());
    const Judged none = Judge(editor, {}, editor.Found());
    REQUIRE(none.ok);
    CHECK(none.issues.IsEmpty());
    REQUIRE(editor.EditMesh([](SkeletalMesh& value) noexcept {
        return value.sourceLods[2].clothBindings.TryPushBack(SkeletalMeshClothBinding{}).IsOk();
    }));
    const Judged bound = Judge(editor, {}, editor.Found());
    REQUIRE(bound.ok);
    REQUIRE(bound.issues.Size() == 1);
    CHECK(bound.Is(0, Kind::ClothingSampling));

    IssueScene cooked;
    REQUIRE(cooked.ready);
    REQUIRE(cooked.UseCookedData());
    REQUIRE(cooked.EditMesh([](SkeletalMesh& value) noexcept {
        return value.renderData.lods[1].clothSections.TryPushBack(SkinnedClothSection{}).IsOk();
    }));
    const Judged section = Judge(cooked, {}, cooked.Found());
    REQUIRE(section.ok);
    REQUIRE(section.issues.Size() == 1);
    CHECK(section.Is(0, Kind::ClothingSampling));
}

// 필터 뼈(편집 데이터): 원본 LOD bonesToRemove의 뼈와 자손(spine·arm), 메시에 없는 이름은 "\n" +
// 이름으로 모인다. 가상 뼈는 원본·대상 뼈가 모두 남으면 통과(앞 가상 뼈를 원본으로 써도), 원본이
// 빠지면 알리고, 뒤 가상 뼈를 원본으로 쓰면 찾지 못한다(고리 없음). 스켈레톤이 없으면 가상 뼈
// 이름은 모두 알린다(UE와 같다).
TEST(EnginePlumeSkeletalMeshIssue_FilteredBonesEditorData) {
    IssueScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.UseEditorData());
    struct Virtual {
        StringView name;
        StringView source;
        StringView target;
    };
    const Virtual virtuals[] = {{"VB leg_root", "leg", "root"},
                                {"VB arm_leg", "arm", "leg"},
                                {"VB chain", "VB leg_root", "root"},
                                {"VB early", "VB late", "root"},
                                {"VB late", "leg", "root"}};
    REQUIRE(scene.EditSkeleton([&](Skeleton& value) noexcept {
        for (const Virtual& item : virtuals) {
            VirtualBone bone;
            bone.name = scene.MeshName(item.name);
            bone.sourceBone = scene.MeshName(item.source);
            bone.targetBone = scene.MeshName(item.target);
            if (!value.virtualBones.TryPushBack(bone)) {
                return false;
            }
        }

        return true;
    }));

    const PortInput input{.bones = {"leg", "arm", "spine", "nope", "VB leg_root", "VB arm_leg",
                                    "VB chain", "VB early", "VB late"}};
    const Judged judged = Judge(scene, input, scene.Found());
    REQUIRE(judged.ok);
    REQUIRE(judged.issues.Size() == 1);
    CHECK(judged.Is(0, Kind::FilteredBonesLodOut, "\narm\nspine\nnope\nVB arm_leg\nVB early"));

    const Judged noSkeleton = Judge(scene, input, scene.Found(false));
    REQUIRE(noSkeleton.ok);
    REQUIRE(noSkeleton.issues.Size() == 1);
    CHECK(
        noSkeleton.Is(0, Kind::FilteredBonesLodOut,
                      "\narm\nspine\nnope\nVB leg_root\nVB arm_leg\nVB chain\nVB early\nVB late"));

    const Judged kept = Judge(scene, {.bones = {"root", "leg"}}, scene.Found());
    REQUIRE(kept.ok);
    CHECK(kept.issues.IsEmpty());
}

// 필터 뼈(쿠킹 데이터): 렌더 LOD requiredBones에 없는 LOD가 하나라도 있으면 알린다.
TEST(EnginePlumeSkeletalMeshIssue_FilteredBonesCookedData) {
    IssueScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.UseCookedData());
    const Judged judged = Judge(scene, {.bones = {"root", "spine", "leg", "arm"}}, scene.Found());
    REQUIRE(judged.ok);
    REQUIRE(judged.issues.Size() == 1);
    CHECK(judged.Is(0, Kind::FilteredBonesLodOut, "\nspine\narm"));

    // 가상 뼈도 렌더 LOD requiredBones로 본다(원본·대상 모두 남아야 함).
    REQUIRE(scene.EditSkeleton([&](Skeleton& value) noexcept {
        VirtualBone kept;
        kept.name = scene.MeshName("VB leg_root");
        kept.sourceBone = scene.MeshName("leg");
        kept.targetBone = scene.MeshName("root");
        VirtualBone lost;
        lost.name = scene.MeshName("VB arm_leg");
        lost.sourceBone = scene.MeshName("arm");
        lost.targetBone = scene.MeshName("leg");
        return value.virtualBones.TryPushBack(kept).IsOk() &&
               value.virtualBones.TryPushBack(lost).IsOk();
    }));
    const Judged virtuals = Judge(scene, {.bones = {"VB leg_root", "VB arm_leg"}}, scene.Found());
    REQUIRE(virtuals.ok);
    REQUIRE(virtuals.issues.Size() == 1);
    CHECK(virtuals.Is(0, Kind::FilteredBonesLodOut, "\nVB arm_leg"));
}

// 이름 비교는 pool 사이에서도 ASCII 대소문자를 무시한다(Name 규칙): 포트 "LEG"·"Root"는 메시
// "leg"·"root"이고, 알릴 때는 포트 글 그대로다.
TEST(EnginePlumeSkeletalMeshIssue_NamesIgnoreCase) {
    IssueScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.UseEditorData());
    const Judged judged =
        Judge(scene, {.regions = {"BODY", "arms"}, .bones = {"LEG", "Root", "ARM"}}, scene.Found());
    REQUIRE(judged.ok);
    REQUIRE(judged.issues.Size() == 1);
    CHECK(judged.Is(0, Kind::FilteredBonesLodOut, "\nARM"));
}

// 원본 LOD 길의 필터 뼈 판정은 빌린 메시의 뼈 계층을 검증한다: 부모 번호가 범위 밖이거나 자기
// 이상이면(고리) ValidateBoneHierarchy의 오류(InvalidArgument)이고 그 뒤 항목은 내지 않는다.
TEST(EnginePlumeSkeletalMeshIssue_CorruptHierarchy) {
    for (const int32 parent : {7, 2}) {
        IssueScene scene;
        REQUIRE(scene.ready);
        REQUIRE(scene.UseEditorData());
        REQUIRE(scene.EditMesh([&](SkeletalMesh& value) noexcept {
            value.bones.bones[1].parentIndex = parent;
            return true;
        }));
        const Judged judged = Judge(scene, {.bones = {"arm"}}, scene.Found());
        CHECK(!judged.ok);
        CHECK(judged.issues.IsEmpty());

        // 필터 뼈가 없으면 계층을 보지 않는다.
        const Judged plain = Judge(scene, {}, scene.Found());
        CHECK(plain.ok);
    }
}

// 할당 실패: N번째 할당에서 실패시키며(1부터) 모든 자리를 지난다. 실패하면 OutOfMemory이고 out에는
// 완성된 앞 항목만 있다(detail 할당 실패는 더한 원소를 되돌린다). 끝내 성공한 결과는 실패 없는
// 결과와 같다.
TEST(EnginePlumeSkeletalMeshIssue_AllocationFailures) {
    IssueScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.UseEditorData());
    ObjectRegistry& registry = scene.rig.world->Objects();
    const ObjectAccessContext& access = scene.rig.world->Access();
    auto created = registry.NewObject<SkeletalMeshPort>(access, TypeIdOf<SkeletalMeshPort>());
    REQUIRE(created);
    RootRef<SkeletalMeshPort> root = Move(created.Value());
    {
        auto writable = registry.ResolveForWrite<SkeletalMeshPort>(access, root.Handle());
        REQUIRE(writable);
        auto pointer = writable.Value().Get();
        REQUIRE(pointer);
        REQUIRE(pointer.Value()->previewMesh.TryAssign(FixedId(IssueMeshPackage), StringView()));
        REQUIRE(PortNames(scene.rig, {"Gone"}, pointer.Value()->samplingRegions));
        REQUIRE(PortNames(scene.rig, {"arm"}, pointer.Value()->filteredBones));
    }

    const SkeletalMeshPortIssueMesh found = scene.Found();
    const Kind kinds[] = {Kind::MissingSamplingRegions, Kind::FilteredBonesLodOut};
    const StringView details[] = {"Gone", "\narm"};
    bool succeeded = false;
    for (usize attempt = 1; attempt <= 64 && !succeeded; ++attempt) {
        test::NFailAllocator failingAllocator(scene.rig.allocator);
        failingAllocator.FailFromAttempt(attempt);
        Array<SkeletalMeshPortIssue> issues(failingAllocator);
        auto judged = SkeletalMeshPortIssues(registry, access, root.Handle(), found, issues);
        succeeded = static_cast<bool>(judged);
        if (!succeeded) {
            CHECK(judged.Error() == ErrorCode::OutOfMemory);
        }

        REQUIRE(issues.Size() <= 2);
        CHECK((succeeded ? issues.Size() == 2 : true));
        for (usize index = 0; index < issues.Size(); ++index) {
            CHECK(issues[index].kind == kinds[index]);
            CHECK(issues[index].detail.View() == details[index]);
        }
    }

    CHECK(succeeded);
}

// 차례: 여섯 종류는 SkeletalMeshPortIssueKind 차례로 나고 앞 것이 있어도 뒤 것을 본다(NoMesh와
// DefaultMeshUnused는 함께 나지 않아 DefaultMeshUnused 쪽). out 끝에 더한다.
TEST(EnginePlumeSkeletalMeshIssue_OrderAndAppend) {
    IssueScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.UseEditorData());
    REQUIRE(scene.EditMesh([](SkeletalMesh& value) noexcept {
        return value.sourceLods[0].clothBindings.TryPushBack(SkeletalMeshClothBinding{}).IsOk();
    }));
    const PortInput input{.mode = PlumeSkeletalMeshSourceMode::Default,
                          .defaultMesh = true,
                          .regions = {"Gone", "Body", "Mid"},
                          .bones = {"arm"}};
    const Judged judged = Judge(scene, input, scene.Found());
    REQUIRE(judged.ok);
    REQUIRE(judged.issues.Size() == 5);
    CHECK(judged.Is(0, Kind::ClothingSampling));
    CHECK(judged.Is(1, Kind::MissingSamplingRegions, "Gone"));
    CHECK(judged.Is(2, Kind::SamplingRegionsUnusable, "Body, Mid"));
    CHECK(judged.Is(3, Kind::DefaultMeshUnused));
    CHECK(judged.Is(4, Kind::FilteredBonesLodOut, "\narm"));

    ObjectRegistry& registry = scene.rig.world->Objects();
    auto created = registry.NewObject<SkeletalMeshPort>(scene.rig.world->Access(),
                                                        TypeIdOf<SkeletalMeshPort>());
    REQUIRE(created);
    RootRef<SkeletalMeshPort> root = Move(created.Value());
    Array<SkeletalMeshPortIssue> issues(scene.rig.allocator);
    REQUIRE(issues.TryEmplaceBack(scene.rig.allocator));
    issues[0].kind = Kind::FilteredBonesLodOut;
    REQUIRE(SkeletalMeshPortIssues(registry, scene.rig.world->Access(), root.Handle(),
                                   SkeletalMeshPortIssueMesh{}, issues));
    REQUIRE(issues.Size() == 2);
    CHECK(issues[0].kind == Kind::FilteredBonesLodOut);
    CHECK(issues[1].kind == Kind::NoMesh);
}

// 포트 문제 모으기(PU8h — 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.3절): 메시 없이 부르므로 설정
// 항목만 난다(천·영역·필터 뼈가 있어도 — 메시 내용 항목은 PU16 미리보기 몫, PUD413). 종류 테이블은
// 여섯 모두(천은 Info), DefaultMeshUnused 고침은 defaultMesh를 비운다.
TEST(EnginePlumeSkeletalMeshIssue_CollectAndFix) {
    IssueScene scene;
    REQUIRE(scene.ready);
    REQUIRE(RegisterEnginePlumePorts().IsOk());
    REQUIRE(scene.UseEditorData());
    ObjectRegistry& registry = scene.rig.world->Objects();
    const ObjectAccessContext access = scene.rig.world->Access();
    auto created = registry.NewObject<SkeletalMeshPort>(access, TypeIdOf<SkeletalMeshPort>());
    REQUIRE(created);
    RootRef<SkeletalMeshPort> root = Move(created.Value());
    {
        auto writable = registry.ResolveForWrite<SkeletalMeshPort>(access, root.Handle());
        REQUIRE(writable);
        SkeletalMeshPort& port = *writable.Value().Get().Value();
        port.sourceMode = PlumeSkeletalMeshSourceMode::Default;
        REQUIRE(port.defaultMesh.TryAssign(FixedId(IssueMeshPackage), StringView()));
        REQUIRE(PortNames(scene.rig, {"Gone"}, port.samplingRegions));
        REQUIRE(PortNames(scene.rig, {"arm"}, port.filteredBones));
    }

    const PlumePortIssueContext context{.registry = registry,
                                        .access = access,
                                        .port = root.Handle(),
                                        .system = ObjectHandle(),
                                        .compiled = nullptr,
                                        .source = PlumePortIssueNoSource};
    Array<PlumePortIssue> issues(scene.rig.allocator);
    REQUIRE(PlumeCollectPortIssues(context, issues));
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0].kind == static_cast<uint32>(Kind::DefaultMeshUnused));
    CHECK(issues[0].detail.IsEmpty());
    const PlumeTypeId type = issues[0].portType;
    const PlumePortClassDesc* desc = PlumePortRegistry::Find(type);
    REQUIRE(desc != nullptr);
    CHECK(desc->issueKinds.Size() == 6);
    for (uint32 kind = 0; kind < 6; ++kind) {
        CHECK(PlumePortRegistry::FindIssueKind(type, kind) != nullptr);
    }

    // 종류 글: 키·원문이 비지 않고 키가 겹치지 않는다(9.23.7절 KindText — 이 모듈 포트 몫).
    for (usize index = 0; index < desc->issueKinds.Size(); ++index) {
        const PlumePortIssueKindDesc& kind = desc->issueKinds[index];
        CHECK((!kind.summary.key.IsEmpty() && !kind.message.key.IsEmpty() &&
               !kind.summary.source.IsEmpty() && !kind.message.source.IsEmpty()));
        CHECK(kind.summary.key != kind.message.key);
        for (usize other = 0; other < index; ++other) {
            CHECK(desc->issueKinds[other].summary.key != kind.summary.key);
            CHECK(desc->issueKinds[other].message.key != kind.message.key);
        }
    }

    CHECK(PlumePortRegistry::FindIssueKind(type, static_cast<uint32>(Kind::ClothingSampling))
              ->severity == PlumePortIssueSeverity::Info);
    const PlumePortIssueKindDesc* unused = PlumePortRegistry::FindIssueKind(type, issues[0].kind);
    REQUIRE((unused != nullptr && unused->fix != nullptr));
    REQUIRE(unused->fix(context, issues[0]));
    issues.Clear();
    REQUIRE(PlumeCollectPortIssues(context, issues));
    REQUIRE(issues.Size() == 1);
    CHECK(issues[0].kind == static_cast<uint32>(Kind::NoMesh));
}

// 종류 값은 저장·표시 표가 기대는 고정 번호다(UE 항목 차례).
TEST(EnginePlumeSkeletalMeshIssue_KindValues) {
    CHECK(static_cast<uint8>(Kind::ClothingSampling) == 0);
    CHECK(static_cast<uint8>(Kind::MissingSamplingRegions) == 1);
    CHECK(static_cast<uint8>(Kind::SamplingRegionsUnusable) == 2);
    CHECK(static_cast<uint8>(Kind::NoMesh) == 3);
    CHECK(static_cast<uint8>(Kind::DefaultMeshUnused) == 4);
    CHECK(static_cast<uint8>(Kind::FilteredBonesLodOut) == 5);
}

// 오류: null port·메시가 있는데 names 없음 InvalidArgument, 다른 포트 class TypeMismatch(out은
// 그대로), 문제 목록 할당 실패 OutOfMemory(out 빔).
TEST(EnginePlumeSkeletalMeshIssue_Errors) {
    IssueScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = scene.rig.world->Objects();
    const ObjectAccessContext& access = scene.rig.world->Access();
    Array<SkeletalMeshPortIssue> issues(scene.rig.allocator);

    auto nullPort = SkeletalMeshPortIssues(registry, access, ObjectHandle{},
                                           SkeletalMeshPortIssueMesh{}, issues);
    CHECK((!nullPort && nullPort.Error() == ErrorCode::InvalidArgument));

    auto created = registry.NewObject<SkeletalMeshPort>(access, TypeIdOf<SkeletalMeshPort>());
    REQUIRE(created);
    RootRef<SkeletalMeshPort> root = Move(created.Value());
    SkeletalMeshPortIssueMesh nameless = scene.Found();
    nameless.names = nullptr;
    auto noNames = SkeletalMeshPortIssues(registry, access, root.Handle(), nameless, issues);
    CHECK((!noNames && noNames.Error() == ErrorCode::InvalidArgument));

    auto other = registry.NewObject<DebugDrawPort>(access, TypeIdOf<DebugDrawPort>());
    REQUIRE(other);
    RootRef<DebugDrawPort> otherRoot = Move(other.Value());
    auto mismatch = SkeletalMeshPortIssues(registry, access, otherRoot.Handle(),
                                           SkeletalMeshPortIssueMesh{}, issues);
    CHECK((!mismatch && mismatch.Error() == ErrorCode::TypeMismatch));
    CHECK(issues.IsEmpty());

    test::NFailAllocator failingAllocator(scene.rig.allocator);
    Array<SkeletalMeshPortIssue> failing(failingAllocator);
    failingAllocator.FailFromAttempt(1);
    auto outOfMemory = SkeletalMeshPortIssues(registry, access, root.Handle(),
                                              SkeletalMeshPortIssueMesh{}, failing);
    CHECK((!outOfMemory && outOfMemory.Error() == ErrorCode::OutOfMemory));
    CHECK(failing.IsEmpty());
}

} // namespace engine_plume_skeletal_mesh_issue_tests_file

#endif
