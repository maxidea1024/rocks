#include "../Private/Functions/MaterialFunctionInstancePreviewWriter.h"
#include "../Private/Functions/MaterialFunctionInstanceSettings.h"
#include "../Private/Functions/MaterialFunctionInstanceStandIn.h"
#include "MaterialFunctionInstanceTestBench.h"

#include <Base/Compiler.h>
#include <AssetDatabase/AssetIndex.h>
#include <Base/InitializerList.h>
#include <Core/Text/String.h>
#include <Object/NativeClass.h>

// 머티리얼 함수 인스턴스의 임시 객체와 편집과 미리보기 사본의 시험이다(Docs/Design/MaterialEditor
// 15.7절).
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

namespace {

using editor::MaterialFunctionInstanceStandIn;

// 자식 인스턴스의 임시 객체다.
struct StandInRig {
    StandInRig() noexcept
        : standIn(bench.env.allocator,
                  {.packages = *bench.set,
                   .catalog = bench.catalog,
                   .instance = RepresentativeOf(*bench.set, ChildFunctionInstanceId),
                   .asset = FixedId(ChildFunctionInstanceId),
                   .applied = &bench.applied}) {
    }

    bool HasAssets(uint64 first, uint64 second) noexcept {
        const Span<const AssetId> assets = standIn.Assets();
        return assets.Size() == 2 && assets[0] == FixedId(first) && assets[1] == FixedId(second);
    }

    // 임시 인스턴스가 스스로 덮은 Gloss다.
    Optional<float> Gloss(ObjectHandle instance) noexcept {
        Optional<float> found;
        CHECK(WithBorrow<MaterialInstance>(
            bench.set->Registry(), instance, [&](MaterialInstance& value) noexcept {
                if (!value.scalarOverrides.IsEmpty()) {
                    CHECK(value.scalarOverrides[0].key.ownerAssetId == FixedId(BaseFunctionId));
                    found = value.scalarOverrides[0].value;
                }

                return true;
            }));
        return found;
    }

    ObjectHandle ParentOf(ObjectHandle instance) noexcept {
        ObjectHandle parent{};
        CHECK(WithBorrow<MaterialInstance>(bench.set->Registry(), instance,
                                           [&](MaterialInstance& value) noexcept {
                                               parent = value.parent.Handle();
                                               return true;
                                           }));
        return parent;
    }

    FunctionInstanceBench bench;
    MaterialFunctionInstanceStandIn standIn;
};

// 쓰지 못한 편집의 마지막 원인이다.
void WatchRejected(MaterialInstanceEditing& editing, ErrorCode& error) noexcept {
    editing.SetOnRejected(MaterialInstanceEditing::RejectedHandler::CreateLambda(
        [&error](StringView, ErrorCode reason) noexcept { error = reason; }));
}

} // namespace

// 임시 객체는 자기 값, 부모들의 값, 함수의 머티리얼로 이어진다. 값만 바꾸면 값만 다시 옮긴다.
TEST(MaterialFunctionInstanceStandIn_KeepsTheLevelsApart) {
    StandInRig rig;
    REQUIRE(rig.bench.ok);
    const Result<ObjectHandle> made = rig.standIn.Refresh();
    REQUIRE(made && made.Value() == rig.standIn.Instance());
    CHECK(rig.HasAssets(ParentFunctionInstanceId, BaseFunctionId));
    CHECK(rig.standIn.Function() == RepresentativeOf(*rig.bench.set, BaseFunctionId));
    CHECK(rig.standIn.FunctionAsset() == FixedId(BaseFunctionId));
    CHECK(rig.standIn.Usage() ==
          Optional<material::MaterialFunctionUsage>(material::MaterialFunctionUsage::General));
    CHECK(!rig.Gloss(made.Value()).HasValue());
    const ObjectHandle parents = rig.ParentOf(made.Value());
    CHECK(rig.Gloss(parents) == Optional<float>(ParentGloss));
    CHECK(WithBorrow<Material>(
        rig.bench.set->Registry(), rig.ParentOf(parents),
        [](Material& value) noexcept { return !value.graph.graphs.IsEmpty(); }));

    REQUIRE(rig.bench.OverrideFunctionScalar(ChildFunctionInstanceId, BaseFunctionId,
                                             GlossParameter, EditedGloss));
    const Result<ObjectHandle> updated = rig.standIn.RefreshValues();
    REQUIRE(updated && updated.Value() == made.Value());
    CHECK(rig.Gloss(updated.Value()) == Optional<float>(EditedGloss));
    CHECK(rig.Gloss(rig.ParentOf(updated.Value())) == Optional<float>(ParentGloss));
}

// 부모가 함수면 부모들의 자리가 없다. 부모가 없으면 임시 인스턴스에도 부모가 없다. 도는 사슬은
// 오류다.
TEST(MaterialFunctionInstanceStandIn_FollowsTheParent) {
    StandInRig rig;
    REQUIRE(rig.bench.ok && rig.standIn.Refresh());
    REQUIRE(rig.bench.SetFunctionParent(ChildFunctionInstanceId, NextFunctionId));
    const Result<ObjectHandle> next = rig.standIn.Refresh();
    REQUIRE(next && rig.standIn.Assets().Size() == 1);
    CHECK(rig.standIn.FunctionAsset() == FixedId(NextFunctionId));
    CHECK(WithBorrow<Material>(rig.bench.set->Registry(), rig.ParentOf(next.Value()),
                               [](Material&) noexcept { return true; }));

    REQUIRE(rig.bench.SetFunctionParent(ChildFunctionInstanceId, 0));
    const Result<ObjectHandle> orphan = rig.standIn.Refresh();
    REQUIRE(orphan);
    CHECK(rig.ParentOf(orphan.Value()).IsNull());
    CHECK(rig.standIn.Function().IsNull() && rig.standIn.FunctionAsset().IsNull());
    CHECK(!rig.standIn.Usage().HasValue() && rig.standIn.Assets().IsEmpty());
    CHECK(rig.standIn.Outputs().IsEmpty());

    REQUIRE(rig.bench.SetFunctionParent(ChildFunctionInstanceId, ParentFunctionInstanceId) &&
            rig.bench.SetFunctionParent(ParentFunctionInstanceId, ChildFunctionInstanceId));
    CHECK(rig.standIn.Refresh().Error() == ErrorCode::CorruptData);
}

// 다른 창이 적용하지 않은 함수는 적용한 판으로 읽는다.
TEST(MaterialFunctionInstanceStandIn_ReadsTheAppliedFunction) {
    StandInRig rig;
    REQUIRE(rig.bench.ok);
    EditorPackageSet& set = *rig.bench.set;
    const ObjectHandle applied =
        rig.bench.applied.Hold(set, FixedId(BaseFunctionId), GeneratedType<MaterialFunction>::Id());
    REQUIRE(!applied.IsNull());
    REQUIRE(
        WithBorrow<MaterialFunction>(set.Registry(), applied, [&](MaterialFunction& copy) noexcept {
            return editor::FillNewMaterialFunctionGraph(rig.bench.catalog,
                                                        material::MaterialFunctionUsage::General,
                                                        copy.graph, copy.layout)
                .IsOk();
        }));
    REQUIRE(rig.standIn.Refresh());
    CHECK(rig.standIn.Function() == applied);
    CHECK(rig.standIn.FunctionAsset() == FixedId(BaseFunctionId));
    REQUIRE(rig.standIn.Outputs().Size() == 1);
    const Guid output = rig.standIn.Outputs()[0];

    // 출력은 임시 머티리얼을 채운 판의 것이다. 값만 옮길 때는 열린 판을 읽지 않는다.
    rig.bench.applied.Release();
    REQUIRE(rig.standIn.RefreshValues());
    CHECK(rig.standIn.Outputs().Size() == 1 && rig.standIn.Outputs()[0] == output);
    REQUIRE(rig.standIn.Refresh());
    CHECK(rig.standIn.Function() == RepresentativeOf(set, BaseFunctionId));
}

// 줄은 함수의 파라미터이고 물려받은 값은 부모 인스턴스의 것이다. 고친 값은 함수 인스턴스에 가고
// undo 하나다.
TEST(MaterialFunctionInstanceEditing_WritesTheInstance) {
    FunctionInstanceBench bench;
    REQUIRE(bench.ok && bench.Start(ChildFunctionInstanceId));
    REQUIRE(bench.instances->StandIn() != nullptr);
    const usize row = bench.RowOf("Gloss");
    REQUIRE(row != IndexNone);
    CHECK(bench.Shows(row, false, ParentGloss));
    REQUIRE(bench.Override(row, true) && bench.SetScalar(row, EditedGloss));
    CHECK(bench.StoredInFunction(GlossParameter) == Optional<float>(EditedGloss));
    CHECK(bench.Shows(row, true, EditedGloss));
    CHECK(bench.WithFunction(ChildFunctionInstanceId, [](MaterialFunctionInstance& value) noexcept {
        return value.scalarOverrides[0].key.ownerAssetId == FixedId(BaseFunctionId) &&
               value.scalarOverrides[0].key.scope.callPath.IsEmpty();
    }));
    CHECK(bench.UndoCount() == 2);

    REQUIRE(bench.Undo() && bench.Undo());
    CHECK(!bench.StoredInFunction(GlossParameter).HasValue());
    CHECK(bench.Shows(row, false, ParentGloss));
    // 부모 인스턴스는 그대로다.
    CHECK(bench.StoredInFunction(GlossParameter, ParentFunctionInstanceId) ==
          Optional<float>(ParentGloss));
}

// 속성은 부모 함수와 미리보기 메시다. 부모를 바꾸면 이름이 같은 파라미터로 override를 옮긴다.
TEST(MaterialFunctionInstanceEditing_ChangesTheParent) {
    FunctionInstanceBench bench;
    REQUIRE(bench.ok && bench.MakeLayers());
    REQUIRE(bench.OverrideFunctionScalar(ChildFunctionInstanceId, BaseFunctionId, GlossParameter,
                                         EditedGloss));
    REQUIRE(bench.Start(ChildFunctionInstanceId));
    CHECK(bench.ShowSettings([](MaterialInstanceObject& settings) noexcept {
        return settings.showsFunctionParent && settings.parent.assetId.IsNull() &&
               settings.functionParent.assetId == FixedId(ParentFunctionInstanceId);
    }));
    REQUIRE(bench.SetSetting("functionParent.assetId", bench.Asset(NextFunctionId)));
    CHECK(bench.HasFunctionParent(ChildFunctionInstanceId, NextFunctionId));
    CHECK(bench.StoredInFunction(NextGlossParameter) == Optional<float>(EditedGloss));
    CHECK(bench.RowOf("gloss") != IndexNone && bench.RowOf("Gloss") == IndexNone);
    CHECK(bench.UndoCount() == 1);
    REQUIRE(bench.Undo());
    CHECK(bench.HasFunctionParent(ChildFunctionInstanceId, ParentFunctionInstanceId));
    CHECK(bench.StoredInFunction(GlossParameter) == Optional<float>(EditedGloss));

    REQUIRE(bench.SetSetting("previewMesh.assetId", bench.Asset(NewTextureId)));
    CHECK(bench.WithFunction(ChildFunctionInstanceId, [](MaterialFunctionInstance& value) noexcept {
        return value.preview.mesh.assetId == FixedId(NewTextureId);
    }));
}

// 자기 자신이나 자식을 부모로 고르면 거절하고 앞의 부모를 보인다.
TEST(MaterialFunctionInstanceEditing_RefusesACycle) {
    FunctionInstanceBench bench;
    REQUIRE(bench.ok && bench.MakeLayers() && bench.Start(ParentFunctionInstanceId));
    ErrorCode error = ErrorCode::None;
    WatchRejected(*bench.instances, error);
    const uint64 parents[] = {ChildFunctionInstanceId, ParentFunctionInstanceId};
    for (const uint64 parent : parents) {
        error = ErrorCode::None;
        (void)bench.SetSetting("functionParent.assetId", bench.Asset(parent));
        CHECK(error == ErrorCode::CycleDetected);
        CHECK(bench.HasFunctionParent(ParentFunctionInstanceId, BaseFunctionId));
        CHECK(bench.UndoCount() == 0);
        CHECK(bench.ShowSettings([](MaterialInstanceObject& settings) noexcept {
            return settings.functionParent.assetId == FixedId(BaseFunctionId);
        }));
    }
}

// 부모가 없으면 줄이 없고, 부모를 고르면 생긴다.
TEST(MaterialFunctionInstanceEditing_StartsWithoutAParent) {
    FunctionInstanceBench bench;
    REQUIRE(bench.ok && bench.SetFunctionParent(ChildFunctionInstanceId, 0));
    REQUIRE(bench.Start(ChildFunctionInstanceId));
    CHECK(bench.instances->ListError() == ErrorCode::None);
    CHECK(bench.RowOf("Gloss") == IndexNone);
    REQUIRE(bench.SetSetting("functionParent.assetId", bench.Asset(BaseFunctionId)));
    CHECK(bench.instances->ListError() == ErrorCode::None);
    CHECK(bench.Shows(bench.RowOf("Gloss"), false, BaseGloss));
}

// 쓰임은 사슬 끝 함수의 것이고 부모가 없으면 비었다. 함수가 아니면 오류다.
TEST(MaterialFunctionInstanceSettings_ReadsTheUsage) {
    FunctionInstanceBench bench;
    REQUIRE(bench.ok);
    const auto read = [&](uint64 id) noexcept {
        return editor::ReadMaterialFunctionUsage(*bench.set, FixedId(id));
    };
    REQUIRE(WithBorrow<MaterialFunction>(
        bench.set->Registry(), RepresentativeOf(*bench.set, BaseFunctionId),
        [](MaterialFunction& value) noexcept {
            value.usage = material::MaterialFunctionUsage::LayerBlend;
            return true;
        }));
    for (const uint64 id : {BaseFunctionId, ParentFunctionInstanceId, ChildFunctionInstanceId}) {
        const auto usage = read(id);
        REQUIRE(usage && usage.Value().HasValue());
        CHECK(*usage.Value() == material::MaterialFunctionUsage::LayerBlend);
    }

    CHECK(read(BaseMaterialId).Error() == ErrorCode::TypeMismatch);
    REQUIRE(bench.SetFunctionParent(ParentFunctionInstanceId, 0));
    const auto orphan = read(ChildFunctionInstanceId);
    CHECK(orphan && !orphan.Value().HasValue());
    REQUIRE(bench.SetFunctionParent(ParentFunctionInstanceId, ChildFunctionInstanceId));
    CHECK(read(ChildFunctionInstanceId).Error() == ErrorCode::CycleDetected);
}

// 사본은 바탕을 부모로 둔 머티리얼 인스턴스이고 바탕은 머티리얼이다. 부모가 없으면 쓰지 않는다.
TEST(MaterialFunctionInstancePreviewWriter_WritesTwoCopies) {
    FunctionInstanceBench bench;
    REQUIRE(bench.ok);
    EditorPackageSet& set = *bench.set;
    const AssetId instance = FixedId(ChildFunctionInstanceId);
    const AssetId preview{Guid{0x4d49, 0x50}};
    const auto pathOf = [&](StringView name, String& out) noexcept {
        return out.TryAssign(bench.project.layout.SavedDirectory()) &&
               out.TryAppend("/Autosaves/Game/") && out.TryAppend(name) && out.TryAppend(".rasset");
    };
    const editor::AssetPreviewBase base =
        editor::MakeMaterialFunctionInstancePreviewBase(instance, &bench.applied);
    const editor::AssetPreviewWriter writer =
        editor::MakeMaterialFunctionInstancePreviewWriter(&bench.applied);
    CHECK(base.asset == editor::MaterialFunctionInstanceBaseId(instance));
    CHECK(!(base.asset == editor::MaterialFunctionInstanceBaseId(FixedId(BaseFunctionId))));
    String basePath(bench.env.allocator);
    String copyPath(bench.env.allocator);
    REQUIRE(pathOf("Base", basePath) && pathOf("Copy", copyPath));
    const usize opened = set.Count();
    REQUIRE(base.writer.Execute(set, instance, base.asset, basePath.View()));
    REQUIRE(writer.Execute(set, instance, preview, copyPath.View()));
    // 임시 객체는 남지 않는다.
    CHECK(set.Count() == opened);

    AssetIndexEntry entry(bench.env.allocator);
    REQUIRE(bench.project.index.ReadFileEntry(bench.project.files, AssetMount::Game, "Base.rasset",
                                              basePath.View(), PackageReadOptions{}, entry));
    CHECK(entry.id == base.asset && entry.type == ObjectTypeIdOf<Material>());
    AssetIndexEntry copy(bench.env.allocator);
    REQUIRE(bench.project.index.ReadFileEntry(bench.project.files, AssetMount::Game, "Copy.rasset",
                                              copyPath.View(), PackageReadOptions{}, copy));
    CHECK(copy.id == preview && copy.type == ObjectTypeIdOf<MaterialInstance>());
    bool pointsAtBase = false;
    for (const auto& dependency : copy.dependencies) {
        pointsAtBase = pointsAtBase || dependency.asset == base.asset;
    }

    CHECK(pointsAtBase);
    REQUIRE(bench.SetFunctionParent(ParentFunctionInstanceId, 0));
    CHECK(base.writer.Execute(set, instance, base.asset, basePath.View()).Error() ==
          ErrorCode::DependencyFailed);
    CHECK(writer.Execute(set, instance, preview, copyPath.View()).Error() ==
          ErrorCode::DependencyFailed);
}

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
