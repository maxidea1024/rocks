#include "../Private/Instances/MaterialInstanceRows.h"
#include "MaterialInstanceTestBench.h"

#include <Base/Compiler.h>
#include <MaterialSchema/VertexInputUsage.h>

// 인스턴스 창의 줄과 편집 시험이다(Docs/Design/MaterialEditor 15.5절): 줄의 칸과 순서, 편집 하나의
// undo 하나, 끈 값의 기억, 부모 값으로 되돌리기, 끌기와 취소, 부모 바꾸기, 갈 곳 없는 override,
// 적용하지 않은 편집의 보류를 본다.
#if ROCKS_WITH_EDITOR_DATA

namespace material_instance_test {

namespace {

constexpr usize KnownInputCount = 10;

// 쓰지 못한 편집의 통지를 센다.
struct RejectionLog {
    uint32 count = 0;
    ErrorCode error = ErrorCode::None;
};

void Watch(MaterialInstanceEditing& editing, RejectionLog& log) noexcept {
    editing.SetOnRejected(MaterialInstanceEditing::RejectedHandler::CreateLambda(
        [&log](StringView, ErrorCode error) noexcept {
            ++log.count;
            log.error = error;
        }));
}

} // namespace

// 파라미터, 사용 대상 순이다. 부모 인스턴스의 값이 물려받은 값이고, 줄을 정한 에셋에 부모와 루트가
// 있다.
TEST(MaterialInstanceRows_Parameters) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    editor::MaterialInstanceRows listed(bench.env.allocator);
    REQUIRE(editor::ListMaterialInstanceRows(
        *bench.set, bench.catalog, RepresentativeOf(*bench.set, ChildInstanceId), listed));
    const struct {
        StringView name;
        MaterialInstanceCell cell;
    } expected[] = {{"Gloss", MaterialInstanceCell::Scalar},
                    {"Shade", MaterialInstanceCell::Scalar},
                    {"Albedo", MaterialInstanceCell::Texture},
                    {"Use Detail", MaterialInstanceCell::Toggle}};
    constexpr usize ParameterCount = sizeof(expected) / sizeof(expected[0]);
    REQUIRE(listed.rows.Size() == ParameterCount + KnownInputCount);
    for (const auto& item : expected) {
        const MaterialInstanceRow* found = nullptr;
        for (usize index = 0; index < ParameterCount; ++index) {
            const MaterialInstanceRow& row = listed.rows[index];
            CHECK(row.kind == MaterialInstanceRowKind::Parameter);
            if (row.parameter.name.View() == item.name) {
                found = &row;
            }
        }

        REQUIRE(found != nullptr);
        CHECK(found->cell == item.cell);
        CHECK(!found->own.isOverridden);
        CHECK(!editor::DiffersFromParent(*found));
        if (item.name == StringView("Gloss")) {
            CHECK(found->inherited.numbers[0] == static_cast<double>(ParentGloss));
            CHECK(found->own.value.numbers[0] == static_cast<double>(ParentGloss));
        }

        if (item.name == StringView("Albedo")) {
            CHECK(found->inherited.asset == FixedId(OldTextureId).value);
        }
    }

    for (usize index = ParameterCount; index < listed.rows.Size(); ++index) {
        CHECK(listed.rows[index].kind == MaterialInstanceRowKind::VertexInput);
        CHECK(listed.rows[index].cell == MaterialInstanceCell::Toggle);
    }

    CHECK(listed.unknownOverrides == 0);
    CHECK(listed.assets.Contains(FixedId(BaseMaterialId)));
    CHECK(listed.assets.Contains(FixedId(ParentInstanceId)));
}

// 후처리 머티리얼은 읽는 이름마다 줄 하나, 쓰는 이름의 줄 하나가 있다. tone mapping을 갈음하면
// 없다.
TEST(MaterialInstanceRows_SceneTextures) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.SetParent(ParentInstanceId, PostMaterialId));
    const auto count = [&]() noexcept {
        editor::MaterialInstanceRows listed(bench.env.allocator);
        CHECK(editor::ListMaterialInstanceRows(
            *bench.set, bench.catalog, RepresentativeOf(*bench.set, ChildInstanceId), listed));
        usize found = 0;
        for (const MaterialInstanceRow& row : listed.rows) {
            if (row.kind == MaterialInstanceRowKind::SceneTexture) {
                CHECK(row.key == (found == 0 ? bench.Intern("Glow") : Name{}));
                ++found;
            }
        }

        return found;
    };
    CHECK(count() == 2);
    REQUIRE(WithBorrow<Material>(
        bench.set->Registry(), RepresentativeOf(*bench.set, PostMaterialId),
        [](Material& material) noexcept {
            material.traits.postProcess.location = material::BlendableLocation::ReplacingTonemapper;
            return true;
        }));
    CHECK(count() == 0);
}

// 켜기와 값 바꾸기가 undo 하나씩이다. 끈 줄의 값은 고칠 수 없다. undo·redo는 화면에도 온다.
TEST(MaterialInstanceEditing_OneUndoPerEdit) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Start());
    const usize gloss = bench.RowOf("Gloss");
    REQUIRE(gloss != IndexNone);
    CHECK(bench.Shows(gloss, false, ParentGloss));
    CHECK(!bench.SetScalar(gloss, EditedGloss));
    CHECK(bench.UndoCount() == 0);

    REQUIRE(bench.Override(gloss, true));
    CHECK(bench.Stored(GlossParameter) == Optional<float>(ParentGloss));
    CHECK(bench.UndoCount() == 1);
    REQUIRE(bench.SetScalar(gloss, EditedGloss));
    CHECK(bench.Stored(GlossParameter) == Optional<float>(EditedGloss));
    CHECK(bench.UndoCount() == 2);
    CHECK(bench.editing->History().NextUndoTitle() == TestTitle);

    REQUIRE(bench.Undo());
    CHECK(bench.Shows(gloss, true, ParentGloss));
    REQUIRE(bench.Undo());
    CHECK(!bench.Stored(GlossParameter).HasValue());
    CHECK(bench.Shows(gloss, false, ParentGloss));
    REQUIRE(bench.Redo());
    REQUIRE(bench.Redo());
    CHECK(bench.Shows(gloss, true, EditedGloss));
}

// 커브를 고르지 않으면 행 번호는 그대로다. 같은 커브가 두 행에 있거나 번호가 정수가 아니어도 첫
// 행으로 바뀌지 않는다.
TEST(MaterialInstanceRows_KeepsTheCurveRow) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok && bench.Start());
    constexpr AssetId Warm{Guid{0x4d4b, 1}};
    constexpr AssetId Cold{Guid{0x4d4b, 2}};
    MaterialInstanceRow row(bench.env.allocator);
    row.cell = MaterialInstanceCell::Curve;
    REQUIRE(row.curves.TryPushBack(Warm) && row.curves.TryPushBack(Cold) &&
            row.curves.TryPushBack(Warm));
    const double stored[] = {2.0, 1.5, 7.0};
    for (const double number : stored) {
        row.own.value.numbers[0] = number;
        CHECK(bench.Show(bench.RowOf("Gloss"), [&](MaterialParameterObject& object) noexcept {
            editor::ShowMaterialInstanceRow(row, object);
            CHECK(editor::TakeMaterialInstanceRow(row, object).value.numbers[0] == number);
            object.curve.assetId = Cold;
            return editor::TakeMaterialInstanceRow(row, object).value.numbers[0] ==
                   (number == 1.5 ? 1.5 : 1.0);
        }));
    }
}

// 끄면 인스턴스에서 사라지고 부모의 값이 보인다. 다시 켜면 앞 값이다. 여러 줄을 한 번에 켜고 끄는
// 것도 undo 하나다.
TEST(MaterialInstanceEditing_RemembersTurnedOffValues) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Start());
    const usize gloss = bench.RowOf("Gloss");
    const usize shade = bench.RowOf("Shade");
    REQUIRE(gloss != IndexNone);
    REQUIRE(shade != IndexNone);
    REQUIRE(bench.Override(gloss, true));
    REQUIRE(bench.SetScalar(gloss, EditedGloss));
    REQUIRE(bench.Override(gloss, false));
    CHECK(!bench.Stored(GlossParameter).HasValue());
    CHECK(bench.Shows(gloss, false, ParentGloss));
    REQUIRE(bench.Override(gloss, true));
    CHECK(bench.Stored(GlossParameter) == Optional<float>(EditedGloss));
    CHECK(bench.Shows(gloss, true, EditedGloss));

    const usize rows[] = {gloss, shade};
    const usize before = bench.UndoCount();
    REQUIRE(bench.instances->SetOverridden(rows, false, "Disable"));
    CHECK(!bench.Stored(GlossParameter).HasValue());
    CHECK(bench.UndoCount() == before + 1);
    REQUIRE(bench.instances->SetOverridden(rows, true, "Enable"));
    CHECK(bench.Stored(GlossParameter) == Optional<float>(EditedGloss));
    CHECK(bench.Stored(ShadeParameter) == Optional<float>(1.0f));
    CHECK(bench.UndoCount() == before + 2);
    // 이미 켜진 줄만 주면 기록이 없다.
    REQUIRE(bench.instances->SetOverridden(rows, true, "Enable"));
    CHECK(bench.UndoCount() == before + 2);
}

// 되돌리기는 부모의 값을 쓰고 덮은 상태는 둔다(UE와 같다).
TEST(MaterialInstanceEditing_ResetKeepsTheOverride) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Start());
    const usize gloss = bench.RowOf("Gloss");
    REQUIRE(gloss != IndexNone);
    const ObjectHandle object = bench.instances->RowObject(gloss);
    PropertyPathBuffer path;
    REQUIRE(bench.PathOf(object, "scalar", path));
    CHECK(!bench.instances->Differs(object, path.View()));
    REQUIRE(bench.Override(gloss, true));
    CHECK(!bench.instances->Differs(object, path.View()));
    REQUIRE(bench.SetScalar(gloss, EditedGloss));
    CHECK(bench.instances->Differs(object, path.View()));
    REQUIRE(bench.instances->Reset(Span<const ObjectHandle>(&object, 1), path.View()));
    CHECK(!bench.instances->Differs(object, path.View()));
    CHECK(bench.Stored(GlossParameter) == Optional<float>(ParentGloss));
    CHECK(bench.Shows(gloss, true, ParentGloss));
    REQUIRE(bench.Undo());
    CHECK(bench.Shows(gloss, true, EditedGloss));
}

// 끄는 동안 프레임마다 인스턴스에 쓴다. 놓으면 undo 하나, 취소하면 끌기 전 값이고 기록이 없다.
TEST(MaterialInstanceEditing_DragWritesLive) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Start());
    const usize gloss = bench.RowOf("Gloss");
    REQUIRE(gloss != IndexNone);
    REQUIRE(bench.Override(gloss, true));
    const usize before = bench.UndoCount();
    EditCommands& proxy = bench.instances->Commands();
    const ObjectHandle object = bench.instances->RowObject(gloss);
    PropertyPathBuffer path;
    REQUIRE(bench.PathOf(object, "scalar", path));
    const float steps[] = {0.6f, 0.7f};
    const bool commits[] = {true, false};
    for (const bool commit : commits) {
        const Optional<float> start = bench.Stored(GlossParameter);
        const CommandResult begun =
            proxy.BeginInteractive(bench.Header(bench.instances->Document()),
                                   Span<const ObjectHandle>(&object, 1), path.View(), TestTitle);
        REQUIRE(begun.IsSuccess());
        const auto header = [&]() noexcept {
            CommandHeader next = bench.Header(bench.instances->Document());
            next.transactionId = begun.transactionId;
            return next;
        };
        for (const float step : steps) {
            const uint64 revision = bench.instances->Revision();
            REQUIRE(proxy.UpdateInteractive(header(), bench.Float(step)).IsSuccess());
            bench.instances->Flush();
            CHECK(bench.instances->IsDragging() && bench.instances->Revision() > revision);
            CHECK(bench.Stored(GlossParameter) == Optional<float>(step));
        }

        if (commit) {
            REQUIRE(proxy.CommitInteractive(header(), bench.Float(EditedGloss)).IsSuccess());
        } else {
            REQUIRE(proxy.CancelInteractive(header()).IsSuccess());
        }

        bench.instances->Flush();
        CHECK(!bench.instances->HasPending() && !bench.instances->IsDragging());
        CHECK(bench.UndoCount() == before + 1);
        CHECK(bench.Stored(GlossParameter) == (commit ? Optional<float>(EditedGloss) : start));
        CHECK(bench.Shows(gloss, true, EditedGloss));
    }

    REQUIRE(bench.Undo());
    CHECK(bench.Stored(GlossParameter) == Optional<float>(ParentGloss));
}

// 부모를 바꾸면 이름과 종류가 같은 파라미터로 override를 옮긴다. undo 하나가 부모와 override를 함께
// 돌린다. 옮길 곳이 없는 것은 남아 세어진다.
TEST(MaterialInstanceEditing_ParentChangeMovesOverrides) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Start());
    REQUIRE(bench.Override(bench.RowOf("Gloss"), true));
    REQUIRE(bench.SetScalar(bench.RowOf("Gloss"), EditedGloss));
    REQUIRE(bench.Override(bench.RowOf("Shade"), true));
    const usize before = bench.UndoCount();
    REQUIRE(bench.SetSetting("parent.assetId", bench.Asset(NextMaterialId)));
    CHECK(bench.ParentOf(ChildInstanceId) == NextMaterialId);
    CHECK(bench.UndoCount() == before + 1);
    CHECK(!bench.Stored(GlossParameter).HasValue());
    CHECK(bench.Stored(NextGlossParameter) == Optional<float>(EditedGloss));
    CHECK(bench.RowOf("Shade") == IndexNone);
    CHECK(bench.instances->UnknownOverrideCount() == 1);
    CHECK(bench.Shows(bench.RowOf("gloss"), true, EditedGloss));

    REQUIRE(bench.Undo());
    CHECK(bench.ParentOf(ChildInstanceId) == ParentInstanceId);
    CHECK(bench.Stored(GlossParameter) == Optional<float>(EditedGloss));
    CHECK(!bench.Stored(NextGlossParameter).HasValue());
    CHECK(bench.instances->UnknownOverrideCount() == 0);
    CHECK(bench.Shows(bench.RowOf("Gloss"), true, EditedGloss));
}

// 이름이 같은 파라미터가 둘이면 값도 하나씩 옮긴다.
TEST(MaterialInstanceEditing_ParentChangePairsSameNames) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    constexpr Guid Before[] = {Guid{0x4d49, 20}, Guid{0x4d49, 21}};
    constexpr Guid After[] = {Guid{0x4d49, 30}, Guid{0x4d49, 31}};
    constexpr float Values[] = {0.125f, 0.625f};
    const struct {
        uint64 material;
        const Guid (&ids)[2];
    } materials[] = {{BaseMaterialId, Before}, {NextMaterialId, After}};
    for (const auto& item : materials) {
        REQUIRE(
            WithBorrow<Material>(bench.set->Registry(), RepresentativeOf(*bench.set, item.material),
                                 [&](Material& material) noexcept {
                                     return bench.AddScalar(material, "Twin", item.ids[0], 0.0f) &&
                                            bench.AddScalar(material, "Twin", item.ids[1], 0.0f);
                                 }));
    }

    for (usize index = 0; index < 2; ++index) {
        REQUIRE(
            bench.AddScalarOverride(ChildInstanceId, BaseMaterialId, Before[index], Values[index]));
    }

    REQUIRE(bench.Start());
    REQUIRE(bench.SetSetting("parent.assetId", bench.Asset(NextMaterialId)));
    for (usize index = 0; index < 2; ++index) {
        CHECK(!bench.Stored(Before[index]).HasValue());
        CHECK(bench.Stored(After[index]) == Optional<float>(Values[index]));
    }

    CHECK(bench.instances->UnknownOverrideCount() == 0);
}

// 자기 자식을 부모로 고르면 쓰지 않고 알린다. 화면은 원래 부모로 돌아온다.
TEST(MaterialInstanceEditing_RefusesACycle) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Start(ParentInstanceId));
    RejectionLog log;
    Watch(*bench.instances, log);
    const uint64 parents[] = {ChildInstanceId, ParentInstanceId};
    uint32 refused = 0;
    for (const uint64 parent : parents) {
        (void)bench.SetSetting("parent.assetId", bench.Asset(parent));
        ++refused;
        CHECK(log.count == refused);
        CHECK(log.error == ErrorCode::CycleDetected);
        CHECK(bench.ParentOf(ParentInstanceId) == BaseMaterialId);
        CHECK(bench.UndoCount() == 0);
        CHECK(bench.ShowSettings([](MaterialInstanceObject& settings) noexcept {
            return settings.parent.assetId == FixedId(BaseMaterialId);
        }));
    }
}

// 갈 곳 없는 override는 그대로 두고 센다. 지우기는 undo 하나이고 다른 override는 남는다.
TEST(MaterialInstanceEditing_UnknownOverrides) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.AddScalarOverride(ChildInstanceId, BaseMaterialId, GlossParameter, EditedGloss));
    REQUIRE(
        bench.AddScalarOverride(ChildInstanceId, BaseMaterialId, MissingParameter, EditedGloss));
    REQUIRE(bench.Start());
    CHECK(bench.instances->UnknownOverrideCount() == 1);
    REQUIRE(bench.SetScalar(bench.RowOf("Gloss"), ParentGloss));
    CHECK(bench.Stored(MissingParameter) == Optional<float>(EditedGloss));
    REQUIRE(bench.instances->RemoveUnknownOverrides());
    CHECK(bench.instances->UnknownOverrideCount() == 0);
    CHECK(!bench.Stored(MissingParameter).HasValue());
    CHECK(bench.Stored(GlossParameter) == Optional<float>(ParentGloss));
    CHECK(bench.UndoCount() == 2);
    REQUIRE(bench.instances->RemoveUnknownOverrides());
    CHECK(bench.UndoCount() == 2);
    REQUIRE(bench.Undo());
    CHECK(bench.instances->UnknownOverrideCount() == 1);
}

// 속성도 켜야 고치고, 껐다 켜면 앞 값이고, 되돌리기는 부모의 값이다. 켜지 않은 참조 속성(조건이
// 걸린 필드)이 있어도 쓴다.
TEST(MaterialInstanceEditing_Settings) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Start());
    const auto stored = [&]() noexcept {
        Optional<bool> found;
        CHECK(bench.With(ChildInstanceId, [&](MaterialInstance& value) noexcept {
            found = value.traitOverrides.twoSided;
            return true;
        }));
        return found;
    };
    CHECK(!bench.SetSetting("twoSided", bench.Bool(true)));
    REQUIRE(bench.SetSetting("overrideTwoSided", bench.Bool(true)));
    CHECK(stored() == Optional<bool>(false));
    REQUIRE(bench.SetSetting("twoSided", bench.Bool(true)));
    CHECK(stored() == Optional<bool>(true));
    CHECK(bench.UndoCount() == 2);
    REQUIRE(bench.SetSetting("overrideTwoSided", bench.Bool(false)));
    CHECK(!stored().HasValue());
    CHECK(bench.ShowSettings(
        [](MaterialInstanceObject& settings) noexcept { return !settings.twoSided; }));
    REQUIRE(bench.SetSetting("overrideTwoSided", bench.Bool(true)));
    CHECK(stored() == Optional<bool>(true));

    const ObjectHandle settings = bench.instances->Settings();
    PropertyPathBuffer path;
    REQUIRE(bench.PathOf(settings, "twoSided", path));
    CHECK(bench.instances->Differs(settings, path.View()));
    REQUIRE(bench.instances->Reset(Span<const ObjectHandle>(&settings, 1), path.View()));
    CHECK(stored() == Optional<bool>(false));
    CHECK(!bench.instances->Differs(settings, path.View()));
    REQUIRE(bench.Undo());
    CHECK(stored() == Optional<bool>(true));
}

// 텍스처는 에셋 객체로, 사용 대상은 켠 목록이나 끈 목록으로, scene texture는 이름의 짝으로 쓴다.
// 원래 이름을 고르면 덮지 않은 것이다.
TEST(MaterialInstanceEditing_OtherRows) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.SetParent(ParentInstanceId, PostMaterialId));
    REQUIRE(bench.Start());
    const Name terrain = bench.Intern(material::TerrainVertexInputName);
    const usize input = bench.RowOf(MaterialInstanceRowKind::VertexInput, terrain);
    REQUIRE(input != IndexNone);
    REQUIRE(bench.Override(input, true));
    CHECK(bench.With(ChildInstanceId, [&](MaterialInstance& value) noexcept {
        return value.traitOverrides.removedVertexInputs.Contains(terrain) &&
               !value.traitOverrides.addedVertexInputs.Contains(terrain);
    }));
    REQUIRE(bench.Set(bench.instances->RowObject(input), "toggle", bench.Bool(true)).IsSuccess());
    bench.instances->Flush();
    CHECK(bench.With(ChildInstanceId, [&](MaterialInstance& value) noexcept {
        return !value.traitOverrides.removedVertexInputs.Contains(terrain) &&
               value.traitOverrides.addedVertexInputs.Contains(terrain);
    }));

    const usize glow = bench.RowOf(MaterialInstanceRowKind::SceneTexture, bench.Intern("Glow"));
    REQUIRE(glow != IndexNone);
    const auto rename = [&](StringView name) noexcept {
        const bool written =
            bench.Set(bench.instances->RowObject(glow), "sceneTexture", bench.Named(name))
                .IsSuccess();
        bench.instances->Flush();
        return written;
    };
    REQUIRE(rename("Haze"));
    CHECK(bench.With(ChildInstanceId, [&](MaterialInstance& value) noexcept {
        return value.userSceneTextureOverrides.Size() == 1 &&
               value.userSceneTextureOverrides[0].key == bench.Intern("Glow") &&
               value.userSceneTextureOverrides[0].value == bench.Intern("Haze");
    }));
    REQUIRE(rename("Glow"));
    CHECK(bench.With(ChildInstanceId, [](MaterialInstance& value) noexcept {
        return value.userSceneTextureOverrides.IsEmpty();
    }));
}

TEST(MaterialInstanceEditing_TextureRow) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    REQUIRE(bench.Start());
    const usize albedo = bench.RowOf("Albedo");
    REQUIRE(albedo != IndexNone);
    REQUIRE(bench.Override(albedo, true));
    const auto holds = [&](uint64 texture) noexcept {
        return bench.With(ChildInstanceId, [&](MaterialInstance& value) noexcept {
            return value.textureOverrides.Size() == 1 && value.textureOverrides[0].value.Handle() ==
                                                             RepresentativeOf(*bench.set, texture);
        });
    };
    CHECK(holds(OldTextureId));
    REQUIRE(
        bench.Set(bench.instances->RowObject(albedo), "texture.assetId", bench.Asset(NewTextureId))
            .IsSuccess());
    bench.instances->Flush();
    CHECK(holds(NewTextureId));
    // 텍스처가 아닌 에셋은 쓰지 않고 알린다.
    RejectionLog log;
    Watch(*bench.instances, log);
    (void)bench.Set(bench.instances->RowObject(albedo), "texture.assetId",
                    bench.Asset(BaseMaterialId));
    bench.instances->Flush();
    CHECK(log.count == 1);
    CHECK(holds(NewTextureId));
    CHECK(bench.Show(albedo, [](MaterialParameterObject& value) noexcept {
        return value.texture.assetId == FixedId(NewTextureId);
    }));
}

// 다른 창이 고치고 적용하지 않은 부모는 적용한 판으로 읽는다. 적용하면 새 값이 보인다.
TEST(MaterialInstanceEditing_ReadsAppliedParents) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    ObjectRegistry& registry = bench.set->Registry();
    const ObjectHandle applied = bench.applied.Hold(*bench.set, FixedId(ParentInstanceId),
                                                    GeneratedType<MaterialInstance>::Id());
    REQUIRE(!applied.IsNull());
    REQUIRE(WithBorrow<MaterialInstance>(registry, applied, [&](MaterialInstance& copy) noexcept {
        return registry
            .SetReference(bench.set->Access(), applied, copy.parent,
                          RepresentativeOf(*bench.set, BaseMaterialId))
            .IsOk();
    }));
    REQUIRE(bench.With(ParentInstanceId, [](MaterialInstance& value) noexcept {
        value.scalarOverrides[0].value = EditedGloss;
        return true;
    }));
    REQUIRE(bench.set->MarkDirty(FixedId(ParentInstanceId)));
    // 적용한 판은 Gloss를 덮지 않는다.
    REQUIRE(bench.Start());
    CHECK(bench.Shows(bench.RowOf("Gloss"), false, BaseGloss));
    bench.instances->Flush();
    CHECK(!bench.instances->HasPending());

    bench.applied.Release();
    bench.instances->Flush();
    CHECK(bench.Shows(bench.RowOf("Gloss"), false, EditedGloss));
}

// 루트 머티리얼도 그렇다. 속성과 후처리 줄이 적용한 판의 것이다.
TEST(MaterialInstanceEditing_ReadsTheAppliedRoot) {
    MaterialInstanceBench bench;
    REQUIRE(bench.ok);
    const auto edit = [](Material& material) noexcept {
        material.traits.domain = MaterialDomain::PostProcess;
        material.lightBakeSettings.diffuseBoost = 3.0f;
        return true;
    };
    const ObjectHandle applied =
        bench.applied.Hold(*bench.set, FixedId(BaseMaterialId), GeneratedType<Material>::Id());
    REQUIRE(!applied.IsNull());
    REQUIRE(WithBorrow<Material>(bench.set->Registry(), applied, [&](Material& copy) noexcept {
        return editor::FillNewMaterialGraph(bench.catalog.Registry(), copy.graph, copy.layout) &&
               bench.AddScalar(copy, "Applied", GlossParameter, NextGloss);
    }));
    REQUIRE(WithBorrow<Material>(bench.set->Registry(),
                                 RepresentativeOf(*bench.set, BaseMaterialId), edit));
    REQUIRE(bench.set->MarkDirty(FixedId(BaseMaterialId)));
    REQUIRE(bench.Start());
    CHECK(bench.RowOf("Applied") != IndexNone && bench.RowOf("Gloss") == IndexNone);
    CHECK(bench.ShowSettings([](MaterialInstanceObject& shown) noexcept {
        return !shown.isPostProcess &&
               shown.diffuseBoost == MaterialLightBakeSettings{}.diffuseBoost;
    }));

    bench.applied.Release();
    bench.instances->Flush();
    CHECK(bench.RowOf("Applied") == IndexNone && bench.RowOf("Gloss") != IndexNone);
    CHECK(bench.ShowSettings([](MaterialInstanceObject& shown) noexcept {
        return shown.isPostProcess && shown.diffuseBoost == 3.0f;
    }));
}

// 에셋을 담는 칸은 저마다의 필드로 값을 주고받고, 다른 칸의 필드는 건드리지 않는다.
TEST(MaterialInstanceRow_AssetCells) {
    SystemAllocator allocator;
    const struct {
        MaterialInstanceCell cell;
        StringView field;
        material::MaterialAssetReference editor::MaterialParameterObject::* member;
    } cases[] = {
        {MaterialInstanceCell::Texture, "texture", &editor::MaterialParameterObject::texture},
        {MaterialInstanceCell::SparseVolumeTexture, "sparseVolumeTexture",
         &editor::MaterialParameterObject::sparseVolumeTexture},
        {MaterialInstanceCell::VirtualTexture, "virtualTexture",
         &editor::MaterialParameterObject::virtualTexture}};
    for (const auto& item : cases) {
        CHECK(editor::MaterialInstanceCellField(item.cell) == item.field);
        MaterialInstanceRow row(allocator);
        row.cell = item.cell;
        row.own.isOverridden = true;
        row.own.value.asset = Guid{0x4d49, 90};
        editor::MaterialParameterObject object(allocator);
        editor::ShowMaterialInstanceRow(row, object);
        for (const auto& other : cases) {
            CHECK((object.*other.member).assetId.IsNull() == (other.cell != item.cell));
        }

        CHECK((object.*item.member).assetId == AssetId{row.own.value.asset});
        (object.*item.member).assetId = AssetId{Guid{0x4d49, 91}};
        const editor::MaterialInstanceRowValue taken = editor::TakeMaterialInstanceRow(row, object);
        CHECK((taken.isOverridden && taken.value.asset == Guid{0x4d49, 91}));
    }
}

} // namespace material_instance_test

#endif // ROCKS_WITH_EDITOR_DATA
