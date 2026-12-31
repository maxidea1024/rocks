#include "MeshCookNuggetScene.h"
#include "MeshToolsTestSupport.h"
#include "StaticMeshCookScene.h"

#include <AssetNugget/NuggetScc.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <Material/MaterialBase.generated.h>
#include <Mesh/StaticMesh/StaticMeshDistanceFieldValidation.h>
#include <MeshRepresentation/MeshDistanceFieldBuild.h>
#include <Platform/Memory.h>

// 정적 메시 쿠킹의 거리장 단계 시험이다(Docs/Design/Renderer 37.5a절): 만드는 조건(프로파일·메시·
// 서버·배율·섹션·머티리얼), 너겟(적중·verify·손상·입력 변경), 대체 메시. 카드 단계(37.5e절)의
// 조건과 너겟도 본다.
using namespace rocks;
namespace static_mesh_cook_distance_field_tests_file {

using rocks::test::mesh_cook_nugget_test::NuggetScene;
using rocks::test::static_mesh_cook_test::CookAndLoad;
using rocks::test::static_mesh_cook_test::CookOut;
using rocks::test::static_mesh_cook_test::CookScene;
using rocks::test::static_mesh_cook_test::CountWarnings;
using rocks::test::static_mesh_cook_test::Loaded;
using rocks::test::static_mesh_cook_test::SceneDependencies;

namespace {

// 쿠킹하고 다시 로드한 거리장이다.
struct CookedField {
    explicit CookedField(Allocator& allocator) noexcept : out(allocator) {
    }

    CookOut out;
    Loaded loaded;
    const StaticMesh* mesh = nullptr;
    const Package* package = nullptr;

    bool Present() const noexcept {
        return mesh != nullptr && !mesh->distanceField.mips.IsEmpty();
    }
};

bool CookField(CookScene& scene, const StaticMeshCookProcessor& processor,
               CookedField& field) noexcept {
    field.mesh = CookAndLoad(scene, processor, field.out, field.loaded);
    field.package = scene.LoadedPackage(field.loaded);
    if (field.mesh == nullptr || field.package == nullptr) {
        return false;
    }

    for (usize index = 0; index < field.mesh->distanceField.mips.Size(); ++index) {
        const StaticMeshDistanceFieldMip& mip = field.mesh->distanceField.mips[index];
        auto bytes = field.package->BulkBytes(mip.data);
        if (!bytes ||
            !ValidateMeshDistanceFieldMipData(mip, static_cast<uint32>(index), bytes.Value())) {
            return false;
        }
    }

    return true;
}

bool SamePackage(const CookOut& left, const CookOut& right) noexcept {
    const Span<const uint8> a = left.sink.Bytes();
    const Span<const uint8> b = right.sink.Bytes();
    return a.Size() == b.Size() && platform::MemoryEquals(a.Data(), b.Data(), a.Size());
}

// 섹션 (0, 0)이 거리장에 들어가지 않는다.
bool ExcludeSection(CookScene& scene) noexcept {
    return scene.Edit([](StaticMesh& value) noexcept {
        MeshSectionInfoEntry entry;
        entry.info.affectDistanceFieldLighting = false;
        return value.sectionInfo.TryPushBack(entry).IsOk();
    });
}

// 메시의 첫 슬롯에 같은 패키지의 머티리얼을 둔다.
bool SetMaterial(CookScene& scene, BlendMode blendMode, bool twoSided) noexcept {
    auto child = scene.editor->FindChild(scene.EditorAccess(), scene.mesh, "Surface");
    ObjectHandle material = child ? child.Value() : ObjectHandle{};
    if (material.IsNull()) {
        auto created = scene.editor->NewObject<Material>(scene.EditorAccess(), TypeIdOf<Material>(),
                                                         scene.mesh, "Surface");
        if (!created) {
            return false;
        }

        material = created.Value().Handle();
    }

    {
        auto borrowed = scene.editor->ResolveForWrite<Material>(scene.EditorAccess(), material);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return false;
        }

        value.Value()->traits.blendMode = blendMode;
        value.Value()->traits.twoSided = twoSided;
    }

    return scene.Edit([&](StaticMesh& value) noexcept {
        return scene.editor
            ->SetElementReference(scene.EditorAccess(), scene.mesh, value.materialSlots, 0,
                                  value.materialSlots[0].material, material)
            .IsOk();
    });
}

// 묶음(섹션) 둘에 삼각형 하나씩인 100 cm 사각형이다.
bool BuildTwoSections(MeshSource& mesh) noexcept {
    const Vec3 points[] = {Vec3(0, 0, 0), Vec3(100, 0, 0), Vec3(100, 100, 0), Vec3(0, 100, 0)};
    const uint32 triangles[2][3] = {{0, 1, 2}, {0, 2, 3}};
    for (const Vec3& point : points) {
        if (!mesh.AddVertex(point)) {
            return false;
        }
    }

    for (const auto& triangle : triangles) {
        uint32 corners[3] = {};
        for (uint32 index = 0; index < 3; ++index) {
            auto corner = mesh.AddCorner(triangle[index]);
            if (!corner) {
                return false;
            }

            corners[index] = corner.Value();
        }

        // 대각선 변(0, 2)은 둘째 삼각형이 다시 쓴다.
        for (uint32 index = 0; index < 3; ++index) {
            const uint32 from = triangle[index];
            const uint32 to = triangle[(index + 1) % 3];
            const bool shared = &triangle != &triangles[0] && from == 0 && to == 2;
            if (!shared && !mesh.AddEdge(from, to)) {
                return false;
            }
        }

        auto group = mesh.AddPolygonGroup();
        if (!group) {
            return false;
        }

        auto polygon = mesh.AddPolygon(Span<const uint32>(corners, 3), group.Value());
        if (!polygon || !mesh.AddTriangle(corners[0], corners[1], corners[2], polygon.Value())) {
            return false;
        }
    }

    return true;
}

} // namespace

// 프로파일이나 메시가 켜야 만든다. 장치 없는 서버, 0 배율, 뺀 섹션·반투명 섹션뿐인 메시는 만들지
// 않는다. bounds는 메시 상자(두께 0인 축은 ±1 cm)다.
TEST(StaticMeshCook_DistanceFieldConditions) {
    CookScene scene;
    REQUIRE(scene.ready && scene.Make(31));
    StaticMeshCookProcessor processor;
    CookedField none(scene.allocator);
    REQUIRE(CookField(scene, processor, none));
    CHECK(!none.Present() && processor.DistanceFieldBuilds() == 0);

    // 메시가 혼자 켠다.
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.generateMeshDistanceField = true;
        return true;
    }));
    CookedField own(scene.allocator);
    REQUIRE(CookField(scene, processor, own));
    REQUIRE(own.Present() && processor.DistanceFieldBuilds() == 1);
    const StaticMeshDistanceField& field = own.mesh->distanceField;
    CHECK(field.bounds.min.x == 0.0 && field.bounds.max.x == 100.0 && field.bounds.min.z == -1.0 &&
          field.bounds.max.z == 1.0);
    CHECK(!field.mostlyTwoSided);
    CHECK(field.mips[0].brickCountX == 3 && field.mips[0].brickCountZ == 1);

    // 프로파일이 켠다(결과는 같다).
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.generateMeshDistanceField = false;
        return true;
    }));
    scene.profile.meshDistanceFields.generate = true;
    CookedField shared(scene.allocator);
    REQUIRE(CookField(scene, processor, shared));
    REQUIRE(shared.Present());
    CHECK(shared.mesh->distanceField.mips[0].brickCount == field.mips[0].brickCount);

    // 배율은 해상도를 바꾸고 0은 만들지 않는다(보존 설정 경고도 없다).
    const auto cookScaled = [&](float scale, uint32& bricks) noexcept {
        if (!scene.Edit([&](StaticMesh& value) noexcept {
                value.sourceLods[0].build.distanceFieldResolutionScale = scale;
                return true;
            })) {
            return false;
        }

        CookedField scaled(scene.allocator);
        if (!CookField(scene, processor, scaled) ||
            CountWarnings(scaled.out, AssetDiagnosticCode::UnsupportedSetting) != 0) {
            return false;
        }

        bricks = scaled.Present() ? scaled.mesh->distanceField.mips[0].brickCountX : 0;
        return true;
    };
    uint32 bricks = 0;
    REQUIRE(cookScaled(2.0f, bricks));
    CHECK(bricks == 6);
    REQUIRE(cookScaled(0.0f, bricks));
    CHECK(bricks == 0);
    REQUIRE(cookScaled(1.0f, bricks));
    CHECK(bricks == 3);

    // 머티리얼: 반투명은 빼고, 마스크는 넣으며, 양면이면 거의 양면이다.
    REQUIRE(SetMaterial(scene, BlendMode::Translucent, false));
    CookedField translucent(scene.allocator);
    REQUIRE(CookField(scene, processor, translucent));
    CHECK(!translucent.Present());
    REQUIRE(SetMaterial(scene, BlendMode::Masked, true));
    CookedField masked(scene.allocator);
    REQUIRE(CookField(scene, processor, masked));
    CHECK(masked.Present() && masked.mesh->distanceField.mostlyTwoSided);

    REQUIRE(ExcludeSection(scene));
    CookedField excluded(scene.allocator);
    REQUIRE(CookField(scene, processor, excluded));
    CHECK(!excluded.Present());

    CookScene server("");
    REQUIRE(server.ready && server.Make(32));
    server.profile.meshDistanceFields.generate = true;
    CookedField headless(server.allocator);
    REQUIRE(CookField(server, processor, headless));
    CHECK(!headless.Present());
}

// 거리장은 렌더 데이터와 다른 너겟이다: 같은 입력은 적중하고, 거리장과 무관한 설정을 바꿔도
// 적중하며, 밀도를 바꾸면 다시 만든다. verify는 다시 만들어 비교한다.
TEST(StaticMeshCook_DistanceFieldNuggets) {
    CookScene scene;
    REQUIRE(scene.ready && scene.Make(33));
    scene.profile.meshDistanceFields.generate = true;
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-distance-field");
    REQUIRE(nuggets.ready);
    StaticMeshCookProcessor processor;
    CookOut first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, nuggets.cache.Get()));
    CHECK(processor.DistanceFieldBuilds() == 1);
    CookOut second(scene.allocator);
    REQUIRE(scene.Cook(processor, second, nuggets.cache.Get()));
    CHECK(processor.DistanceFieldBuilds() == 1 && SamePackage(first, second));
    CookOut verified(scene.allocator);
    REQUIRE(scene.Cook(processor, verified, nuggets.cache.Get(), true));
    CHECK(processor.DistanceFieldBuilds() == 2 && SamePackage(first, verified));

    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.positiveBoundsExtension = Vec3d(0.0, 0.0, 10.0);
        return true;
    }));
    CookOut extended(scene.allocator);
    REQUIRE(scene.Cook(processor, extended, nuggets.cache.Get()));
    CHECK(processor.DistanceFieldBuilds() == 2);

    scene.profile.meshDistanceFields.voxelDensity = 0.4f;
    CookOut denser(scene.allocator);
    REQUIRE(scene.Cook(processor, denser, nuggets.cache.Get()));
    CHECK(processor.DistanceFieldBuilds() == 3 && !SamePackage(extended, denser));

    // 만들 표면이 없다는 결과도 너겟이다.
    REQUIRE(ExcludeSection(scene));
    CookOut empty(scene.allocator);
    REQUIRE(scene.Cook(processor, empty, nuggets.cache.Get()));
    CHECK(processor.DistanceFieldBuilds() == 4);
    CookOut emptyAgain(scene.allocator);
    REQUIRE(scene.Cook(processor, emptyAgain, nuggets.cache.Get()));
    CHECK(processor.DistanceFieldBuilds() == 4 && SamePackage(empty, emptyAgain));
}

// 대체 메시: 다른 패키지 메시의 LOD 0으로 만들고 섹션 값은 이 메시의 것이다. 대상의 빌드 설정을
// 바꾸면 다시 만든다. 이 메시에 없는 섹션은 빼고 경고한다(적중에서도). 의존을 못 열면
// MissingDependency다.
TEST(StaticMeshCook_DistanceFieldReplacement) {
    CookScene scene;
    REQUIRE(scene.ready && scene.Make(34));
    const double scales[] = {2.0, 4.0};
    REQUIRE(scene.MakeOther(35, Span<const double>(scales, 2)));
    scene.profile.meshDistanceFields.generate = true;
    const auto replace = [&](ObjectHandle target) noexcept {
        return scene.Edit([&](StaticMesh& value) noexcept {
            return scene.editor
                ->SetReference(scene.EditorAccess(), scene.mesh, value.distanceFieldReplacementMesh,
                               target)
                .IsOk();
        });
    };
    REQUIRE(replace(scene.otherMesh));
    StaticMeshCookProcessor processor;
    CookOut missing(scene.allocator);
    CHECK(!scene.Cook(processor, missing));
    CHECK(missing.failure.code == AssetDiagnosticCode::MissingDependency &&
          missing.failure.related == scene.otherAsset);

    NuggetScene nuggets(scene.allocator, "static-mesh-cook-distance-replacement");
    REQUIRE(nuggets.ready);
    SceneDependencies dependencies(scene);
    const auto cook = [&](CookedField& field) noexcept {
        if (!scene.Cook(processor, field.out, nuggets.cache.Get(), false, &dependencies) ||
            !scene.Load(field.out.sink.Bytes(), field.loaded)) {
            return false;
        }

        field.mesh = scene.LoadedMesh(field.loaded);
        return field.mesh != nullptr;
    };
    const auto skipped = [](const CookedField& field) noexcept {
        for (const CookDiagnostic& warning : field.out.warnings) {
            if (warning.code == AssetDiagnosticCode::InvalidSetting &&
                warning.setting == StaticMeshDistanceFieldSectionWarningSetting) {
                return true;
            }
        }

        return false;
    };
    const uint64 before = processor.DistanceFieldBuilds();
    CookedField replaced(scene.allocator);
    REQUIRE(cook(replaced));
    REQUIRE(replaced.Present());
    // 렌더 메시는 100 cm 그대로고 거리장만 대상의 LOD 0(200 cm)이다.
    CHECK(replaced.mesh->renderData.box.max.x == 100.0);
    CHECK(replaced.mesh->distanceField.bounds.max.x == 200.0);
    CHECK(processor.DistanceFieldBuilds() == before + 1 && !skipped(replaced));

    CookedField hit(scene.allocator);
    REQUIRE(cook(hit));
    CHECK(processor.DistanceFieldBuilds() == before + 1 && SamePackage(replaced.out, hit.out));
    REQUIRE(scene.EditOther([](StaticMesh& value) noexcept {
        value.sourceLods[0].build.buildScale = Vec3d(3.0, 3.0, 3.0);
        return true;
    }));
    CookedField rescaled(scene.allocator);
    REQUIRE(cook(rescaled));
    REQUIRE(rescaled.Present());
    CHECK(rescaled.mesh->distanceField.bounds.max.x == 300.0);

    // 대상에 둘째 섹션이 있으면 빼고 경고한다.
    MeshSource sections(scene.allocator);
    REQUIRE(BuildTwoSections(sections));
    REQUIRE(scene.EditOther([&](StaticMesh& value) noexcept {
        return scene.editor->AddElement(scene.EditorAccess(), scene.otherMesh, value.materialSlots)
                   .IsOk() &&
               sections.Store(scene.otherBulk, scene.names, value.sourceLods[0].source).IsOk();
    }));
    const uint64 builds = processor.DistanceFieldBuilds();
    CookedField partial(scene.allocator);
    REQUIRE(cook(partial));
    CHECK(partial.Present() && skipped(partial));
    CookedField partialHit(scene.allocator);
    REQUIRE(cook(partialHit));
    CHECK(skipped(partialHit) && processor.DistanceFieldBuilds() == builds + 1);

    // 자기 자신은 대체가 아니다(의존 없이 성공).
    REQUIRE(replace(scene.mesh));
    CookOut self(scene.allocator);
    CHECK(scene.Cook(processor, self));
}

// 카드(37.5e절 5)는 거리장이 있을 때만 만든다. 한 면 평면은 앞면 쪽 하나, 양면이면 둘이다. 거리장에
// 넣지 않는 섹션뿐이거나 최대 수가 0이면 없다. 다시 쿠킹한 에디터 값은 비어 있다.
TEST(StaticMeshCook_CardsConditions) {
    CookScene scene;
    REQUIRE(scene.ready && scene.Make(41));
    StaticMeshCookProcessor processor;
    CookedField none(scene.allocator);
    REQUIRE(CookField(scene, processor, none));
    CHECK(!none.mesh->cards.IsPresent() && processor.CardBuilds() == 0);

    scene.profile.meshDistanceFields.generate = true;
    CookedField plane(scene.allocator);
    REQUIRE(CookField(scene, processor, plane));
    REQUIRE(plane.Present() && processor.CardBuilds() == 1);
    REQUIRE(plane.mesh->cards.cards.Size() == 1);
    CHECK(!plane.mesh->cards.mostlyTwoSided);
    // 상자는 거리장 상자보다 축마다 1 cm 크다.
    CHECK(plane.mesh->cards.bounds.max.x == plane.mesh->distanceField.bounds.max.x + 1.0);

    REQUIRE(SetMaterial(scene, BlendMode::Masked, true));
    CookedField twoSided(scene.allocator);
    REQUIRE(CookField(scene, processor, twoSided));
    CHECK(twoSided.mesh->cards.cards.Size() == 2 && twoSided.mesh->cards.mostlyTwoSided);

    // 최대 수는 [0, 32]로 자른다.
    const auto cookLimit = [&](int32 limit, CookedField& field) noexcept {
        return scene.Edit([&](StaticMesh& value) noexcept {
            value.sourceLods[0].build.maxRadiaMeshCards = limit;
            return true;
        }) && CookField(scene, processor, field);
    };
    CookedField one(scene.allocator);
    REQUIRE(cookLimit(1, one));
    CHECK(one.mesh->cards.cards.Size() == 1);
    CookedField zero(scene.allocator);
    REQUIRE(cookLimit(0, zero));
    CHECK(zero.Present() && !zero.mesh->cards.IsPresent());
    CookedField negative(scene.allocator);
    REQUIRE(cookLimit(-3, negative));
    CHECK(!negative.mesh->cards.IsPresent());
    CookedField many(scene.allocator);
    REQUIRE(cookLimit(100, many));
    CHECK(many.mesh->cards.cards.Size() == 2 &&
          CountWarnings(many.out, AssetDiagnosticCode::UnsupportedSetting) == 0);

    REQUIRE(ExcludeSection(scene));
    CookedField excluded(scene.allocator);
    REQUIRE(CookField(scene, processor, excluded));
    CHECK(!excluded.Present() && !excluded.mesh->cards.IsPresent());
}

// 카드는 거리장과 다른 너겟이다: 최대 수만 바꾸면 거리장은 적중한다. verify는 다시 만들어 비교한다.
TEST(StaticMeshCook_CardsNuggets) {
    CookScene scene;
    REQUIRE(scene.ready && scene.Make(42));
    scene.profile.meshDistanceFields.generate = true;
    NuggetScene nuggets(scene.allocator, "static-mesh-cook-cards");
    REQUIRE(nuggets.ready);
    StaticMeshCookProcessor processor;
    CookOut first(scene.allocator);
    REQUIRE(scene.Cook(processor, first, nuggets.cache.Get()));
    CHECK(processor.CardBuilds() == 1);
    CookOut second(scene.allocator);
    REQUIRE(scene.Cook(processor, second, nuggets.cache.Get()));
    CHECK(processor.CardBuilds() == 1 && SamePackage(first, second));
    CookOut verified(scene.allocator);
    REQUIRE(scene.Cook(processor, verified, nuggets.cache.Get(), true));
    CHECK(processor.CardBuilds() == 2 && SamePackage(first, verified));

    const uint64 fields = processor.DistanceFieldBuilds();
    REQUIRE(scene.Edit([](StaticMesh& value) noexcept {
        value.sourceLods[0].build.maxRadiaMeshCards = 3;
        return true;
    }));
    CookOut limited(scene.allocator);
    REQUIRE(scene.Cook(processor, limited, nuggets.cache.Get()));
    CHECK(processor.CardBuilds() == 3 && processor.DistanceFieldBuilds() == fields);

    // 상자가 바뀌면(밀도 → 거의 양면일 때의 상자) 카드 키도 바뀐다. 한 면 메시의 상자는 그대로라
    // 카드는 적중하고 거리장만 다시 만든다.
    scene.profile.meshDistanceFields.voxelDensity = 0.4f;
    CookOut denser(scene.allocator);
    REQUIRE(scene.Cook(processor, denser, nuggets.cache.Get()));
    CHECK(processor.CardBuilds() == 3 && processor.DistanceFieldBuilds() == fields + 1);
}

// 거리장 조명에 참여하는 반투명 섹션은 거리장에는 없지만 카드로는 덮는다.
TEST(StaticMeshCook_CardsCoverTranslucentSections) {
    CookScene scene;
    REQUIRE(scene.ready && scene.Make(43));
    scene.profile.meshDistanceFields.generate = true;
    MeshSource sections(scene.allocator);
    REQUIRE(BuildTwoSections(sections));
    // 첫 슬롯(섹션 0)만 반투명이고 둘째 섹션은 머티리얼이 없어 불투명이다. 섹션은 이름으로 슬롯을
    // 찾는다.
    const StringView slots[] = {"Glass", "Frame"};
    REQUIRE(mesh_tools_test::SlotNames(sections, slots));
    REQUIRE(scene.Edit([&](StaticMesh& value) noexcept {
        if (!scene.editor->AddElement(scene.EditorAccess(), scene.mesh, value.materialSlots)) {
            return false;
        }

        for (usize index = 0; index < 2; ++index) {
            auto name = scene.names.TryIntern(slots[index]);
            if (!name) {
                return false;
            }

            value.materialSlots[index].importedSlotName = name.Value();
        }

        return sections.Store(scene.sourceBulk, scene.names, value.sourceLods[0].source).IsOk();
    }));
    REQUIRE(SetMaterial(scene, BlendMode::Translucent, false));
    StaticMeshCookProcessor processor;
    CookedField mixed(scene.allocator);
    REQUIRE(CookField(scene, processor, mixed));
    REQUIRE(mixed.Present() && mixed.mesh->cards.cards.Size() == 1);
    const StaticMeshCard full = mixed.mesh->cards.cards[0];
    // 삼각형 둘을 다 덮으므로 카드가 사각형 전체다.
    CHECK(full.halfExtent.x > 48.0f && full.halfExtent.y > 48.0f);
}

} // namespace static_mesh_cook_distance_field_tests_file
