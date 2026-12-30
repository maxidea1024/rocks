#include "../Private/Functions/MaterialFunctionInstanceStandIn.h"
#include "../Private/Instances/MaterialInstanceErrors.h"
#include "MaterialDiagnosisTestBench.h"

#include <Base/Compiler.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialFunction.generated.h>
#include <Material/MaterialFunction.h>
#include <Material/MaterialFunctionInstance.generated.h>
#include <Material/MaterialFunctionInstance.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>
#include <Object/NativeClass.h>

// 인스턴스가 쓰는 셰이더의 오류 시험이다(Docs/Design/MaterialEditor 15.5c절): 물려받은 셰이더의
// 주인, 자기 셰이더, 고친 뒤의 갱신.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_errors_tests_file {

using namespace material_diagnosis_test;
using editor::MaterialInstanceErrors;

namespace {

constexpr uint64 ParentInstanceId = 4340;
constexpr uint64 ChildInstanceId = 4341;

// bench의 머티리얼 → 부모 인스턴스 → 자식 인스턴스다.
struct InstanceErrorsBench {
    InstanceErrorsBench() noexcept {
        ok = bench.ok && Make("MI_ErrorParent", ParentInstanceId, bench.material) &&
             Make("MI_ErrorChild", ChildInstanceId, Object(ParentInstanceId));
        if (!ok) {
            return;
        }

        auto made = UniquePtr<MaterialInstanceErrors>::TryMake(
            bench.nodes.env.allocator, bench.nodes.env.allocator, Sources());
        ok = made.IsOk();
        if (ok) {
            errors = Move(made.Value());
        }
    }

    bool Make(StringView name, uint64 id, ObjectHandle parent) noexcept {
        ObjectRegistry& objects = bench.nodes.set->Registry();
        return bench.nodes.MakeAsset<MaterialInstance>(name, id) &&
               WithBorrow<MaterialInstance>(objects, Object(id),
                                            [&](MaterialInstance& value) noexcept {
                                                return objects
                                                    .SetReference(bench.nodes.set->Access(),
                                                                  Object(id), value.parent, parent)
                                                    .IsOk();
                                            }) &&
               bench.nodes.set->MarkDirty(FixedId(id));
    }

    // 셰이더를 따로 갖게 한다.
    bool MakeStatic(uint64 id) noexcept {
        return WithBorrow<MaterialInstance>(bench.nodes.set->Registry(), Object(id),
                                            [](MaterialInstance& value) noexcept {
                                                value.traitOverrides.blendMode = BlendMode::Masked;
                                                return true;
                                            }) &&
               bench.nodes.set->MarkDirty(FixedId(id));
    }

    ObjectHandle Object(uint64 id) noexcept {
        return RepresentativeOf(*bench.nodes.set, id);
    }

    MaterialDiagnosis::Sources Sources() noexcept {
        return {.packages = *bench.nodes.set,
                .catalog = bench.nodes.catalog,
                .material = Object(ChildInstanceId),
                .shaders = &bench.shaders.table,
                .titles = bench.titles.Get()};
    }

    // 자식이 쓰는 셰이더를 brokenLine에서 실패한 것으로 올린다(비면 성공).
    bool Compile(StringView brokenLine) noexcept {
        MaterialDiagnosis diagnosis(bench.nodes.env.allocator, Sources());
        return diagnosis.Update() && bench.shaders.Compile(diagnosis.ShaderSource(), brokenLine);
    }

    DiagnosisBench bench;
    UniquePtr<MaterialInstanceErrors> errors;
    bool ok = false;
};

} // namespace

// 셰이더를 물려받으면 주인은 그것을 가진 머티리얼이다. 컴파일이 성공하면 오류가 사라진다.
TEST(MaterialInstanceErrors_InheritedShader) {
    InstanceErrorsBench rig;
    REQUIRE(rig.ok && rig.bench.AddCustom(BrokenCode));
    MaterialInstanceErrors& errors = *rig.errors;
    CHECK(errors.HasWork(1));
    CHECK(!errors.Update(1));
    CHECK(errors.Count() == 0 && errors.First().IsEmpty() && !errors.HasWork(1));

    REQUIRE(rig.Compile(BrokenCode));
    REQUIRE(errors.HasWork(1));
    CHECK(errors.Update(1) && !errors.HasWork(1));
    CHECK(errors.Count() == 1);
    CHECK(errors.Owner() == FixedId(DiagnosedMaterialId));
    CHECK(errors.OwnerType() == ObjectTypeIdOf<Material>());
    constexpr StringView Expected = ": line 1: broken";
    const StringView first = errors.First();
    REQUIRE(first.ByteCount() > Expected.ByteCount());
    CHECK(StringView(first.Data() + first.ByteCount() - Expected.ByteCount(),
                     Expected.ByteCount()) == Expected);

    // 같은 결과에는 바뀐 것이 없다.
    CHECK(errors.HasWork(2) && !errors.Update(2));
    CHECK(errors.IsOwnerKnown() && errors.ShaderCount() == 0);
    REQUIRE(rig.Compile({}));
    CHECK(errors.Update(2));
    // 물려받은 셰이더는 세지 않는다.
    CHECK(errors.ShaderCount() == 0);
    CHECK(errors.Count() == 0 && errors.Owner().IsNull() && errors.First().IsEmpty());
}

// 정적 override가 있는 가장 가까운 조상이 주인이다. 자기에게 있으면 주인이 없다.
TEST(MaterialInstanceErrors_NearestStaticOwner) {
    InstanceErrorsBench rig;
    REQUIRE(rig.ok && rig.bench.AddCustom(BrokenCode) && rig.MakeStatic(ParentInstanceId));
    MaterialInstanceErrors& errors = *rig.errors;
    REQUIRE(rig.Compile(BrokenCode));
    CHECK(errors.Update(1));
    CHECK(errors.Count() == 1 && errors.Owner() == FixedId(ParentInstanceId));
    CHECK(errors.OwnerType() == ObjectTypeIdOf<MaterialInstance>());

    // 오류의 글이 같아도 주인이 바뀌면 다시 보인다.
    REQUIRE(rig.MakeStatic(ChildInstanceId) && rig.Compile(BrokenCode));
    CHECK(errors.Update(2));
    CHECK(errors.Count() == 1 && errors.Owner().IsNull());

    // 자기 셰이더는 센다.
    REQUIRE(rig.Compile({}));
    CHECK(errors.Update(2));
    CHECK(errors.Count() == 0 && errors.ShaderCount() != 0);
}

// 부모의 그래프가 잘못되면 컴파일하지 않아도 오류다. 부모가 없으면 오류로 보지 않는다.
TEST(MaterialInstanceErrors_GraphErrorsAndNoParent) {
    InstanceErrorsBench rig;
    REQUIRE(rig.ok && rig.bench.Remove(DiagnosedOutput));
    MaterialInstanceErrors& errors = *rig.errors;
    CHECK(errors.Update(1));
    CHECK(errors.Count() == 1 && errors.Owner() == FixedId(DiagnosedMaterialId));

    ObjectRegistry& objects = rig.bench.nodes.set->Registry();
    REQUIRE(WithBorrow<MaterialInstance>(
        objects, rig.Object(ChildInstanceId), [&](MaterialInstance& value) noexcept {
            return objects
                .SetReference(rig.bench.nodes.set->Access(), rig.Object(ChildInstanceId),
                              value.parent, ObjectHandle{})
                .IsOk();
        }));
    REQUIRE(rig.bench.nodes.set->MarkDirty(FixedId(ChildInstanceId)));
    CHECK(errors.Update(2));
    CHECK(errors.Count() == 0 && errors.Owner().IsNull());
}

// 함수 인스턴스의 오류는 임시 객체로 보고 주인은 진짜 에셋이다. 함수를 읽지 못하면 오류로 보지
// 않는다.
TEST(MaterialInstanceErrors_FunctionInstance) {
    DiagnosisBench bench;
    REQUIRE(bench.ok && bench.AddFunctionCustom(SecondFunctionId, BrokenCode, SecondExtra) &&
            bench.WireFunction(SecondFunctionId, DiagnosedCustom, SecondResult));
    EditorPackageSet& set = *bench.nodes.set;
    Allocator& allocator = bench.nodes.env.allocator;
    const ObjectHandle instance = RepresentativeOf(set, FunctionInstanceId);
    editor::MaterialFunctionInstanceStandIn standIn(allocator,
                                                    {.packages = set,
                                                     .catalog = bench.nodes.catalog,
                                                     .instance = instance,
                                                     .asset = FixedId(FunctionInstanceId)});
    REQUIRE(standIn.Refresh());
    const MaterialDiagnosis::Sources sources{.packages = set,
                                             .catalog = bench.nodes.catalog,
                                             .material = instance,
                                             .shaders = &bench.shaders.table,
                                             .titles = bench.titles.Get(),
                                             .edited = FixedId(FunctionInstanceId),
                                             .standIn = &standIn};
    MaterialInstanceErrors errors(allocator, sources, &standIn);
    CHECK(!errors.Update(1) && errors.Count() == 0);
    const auto compile = [&](StringView brokenLine) noexcept {
        MaterialDiagnosis diagnosis(allocator, sources);
        return diagnosis.Update() && bench.shaders.Compile(diagnosis.ShaderSource(), brokenLine);
    };
    REQUIRE(compile(BrokenCode));
    CHECK(errors.Update(1) && errors.Count() != 0);
    CHECK(errors.Owner() == FixedId(SecondFunctionId));
    CHECK(errors.OwnerType() == ObjectTypeIdOf<MaterialFunction>());

    ObjectRegistry& objects = set.Registry();
    REQUIRE(WithBorrow<MaterialFunctionInstance>(
        objects, instance, [&](MaterialFunctionInstance& value) noexcept {
            return objects.SetReference(set.Access(), instance, value.parent, ObjectHandle{})
                .IsOk();
        }));
    REQUIRE(set.MarkDirty(FixedId(FunctionInstanceId)));
    CHECK(errors.Update(2));
    CHECK(errors.Count() == 0 && errors.Owner().IsNull());
}

} // namespace material_instance_errors_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
