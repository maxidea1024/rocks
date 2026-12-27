#include "../Private/Instances/MaterialDerivedInstances.h"
#include "../Private/Instances/MaterialHierarchy.h"
#include "../Private/PlatformStats/MaterialPlatformColumn.h"
#include "MaterialInstanceAssetBench.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/DerivedAssetBuildContext.h>
#include <AssetDatabase/DerivedAssetDescription.h>
#include <AssetDatabase/DerivedAssetGenerator.h>
#include <AssetDatabase/DerivedAssetGeneratorTable.h>
#include <AssetDatabase/DerivedAssetResolve.h>
#include <AssetRuntime/DerivedAsset.h>
#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Core/Text/String.h>
#include <Core/Text/StringBuilder.h>
#include <Material/MaterialInstanceTags.h>

// 머티리얼의 부모 사슬과 인스턴스를 읽는 시험이다(Docs/Design/MaterialEditor 15.5a절).
namespace material_hierarchy_tests_file {

using namespace rocks;
using namespace material_instance_asset_test;
using editor::MaterialHierarchy;
using editor::MaterialHierarchyItem;
using editor::MaterialPlatformSubject;

namespace {

constexpr StringView FirstPath = "/Game/Rocks/MI_Alpha";
constexpr StringView SecondPath = "/Game/Rocks/MI_beta";
constexpr StringView InnerPath = "/Game/Rocks/Deep/MI_Inner";

// 만들고 저장한 에셋은 이미 닫혀 있을 수 있다. 열려 있으면 닫는다.
bool CloseAsset(InstanceAssetBench& bench, AssetId asset) noexcept {
    return bench.Packages().Find(asset) == nullptr ||
           static_cast<bool>(bench.Packages().Close(asset));
}

struct HierarchyRig {
    HierarchyRig() noexcept : found(bench.env.allocator) {
        // 이름의 대소문자와 만든 순서가 결과의 순서를 바꾸지 않는다.
        if (bench.ok) {
            second = bench.MakeInstance(SecondPath, bench.rock);
            first = bench.MakeInstance(FirstPath, bench.rock);
            inner = bench.MakeInstance(InnerPath, first);
        }

        ok = !second.IsNull() && !first.IsNull() && !inner.IsNull();
    }

    bool Read(AssetId asset) noexcept {
        return editor::ReadMaterialHierarchy(bench.Packages(), bench.Session().Service().Index(),
                                             asset, found)
            .IsOk();
    }

    static bool Holds(const Array<MaterialHierarchyItem>& items,
                      std::initializer_list<AssetId> wanted) noexcept {
        usize index = 0;
        for (const AssetId asset : wanted) {
            if (index >= items.Size() || items[index].asset != asset) {
                return false;
            }

            ++index;
        }

        return index == items.Size();
    }

    // 머티리얼 아래에서 셰이더를 따로 갖는 인스턴스가 차례대로 wanted인가다.
    bool Derives(std::initializer_list<AssetId> wanted,
                 usize limit = NumericLimits<usize>::Max()) noexcept {
        Array<MaterialPlatformSubject> derived(bench.env.allocator);
        if (!editor::ListMaterialDerivedInstances(
                bench.Packages(), bench.Session().Service().Index(), bench.rock, limit, derived)) {
            return false;
        }

        usize index = 0;
        for (const AssetId asset : wanted) {
            if (index >= derived.Size() || derived[index].asset != asset ||
                derived[index].name.IsEmpty()) {
                return false;
            }

            ++index;
        }

        return index == derived.Size();
    }

    // instance의 부모를 저장하지 않고 바꾼다.
    bool Reparent(AssetId instance, AssetId parent) noexcept {
        const ObjectHandle object = bench.Open(instance);
        const ObjectHandle target = parent.IsNull() ? ObjectHandle{} : bench.Open(parent);
        ObjectRegistry& objects = bench.Packages().Registry();
        return bench.With<MaterialInstance>(instance, [&](MaterialInstance& value) noexcept {
            return objects.SetReference(bench.Packages().Access(), object, value.parent, target)
                .IsOk();
        });
    }

    InstanceAssetBench bench;
    MaterialHierarchy found;
    AssetId first{};
    AssetId second{};
    AssetId inner{};
    bool ok = false;
};

// 원본을 부모로 하는 인스턴스를 파일 없이 만드는 생성기다(지형의 layer 조합과 같은 색인 항목).
class DerivedInstanceGenerator final : public DerivedAssetGenerator {
public:
    StringView Name() const noexcept override {
        return "HierarchyTest";
    }

    uint32 Version() const noexcept override {
        return 1;
    }

    Result<void> Describe(const DerivedAssetRecipeView& recipe,
                          DerivedAssetDescription& out) const noexcept override {
        out.type = ObjectTypeIdOf<MaterialInstance>();
        PackageTag tag(out.tags.GetAllocator());
        StringBuilder<64> parent(out.tags.GetAllocator());
        const bool made = parent.TryAppendFormat("{}", recipe.source.value) &&
                          tag.key.TryAssign(MaterialParentTagKey) &&
                          tag.value.TryAssign(parent.View()) && out.tags.TryPushBack(Move(tag)) &&
                          out.dependencies.TryPushBack(PackageDependencyEntry{
                              recipe.source, PackageDependencyKind::Hard, TypeId{}, false});
        return made ? Result<void>::Success() : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> Build(const DerivedAssetBuildContext&) const noexcept override {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }
};

} // namespace

// 머티리얼에는 바로 아래 인스턴스만 이름 순으로 있다. 인스턴스의 부모는 맨 위 머티리얼부터다.
TEST(MaterialHierarchy_ListsParentsAndInstances) {
    HierarchyRig rig;
    REQUIRE(rig.ok);
    REQUIRE(rig.Read(rig.bench.rock));
    CHECK(rig.found.parents.IsEmpty());
    REQUIRE(HierarchyRig::Holds(rig.found.instances, {rig.first, rig.second}));
    CHECK(rig.found.instances[0].name.View() == "MI_Alpha");
    CHECK(rig.found.instances[0].type == ObjectTypeIdOf<MaterialInstance>());

    REQUIRE(rig.Read(rig.first));
    CHECK(HierarchyRig::Holds(rig.found.parents, {rig.bench.rock}));
    CHECK(HierarchyRig::Holds(rig.found.instances, {rig.inner}));

    REQUIRE(rig.Read(rig.inner));
    REQUIRE(HierarchyRig::Holds(rig.found.parents, {rig.bench.rock, rig.first}));
    CHECK(rig.found.parents[0].type == ObjectTypeIdOf<Material>());
    CHECK(rig.found.parents[0].name.View() == "M_Rock");
    CHECK(rig.found.instances.IsEmpty());
}

// 열린 인스턴스는 저장하지 않은 부모를 따른다. 저장한 파일의 태그보다 앞선다.
TEST(MaterialHierarchy_FollowsUnsavedParents) {
    HierarchyRig rig;
    REQUIRE(rig.ok);
    REQUIRE(rig.Reparent(rig.second, rig.first));
    REQUIRE(rig.Read(rig.bench.rock));
    CHECK(HierarchyRig::Holds(rig.found.instances, {rig.first}));
    REQUIRE(rig.Read(rig.first));
    CHECK(HierarchyRig::Holds(rig.found.instances, {rig.second, rig.inner}));
    REQUIRE(rig.Read(rig.second));
    CHECK(HierarchyRig::Holds(rig.found.parents, {rig.bench.rock, rig.first}));

    REQUIRE(rig.Reparent(rig.second, AssetId{}));
    REQUIRE(rig.Read(rig.second));
    CHECK(rig.found.parents.IsEmpty());
    REQUIRE(rig.Read(rig.first));
    CHECK(HierarchyRig::Holds(rig.found.instances, {rig.inner}));
}

// 고리를 이룬 사슬은 이미 지나온 에셋에서 멈춘다. 연 에셋이 고리 밖에 있어도 같다.
TEST(MaterialHierarchy_StopsAtACycle) {
    HierarchyRig rig;
    REQUIRE(rig.ok);
    REQUIRE(rig.Reparent(rig.first, rig.second) && rig.Reparent(rig.second, rig.first));
    REQUIRE(rig.Read(rig.inner));
    CHECK(HierarchyRig::Holds(rig.found.parents, {rig.second, rig.first}));
    REQUIRE(rig.Read(rig.first));
    CHECK(HierarchyRig::Holds(rig.found.parents, {rig.second}));
}

// 닫힌 인스턴스는 태그로 읽는다. 목록을 읽어도 패키지를 열지 않는다.
TEST(MaterialHierarchy_ReadsClosedInstancesFromTheIndex) {
    HierarchyRig rig;
    REQUIRE(rig.ok);
    REQUIRE(CloseAsset(rig.bench, rig.inner) && CloseAsset(rig.bench, rig.first) &&
            CloseAsset(rig.bench, rig.second));
    REQUIRE(rig.Read(rig.bench.rock));
    CHECK(HierarchyRig::Holds(rig.found.instances, {rig.first, rig.second}));
    REQUIRE(rig.Read(rig.inner));
    CHECK(HierarchyRig::Holds(rig.found.parents, {rig.bench.rock, rig.first}));
    CHECK(rig.bench.Packages().Find(rig.first) == nullptr);
    CHECK(rig.bench.Packages().Find(rig.second) == nullptr);
    CHECK(rig.bench.Packages().Find(rig.inner) == nullptr);
}

// 셰이더를 따로 갖는 인스턴스만 찾는다. 갖지 않은 인스턴스의 아래는 보고, 가진 인스턴스의 아래는
// 보지 않는다.
TEST(MaterialHierarchy_ListsInstancesWithTheirOwnShaders) {
    HierarchyRig rig;
    REQUIRE(rig.ok);
    CHECK(rig.Derives({}));
    REQUIRE(rig.bench.Override(rig.inner));
    CHECK(rig.Derives({rig.inner}));
    REQUIRE(rig.bench.Override(rig.second));
    // 가까운 것이 먼저다.
    CHECK(rig.Derives({rig.second, rig.inner}));
    CHECK(rig.Derives({rig.second}, 1));
    CHECK(rig.Derives({}, 0));
    REQUIRE(rig.bench.Override(rig.first));
    CHECK(rig.Derives({rig.first, rig.second}));
}

// 닫힌 인스턴스는 색인의 태그로 가린다. 열지 않는다.
TEST(MaterialHierarchy_FindsClosedInstancesWithTheirOwnShaders) {
    HierarchyRig rig;
    REQUIRE(rig.ok && rig.bench.Override(rig.second));
    const Result<AssetId> copy = editor::CopyMaterialInstance(
        rig.bench.Session(), rig.second, "/Game/Rocks/MI_Copy", rig.bench.report);
    REQUIRE(copy);
    REQUIRE(CloseAsset(rig.bench, copy.Value()) && CloseAsset(rig.bench, rig.inner) &&
            CloseAsset(rig.bench, rig.first));
    CHECK(rig.Derives({rig.second, copy.Value()}));
    CHECK(rig.bench.Packages().Find(copy.Value()) == nullptr);
    CHECK(rig.bench.Packages().Find(rig.first) == nullptr);
    CHECK(rig.bench.Packages().Find(rig.inner) == nullptr);
}

// 함수도 그렇다: 함수에는 바로 아래 함수 인스턴스가, 함수 인스턴스에는 위의 사슬도 있다. 닫힌 것은
// 태그로 읽는다.
TEST(MaterialHierarchy_ListsFunctionInstances) {
    InstanceAssetBench bench;
    REQUIRE(bench.ok);
    const AssetId function = bench.MakeAsset<MaterialFunction>("/Game/Rocks/MF_Rock");
    const AssetId first = bench.MakeInstance("/Game/Rocks/MFI_Alpha", function);
    const AssetId inner = bench.MakeInstance("/Game/Rocks/MFI_Inner", first);
    REQUIRE(!function.IsNull() && !first.IsNull() && !inner.IsNull());
    MaterialHierarchy found(bench.env.allocator);
    const auto read = [&](AssetId asset) noexcept {
        return editor::ReadMaterialHierarchy(bench.Packages(), bench.Session().Service().Index(),
                                             asset, found)
            .IsOk();
    };
    REQUIRE(read(function));
    CHECK(found.parents.IsEmpty() && HierarchyRig::Holds(found.instances, {first}));
    REQUIRE(read(first));
    CHECK(HierarchyRig::Holds(found.parents, {function}));
    CHECK(HierarchyRig::Holds(found.instances, {inner}));

    REQUIRE(CloseAsset(bench, inner) && CloseAsset(bench, first));
    REQUIRE(read(function));
    REQUIRE(HierarchyRig::Holds(found.instances, {first}));
    CHECK(found.instances[0].type == ObjectTypeIdOf<MaterialFunctionInstance>());
    REQUIRE(read(inner));
    REQUIRE(HierarchyRig::Holds(found.parents, {function, first}));
    CHECK(found.parents[0].type == ObjectTypeIdOf<MaterialFunction>());
    CHECK(bench.Packages().Find(first) == nullptr && bench.Packages().Find(inner) == nullptr);
}

// 파일 없이 만든 파생 인스턴스는 사용자가 만든 것이 아니라 자식으로 보이지 않는다.
TEST(MaterialHierarchy_LeavesOutDerivedInstances) {
    HierarchyRig rig;
    REQUIRE(rig.ok);
    const DerivedInstanceGenerator generator;
    DerivedAssetGeneratorTable generators(rig.bench.env.allocator);
    REQUIRE(generators.Add(generator));
    AssetIndex& index = rig.bench.Session().Service().Index();
    const DerivedAssetRecipeView recipe{generator.Name(), rig.bench.rock, "0"};
    REQUIRE(AddDerivedAsset(index, generators, recipe));
    const Result<AssetId> derived = DerivedAssetId(recipe);
    REQUIRE(derived && index.FindById(derived.Value()));
    REQUIRE(rig.Read(rig.bench.rock));
    CHECK(HierarchyRig::Holds(rig.found.instances, {rig.first, rig.second}));
    CHECK(rig.Derives({}));
}

// 색인에 없는 에셋이면 비었다. 앞에 담긴 것은 지운다.
TEST(MaterialHierarchy_UnknownAssetIsEmpty) {
    HierarchyRig rig;
    REQUIRE(rig.ok);
    REQUIRE(rig.Read(rig.inner));
    REQUIRE(rig.Read(AssetId{Guid{0x4d48, 1}}));
    CHECK(rig.found.parents.IsEmpty() && rig.found.instances.IsEmpty());
}

} // namespace material_hierarchy_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
