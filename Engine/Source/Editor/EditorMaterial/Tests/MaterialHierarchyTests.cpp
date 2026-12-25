#include "../Private/Instances/MaterialHierarchy.h"
#include "MaterialInstanceAssetBench.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/InitializerList.h>
#include <Core/Text/String.h>

// 머티리얼의 부모 사슬과 인스턴스를 읽는 시험이다(Docs/Design/MaterialEditor 15.5a절).
namespace material_hierarchy_tests_file {

using namespace rocks;
using namespace material_instance_asset_test;
using editor::MaterialHierarchy;
using editor::MaterialHierarchyItem;

namespace {

constexpr StringView FirstPath = "/Game/Rocks/MI_Alpha";
constexpr StringView SecondPath = "/Game/Rocks/MI_beta";
constexpr StringView InnerPath = "/Game/Rocks/Deep/MI_Inner";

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

// 닫힌 인스턴스는 태그로 읽는다. 목록을 읽어도 패키지를 열지 않는다.
TEST(MaterialHierarchy_ReadsClosedInstancesFromTheIndex) {
    HierarchyRig rig;
    REQUIRE(rig.ok);
    REQUIRE(rig.bench.Packages().Close(rig.inner));
    REQUIRE(rig.bench.Packages().Close(rig.first));
    REQUIRE(rig.bench.Packages().Close(rig.second));
    REQUIRE(rig.Read(rig.bench.rock));
    CHECK(HierarchyRig::Holds(rig.found.instances, {rig.first, rig.second}));
    REQUIRE(rig.Read(rig.inner));
    CHECK(HierarchyRig::Holds(rig.found.parents, {rig.bench.rock, rig.first}));
    CHECK(rig.bench.Packages().Find(rig.first) == nullptr);
    CHECK(rig.bench.Packages().Find(rig.second) == nullptr);
    CHECK(rig.bench.Packages().Find(rig.inner) == nullptr);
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
