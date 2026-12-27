#include "../Private/Apply/MaterialApplyFlow.h"
#include "../Private/Apply/MaterialInstanceApplyErrors.h"
#include "MaterialDiagnosisTestBench.h"

#include <Base/Compiler.h>
#include <Core/Text/StringBuilder.h>
#include <Material/MaterialBase.generated.h>
#include <Material/MaterialInstance.generated.h>
#include <Material/MaterialInstance.h>

// 적용하기 전에 파생 인스턴스를 보는 시험이다(Docs/Design/MaterialEditor MED117).
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_apply_errors_tests_file {

using namespace material_diagnosis_test;
using editor::MaterialApplyErrors;
using editor::MaterialApplyInstanceLimit;

namespace {

constexpr uint64 FirstInstance = 4350;
constexpr StringView MaskPin = "OpacityMask";

// 불투명한 머티리얼이다. OpacityMask에 이은 Normalize는 입력이 없어 Masked에서만 오류다.
struct InstanceApplyBench {
    InstanceApplyBench() noexcept {
        ok = bench.ok && bench.Add(DiagnosedNormalize, "Material.Normalize") &&
             bench.Wire(DiagnosedNormalize, bench.nodes.Intern("Result"), DiagnosedOutput,
                        bench.nodes.Intern(MaskPin));
    }

    bool AddInstance(uint64 number, StringView name) noexcept {
        ObjectRegistry& objects = bench.nodes.set->Registry();
        const uint64 id = FirstInstance + number;
        return bench.nodes.MakeAsset<MaterialInstance>(name, id) &&
               Change(number, [&](MaterialInstance& value) noexcept {
                   return objects
                       .SetReference(bench.nodes.set->Access(), Object(number), value.parent,
                                     bench.material)
                       .IsOk();
               });
    }

    template <typename Edit>
    bool Change(uint64 number, Edit&& edit) noexcept {
        return WithBorrow<MaterialInstance>(bench.nodes.set->Registry(), Object(number),
                                            static_cast<Edit&&>(edit)) &&
               bench.nodes.set->MarkDirty(FixedId(FirstInstance + number));
    }

    bool SetMasked(uint64 number, float clip = 0.5f) noexcept {
        return Change(number, [clip](MaterialInstance& value) noexcept {
            value.traitOverrides.blendMode = BlendMode::Masked;
            value.traitOverrides.opacityMaskClipValue = clip;
            return true;
        });
    }

    ObjectHandle Object(uint64 number) noexcept {
        return RepresentativeOf(*bench.nodes.set, FirstInstance + number);
    }

    bool Read(MaterialApplyErrors& out) noexcept {
        return bench.nodes.project.Rebuild() && bench.diagnosis->Update() &&
               editor::ReadMaterialInstanceApplyErrors(bench.nodes.env.allocator,
                                                       {.packages = *bench.nodes.set,
                                                        .index = bench.nodes.project.index,
                                                        .catalog = bench.nodes.catalog,
                                                        .asset = FixedId(DiagnosedMaterialId),
                                                        .material = bench.material,
                                                        .titles = bench.titles.Get()},
                                                       bench.diagnosis->Diagnostics(), out)
                   .IsOk();
    }

    DiagnosisBench bench;
    bool ok = false;
};

} // namespace

// 머티리얼에는 없고 인스턴스에만 있는 오류를 인스턴스와 노드의 이름으로 알린다. 셰이더를 물려받는
// 인스턴스는 보지 않는다.
TEST(MaterialInstanceApplyErrors_FindsInstanceErrors) {
    InstanceApplyBench rig;
    REQUIRE(rig.ok && rig.AddInstance(0, "MI_Plain") && rig.AddInstance(1, "MI_Masked"));
    MaterialApplyErrors none(rig.bench.nodes.env.allocator);
    REQUIRE(rig.Read(none));
    CHECK(rig.bench.diagnosis->ErrorCount() == 0);
    CHECK(none.instanceCount == 0 && none.instanceLines.IsEmpty() && none.uncheckedInstances == 0);

    REQUIRE(rig.SetMasked(1));
    MaterialApplyErrors errors(rig.bench.nodes.env.allocator);
    REQUIRE(rig.Read(errors));
    CHECK(rig.bench.diagnosis->ErrorCount() == 0 && errors.count == 0);
    REQUIRE(errors.instanceCount == 1u && errors.instanceLines.Size() == 1u);
    const StringView line = errors.instanceLines[0].View();
    CHECK(line.StartsWith("MI_Masked \xE2\x80\x94 "));
    CHECK(line.EndsWith(": Missing input VectorInput"));
}

// 번역이 같은 인스턴스는 하나로 센다. 머티리얼에도 있는 오류는 다시 세지 않는다.
TEST(MaterialInstanceApplyErrors_CountsSameTranslationsOnce) {
    InstanceApplyBench rig;
    REQUIRE(rig.ok && rig.AddInstance(0, "MI_One") && rig.AddInstance(1, "MI_Two") &&
            rig.SetMasked(0) && rig.SetMasked(1));
    MaterialApplyErrors errors(rig.bench.nodes.env.allocator);
    REQUIRE(rig.Read(errors));
    CHECK(errors.instanceCount == 1);

    REQUIRE(rig.bench.Wire(DiagnosedNormalize, rig.bench.nodes.Intern("Result"), DiagnosedOutput,
                           rig.bench.nodes.Intern(EmissivePin)));
    MaterialApplyErrors shared(rig.bench.nodes.env.allocator);
    REQUIRE(rig.Read(shared));
    CHECK(rig.bench.diagnosis->ErrorCount() != 0 && shared.instanceCount == 0);
}

// 상한까지만 번역하고 나머지는 수만 센다. 줄도 앞의 몇 개만 담는다.
TEST(MaterialInstanceApplyErrors_StopsAtTheLimit) {
    constexpr usize ExtraInstances = 2;
    constexpr usize InstanceTotal = MaterialApplyInstanceLimit + ExtraInstances;
    InstanceApplyBench rig;
    REQUIRE(rig.ok);
    for (usize number = 0; number < InstanceTotal; ++number) {
        StringBuilder<> name(rig.bench.nodes.env.allocator);
        // 자르는 값이 다르면 번역도 다르다.
        const float clip = static_cast<float>(number + 1) / static_cast<float>(InstanceTotal + 1);
        REQUIRE(name.TryAppendFormat("MI_Number{}", number) &&
                rig.AddInstance(number, name.View()) && rig.SetMasked(number, clip));
    }

    MaterialApplyErrors errors(rig.bench.nodes.env.allocator);
    REQUIRE(rig.Read(errors));
    CHECK(errors.instanceCount == MaterialApplyInstanceLimit);
    CHECK(errors.instanceLines.Size() == editor::MaterialApplyErrorLines);
    CHECK(errors.uncheckedInstances == ExtraInstances);

    // 상한 뒤에 있어도 이미 본 것과 번역이 같으면 본 것이다.
    REQUIRE(rig.SetMasked(InstanceTotal - 1, 1.0f / static_cast<float>(InstanceTotal + 1)));
    MaterialApplyErrors repeated(rig.bench.nodes.env.allocator);
    REQUIRE(rig.Read(repeated));
    CHECK(repeated.instanceCount == MaterialApplyInstanceLimit);
    CHECK(repeated.uncheckedInstances == ExtraInstances - 1);
}

} // namespace material_instance_apply_errors_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
