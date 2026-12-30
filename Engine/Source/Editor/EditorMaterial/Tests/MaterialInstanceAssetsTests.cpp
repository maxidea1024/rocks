#include "MaterialInstanceAssetBench.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Text/String.h>
#include <MaterialSchema/MaterialTraitEnums.h>

// 머티리얼 인스턴스를 만들고 복사하는 시험과 미리보기 값의 시험이다(Docs/Design/MaterialEditor
// 15.5절).
namespace material_instance_assets_tests_file {

using namespace rocks;
using namespace material_instance_asset_test;
using editor::MaterialPreviewProblem;
using editor::MaterialPreviewValues;
using editor::ReadMaterialInstancePreview;

namespace {

constexpr AssetId OwnMesh{Guid{0x4d4941, 11}};
constexpr AssetId ParentMesh{Guid{0x4d4941, 12}};
constexpr AssetId RootMesh{Guid{0x4d4941, 13}};

} // namespace

// 새 인스턴스는 부모 옆에 "_Inst"를 붙인 이름이고, 차 있으면 번호가 붙는다. 엔진 에셋의 인스턴스는
// /Game에 둔다.
TEST(MaterialInstanceAssets_SuggestsAFreeName) {
    InstanceAssetBench bench;
    REQUIRE(bench.ok);
    String folder(bench.env.allocator);
    String name(bench.env.allocator);
    REQUIRE(editor::SuggestMaterialInstancePath(bench.Session(), bench.rock, folder, name));
    CHECK(folder.View() == "/Game/Rocks" && name.View() == "M_Rock_Inst");

    REQUIRE(!bench.MakeInstance("/Game/Rocks/M_Rock_Inst", bench.rock).IsNull());
    REQUIRE(editor::SuggestMaterialInstancePath(bench.Session(), bench.rock, folder, name));
    CHECK(folder.View() == "/Game/Rocks" && name.View() == "M_Rock_Inst1");

    const AssetIndexEntry* engine = bench.scene.Entry(EngineAssetPath);
    REQUIRE(engine != nullptr);
    REQUIRE(editor::SuggestMaterialInstancePath(bench.Session(), engine->id, folder, name));
    CHECK(folder.View() == "/Game" && name.View() == "M_Engine_Inst");

    CHECK(editor::SuggestMaterialInstancePath(bench.Session(), AssetId{Guid{1, 2}}, folder, name)
              .Error() == ErrorCode::NotFound);
}

// 부모를 주고 만든다. 값의 원본을 주면 덮은 파라미터만 옮기고 속성은 물려받는다.
TEST(MaterialInstanceAssets_CreatesWithParentAndParameters) {
    InstanceAssetBench bench;
    REQUIRE(bench.ok);
    const AssetId instance = bench.MakeInstance(RockInstancePath, bench.rock);
    REQUIRE(!instance.IsNull());
    CHECK(bench.report.path.View() == RockInstancePath);
    CHECK(bench.ParentOf(instance) == bench.rock);
    CHECK(!bench.HasParameter(instance) && !bench.HasTrait(instance));

    // 저장하지 않은 값도 옮긴다.
    REQUIRE(bench.Override(instance));
    const AssetId child = bench.MakeInstance("/Game/Rocks/MI_Child", instance, instance);
    REQUIRE(!child.IsNull());
    CHECK(bench.ParentOf(child) == instance);
    CHECK(bench.HasParameter(child) && !bench.HasTrait(child));
    // 원본은 그대로다.
    CHECK(bench.HasParameter(instance) && bench.HasTrait(instance));

    // 부모 없는 인스턴스도 만든다.
    const AssetId orphan = bench.MakeInstance("/Game/Rocks/MI_Orphan", {});
    REQUIRE(!orphan.IsNull());
    CHECK(bench.ParentOf(orphan).IsNull());

    // 없는 부모면 만들지 않는다.
    CHECK(bench.MakeInstance("/Game/Rocks/MI_Lost", AssetId{Guid{1, 2}}).IsNull());
    CHECK(bench.scene.Entry("/Game/Rocks/MI_Lost") == nullptr);
}

// 부모가 함수면 함수 인스턴스를 만든다. 덮은 파라미터도 옮긴다. 부모가 없으면 준 타입이다.
TEST(MaterialInstanceAssets_CreatesFunctionInstances) {
    InstanceAssetBench bench;
    REQUIRE(bench.ok);
    constexpr StringView FirstPath = "/Game/Rocks/MFI_First";
    const TypeId type = ObjectTypeIdOf<MaterialFunctionInstance>();
    const AssetId function = bench.MakeAsset<MaterialFunction>("/Game/Rocks/MF_Rock");
    const AssetId first = bench.MakeInstance(FirstPath, function);
    REQUIRE(!function.IsNull() && !first.IsNull());
    CHECK(bench.HasType(FirstPath, type) && bench.FunctionParentOf(first) == function);
    REQUIRE(
        bench.With<MaterialFunctionInstance>(first, [&](MaterialFunctionInstance& value) noexcept {
            material::ScalarParameterOverride item(bench.Packages().Registry().ObjectAllocator());
            item.key.ownerAssetId = function;
            item.key.parameterId = MossParameter;
            item.value = MossValue;
            return value.scalarOverrides.TryPushBack(Move(item)).IsOk();
        }));

    const AssetId child = bench.MakeInstance("/Game/Rocks/MFI_Child", first, first);
    REQUIRE(!child.IsNull());
    CHECK(bench.FunctionParentOf(child) == first);
    CHECK(
        bench.With<MaterialFunctionInstance>(child, [&](MaterialFunctionInstance& value) noexcept {
            return value.scalarOverrides.Size() == 1 &&
                   value.scalarOverrides[0].key.ownerAssetId == function &&
                   value.scalarOverrides[0].key.parameterId == MossParameter &&
                   value.scalarOverrides[0].value == MossValue;
        }));

    // 준 값도 덮는다.
    Array<editor::MaterialParameterAssignment> given(bench.env.allocator);
    REQUIRE(given.TryPushBack(editor::MaterialParameterAssignment(bench.env.allocator)));
    given[0].parameter.type = material::MaterialParameterType::Scalar;
    given[0].parameter.key.ownerAssetId = function;
    given[0].parameter.key.parameterId = MossParameter;
    given[0].value.numbers[0] = MossValue;
    const Result<AssetId> filled = editor::CreateMaterialInstance(
        bench.Session(),
        {.path = "/Game/Rocks/MFI_Given", .parent = function, .parameters = given.View()},
        bench.report);
    REQUIRE(filled);
    CHECK(bench.With<MaterialFunctionInstance>(
        filled.Value(), [&](MaterialFunctionInstance& value) noexcept {
            return value.scalarOverrides.Size() == 1 &&
                   value.scalarOverrides[0].key.parameterId == MossParameter &&
                   value.scalarOverrides[0].value == MossValue;
        }));

    const Result<AssetId> orphan = editor::CreateMaterialInstance(
        bench.Session(), {.path = "/Game/Rocks/MFI_Orphan", .type = type}, bench.report);
    REQUIRE(orphan);
    CHECK(bench.HasType("/Game/Rocks/MFI_Orphan", type));
    CHECK(bench.FunctionParentOf(orphan.Value()).IsNull());
}

// 만들기는 되돌리기 하나다.
TEST(MaterialInstanceAssets_CreateIsOneUndo) {
    InstanceAssetBench bench;
    REQUIRE(bench.ok);
    const usize before = bench.Session().History().UndoCount();
    REQUIRE(!bench.MakeInstance(RockInstancePath, bench.rock).IsNull());
    CHECK(bench.Session().History().UndoCount() == before + 1);
    REQUIRE(bench.Session().Undo(bench.report));
    CHECK(bench.scene.Entry(RockInstancePath) == nullptr);
    CHECK(bench.scene.Entry(RockPath) != nullptr);
}

// 복사는 저장하지 않은 편집까지 통째로 옮긴다. 차 있는 경로면 다음 빈 이름이다.
TEST(MaterialInstanceAssets_CopiesEverything) {
    InstanceAssetBench bench;
    REQUIRE(bench.ok);
    const AssetId instance = bench.MakeInstance(RockInstancePath, bench.rock);
    REQUIRE(!instance.IsNull() && bench.Override(instance));
    const Result<AssetId> copied = editor::CopyMaterialInstance(
        bench.Session(), instance, "/Game/Rocks/MI_Copy", bench.report);
    REQUIRE(copied && copied.Value() != instance);
    CHECK(bench.ParentOf(copied.Value()) == bench.rock);
    CHECK(bench.HasParameter(copied.Value()) && bench.HasTrait(copied.Value()));

    const Result<AssetId> again = editor::CopyMaterialInstance(bench.Session(), instance,
                                                               "/Game/Rocks/MI_Copy", bench.report);
    REQUIRE(again && again.Value() != copied.Value());
    CHECK(bench.scene.Entry("/Game/Rocks/MI_Copy1") != nullptr);

    CHECK(editor::CopyMaterialInstance(bench.Session(), AssetId{Guid{1, 2}}, "/Game/Rocks/MI_None",
                                       bench.report)
              .Error() == ErrorCode::NotFound);
}

// 미리보기 메시는 자기 것, 사슬에서 가까운 부모의 것 순서다. 도메인은 사슬 끝 머티리얼의 것이다.
TEST(MaterialInstanceAssets_PreviewFollowsTheChain) {
    InstanceAssetBench bench;
    REQUIRE(bench.ok);
    const AssetId parent = bench.MakeInstance(RockInstancePath, bench.rock);
    const AssetId child = bench.MakeInstance("/Game/Rocks/MI_Child", parent);
    REQUIRE(!parent.IsNull() && !child.IsNull());
    const auto read = [&](AssetId asset) noexcept {
        return ReadMaterialInstancePreview(bench.Packages(), bench.Open(asset));
    };
    CHECK(read(child) == MaterialPreviewValues{});

    REQUIRE(bench.With<Material>(bench.rock, [](Material& value) noexcept {
        value.preview.mesh.assetId = RootMesh;
        value.traits.domain = MaterialDomain::UserInterface;
        return true;
    }));
    CHECK(read(child).mesh == RootMesh && read(child).domain == MaterialDomain::UserInterface);
    const auto setMesh = [&](AssetId asset, AssetId mesh) noexcept {
        return bench.With<MaterialInstance>(asset, [&](MaterialInstance& value) noexcept {
            value.preview.mesh.assetId = mesh;
            return true;
        });
    };
    REQUIRE(setMesh(parent, ParentMesh));
    CHECK(read(child).mesh == ParentMesh && read(parent).mesh == ParentMesh);
    REQUIRE(setMesh(child, OwnMesh));
    CHECK(read(child).mesh == OwnMesh && read(parent).mesh == ParentMesh);
    CHECK(read(child).problem == MaterialPreviewProblem::None);
}

// 부모가 없으면 NoParent, 위의 인스턴스에 부모가 없으면 MissingParent다.
TEST(MaterialInstanceAssets_PreviewTellsWhatIsMissing) {
    InstanceAssetBench bench;
    REQUIRE(bench.ok);
    const AssetId orphan = bench.MakeInstance("/Game/Rocks/MI_Orphan", {});
    const AssetId child = bench.MakeInstance("/Game/Rocks/MI_Child", orphan);
    REQUIRE(!orphan.IsNull() && !child.IsNull());
    CHECK(ReadMaterialInstancePreview(bench.Packages(), bench.Open(orphan)).problem ==
          MaterialPreviewProblem::NoParent);
    CHECK(ReadMaterialInstancePreview(bench.Packages(), bench.Open(child)).problem ==
          MaterialPreviewProblem::MissingParent);
    CHECK(ReadMaterialInstancePreview(bench.Packages(), ObjectHandle{}).problem ==
          MaterialPreviewProblem::MissingParent);
}

} // namespace material_instance_assets_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
