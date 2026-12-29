#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Animation/BoneHierarchy.h>
#include <Animation/Skeleton.generated.h>
#include <Animation/Skeleton.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringView.h>
#include <EnginePlume/DebugDrawPort.generated.h>
#include <EnginePlume/DebugDrawPort.h>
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
#include <Object/AssetId.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "EnginePlumeSkeletalMeshWorld.h"

// PU8g4e SkeletalMesh 포트 문제 판정 시험이다(Docs/Design/Plume/09-DataPorts/
// 09.21.9-Pu8g4EditorTestsDecisions.ko.md 9.21.9절): 여섯 종류의 조건·차례·detail, 편집 데이터
// (원본 LOD)와 쿠킹 렌더 데이터 두 길, 포트 pool과 다른 메시 pool의 이름 비교, 가상 뼈(PUD384),
// 메시 없음은 내용 항목을 건너뜀, 오류(null·names 없음·다른 class·할당 실패).
namespace engine_plume_skeletal_mesh_issue_tests_file {

using namespace rocks;
using namespace rocks::engine_plume_skeletal_mesh_world_test;
using namespace rocks::skeletal_mesh_package_test;
using Kind = SkeletalMeshPortIssueKind;

constexpr uint64 IssueContextHigh = 0x504c534953535545ull;
constexpr uint64 IssueMeshPackage = 81;
constexpr uint64 IssueSkeletonPackage = 82;

// 메시 뼈다: root → spine → arm, root → leg. 원본 LOD 1이 spine(과 자식 arm)을 뺀다.
constexpr StringView IssueBones[] = {"root", "spine", "arm", "leg"};
constexpr int32 IssueParents[] = {NoParentBone, 0, 1, 0};
// 영역(이름, 원본 lodIndex)이다. Far는 −1(마지막 원본 LOD = 2)이다.
struct IssueRegion {
    StringView name;
    int32 lodIndex;
};
constexpr IssueRegion IssueRegions[] = {
    {"Body", 0}, {"Arms", 0}, {"Mid", 1}, {"Far", -1}, {"Last", 2}};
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
                if (bone.name.IsNone() || !value.bones.bones.TryPushBack(Move(bone))) {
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

    // 쿠킹 데이터: 렌더 LOD 둘(requiredBones {root, spine, arm, leg}·{root, leg})과 영역 다섯의
    // 쿠킹 값(원본 LOD 1이 빠져 Mid가 렌더 LOD 0 — Body·Mid 함께 쓸 수 있음, Arms는 삼각형 없음).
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

            const int32 cookedLods[IssueRegionCount] = {0, 0, 0, 1, 1};
            const bool hasTriangles[IssueRegionCount] = {true, false, true, true, true};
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
}

// 영역(쿠킹 데이터): 쿠킹 lod(렌더 번호)로 비교하고(원본 LOD가 달라도 렌더 LOD가 같으면 함께
// 씀), 쿠킹 삼각형이 없는 영역은 하나만 있어도 쓸 수 없다.
TEST(EnginePlumeSkeletalMeshIssue_RegionsCookedData) {
    IssueScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.UseCookedData());
    const SkeletalMeshPortIssueMesh found = scene.Found();

    const Judged together = Judge(scene, {.regions = {"Body", "Mid"}}, found);
    REQUIRE(together.ok);
    CHECK(together.issues.IsEmpty());

    const Judged empty = Judge(scene, {.regions = {"Arms"}}, found);
    REQUIRE(empty.ok);
    REQUIRE(empty.issues.Size() == 1);
    CHECK(empty.Is(0, Kind::SamplingRegionsUnusable, "Arms"));

    const Judged apart = Judge(scene, {.regions = {"Body", "Far"}}, found);
    REQUIRE(apart.ok);
    REQUIRE(apart.issues.Size() == 1);
    CHECK(apart.Is(0, Kind::SamplingRegionsUnusable, "Body, Far"));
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
