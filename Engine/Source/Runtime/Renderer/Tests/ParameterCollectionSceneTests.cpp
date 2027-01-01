#include "InstanceGroupBench.h"
#include "RaySceneTestBench.h"
#include "RendererTestInstances.h"

#include <Base/InitializerList.h>
#include <RenderData/RenderMaterialCollection.h>
#include <RenderData/RenderParameterCollectionUpdate.h>
#include <Renderer/RenderTerrainTable.h>
#include <Renderer/SceneParameterCollections.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "../Private/VoxelRowKeys.h"

// 파라미터 컬렉션의 기본값(머티리얼)과 World 값(장면), 값이 바뀔 때 다시 그리는 것의
// 시험이다(Docs/Design/MaterialSystem 9.9절).
using namespace rocks;

namespace parameter_collection_scene_tests_file {

namespace ray_scene_test = render::ray_scene_test;
using render::RenderInstanceAdd;
using render::RenderMaterialCollection;
using render::RenderMaterialId;
using render::RenderMaterialReason;
using render::RenderMaterialVerdict;
using render::RenderParameterCollectionUpdate;
using render::SceneChangeList;
using render::SceneParameterCollections;
using renderer_test::InstanceId;
using renderer_test::TestMaterial;
using renderer_test::TestMaterialOptions;

constexpr AssetId Weather{Guid{0x5043563253434e00ull, 1}};
constexpr AssetId Other{Guid{0x5043563253434e00ull, 2}};
constexpr RenderMaterialId MaskedReader{SlotHandle{1, 1}};
constexpr RenderMaterialId OpaqueReader{SlotHandle{2, 1}};
constexpr RenderMaterialId MaskedPlain{SlotHandle{3, 1}};

ContentHash LayoutOf(uint8 key) noexcept {
    ContentHash layout;
    layout.bytes[0] = key;
    return layout;
}

// 컬렉션 하나의 기본값이다. 배열은 머티리얼을 더한 뒤 놓아도 된다.
struct Defaults {
    explicit Defaults(float value, uint8 layout = 1, AssetId asset = Weather) noexcept
        : values{Vec4(value, 0.0f, 0.0f, 0.0f), Vec4(0.0f, value, 0.0f, 0.0f)},
          collection{asset, LayoutOf(layout), values} {
    }

    render::RenderMaterialDesc Of(const TestMaterial& material) const noexcept {
        render::RenderMaterialDesc desc = material.Desc();
        desc.parameterCollections = Span<const RenderMaterialCollection>(&collection, 1);
        return desc;
    }

    Vec4 values[2];
    RenderMaterialCollection collection;
};

TestMaterialOptions ReaderOptions(bool masked, bool reads, uint8 shaderSet) noexcept {
    TestMaterialOptions options;
    options.blendMode = masked ? BlendMode::Masked : BlendMode::Opaque;
    options.usesOpacityMask = masked;
    options.usesCollection = reads;
    options.collectionLayout = LayoutOf(1);
    options.shaderSet = shaderSet;
    return options;
}

// 컬렉션을 읽는 머티리얼 둘과 읽지 않는 하나다. 장면보다 오래 산다.
struct ReaderMaterials {
    ReaderMaterials() noexcept
        : masked(materialAllocator, ReaderOptions(true, true, 0x5B)),
          opaque(materialAllocator, ReaderOptions(false, true, 0x5C)),
          plain(materialAllocator, ReaderOptions(true, false, 0x5D)) {
    }

    SystemAllocator materialAllocator;
    TestMaterial masked;
    TestMaterial opaque;
    TestMaterial plain;
};

inline constexpr RenderMaterialId Sections[3][1] = {{MaskedReader}, {OpaqueReader}, {MaskedPlain}};

struct ReaderBench : ReaderMaterials, renderer_test::GroupBench {
    ReaderBench() noexcept {
        const Defaults defaults(1.0f);
        ready = ready && masked.ready && opaque.ready && plain.ready &&
                materials.table.Add(MaskedReader, defaults.Of(masked)).IsOk() &&
                materials.table.Add(OpaqueReader, defaults.Of(opaque)).IsOk() &&
                materials.table.Add(MaskedPlain, plain.Desc()).IsOk();
    }

    // 렌더러의 한 프레임처럼 행, 컬렉션 값, 머티리얼 변화를 차례로 적용한다(Renderer::ApplyFrame).
    bool ApplyFrame(const SceneChangeList& changes) noexcept {
        if (!GroupBench::Apply(changes)) {
            return false;
        }

        scene.ParameterCollections().Apply(changes.parameterCollectionUpdates);
        scene.ApplyMaterialChanges(materials.table, true);
        materials.table.ClearChanged();
        return true;
    }

    // 행 0은 MaskedReader, 1은 OpaqueReader, 2는 MaskedPlain이다.
    bool AddRows() noexcept {
        RenderInstanceAdd adds[3] = {};
        for (uint32 index = 0; index < 3; ++index) {
            adds[index] = RenderInstanceAdd{
                InstanceId(index), Desc(Mat4d::Identity(), render::RenderInstanceKind::StaticMesh)};
            adds[index].desc.flags = renderer_test::PlainInstanceFlags;
            adds[index].desc.sectionMaterials = Sections[index];
        }

        SceneChangeList changes;
        changes.adds = adds;
        return ApplyFrame(changes);
    }

    bool Send(float value, uint8 layout = 1, AssetId asset = Weather) noexcept {
        const Vec4 values[] = {Vec4(value, 0.0f, 0.0f, 0.0f), Vec4(0.0f, value, 0.0f, 0.0f)};
        const RenderParameterCollectionUpdate update{asset, LayoutOf(layout), values};
        SceneChangeList changes;
        changes.parameterCollectionUpdates =
            Span<const RenderParameterCollectionUpdate>(&update, 1);
        return ApplyFrame(changes);
    }
};

bool Apply(SceneParameterCollections& collections, AssetId asset, uint8 layout,
           Span<const Vec4> values) noexcept {
    const RenderParameterCollectionUpdate update{asset, LayoutOf(layout), values};
    const Span<const RenderParameterCollectionUpdate> updates(&update, 1);
    if (!collections.Reserve(updates)) {
        return false;
    }

    collections.Apply(updates);
    return true;
}

// 칸이 없거나 비었거나 배치가 다르면 기본 머티리얼이다. 기본값은 렌더러가 사본을 갖는다.
TEST(ParameterCollectionScene_MaterialNeedsTheSameLayout) {
    ReaderBench bench;
    REQUIRE(bench.ready);
    render::RenderMaterialTable& table = bench.materials.table;
    const render::RenderMaterial* const reader = table.Find(OpaqueReader);
    REQUIRE(reader->verdict == RenderMaterialVerdict::Draw);
    const render::RenderMaterialCollectionValues* const held =
        render::MaterialCollectionAt(*reader, 0);
    REQUIRE(held != nullptr && held->values.Size() == 2);
    CHECK(held->collection == Weather && held->values[0].x == 1.0f && held->values[1].y == 1.0f);
    CHECK(render::MaterialCollectionAt(*reader, 1) == nullptr);

    // 번호는 table마다 새로 쓴다.
    const auto reasonOf = [&](const render::RenderMaterialDesc& desc, uint32 index) noexcept {
        const RenderMaterialId id{SlotHandle{10 + index, 1}};
        CHECK(table.Add(id, desc));
        const render::RenderMaterial* const added = table.Find(id);
        return added != nullptr && added->verdict == RenderMaterialVerdict::Skip
                   ? added->reason
                   : RenderMaterialReason::None;
    };
    CHECK(reasonOf(bench.opaque.Desc(), 0) == RenderMaterialReason::Collections);
    const Defaults otherLayout(1.0f, 2);
    CHECK(reasonOf(otherLayout.Of(bench.opaque), 1) == RenderMaterialReason::Collections);
    const Defaults deleted(1.0f, 1, AssetId{});
    CHECK(reasonOf(deleted.Of(bench.opaque), 2) == RenderMaterialReason::Collections);
    const Defaults same(5.0f);
    CHECK(reasonOf(same.Of(bench.opaque), 3) == RenderMaterialReason::None);
}

// 값은 컬렉션마다 하나이고 배치가 맞을 때만 읽힌다. 그대로인 값은 바뀜이 아니다.
TEST(ParameterCollectionScene_KeepsTheLatestValues) {
    SystemAllocator allocator;
    SceneParameterCollections collections(allocator);
    const Vec4 first[] = {Vec4(1.0f, 2.0f, 3.0f, 4.0f)};
    const Vec4 second[] = {Vec4(5.0f, 0.0f, 0.0f, 0.0f), Vec4(6.0f, 0.0f, 0.0f, 0.0f)};
    CHECK(collections.Find(Weather, LayoutOf(1)) == nullptr && !collections.HasChanged());
    REQUIRE(Apply(collections, Weather, 1, first));
    const render::RenderMaterialCollectionValues* const row =
        collections.Find(Weather, LayoutOf(1));
    REQUIRE(row != nullptr && row->values.Size() == 1);
    CHECK(row->values[0].w == 4.0f && collections.HasChanged());
    CHECK(collections.Find(Weather, LayoutOf(2)) == nullptr);
    CHECK(collections.Find(Other, LayoutOf(1)) == nullptr);

    collections.ClearChanged();
    const uint64 revision = collections.Revision();
    REQUIRE(Apply(collections, Weather, 1, first));
    CHECK(collections.Revision() == revision && !collections.HasChanged());
    REQUIRE(Apply(collections, Other, 1, first));
    CHECK(collections.Revision() > revision && collections.All().Size() == 2);

    // 배치가 바뀌면 옛 배치로는 찾을 수 없다.
    REQUIRE(Apply(collections, Weather, 2, second));
    CHECK(collections.Find(Weather, LayoutOf(1)) == nullptr);
    REQUIRE(collections.Find(Weather, LayoutOf(2)) != nullptr);
    CHECK(collections.Find(Weather, LayoutOf(2))->values.Size() == 2);
    CHECK(collections.All().Size() == 2);
    // null 컬렉션은 버린다.
    REQUIRE(Apply(collections, AssetId{}, 1, first));
    CHECK(collections.All().Size() == 2);
}

// 자리를 마련하지 못하면 가진 값은 그대로다.
TEST(ParameterCollectionScene_FailedReserveChangesNothing) {
    SystemAllocator allocator;
    const Vec4 first[] = {Vec4(1.0f, 0.0f, 0.0f, 0.0f)};
    // 첫 할당이 잡아 둔 자리보다 많다.
    constexpr usize MoreVectors = 64;
    Vec4 more[MoreVectors];
    for (Vec4& value : more) {
        value = Vec4(2.0f, 0.0f, 0.0f, 0.0f);
    }

    test::NFailAllocator failing(allocator);
    SceneParameterCollections collections(failing);
    REQUIRE(Apply(collections, Weather, 1, first));
    const uint64 revision = collections.Revision();
    failing.FailOnAttempt(1);
    CHECK(!Apply(collections, Weather, 2, more));
    failing.DisableFailure();
    REQUIRE(collections.Find(Weather, LayoutOf(1)) != nullptr);
    CHECK(collections.Find(Weather, LayoutOf(1))->values[0].x == 1.0f);
    CHECK(collections.Revision() == revision);
    REQUIRE(Apply(collections, Weather, 2, more));
    REQUIRE(collections.Find(Weather, LayoutOf(2)) != nullptr);
    CHECK(collections.Find(Weather, LayoutOf(2))->values.Size() == MoreVectors);

    // 행을 더한 뒤 값의 자리를 얻지 못한 새 컬렉션은 읽히지 않는다.
    failing.FailOnAttempt(1);
    CHECK(!Apply(collections, Other, 1, first));
    failing.DisableFailure();
    CHECK(collections.Find(Other, LayoutOf(1)) == nullptr);
    CHECK(collections.Find(Other, ContentHash{}) == nullptr);
    REQUIRE(Apply(collections, Other, 1, first));
    CHECK(collections.Find(Other, LayoutOf(1)) != nullptr);
}

// 모양이 컬렉션을 따르는 행만 그림자를 다시 그린다. 값을 받지 않은 장면은 그대로다.
TEST(ParameterCollectionScene_OnlyShapedRowsRedraw) {
    ReaderBench bench;
    ReaderBench untouched;
    REQUIRE(bench.ready && untouched.ready);
    REQUIRE(bench.AddRows() && untouched.AddRows());
    uint64 before[3] = {};
    for (uint32 row = 0; row < 3; ++row) {
        before[row] = bench.scene.MaterialRevision(row);
    }

    const auto raised = [&](uint32 row) noexcept {
        const uint64 now = bench.scene.MaterialRevision(row);
        const bool isRaised = now != before[row];
        before[row] = now;
        return isRaised;
    };
    REQUIRE(bench.Send(2.0f));
    CHECK(raised(0) && !raised(1) && !raised(2));
    // 같은 값과 아무 머티리얼도 읽지 않는 컬렉션은 행을 바꾸지 않는다.
    REQUIRE(bench.Send(2.0f));
    CHECK(!raised(0) && !raised(1) && !raised(2));
    REQUIRE(bench.Send(3.0f, 1, Other));
    CHECK(!raised(0) && !raised(1) && !raised(2));
    REQUIRE(bench.ApplyFrame({}));
    CHECK(!raised(0));
    // 배치가 달라져 기본값으로 돌아간 것도 바뀐 것이다.
    REQUIRE(bench.Send(2.0f, 2));
    CHECK(raised(0) && !raised(1) && !raised(2));
    REQUIRE(untouched.ApplyFrame({}));
    CHECK(!untouched.scene.ParameterCollections().HasChanged());
    CHECK(untouched.scene.ParameterCollections().Find(Weather, LayoutOf(1)) == nullptr);
}

// 재질을 굳혀 두는 캐시의 번호는 읽는 컬렉션만 따른다.
TEST(ParameterCollectionScene_CachesFollowTheReadValues) {
    ReaderBench bench;
    REQUIRE(bench.ready && bench.AddRows());
    const auto keyOf = [&](uint32 row) noexcept {
        return render::MakeVoxelRowKeys(bench.scene, row, &bench.materials.table).materialKey;
    };
    const render::RenderMaterial& reader = *bench.materials.table.Find(OpaqueReader);
    const render::RenderMaterial& plain = *bench.materials.table.Find(MaskedPlain);
    const SceneParameterCollections& collections = bench.scene.ParameterCollections();
    // 장면의 값을 읽지 않으면 머티리얼의 번호 그대로다.
    CHECK(collections.MixRevision(reader, reader.revision) == reader.revision);
    const uint64 readerKey = keyOf(1);
    const uint64 plainKey = keyOf(2);
    REQUIRE(bench.Send(2.0f));
    const uint64 mixed = collections.MixRevision(reader, reader.revision);
    CHECK(mixed != reader.revision && keyOf(1) != readerKey && keyOf(2) == plainKey);
    CHECK(collections.MixRevision(plain, plain.revision) == plain.revision);
    REQUIRE(bench.Send(3.0f));
    CHECK(collections.MixRevision(reader, reader.revision) != mixed);
    // 맞지 않는 배치는 기본값을 읽는다.
    REQUIRE(bench.Send(3.0f, 2));
    CHECK(collections.MixRevision(reader, reader.revision) == reader.revision);
    CHECK(keyOf(1) == readerKey);
    // 지형의 캐시도 같은 번호를 쓴다.
    REQUIRE(bench.Send(4.0f));
    CHECK(bench.scene.Terrains().MaterialRevision(reader, reader.revision) ==
          collections.MixRevision(reader, reader.revision));
}

// 컬렉션만 실은 packet도 그림을 바꾼다.
TEST(ParameterCollectionScene_UpdatesAreDrawnChanges) {
    const RenderParameterCollectionUpdate update{Weather, LayoutOf(1), {}};
    SceneChangeList changes;
    CHECK(!render::HasDrawnSceneChanges(changes));
    changes.parameterCollectionUpdates = Span<const RenderParameterCollectionUpdate>(&update, 1);
    CHECK(render::HasDrawnSceneChanges(changes) && render::HasSceneChanges(changes));
}

// 값이 장면마다 다르므로 불투명도 테이블도 장면마다 따로다. 컬렉션을 읽지 않으면 장면끼리 나눈다.
TEST(ParameterCollectionScene_RayOpacityTablesBelongToTheScene) {
    constexpr uint32 ReaderIndex = 40;
    constexpr uint32 AnyWords = 1u << 20;
    SystemAllocator allocator;
    TestMaterial masked(allocator, ReaderOptions(true, true, 0x6B));
    ray_scene_test::Bench bench;
    REQUIRE(bench.ready && masked.ready);
    const Defaults defaults(1.0f);
    const RenderMaterialId reader = ray_scene_test::MaterialId(ReaderIndex);
    REQUIRE(bench.materials.table.Add(reader, defaults.Of(masked)));
    for (const RenderMaterialId material :
         {reader, ray_scene_test::MaterialId(ray_scene_test::MaskedMaterial)}) {
        RenderInstanceAdd add = ray_scene_test::InstanceAddOf(material == reader ? 0u : 1u,
                                                              renderer_test::TranslationOf(0.0));
        add.desc.sectionMaterials = Span<const RenderMaterialId>(&material, 1);
        REQUIRE(bench.Add(add));
    }

    REQUIRE(bench.opacity.TableCount() == 2);
    uint32 seen = 0;
    render::RayOpacityJob job;
    while (bench.opacity.NextJob(AnyWords, job)) {
        const render::RenderSceneId expected =
            job.key.material == reader ? bench.scene.Id() : render::RenderSceneId{};
        CHECK(job.key.scene == expected);
        bench.opacity.Accept(job);
        ++seen;
    }

    CHECK(seen == 2);
}

} // namespace parameter_collection_scene_tests_file
