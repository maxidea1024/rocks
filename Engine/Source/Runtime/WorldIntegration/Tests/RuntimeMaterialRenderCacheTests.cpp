#include "RuntimeMaterialTestSupport.h"
#include "TextureUseTestSupport.h"

#include <Base/InitializerList.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialSchema/MaterialParameterCopy.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <WorldIntegration/Materials/RuntimeMaterialRenderCache.h>
#include <WorldIntegration/Materials/RuntimeMaterialStore.h>

// 런타임 머티리얼 렌더 사본 시험이다(Docs/Design/Terrain 14.4.1절 TNR1c1).
using namespace rocks;
using namespace rocks::test::runtime_material_test_support;
using rocks::test::render_scene_test_support::FakeResources;

namespace runtime_material_render_cache_tests_file {

struct Bench {
    Bench() noexcept : parent(allocator), store(allocator), cache(allocator, resources) {
        parent.Install(resources);
        ready = parent.ready && cache.AttachStore(store, &parent.names).IsOk();
        auto made = store.Create(ParentAsset);
        ready = ready && made.IsOk();
        if (made) {
            id = made.Value();
        }
    }

    void ParentReady() noexcept {
        resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;
    }

    // 텍스처 에셋의 상태와 2D 여부를 정한다.
    void SetTexture(
        AssetId texture, TextureRenderState state,
        graphics::TextureDimension dimension = graphics::TextureDimension::Texture2D) noexcept {
        FakeResources::Entry& entry = resources.Ensure(texture);
        entry.textureState = state;
        entry.dimension = dimension;
        entry.textureWidth = texture == FirstTexture ? 256 : 512;
        entry.textureHeight = 64;
    }

    MaterialRenderInfo Info() const noexcept {
        MaterialRenderInfo info;
        (void)cache.Find(id, info);
        return info;
    }

    SystemAllocator allocator;
    ParentMaterial parent;
    FakeResources resources;
    RuntimeMaterialStore store;
    RuntimeMaterialRenderCache cache;
    RuntimeMaterialId id;
    bool ready = false;
};

// 부모가 준비되면 부모 테이블에 저장소의 값을 덮은 사본이 된다. 없는 이름·다른 종류는 빼고 나머지를
// 넣는다. 저장소에 없는 번호는 NotFound다.
TEST(WorldIntegration_RuntimeMaterialCacheValues) {
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE(bench.store.SetScalar(bench.id, bench.parent.Named("Wetness"), 0.5f));
    REQUIRE(bench.store.SetVector(bench.id, bench.parent.Named("Missing"), LinearColor()));
    REQUIRE(bench.store.SetScalar(bench.id, bench.parent.Named("Tint"), 1.0f));
    REQUIRE(
        bench.store.SetScalar(bench.id, bench.parent.parameters[CallWetnessParameter].key, 2.0f));
    REQUIRE(bench.store.SetBool(bench.id, bench.parent.Named("Snow"), true));
    REQUIRE(bench.cache.Acquire(bench.id));
    CHECK(bench.Info().state == MaterialRenderState::Loading && bench.Info().desc == nullptr);
    // 크기를 재지 않는 사용자(기본값)가 있으면 부모를 두 종류로 하나씩 잡는다.
    CHECK(bench.resources.Find(ParentAsset)->users == 2 &&
          bench.resources.Find(ParentAsset)->unmeasuredUsers == 1);
    // 준비 전에는 확인할 수 없어 받아 둔다.
    CHECK(bench.cache.Check(bench.id, bench.parent.Named("Missing"),
                            material::MaterialParameterType::Vector));

    bench.ParentReady();
    bench.cache.Update();
    const MaterialRenderInfo info = bench.Info();
    REQUIRE((info.state == MaterialRenderState::Ready && info.desc != nullptr));
    REQUIRE(info.desc->parameters.Size() == ParentParameterCount);
    CHECK(info.desc->parameters[WetnessParameter].defaults[0] == 0.5);
    CHECK(info.desc->parameters[TintParameter].defaults[0] == 0.0);
    CHECK(info.desc->parameters[CallWetnessParameter].defaults[0] == 2.0);
    CHECK(info.desc->parameters[SnowParameter].defaults[0] == 1.0);
    CHECK(bench.parent.parameters[WetnessParameter].defaults[0] == 0.25);
    // 텍스처 파라미터마다 런타임 칸이 붙고, 값이 없으면 부모 칸을 그대로 가리킨다.
    REQUIRE(info.desc->textures.Size() == ParentTextureCount + 2);
    CHECK(info.desc->referencedTextureCount == ParentTextureCount + 2);
    CHECK(info.desc->textures[0].slot == ParentTextureSlot && info.desc->textures[1].IsNull());
    CHECK(info.desc->parameters[WeightsParameter].texture == 0);

    auto missing = bench.cache.Check(bench.id, bench.parent.Named("Missing"),
                                     material::MaterialParameterType::Vector);
    REQUIRE(!missing);
    CHECK(missing.Error() == ErrorCode::NotFound);
    auto mismatch = bench.cache.Check(bench.id, bench.parent.Named("Tint"),
                                      material::MaterialParameterType::Scalar);
    REQUIRE(!mismatch);
    CHECK(mismatch.Error() == ErrorCode::TypeMismatch);

    auto unknown = bench.cache.Acquire(RuntimeMaterialId{SlotHandle{40, 1}, bench.id.store});
    REQUIRE(!unknown);
    CHECK(unknown.Error() == ErrorCode::NotFound);

    bench.cache.Release(bench.id);
    CHECK(bench.resources.Find(ParentAsset)->users == 0 && bench.cache.Count() == 0);
}

// 가상 텍스처 파라미터마다 런타임 칸이 부모 테이블 뒤에 붙는다. 에셋의 id라 읽기를 기다리지 않는다.
// 값이 없으면 부모 칸을 가리키고, null이면 비어 있는 것이다. 지우면 부모 값으로
// 돌아간다(VirtualTexture 7.7절).
TEST(WorldIntegration_RuntimeMaterialCacheVirtualTextures) {
    constexpr uint32 Ground = ParentParameterCount;
    constexpr uint32 Snow = ParentParameterCount + 1;
    constexpr auto Kind = material::MaterialParameterType::RuntimeVirtualTexture;
    Bench bench;
    REQUIRE(bench.ready);
    REQUIRE((bench.parent.Add(Kind, "Ground", 0) && bench.parent.Add(Kind, "SnowGround", 0)));
    const render::RenderVirtualTextureId shared{AssetId{Guid{0x5254, 1}}};
    const AssetId chosen{Guid{0x5254, 2}};
    bench.parent.Install(bench.resources);
    bench.resources.materialDesc.virtualTextures =
        Span<const render::RenderVirtualTextureId>(&shared, 1);
    REQUIRE(bench.store.SetVirtualTexture(bench.id, bench.parent.Named("SnowGround"), chosen));
    // 종류가 다른 값은 뺀다.
    REQUIRE(bench.store.SetVirtualTexture(bench.id, bench.parent.Named("Detail"), chosen));
    REQUIRE(bench.cache.Acquire(bench.id));
    bench.ParentReady();
    bench.cache.Update();
    MaterialRenderInfo info = bench.Info();
    REQUIRE((info.state == MaterialRenderState::Ready && info.desc != nullptr));
    REQUIRE(info.desc->virtualTextures.Size() == 3);
    CHECK(info.desc->virtualTextures[0] == shared && info.desc->virtualTextures[1].asset.IsNull());
    CHECK(info.desc->virtualTextures[2].asset == chosen);
    CHECK(info.desc->parameters[Ground].texture == 0 && info.desc->parameters[Snow].texture == 2);
    CHECK(info.desc->parameters[DetailParameter].texture == 0);
    // 텍스처 칸은 늘지 않는다.
    CHECK(info.desc->textures.Size() == ParentTextureCount + 2);
    auto parent = bench.cache.ParentVirtualTexture(bench.id, bench.parent.Named("SnowGround"));
    REQUIRE(parent);
    CHECK(parent.Value() == shared.asset);
    CHECK(bench.cache.ParentVirtualTexture(bench.id, bench.parent.Named("Detail")).Error() ==
          ErrorCode::TypeMismatch);

    REQUIRE(bench.store.SetVirtualTexture(bench.id, bench.parent.Named("SnowGround"), AssetId{}));
    REQUIRE(bench.store.SetVirtualTexture(bench.id, bench.parent.Named("Ground"), chosen));
    bench.cache.Update();
    info = bench.Info();
    REQUIRE(info.desc->virtualTextures.Size() == 3);
    CHECK(info.desc->parameters[Snow].texture == material::NoMaterialReference);
    CHECK(info.desc->parameters[Ground].texture == 1);
    CHECK(info.desc->virtualTextures[1].asset == chosen);
    CHECK(info.desc->virtualTextures[2].asset.IsNull());

    REQUIRE(bench.store.ClearAll(bench.id));
    bench.cache.Update();
    info = bench.Info();
    CHECK(info.desc->parameters[Snow].texture == 0 && info.desc->parameters[Ground].texture == 0);
    bench.cache.Release(bench.id);
}

// 값 사본의 수명: 보낸 적 없는 사본은 바로, 받아들여진 사본은 다음 것이 받아들여지고 마커가 도달한
// 뒤에 놓는다. 값이 그대로면 사본도 그대로다.
TEST(WorldIntegration_RuntimeMaterialCacheSnapshotLifetime) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.ParentReady();
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    bench.SetTexture(SecondTexture, TextureRenderState::Ready);
    const RuntimeMaterialParameter weights = bench.parent.Named("Weights");
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(FirstTexture)));
    // 부모가 이미 준비됐으면 잡을 때 바로 Ready다.
    REQUIRE(bench.cache.Acquire(bench.id));
    REQUIRE(bench.Info().desc != nullptr);
    const render::RenderMaterialDesc* const first = bench.Info().desc;
    CHECK(first->parameters[WeightsParameter].texture == ParentTextureCount);
    CHECK(first->parameters[DetailParameter].texture == 0);
    CHECK(first->textures[ParentTextureCount].slot == bench.resources.TextureSlot(FirstTexture));
    CHECK(bench.cache.HasUnsentValues(bench.id));
    bench.cache.Update();
    CHECK(bench.Info().desc == first);

    // 보낸 적 없는 사본은 새 값이 오면 바로 사라진다(마커를 기다리지 않는다).
    REQUIRE(bench.store.SetScalar(bench.id, bench.parent.Named("Wetness"), 1.0f));
    bench.cache.Update();
    CHECK(!bench.cache.HasUnmarkedRetired());
    bench.cache.MarkSent(bench.id);
    CHECK(!bench.cache.HasUnsentValues(bench.id) && !bench.cache.HasUnmarkedRetired());

    const render::RenderMaterialDesc* const sent = bench.Info().desc;
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(SecondTexture)));
    bench.cache.Update();
    CHECK(bench.Info().desc != sent && bench.cache.HasUnsentValues(bench.id));
    // 렌더러가 아직 옛 사본을 빌린다 — 첫 텍스처 사용자가 남는다.
    CHECK(sent->parameters[WetnessParameter].defaults[0] == 1.0);
    CHECK(bench.resources.Find(FirstTexture)->users == 1);
    // 거부된 뒤 또 바뀌어도 받아들여진 사본은 그대로다.
    REQUIRE(bench.store.SetScalar(bench.id, bench.parent.Named("Wetness"), 2.0f));
    bench.cache.Update();
    CHECK(sent->parameters[WetnessParameter].defaults[0] == 1.0);
    CHECK(!bench.cache.HasUnmarkedRetired());

    bench.cache.MarkSent(bench.id);
    REQUIRE(bench.cache.HasUnmarkedRetired());
    CHECK(bench.resources.Find(FirstTexture)->users == 1);
    render::testing::RecordingDevice device{bench.allocator};
    render::RenderLane lane{bench.allocator, device};
    render::RenderLaneConfig config;
    config.mode = render::RenderLaneMode::Inline;
    config.hangTimeoutMs = 0;
    REQUIRE(lane.Start(config));
    // 마커가 없으면 놓지 않는다.
    bench.cache.ReleaseReached(lane);
    CHECK(bench.resources.Find(FirstTexture)->users == 1);
    auto marker = lane.PostMarker();
    REQUIRE(marker);
    bench.cache.MarkRetired(marker.Value());
    CHECK(!bench.cache.HasUnmarkedRetired());
    REQUIRE(lane.WaitMarker(marker.Value()));
    bench.cache.ReleaseReached(lane);
    CHECK(bench.resources.Find(FirstTexture)->users == 0);
    CHECK(bench.resources.Find(SecondTexture)->users > 0);

    // 마커 없는 옛 사본이 남은 채 놓아도 모두 돌려준다.
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(FirstTexture)));
    bench.cache.Update();
    bench.cache.MarkSent(bench.id);
    CHECK(bench.cache.HasUnmarkedRetired());
    bench.cache.Release(bench.id);
    CHECK(!bench.cache.HasUnmarkedRetired());
    CHECK(bench.resources.Find(FirstTexture)->users == 0 &&
          bench.resources.Find(SecondTexture)->users == 0 &&
          bench.resources.Find(ParentAsset)->users == 0);
    CHECK(lane.Shutdown());
}

// 텍스처 칸: 처음에는 읽힐 때까지 기다리고, 그 뒤에는 읽힐 때까지 앞 텍스처를 쓰되 다른 값은 바로
// 바뀐다. 실패·다른 차원은 앞 텍스처를 두고, 값을 지우면 부모 텍스처로 돌아간다.
TEST(WorldIntegration_RuntimeMaterialCacheTextures) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.ParentReady();
    bench.SetTexture(FirstTexture, TextureRenderState::Loading);
    const RuntimeMaterialParameter weights = bench.parent.Named("Weights");
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(FirstTexture)));
    CHECK(bench.cache.CheckLatest(bench.id).Error() == ErrorCode::NotFound);
    REQUIRE(bench.cache.Acquire(bench.id));
    CHECK(bench.Info().state == MaterialRenderState::WaitingTextures);
    CHECK(bench.cache.CheckLatest(bench.id).Error() == ErrorCode::NotReady);
    bench.SetTexture(FirstTexture, TextureRenderState::Uploading);
    bench.cache.Update();
    CHECK(bench.Info().state == MaterialRenderState::WaitingTextures);
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    bench.cache.Update();
    REQUIRE(bench.Info().state == MaterialRenderState::Ready);
    CHECK(bench.cache.CheckLatest(bench.id).IsOk());
    const auto shown = [&bench]() noexcept {
        const render::RenderMaterialDesc& desc = *bench.Info().desc;
        return desc.textures[desc.parameters[WeightsParameter].texture].slot;
    };
    // 텍스처 크기 노드가 읽을 값도 보이는 텍스처의 것이다(렌더러 53.4절 FU4).
    const auto shownExtent = [&bench]() noexcept {
        const render::RenderMaterialDesc& desc = *bench.Info().desc;
        CHECK(desc.textureExtents.Size() == desc.textures.Size());
        return desc.textureExtents[desc.parameters[WeightsParameter].texture];
    };
    const auto extentOf = [&bench](AssetId texture) noexcept {
        const FakeResources::Entry& entry = *bench.resources.Find(texture);
        return render::RenderTextureExtent{entry.textureWidth, entry.textureHeight, 1};
    };
    CHECK(shown() == bench.resources.TextureSlot(FirstTexture));
    CHECK(shownExtent() == extentOf(FirstTexture));

    bench.SetTexture(SecondTexture, TextureRenderState::Loading);
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(SecondTexture)));
    REQUIRE(bench.store.SetScalar(bench.id, bench.parent.Named("Wetness"), 0.75f));
    CHECK(bench.cache.CheckLatest(bench.id).Error() == ErrorCode::NotReady);
    bench.cache.Update();
    CHECK(shown() == bench.resources.TextureSlot(FirstTexture));
    CHECK(bench.Info().desc->parameters[WetnessParameter].defaults[0] == 0.75);
    // 값은 새것이지만 텍스처는 아직 앞 것이다.
    CHECK(bench.cache.CheckLatest(bench.id).Error() == ErrorCode::NotReady);
    bench.SetTexture(SecondTexture, TextureRenderState::Ready);
    bench.cache.Update();
    CHECK(bench.cache.CheckLatest(bench.id).IsOk());
    CHECK(shown() == bench.resources.TextureSlot(SecondTexture));
    CHECK(shownExtent() == extentOf(SecondTexture));
    CHECK(bench.resources.Find(FirstTexture)->users == 0);

    // cube는 2D 칸에 묶지 않는다.
    bench.SetTexture(FirstTexture, TextureRenderState::Ready,
                     graphics::TextureDimension::TextureCube);
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(FirstTexture)));
    bench.cache.Update();
    CHECK(shown() == bench.resources.TextureSlot(SecondTexture));
    CHECK(bench.cache.CheckLatest(bench.id).Error() == ErrorCode::DependencyFailed);

    // 정수 형식의 render target도 묶지 않는다.
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    bench.resources.Ensure(FirstTexture).textureFormat = graphics::PixelFormat::R32Uint;
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(SecondTexture)));
    bench.cache.Update();
    REQUIRE(bench.cache.CheckLatest(bench.id).IsOk());
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(FirstTexture)));
    bench.cache.Update();
    CHECK(shown() == bench.resources.TextureSlot(SecondTexture));
    CHECK(bench.cache.CheckLatest(bench.id).Error() == ErrorCode::DependencyFailed);
    bench.resources.Ensure(FirstTexture).textureFormat = graphics::PixelFormat::RGBA8Unorm;

    // 삽입 텍스처: 쓰는 동안 UsesLaneTexture가 참이다.
    const render::RenderHandle lane{SlotHandle{70, 3}};
    CHECK(!bench.cache.UsesLaneTexture(lane));
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(lane, LaneExtent)));
    bench.cache.Update();
    CHECK(shown() == lane.slot && bench.cache.UsesLaneTexture(lane));
    CHECK(shownExtent() == LaneExtent);
    CHECK(bench.resources.Find(SecondTexture)->users == 0 &&
          bench.resources.Find(FirstTexture)->users == 0);

    // 보이는 삽입 텍스처의 내용이 바뀌면 번호가 오른 사본을 한 번 다시 보낸다. 다른 텍스처의
    // 내용은 상관없다.
    bench.cache.MarkSent(bench.id);
    const uint64 content = bench.Info().desc->textureContentRevision;
    bench.cache.NoteLaneTextureContent(render::RenderHandle{SlotHandle{70, 4}});
    bench.cache.NoteLaneTextureContent(render::RenderHandle{});
    bench.cache.Update();
    CHECK(!bench.cache.HasUnsentValues(bench.id));
    bench.cache.NoteLaneTextureContent(lane);
    bench.cache.NoteLaneTextureContent(lane);
    bench.cache.Update();
    CHECK(bench.cache.HasUnsentValues(bench.id));
    CHECK(bench.Info().desc->textureContentRevision == content + 1 && shown() == lane.slot);
    bench.cache.MarkSent(bench.id);
    bench.cache.Update();
    CHECK(!bench.cache.HasUnsentValues(bench.id));
    REQUIRE(bench.store.Clear(bench.id, weights));
    bench.cache.Update();
    CHECK(shown() == ParentTextureSlot);
    CHECK(shownExtent() == ParentTextureExtent);
    // 렌더러가 옛 사본을 놓을 때까지 삽입 텍스처를 회수하면 안 된다.
    CHECK(bench.cache.UsesLaneTexture(lane));
    bench.cache.MarkSent(bench.id);
    CHECK(bench.cache.UsesLaneTexture(lane));
    bench.cache.DropUnmarkedRetired();
    CHECK(!bench.cache.UsesLaneTexture(lane));

    // 없음은 부모 칸도 런타임 칸도 가리키지 않는다.
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture{}));
    bench.cache.Update();
    CHECK(bench.Info().desc->parameters[WeightsParameter].texture == material::NoMaterialReference);
    bench.cache.Release(bench.id);
}

// 재지 않는 사용자가 있는 동안에만 부모를 "재지 않는다"로 하나 더 잡고, 자기가 바꾼 텍스처를
// 센다. 텍스처를 바꾸면 옮겨 세고, 세다가 실패하면 전의 것이 남고 다음 Update에서 다시 한다.
TEST(WorldIntegration_RuntimeMaterialCacheUserKinds) {
    Bench bench;
    REQUIRE(bench.ready);
    rocks::test::texture_use_test_support::RecordedTextureUses recorded(bench.allocator);
    bench.resources.textureUses = &recorded;
    bench.ParentReady();
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    bench.SetTexture(SecondTexture, TextureRenderState::Ready);
    const RuntimeMaterialParameter weights = bench.parent.Named("Weights");
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(bench.cache.Acquire(bench.id, MaterialUserKind::Measured));
    const FakeResources::Entry& parent = *bench.resources.Find(ParentAsset);
    CHECK(parent.users == 1 && parent.unmeasuredUsers == 0);
    CHECK(recorded.UnmeasuredCount(FirstTexture) == 0);

    for (uint32 user = 0; user < 2; ++user) {
        REQUIRE(bench.cache.Acquire(bench.id));
        CHECK(parent.users == 2 && parent.unmeasuredUsers == 1);
        CHECK(recorded.UnmeasuredCount(FirstTexture) == 1);
    }

    recorded.failure = ErrorCode::OutOfMemory;
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(SecondTexture)));
    bench.cache.Update();
    CHECK(recorded.UnmeasuredCount(FirstTexture) == 1 &&
          recorded.UnmeasuredCount(SecondTexture) == 0);
    recorded.failure = ErrorCode::None;
    bench.cache.Update();
    CHECK(recorded.UnmeasuredCount(FirstTexture) == 0 &&
          recorded.UnmeasuredCount(SecondTexture) == 1);

    // 렌더러가 아직 그리는 사본의 텍스처도 센다.
    bench.cache.MarkSent(bench.id);
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(FirstTexture)));
    bench.cache.Update();
    CHECK(recorded.UnmeasuredCount(FirstTexture) == 1 &&
          recorded.UnmeasuredCount(SecondTexture) == 1);
    bench.cache.MarkSent(bench.id);
    bench.cache.Update();
    CHECK(recorded.UnmeasuredCount(FirstTexture) == 1 &&
          recorded.UnmeasuredCount(SecondTexture) == 0);

    bench.cache.Release(bench.id);
    CHECK(parent.unmeasuredUsers == 1 && recorded.UnmeasuredCount(FirstTexture) == 1);
    bench.cache.Release(bench.id);
    CHECK(parent.users == 1 && parent.unmeasuredUsers == 0);
    CHECK(recorded.UnmeasuredCount(FirstTexture) == 0);
    // 잡지 않은 종류로 놓으면 빼지 않는다.
    bench.cache.Release(bench.id);
    CHECK(parent.users == 1 && parent.unmeasuredUsers == 0 && bench.cache.Count() == 1);
    bench.cache.Release(bench.id, MaterialUserKind::Measured);
    CHECK(parent.users == 0 && bench.cache.Count() == 0);

    // 마지막 사용자가 재지 않는 쪽이어도 모두 놓는다.
    REQUIRE(bench.cache.Acquire(bench.id));
    CHECK(recorded.UnmeasuredCount(FirstTexture) == 1);
    bench.cache.Release(bench.id, MaterialUserKind::Measured);
    CHECK(parent.users == 2 && recorded.UnmeasuredCount(FirstTexture) == 1);
    bench.cache.Release(bench.id);
    CHECK(parent.users == 0 && recorded.UnmeasuredCount(FirstTexture) == 0);
}

// 쓰는 텍스처가 바뀐 것만 바뀌었다고 알린다. 처음 준비된 것도 든다. 지우면 다음 변경까지 없다.
TEST(WorldIntegration_RuntimeMaterialCacheTextureChanges) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.ParentReady();
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    bench.SetTexture(SecondTexture, TextureRenderState::Loading);
    const RuntimeMaterialParameter weights = bench.parent.Named("Weights");
    auto other = bench.store.Create(ParentAsset);
    REQUIRE(other);
    CHECK(!bench.cache.HasTextureChanges() && !bench.cache.HaveTexturesChanged(bench.id));
    REQUIRE(bench.cache.Acquire(bench.id) && bench.cache.Acquire(other.Value()));
    CHECK(bench.cache.HasTextureChanges() && bench.cache.HaveTexturesChanged(bench.id) &&
          bench.cache.HaveTexturesChanged(other.Value()));
    bench.cache.ClearTextureChanges();
    CHECK(!bench.cache.HasTextureChanges() && !bench.cache.HaveTexturesChanged(bench.id));

    REQUIRE(bench.store.SetScalar(bench.id, bench.parent.Named("Wetness"), 1.0f));
    bench.cache.Update();
    CHECK(!bench.cache.HasTextureChanges());

    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(FirstTexture)));
    bench.cache.Update();
    CHECK(bench.cache.HaveTexturesChanged(bench.id) &&
          !bench.cache.HaveTexturesChanged(other.Value()));
    bench.cache.ClearTextureChanges();

    // 읽는 중인 텍스처는 보일 때 바뀐다.
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(SecondTexture)));
    bench.cache.Update();
    bench.cache.ClearTextureChanges();
    bench.cache.Update();
    CHECK(!bench.cache.HasTextureChanges());
    bench.SetTexture(SecondTexture, TextureRenderState::Ready);
    bench.cache.Update();
    CHECK(bench.cache.HaveTexturesChanged(bench.id));
    bench.cache.Release(bench.id);
    bench.cache.Release(other.Value());
    CHECK(!bench.cache.HaveTexturesChanged(bench.id));
}

// 텍스처를 읽는 배율은 저장소의 값으로 계산한다. 값이 배율을 바꾸면 텍스처가 그대로여도 다시 적어야
// 하고, 배율과 무관한 값은 그렇지 않다. 부모를 고쳐 저장해 배율이 바뀐 것도 같다.
TEST(WorldIntegration_RuntimeMaterialCacheTextureScales) {
    Bench bench;
    REQUIRE((bench.ready && bench.parent.TileWeightsByWetness()));
    bench.ParentReady();
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    REQUIRE(bench.store.SetTexture(bench.id, bench.parent.Named("Weights"),
                                   RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(bench.cache.Acquire(bench.id));
    const auto scaleOf = [&bench](uint32 parameter) noexcept {
        const MaterialRenderInfo info = bench.Info();
        for (const MaterialTextureScale& scale : info.textureScales) {
            if (scale.texture == info.desc->parameters[parameter].texture) {
                return scale.scale;
            }
        }

        return -1.0;
    };
    // Weights는 자기 칸이고 Detail은 부모의 칸이다.
    CHECK(bench.Info().textureScales.Size() == 2);
    CHECK(scaleOf(WeightsParameter) == 0.25 && scaleOf(DetailParameter) == 1.0);
    bench.cache.ClearTextureChanges();

    REQUIRE(bench.store.SetVector(bench.id, bench.parent.Named("Tint"), LinearColor()));
    bench.cache.Update();
    CHECK(!bench.cache.HasTextureChanges() && scaleOf(WeightsParameter) == 0.25);

    REQUIRE(bench.store.SetScalar(bench.id, bench.parent.Named("Wetness"), 4.0f));
    bench.cache.Update();
    CHECK(bench.cache.HaveTexturesChanged(bench.id) && scaleOf(WeightsParameter) == 4.0);
    bench.cache.ClearTextureChanges();

    // 부모의 새 판이 Detail을 다른 채널에서 읽는다.
    bench.parent.artifacts[0].textureSamples[1].uvChannel = 2;
    RenderResourceSwap swap(bench.allocator);
    REQUIRE(swap.materials.TryPushBack(ParentAsset));
    bench.cache.NoteRefreshed(swap);
    bench.cache.Update();
    CHECK(bench.cache.HaveTexturesChanged(bench.id) && scaleOf(WeightsParameter) == 4.0);
    REQUIRE(bench.Info().textureScales.Size() == 2);
    CHECK(bench.Info().textureScales[1].uvChannel == 2);
    bench.cache.Release(bench.id);
}

// 부모를 고쳐 저장해 표면을 미는 거리만 바뀌어도 쓰임을 다시 적게 한다. 보임을 판단하는 여유가 그
// 거리다. 거리가 그대로인 새 판은 알리지 않는다.
TEST(WorldIntegration_RuntimeMaterialCacheReachChanges) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.ParentReady();
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    REQUIRE(bench.store.SetTexture(bench.id, bench.parent.Named("Weights"),
                                   RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(bench.cache.Acquire(bench.id));
    const auto refresh = [&bench]() noexcept {
        bench.cache.ClearTextureChanges();
        RenderResourceSwap swap(bench.allocator);
        CHECK(swap.materials.TryPushBack(ParentAsset));
        bench.cache.NoteRefreshed(swap);
        bench.cache.Update();
        return bench.cache.HaveTexturesChanged(bench.id);
    };
    CHECK(!refresh());
    bench.resources.Ensure(ParentAsset).worldOffsetReach = 10.0f;
    CHECK((refresh() && bench.Info().worldOffsetReach == 10.0f));
    CHECK(!refresh());
    bench.resources.Ensure(ParentAsset).displacementReach = 3.0f;
    CHECK((refresh() && bench.Info().displacementReach == 3.0f));
    CHECK(!refresh());
    // 가상 텍스처에 그리는 출력이 생기거나 없어져도 알린다.
    const bool draws = bench.Info().drawsVirtualTextures;
    bench.resources.Ensure(ParentAsset).drawsVirtualTextures = !draws;
    CHECK((refresh() && bench.Info().drawsVirtualTextures == !draws));
    CHECK(!refresh());
    bench.cache.Release(bench.id);
}

// 쿠킹한 셰이더가 읽지 않는 텍스처 파라미터(접힌 분기의 것)는 종류를 모르므로 어떤 차원이든 받는다.
TEST(WorldIntegration_RuntimeMaterialCacheUnreadTexture) {
    Bench bench;
    REQUIRE(bench.ready);
    // Detail의 자리가 마지막이다.
    REQUIRE(bench.parent.artifacts[0].textures.Last().parameter == DetailParameter);
    (void)bench.parent.artifacts[0].textures.TryPopBack();
    bench.ParentReady();
    bench.SetTexture(FirstTexture, TextureRenderState::Ready,
                     graphics::TextureDimension::TextureCube);
    REQUIRE(bench.store.SetTexture(bench.id, bench.parent.Named("Detail"),
                                   RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(bench.cache.Acquire(bench.id));
    bench.cache.Update();
    REQUIRE(bench.Info().state == MaterialRenderState::Ready);
    const render::RenderMaterialDesc& desc = *bench.Info().desc;
    CHECK(desc.textures[desc.parameters[DetailParameter].texture].slot ==
          bench.resources.TextureSlot(FirstTexture));
    bench.cache.Release(bench.id);
}

// 부모가 실패하면 실패다. 저장소가 떼이거나 값이 지워져도 놓을 때까지 마지막 값으로 남는다.
TEST(WorldIntegration_RuntimeMaterialCacheParentFailureAndDetach) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.resources.Ensure(ParentAsset).state = MaterialRenderState::Failed;
    REQUIRE(bench.cache.Acquire(bench.id));
    CHECK(bench.Info().state == MaterialRenderState::Failed && bench.Info().desc == nullptr);
    bench.cache.Release(bench.id);

    bench.ParentReady();
    REQUIRE(bench.store.SetScalar(bench.id, bench.parent.Named("Wetness"), 0.5f));
    REQUIRE(bench.cache.Acquire(bench.id));
    REQUIRE(bench.Info().desc != nullptr);
    REQUIRE(bench.store.Release(bench.id));
    bench.cache.Update();
    REQUIRE(bench.Info().desc != nullptr);
    CHECK(bench.Info().desc->parameters[WetnessParameter].defaults[0] == 0.5);
    bench.cache.DetachStore(bench.store);
    bench.cache.Update();
    CHECK(bench.Info().desc->parameters[WetnessParameter].defaults[0] == 0.5);
    bench.cache.Release(bench.id);
    CHECK(bench.resources.Find(ParentAsset)->users == 0);
}

// 같은 파라미터를 이름과 키로 함께 바꾸면 마지막에 적은 쪽이 이긴다(같은 자리의 값을 다시 적어도).
TEST(WorldIntegration_RuntimeMaterialCacheLastWriteWins) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.ParentReady();
    const RuntimeMaterialParameter byName = bench.parent.Named("Wetness");
    const RuntimeMaterialParameter byKey(bench.parent.parameters[WetnessParameter].key);
    REQUIRE(bench.store.SetScalar(bench.id, byName, 0.1f));
    REQUIRE(bench.store.SetScalar(bench.id, byKey, 0.2f));
    REQUIRE(bench.cache.Acquire(bench.id));
    const auto shown = [&bench]() noexcept {
        return static_cast<float>(bench.Info().desc->parameters[WetnessParameter].defaults[0]);
    };
    REQUIRE(bench.Info().desc != nullptr);
    CHECK(shown() == 0.2f);
    REQUIRE(bench.store.SetScalar(bench.id, byName, 0.3f));
    bench.cache.Update();
    CHECK(shown() == 0.3f);
    // 비트가 같은 값이어도 다른 쪽보다 나중에 적었으면 이긴다.
    REQUIRE(bench.store.SetScalar(bench.id, byKey, 0.2f));
    bench.cache.Update();
    CHECK(shown() == 0.2f);
    bench.cache.Release(bench.id);
}

// 글꼴 페이지: 부모를 읽는 중에 넣어도 글꼴 파라미터 모두에 들어가고, 보통 텍스처 파라미터는
// 그대로다. 이름이나 키로 짚은 텍스처는 적은 순서와 상관없이 페이지를 이긴다. AppliedValue는
// 그려지는 값을 준다(Docs/Design/Font 18.5절).
TEST(WorldIntegration_RuntimeMaterialCacheFontPage) {
    constexpr auto Kind = material::MaterialParameterType::Texture;
    Bench bench;
    REQUIRE(bench.ready);
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    bench.SetTexture(SecondTexture, TextureRenderState::Ready);
    const RuntimeMaterialParameter weights = bench.parent.Named("Weights");
    const RuntimeMaterialParameter detail = bench.parent.Named("Detail");
    const auto shown = [&bench](uint32 parameter) noexcept {
        const render::RenderMaterialDesc& desc = *bench.Info().desc;
        return desc.textures[desc.parameters[parameter].texture].slot;
    };
    const auto applied = [&bench](const RuntimeMaterialParameter& parameter) noexcept {
        auto value = bench.cache.AppliedValue(bench.id, parameter, Kind);
        return value && value.Value() != nullptr ? value.Value()->texture.asset : AssetId{};
    };
    const SlotHandle first = bench.resources.TextureSlot(FirstTexture);
    const SlotHandle second = bench.resources.TextureSlot(SecondTexture);

    REQUIRE(bench.store.SetFontPage(bench.id, RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(bench.cache.Acquire(bench.id));
    CHECK(bench.Info().state == MaterialRenderState::Loading);
    bench.parent.parameters[WeightsParameter].isFont = true;
    bench.ParentReady();
    bench.cache.Update();
    REQUIRE(bench.Info().desc != nullptr);
    CHECK(shown(WeightsParameter) == first && shown(DetailParameter) == ParentTextureSlot);
    CHECK(applied(weights) == FirstTexture && applied(detail).IsNull());

    // 이름으로 짚은 값이 먼저 있어도, 나중에 넣은 페이지가 덮지 않는다.
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(SecondTexture)));
    bench.cache.Update();
    CHECK(shown(WeightsParameter) == second && applied(weights) == SecondTexture);
    REQUIRE(bench.store.ClearFontPage(bench.id));
    REQUIRE(bench.store.SetFontPage(bench.id, RuntimeMaterialTexture(FirstTexture)));
    bench.cache.Update();
    CHECK(shown(WeightsParameter) == second && applied(weights) == SecondTexture);
    REQUIRE(bench.store.Clear(bench.id, weights));
    bench.cache.Update();
    CHECK(shown(WeightsParameter) == first && applied(weights) == FirstTexture);

    // 종류가 다른 이름 값은 버려지므로 페이지를 가리지 않는다.
    REQUIRE(bench.store.SetScalar(bench.id, weights, 1.0f));
    bench.cache.Update();
    CHECK(shown(WeightsParameter) == first && applied(weights) == FirstTexture);

    // 페이지를 지우면 부모 텍스처로 돌아가고 텍스처를 놓는다.
    REQUIRE(bench.store.ClearFontPage(bench.id));
    bench.cache.Update();
    CHECK(shown(WeightsParameter) == ParentTextureSlot && applied(weights).IsNull());
    bench.cache.Release(bench.id);
    CHECK(bench.resources.Find(FirstTexture)->users == 0 &&
          bench.resources.Find(SecondTexture)->users == 0 &&
          bench.resources.Find(ParentAsset)->users == 0);
}

// 부모의 새 판에서 글꼴 파라미터가 늘거나 줄면 페이지가 따라간다. 새 판이 준비될 때까지는 앞 판의
// 모습으로 그린다.
TEST(WorldIntegration_RuntimeMaterialCacheFontPageRefreshed) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.parent.parameters[WeightsParameter].isFont = true;
    bench.ParentReady();
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    bench.SetTexture(SecondTexture, TextureRenderState::Ready);
    REQUIRE(bench.store.SetFontPage(bench.id, RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(bench.cache.Acquire(bench.id));
    bench.cache.MarkSent(bench.id);
    const auto shown = [&bench](uint32 parameter) noexcept {
        const render::RenderMaterialDesc& desc = *bench.Info().desc;
        return desc.textures[desc.parameters[parameter].texture].slot;
    };
    const SlotHandle first = bench.resources.TextureSlot(FirstTexture);
    REQUIRE(bench.Info().desc != nullptr);
    CHECK(shown(WeightsParameter) == first && shown(DetailParameter) == ParentTextureSlot);

    RenderResourceSwap swap(bench.allocator);
    REQUIRE(swap.materials.TryPushBack(ParentAsset));
    const auto refresh = [&](render::RenderMaterialDesc& next) noexcept {
        bench.resources.Ensure(ParentAsset).desc = &next;
        bench.cache.NoteRefreshed(swap);
    };
    // 글꼴 파라미터가 둘이 된다.
    auto more =
        material::TryCopyMaterialParameters(bench.parent.parameters.View(), bench.allocator);
    REQUIRE(more);
    more.Value()[DetailParameter].isFont = true;
    render::RenderMaterialDesc both = bench.resources.materialDesc;
    both.parameters = more.Value().View();
    refresh(both);
    CHECK(shown(DetailParameter) == ParentTextureSlot);
    bench.cache.Update();
    CHECK(shown(WeightsParameter) == first && shown(DetailParameter) == first);
    bench.cache.MarkSent(bench.id);

    // 글꼴 파라미터가 없어진다. 페이지를 바꿔도 아무 일이 없고, 텍스처를 잡지 않는다.
    auto none =
        material::TryCopyMaterialParameters(bench.parent.parameters.View(), bench.allocator);
    REQUIRE(none);
    none.Value()[WeightsParameter].isFont = false;
    render::RenderMaterialDesc plain = bench.resources.materialDesc;
    plain.parameters = none.Value().View();
    refresh(plain);
    bench.cache.Update();
    CHECK(shown(WeightsParameter) == ParentTextureSlot &&
          shown(DetailParameter) == ParentTextureSlot);
    bench.cache.MarkSent(bench.id);
    REQUIRE(bench.store.SetFontPage(bench.id, RuntimeMaterialTexture(SecondTexture)));
    bench.cache.Update();
    CHECK(shown(WeightsParameter) == ParentTextureSlot);
    CHECK(bench.resources.Find(SecondTexture)->users == 0);

    // 다시 생기면 그동안 바뀐 페이지를 읽는다.
    bench.cache.MarkSent(bench.id);
    refresh(both);
    bench.cache.Update();
    const SlotHandle second = bench.resources.TextureSlot(SecondTexture);
    CHECK(shown(WeightsParameter) == second && shown(DetailParameter) == second);
    bench.cache.Release(bench.id);
    CHECK(bench.resources.Find(FirstTexture)->users == 0 &&
          bench.resources.Find(SecondTexture)->users == 0 &&
          bench.resources.Find(ParentAsset)->users == 0);
}

// 부모의 새 판을 렌더러가 아직 받지 않은 동안 페이지를 바꾸면, 렌더러에 있는 옛 판에는 그 판의 글꼴
// 파라미터에만 새 페이지가 들어간다.
TEST(WorldIntegration_RuntimeMaterialCacheFontPageWhileHeld) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.parent.parameters[WeightsParameter].isFont = true;
    bench.ParentReady();
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    bench.SetTexture(SecondTexture, TextureRenderState::Ready);
    REQUIRE(bench.store.SetFontPage(bench.id, RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(bench.cache.Acquire(bench.id));
    bench.cache.MarkSent(bench.id);

    // 새 판에서는 Weights가 아니라 Detail이 글꼴 파라미터다.
    auto parameters =
        material::TryCopyMaterialParameters(bench.parent.parameters.View(), bench.allocator);
    REQUIRE(parameters);
    parameters.Value()[WeightsParameter].isFont = false;
    parameters.Value()[DetailParameter].isFont = true;
    render::RenderMaterialDesc next = bench.resources.materialDesc;
    next.parameters = parameters.Value().View();
    bench.resources.Ensure(ParentAsset).desc = &next;
    RenderResourceSwap swap(bench.allocator);
    REQUIRE(swap.materials.TryPushBack(ParentAsset));
    bench.cache.NoteRefreshed(swap);
    bench.cache.Update();
    REQUIRE(bench.cache.HasUnsentValues(bench.id));

    REQUIRE(bench.store.SetFontPage(bench.id, RuntimeMaterialTexture(SecondTexture)));
    bench.cache.Update();
    const auto shown = [](const render::RenderMaterialDesc& desc, uint32 parameter) noexcept {
        return desc.textures[desc.parameters[parameter].texture].slot;
    };
    const SlotHandle second = bench.resources.TextureSlot(SecondTexture);
    const render::RenderMaterialDesc* const held = bench.cache.PrepareHeldValues(bench.id);
    REQUIRE(held != nullptr);
    CHECK(shown(*held, WeightsParameter) == second);
    CHECK(shown(*held, DetailParameter) == ParentTextureSlot);
    bench.cache.MarkHeldValuesSent(bench.id);
    REQUIRE(bench.Info().desc != nullptr);
    CHECK(shown(*bench.Info().desc, WeightsParameter) == ParentTextureSlot);
    CHECK(shown(*bench.Info().desc, DetailParameter) == second);

    bench.cache.MarkSent(bench.id);
    bench.cache.Release(bench.id);
    CHECK(bench.resources.Find(FirstTexture)->users == 0 &&
          bench.resources.Find(SecondTexture)->users == 0 &&
          bench.resources.Find(ParentAsset)->users == 0);
}

// 삽입 텍스처를 글꼴 페이지로 넣으면 내용이 바뀔 때 다시 보내고, 페이지를 바꾸면 새것을 읽는
// 중이어도 바로 그리지 않는다(주인이 곧 놓을 수 있다).
TEST(WorldIntegration_RuntimeMaterialCacheLaneFontPage) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.parent.parameters[WeightsParameter].isFont = true;
    bench.ParentReady();
    const render::RenderHandle lane{SlotHandle{70, 3}};
    REQUIRE(bench.store.SetFontPage(bench.id, RuntimeMaterialTexture(lane, LaneExtent)));
    REQUIRE(bench.cache.Acquire(bench.id));
    REQUIRE(bench.Info().desc != nullptr);
    const auto shown = [&bench]() noexcept {
        const render::RenderMaterialDesc& desc = *bench.Info().desc;
        return desc.textures[desc.parameters[WeightsParameter].texture].slot;
    };
    CHECK(shown() == lane.slot && bench.cache.UsesLaneTexture(lane));
    bench.cache.MarkSent(bench.id);

    const uint64 content = bench.Info().desc->textureContentRevision;
    bench.cache.NoteLaneTextureContent(lane);
    bench.cache.Update();
    CHECK(bench.cache.HasUnsentValues(bench.id));
    CHECK(bench.Info().desc->textureContentRevision == content + 1 && shown() == lane.slot);
    bench.cache.MarkSent(bench.id);

    bench.SetTexture(FirstTexture, TextureRenderState::Loading);
    REQUIRE(bench.store.SetFontPage(bench.id, RuntimeMaterialTexture(FirstTexture)));
    bench.cache.Update();
    CHECK(shown() == ParentTextureSlot && bench.cache.HasUnsentValues(bench.id));
    bench.cache.MarkSent(bench.id);
    bench.cache.DropUnmarkedRetired();
    CHECK(!bench.cache.UsesLaneTexture(lane));
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    bench.cache.Update();
    CHECK(shown() == bench.resources.TextureSlot(FirstTexture));
    bench.cache.Release(bench.id);
    CHECK(bench.resources.Find(FirstTexture)->users == 0);
}

// 그리고 있는 머티리얼의 새 텍스처가 실패하면 앞 텍스처를 두고 다른 값은 바뀐다. 그 뒤 다른
// 텍스처를 정하면 바뀐다.
TEST(WorldIntegration_RuntimeMaterialCacheFailedTexture) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.ParentReady();
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    const RuntimeMaterialParameter weights = bench.parent.Named("Weights");
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(bench.cache.Acquire(bench.id));
    REQUIRE(bench.Info().desc != nullptr);
    const auto shown = [&bench]() noexcept {
        const render::RenderMaterialDesc& desc = *bench.Info().desc;
        return desc.textures[desc.parameters[WeightsParameter].texture].slot;
    };
    CHECK(shown() == bench.resources.TextureSlot(FirstTexture));

    // 올리는 중이면 아직 바꾸지 않는다.
    bench.SetTexture(SecondTexture, TextureRenderState::Uploading);
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(SecondTexture)));
    REQUIRE(bench.store.SetScalar(bench.id, bench.parent.Named("Wetness"), 0.5f));
    bench.cache.Update();
    CHECK(shown() == bench.resources.TextureSlot(FirstTexture));
    CHECK(bench.Info().desc->parameters[WetnessParameter].defaults[0] == 0.5);
    bench.SetTexture(SecondTexture, TextureRenderState::Failed);
    bench.cache.Update();
    bench.cache.Update();
    CHECK(bench.Info().state == MaterialRenderState::Ready);
    CHECK(shown() == bench.resources.TextureSlot(FirstTexture));

    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture{}));
    bench.cache.Update();
    CHECK(bench.Info().desc->parameters[WeightsParameter].texture == material::NoMaterialReference);
    bench.cache.Release(bench.id);
    CHECK(bench.resources.Find(FirstTexture)->users == 0 &&
          bench.resources.Find(SecondTexture)->users == 0);
}

// 삽입 텍스처를 아직 읽는 중이거나 읽지 못한 에셋으로 바꾸면 앞 텍스처 대신 부모 텍스처를 그린다.
// 주인은 값을 바꾼 뒤 옛 텍스처를 바로 놓을 수 있다.
TEST(WorldIntegration_RuntimeMaterialCacheDropsReplacedLaneTexture) {
    for (const TextureRenderState next :
         {TextureRenderState::Loading, TextureRenderState::Uploading, TextureRenderState::Failed}) {
        Bench bench;
        REQUIRE(bench.ready);
        bench.ParentReady();
        const RuntimeMaterialParameter weights = bench.parent.Named("Weights");
        const render::RenderHandle lane{SlotHandle{70, 3}};
        REQUIRE(
            bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(lane, LaneExtent)));
        REQUIRE(bench.cache.Acquire(bench.id));
        REQUIRE(bench.Info().desc != nullptr);
        const auto shown = [&bench]() noexcept {
            const render::RenderMaterialDesc& desc = *bench.Info().desc;
            return desc.textures[desc.parameters[WeightsParameter].texture].slot;
        };
        CHECK(shown() == lane.slot);
        bench.cache.MarkSent(bench.id);

        bench.SetTexture(FirstTexture, next);
        REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(FirstTexture)));
        bench.cache.Update();
        CHECK(shown() == ParentTextureSlot && bench.cache.HasUnsentValues(bench.id));
        bench.cache.MarkSent(bench.id);
        bench.cache.DropUnmarkedRetired();
        CHECK(!bench.cache.UsesLaneTexture(lane));

        if (next != TextureRenderState::Failed) {
            bench.SetTexture(FirstTexture, TextureRenderState::Ready);
            bench.cache.Update();
            CHECK(shown() == bench.resources.TextureSlot(FirstTexture));
        }

        bench.cache.Release(bench.id);
        CHECK(bench.resources.Find(FirstTexture)->users == 0);
    }
}

// 할당이 어디서 실패해도 실패로 굳지 않고 다음 Update에서 완성된다. 그동안 그리던 사본은 그대로고,
// 놓으면 사용자가 남지 않는다.
TEST(WorldIntegration_RuntimeMaterialCacheAllocationRetry) {
    constexpr uint64 MaxAttempts = 128;
    bool finished = false;
    for (uint64 failAt = 1; failAt <= MaxAttempts && !finished; ++failAt) {
        SystemAllocator inner;
        test::NFailAllocator gate(inner);
        ParentMaterial parent(inner);
        FakeResources resources;
        RuntimeMaterialStore store(inner);
        RuntimeMaterialRenderCache cache(gate, resources);
        REQUIRE(parent.ready);
        parent.Install(resources);
        REQUIRE(cache.AttachStore(store, &parent.names));
        auto made = store.Create(ParentAsset);
        REQUIRE(made);
        const RuntimeMaterialId id = made.Value();
        REQUIRE(store.SetScalar(id, parent.Named("Wetness"), 0.5f));
        const render::RenderHandle lane{SlotHandle{70, 3}};
        REQUIRE(store.SetTexture(id, parent.Named("Weights"),
                                 RuntimeMaterialTexture(lane, LaneExtent)));
        REQUIRE(cache.Acquire(id));
        resources.Ensure(ParentAsset).state = MaterialRenderState::Ready;

        gate.FailOnAttempt(failAt);
        cache.Update();
        finished = gate.Attempts() < failAt;
        gate.DisableFailure();
        MaterialRenderInfo info;
        REQUIRE(cache.Find(id, info));
        CHECK(info.state != MaterialRenderState::Failed);
        cache.Update();
        REQUIRE((cache.Find(id, info) && info.desc != nullptr));
        CHECK(info.desc->parameters[WetnessParameter].defaults[0] == 0.5);
        CHECK(info.desc->textures[info.desc->parameters[WeightsParameter].texture].slot ==
              lane.slot);
        cache.MarkSent(id);

        // 그리는 중에 실패하면 앞 사본이 남는다.
        REQUIRE(store.SetScalar(id, parent.Named("Wetness"), 0.75f));
        gate.FailOnAttempt(failAt);
        cache.Update();
        const bool failed = gate.Attempts() >= failAt;
        gate.DisableFailure();
        REQUIRE((cache.Find(id, info) && info.desc != nullptr));
        CHECK(info.desc->parameters[WetnessParameter].defaults[0] == (failed ? 0.5 : 0.75));
        cache.Update();
        REQUIRE((cache.Find(id, info) && info.desc != nullptr));
        CHECK(info.desc->parameters[WetnessParameter].defaults[0] == 0.75);

        cache.Release(id);
        CHECK(!cache.UsesLaneTexture(lane) && resources.Find(ParentAsset)->users == 0);
    }

    CHECK(finished);
}

// 부모의 새 판: 파라미터 순서가 바뀌어도 값과 텍스처 칸이 같은 파라미터를 따라가고, 새 사본을
// 렌더러가 받을 때까지 옛 판을 놓지 못하게 한다. 텍스처의 새 판은 그 칸만 바꾼다.
TEST(WorldIntegration_RuntimeMaterialCacheRefreshed) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.ParentReady();
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    REQUIRE(bench.store.SetTexture(bench.id, bench.parent.Named("Weights"),
                                   RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(bench.store.SetScalar(bench.id, bench.parent.Named("Wetness"), 0.5f));
    REQUIRE(bench.cache.Acquire(bench.id));
    bench.cache.MarkSent(bench.id);
    CHECK(!bench.cache.HasPendingRefresh());

    // 새 부모 판: Snow가 없어져 그 뒤 파라미터의 번호가 하나씩 당겨진다.
    constexpr uint32 newWeights = WeightsParameter - 1;
    constexpr uint32 newDetail = DetailParameter - 1;
    auto parameters =
        material::TryCopyMaterialParameters(bench.parent.parameters.View(), bench.allocator);
    REQUIRE((parameters && parameters.Value().TryRemoveAt(SnowParameter)));
    Array<material::MaterialArtifact> artifacts(bench.allocator);
    REQUIRE(artifacts.TryEmplaceBack(bench.allocator));
    for (const uint32 parameter : {newWeights, newDetail}) {
        material::MaterialTextureSlot slot;
        slot.source = material::MaterialTextureSource::Parameter;
        slot.kind = material::MaterialTextureKind::Texture2D;
        slot.parameter = parameter;
        slot.texture = 0;
        REQUIRE(artifacts[0].textures.TryPushBack(slot));
        REQUIRE(artifacts[0].textureSamples.TryPushBack(
            PlainSample(static_cast<uint32>(artifacts[0].textures.Size() - 1))));
    }

    render::RenderMaterialDesc next = bench.resources.materialDesc;
    next.parameters = parameters.Value().View();
    next.artifacts = artifacts.View();
    bench.resources.Ensure(ParentAsset).desc = &next;
    RenderResourceSwap swap(bench.allocator);
    REQUIRE(swap.materials.TryPushBack(ParentAsset));
    const render::RenderMaterialDesc* const sent = bench.Info().desc;
    bench.cache.NoteRefreshed(swap);
    CHECK(bench.cache.IsRebuildPending(bench.id) && bench.cache.HasPendingRefresh());
    CHECK(bench.Info().desc == sent && !bench.cache.HasUnsentValues(bench.id));
    bench.cache.Update();
    CHECK(!bench.cache.IsRebuildPending(bench.id) && bench.cache.HasPendingRefresh());
    REQUIRE((bench.Info().desc != nullptr && bench.Info().desc != sent));
    const render::RenderMaterialDesc& desc = *bench.Info().desc;
    CHECK(desc.parameters[WetnessParameter].defaults[0] == 0.5);
    CHECK(desc.parameters[newDetail].texture == 0);
    CHECK(desc.textures[desc.parameters[newWeights].texture].slot ==
          bench.resources.TextureSlot(FirstTexture));
    bench.cache.MarkSent(bench.id);
    CHECK(!bench.cache.HasPendingRefresh());

    // 텍스처의 새 판: 크기를 다시 읽는다.
    constexpr uint32 newWidth = 1024;
    bench.resources.Ensure(FirstTexture).textureWidth = newWidth;
    swap.Clear();
    REQUIRE(swap.textures.TryPushBack(FirstTexture));
    bench.cache.NoteRefreshed(swap);
    bench.cache.Update();
    CHECK(bench.cache.HasUnsentValues(bench.id) && bench.cache.HasPendingRefresh());
    const render::RenderMaterialDesc& resized = *bench.Info().desc;
    CHECK(resized.textureExtents[resized.parameters[newWeights].texture].x == newWidth);
    bench.cache.MarkSent(bench.id);

    // 셰이더가 읽지 못하는 차원이 되면 부모 텍스처로 그리고, 다시 고치면 돌아온다.
    bench.SetTexture(FirstTexture, TextureRenderState::Ready,
                     graphics::TextureDimension::TextureCube);
    bench.cache.NoteRefreshed(swap);
    bench.cache.Update();
    CHECK(bench.Info().desc->parameters[newWeights].texture == 0);
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    bench.cache.NoteRefreshed(swap);
    bench.cache.Update();
    CHECK(bench.Info().desc->parameters[newWeights].texture != 0);

    bench.cache.Release(bench.id);
    CHECK(bench.resources.Find(FirstTexture)->users == 0 &&
          bench.resources.Find(ParentAsset)->users == 0);
}

// 값으로 넣은 텍스처는 그 파라미터를 읽는 셰이더가 바라는 종류로 잡는다. 같은 텍스처라도 모든 mip이
// 필요한 파라미터만 모든 mip을 기다리고, 큰 mip을 읽지 못하면 있는 mip으로 그린다.
TEST(WorldIntegration_RuntimeMaterialCacheWholeResidentTextures) {
    Bench bench;
    REQUIRE(bench.ready);
    // Weights(slot 0)만 모든 mip이 필요하다.
    bench.parent.artifacts[0].textures[0].wholeResident = true;
    bench.ParentReady();
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    FakeResources::Entry& texture = bench.resources.Ensure(FirstTexture);
    texture.textureTailOnly = true;
    // 이미 그리고 있어야 칸마다 따로 바뀐다. 처음에는 모든 칸을 함께 기다린다(아래).
    REQUIRE(bench.cache.Acquire(bench.id));
    REQUIRE(bench.Info().desc != nullptr);
    for (const StringView name : {StringView("Weights"), StringView("Detail")}) {
        REQUIRE(bench.store.SetTexture(bench.id, bench.parent.Named(name),
                                       RuntimeMaterialTexture(FirstTexture)));
    }

    bench.cache.Update();
    const auto shows = [&bench](uint32 parameter) noexcept {
        const render::RenderMaterialDesc& desc = *bench.Info().desc;
        return desc.textures[desc.parameters[parameter].texture].slot ==
               bench.resources.TextureSlot(FirstTexture);
    };
    CHECK(!shows(WeightsParameter) && shows(DetailParameter));
    CHECK(texture.streamedUsers > 0 && texture.users > texture.streamedUsers);

    // 모든 mip이 올라왔다.
    texture.textureTailOnly = false;
    bench.cache.Update();
    CHECK(shows(WeightsParameter) && shows(DetailParameter));
    bench.cache.Release(bench.id);
    CHECK(texture.users == 0 && texture.streamedUsers == 0);

    // 처음 그릴 때는 모든 mip을 기다린다. 큰 mip을 읽지 못하면 있는 mip으로 그린다.
    texture.textureTailOnly = true;
    REQUIRE(bench.cache.Acquire(bench.id));
    bench.cache.Update();
    CHECK(bench.Info().state == MaterialRenderState::WaitingTextures);
    CHECK(bench.Info().desc == nullptr);
    texture.textureTailFailed = true;
    bench.cache.Update();
    REQUIRE(bench.Info().desc != nullptr);
    CHECK(shows(WeightsParameter) && shows(DetailParameter));
    bench.cache.Release(bench.id);
    CHECK(texture.users == 0 && texture.streamedUsers == 0);
}

// 부모의 새 판에서 텍스처는 그대로이고 종류만 바뀐다. 새 종류로 준비될 때까지 옛 종류로 쥔 것을
// 그린다.
TEST(WorldIntegration_RuntimeMaterialCacheWholeResidentChanges) {
    for (const bool whole : {false, true}) {
        Bench bench;
        REQUIRE(bench.ready);
        bench.parent.artifacts[0].textures[0].wholeResident = !whole;
        bench.ParentReady();
        // 텍스처가 늦게 올라온 적이 있다. 뒤의 변화는 따로 센다.
        bench.SetTexture(FirstTexture, TextureRenderState::Uploading);
        FakeResources::Entry& texture = bench.resources.Ensure(FirstTexture);
        REQUIRE(bench.cache.Acquire(bench.id));
        REQUIRE(bench.store.SetTexture(bench.id, bench.parent.Named("Weights"),
                                       RuntimeMaterialTexture(FirstTexture)));
        bench.cache.Update();
        bench.SetTexture(FirstTexture, TextureRenderState::Ready);
        bench.cache.Update();
        REQUIRE(bench.Info().desc != nullptr);
        CHECK(bench.Info().desc->lateTextureRevision == 1);
        bench.cache.MarkSent(bench.id);
        const auto shows = [&bench]() noexcept {
            const render::RenderMaterialDesc& desc = *bench.Info().desc;
            return desc.textures[desc.parameters[WeightsParameter].texture].slot ==
                   bench.resources.TextureSlot(FirstTexture);
        };
        REQUIRE(shows());
        CHECK(texture.streamedUsers == (whole ? texture.users : 0));

        Array<material::MaterialArtifact> artifacts(bench.allocator);
        REQUIRE(artifacts.TryEmplaceBack(bench.allocator));
        for (const material::MaterialTextureSlot& old : bench.parent.artifacts[0].textures) {
            material::MaterialTextureSlot slot = old;
            slot.wholeResident = whole && slot.parameter == WeightsParameter;
            const uint32 number = static_cast<uint32>(artifacts[0].textures.Size());
            REQUIRE((artifacts[0].textures.TryPushBack(slot) &&
                     artifacts[0].textureSamples.TryPushBack(PlainSample(number))));
        }

        render::RenderMaterialDesc next = bench.resources.materialDesc;
        next.artifacts = artifacts.View();
        bench.resources.Ensure(ParentAsset).desc = &next;
        // 지금은 꼬리만 있어 Full 사용자는 기다린다.
        texture.textureTailOnly = true;
        RenderResourceSwap swap(bench.allocator);
        REQUIRE(swap.materials.TryPushBack(ParentAsset));
        bench.cache.NoteRefreshed(swap);
        bench.cache.Update();
        CHECK(shows());
        const uint64 late = bench.Info().desc->lateTextureRevision;
        texture.textureTailOnly = false;
        for (uint32 frame = 0; frame < 3; ++frame) {
            bench.cache.Update();
            bench.cache.MarkSent(bench.id);
        }

        CHECK(shows());
        CHECK(!bench.cache.HasPendingRefresh());
        // 큰 mip을 기다린 새 종류는 그림이 늦게 바뀐다.
        CHECK(bench.Info().desc->lateTextureRevision == late + (whole ? 1u : 0u));
        // 새 종류로 쥔다. 옛 종류는 렌더러가 다 쓸 때까지 앞 사본이 쥐고 있다.
        CHECK(whole ? texture.users > texture.streamedUsers : texture.streamedUsers > 0);
        bench.cache.Release(bench.id);
        CHECK(texture.users == 0 && texture.streamedUsers == 0);
        CHECK(bench.resources.Find(ParentAsset)->users == 0);
    }
}

// 텍스처를 읽는 동안 부모의 새 판이 종류를 바꾼다. 옛 종류로 쥔 것은 놓고 새 종류로 기다린다. 아직
// 아무것도 그리지 않았을 때와, 부모의 텍스처로 만든 사본을 아직 보내지 않았을 때다.
TEST(WorldIntegration_RuntimeMaterialCacheWholeResidentChangesWhileLoading) {
    for (const bool whole : {false, true}) {
        for (const bool hasCopy : {false, true}) {
            Bench bench;
            REQUIRE(bench.ready);
            bench.parent.artifacts[0].textures[0].wholeResident = !whole;
            bench.ParentReady();
            if (hasCopy) {
                REQUIRE(bench.cache.Acquire(bench.id));
                REQUIRE(bench.Info().desc != nullptr);
            }

            bench.SetTexture(FirstTexture, TextureRenderState::Loading);
            FakeResources::Entry& texture = bench.resources.Ensure(FirstTexture);
            REQUIRE(bench.store.SetTexture(bench.id, bench.parent.Named("Weights"),
                                           RuntimeMaterialTexture(FirstTexture)));
            if (!hasCopy) {
                REQUIRE(bench.cache.Acquire(bench.id));
            }

            bench.cache.Update();
            REQUIRE((bench.Info().desc != nullptr) == hasCopy);
            CHECK(texture.users == 1 && texture.streamedUsers == (whole ? 1 : 0));

            bench.parent.artifacts[0].textures[0].wholeResident = whole;
            RenderResourceSwap swap(bench.allocator);
            REQUIRE(swap.materials.TryPushBack(ParentAsset));
            bench.cache.NoteRefreshed(swap);
            bench.cache.Update();
            CHECK(texture.users == 1 && texture.streamedUsers == (whole ? 0 : 1));

            texture.textureState = TextureRenderState::Ready;
            bench.cache.Update();
            REQUIRE(bench.Info().desc != nullptr);
            const render::RenderMaterialDesc& desc = *bench.Info().desc;
            CHECK(desc.textures[desc.parameters[WeightsParameter].texture].slot ==
                  bench.resources.TextureSlot(FirstTexture));
            bench.cache.Release(bench.id);
            CHECK(texture.users == 0 && texture.streamedUsers == 0);
        }
    }
}

// 텍스처의 그림이 값을 바꾼 때보다 늦게 바뀌면 번호가 오른다. 값을 바꾼 쪽은 그때 가상 텍스처를
// 다시 그리게 할 수 없다. 값을 바꾼 Update에서 바로 보인 것과, 텍스처가 아닌 값은 아니다.
TEST(WorldIntegration_RuntimeMaterialCacheLateTextures) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.ParentReady();
    bench.SetTexture(FirstTexture, TextureRenderState::Loading);
    bench.SetTexture(SecondTexture, TextureRenderState::Ready);
    const RuntimeMaterialParameter weights = bench.parent.Named("Weights");
    const auto set = [&bench, weights](AssetId texture) noexcept {
        REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(texture)));
        bench.cache.Update();
    };
    const auto revision = [&bench]() noexcept {
        const render::RenderMaterialDesc* desc = bench.Info().desc;
        CHECK(desc != nullptr);
        return desc != nullptr ? desc->lateTextureRevision : ~0ull;
    };
    const auto shown = [&bench]() noexcept {
        const render::RenderMaterialDesc& desc = *bench.Info().desc;
        return desc.textures[desc.parameters[WeightsParameter].texture].slot;
    };
    const auto refresh = [&bench](AssetId texture) noexcept {
        RenderResourceSwap swap(bench.allocator);
        REQUIRE(swap.textures.TryPushBack(texture));
        bench.cache.NoteRefreshed(swap);
        bench.cache.Update();
    };

    // 첫 사본은 텍스처를 모두 기다린 뒤에 만들므로 늦은 것이 없다.
    REQUIRE(bench.store.SetTexture(bench.id, weights, RuntimeMaterialTexture(FirstTexture)));
    REQUIRE(bench.cache.Acquire(bench.id));
    bench.cache.Update();
    REQUIRE(bench.Info().desc == nullptr);
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    bench.cache.Update();
    CHECK(revision() == 0);

    // 준비된 텍스처와 텍스처가 아닌 값은 바로 보인다.
    set(SecondTexture);
    CHECK(shown() == bench.resources.TextureSlot(SecondTexture) && revision() == 0);
    REQUIRE(bench.store.SetScalar(bench.id, bench.parent.Named("Wetness"), 0.5f));
    bench.cache.Update();
    CHECK(revision() == 0);

    // 늦게 올라왔다. 한 번만 오른다.
    bench.SetTexture(FirstTexture, TextureRenderState::Uploading);
    set(FirstTexture);
    CHECK(shown() == bench.resources.TextureSlot(SecondTexture) && revision() == 0);
    bench.SetTexture(FirstTexture, TextureRenderState::Ready);
    bench.cache.Update();
    CHECK(shown() == bench.resources.TextureSlot(FirstTexture) && revision() == 1);
    REQUIRE(bench.store.SetScalar(bench.id, bench.parent.Named("Wetness"), 0.75f));
    bench.cache.Update();
    CHECK(revision() == 1);

    // 기다리다가 보이던 텍스처나 준비된 텍스처로 다시 바꾸면 늦은 것이 아니다.
    bench.SetTexture(SecondTexture, TextureRenderState::Loading);
    set(SecondTexture);
    set(FirstTexture);
    CHECK(revision() == 1);
    set(SecondTexture);
    set(AssetId{});
    CHECK(revision() == 1);
    bench.SetTexture(SecondTexture, TextureRenderState::Ready);
    set(SecondTexture);
    CHECK(shown() == bench.resources.TextureSlot(SecondTexture) && revision() == 1);

    // 보이는 텍스처를 다시 저장했거나 읽지 못한 mip을 뒤에 읽었다. 다른 텍스처의 것은 상관없다.
    refresh(FirstTexture);
    CHECK(revision() == 1);
    refresh(SecondTexture);
    CHECK(revision() == 2);

    // 셰이더가 읽지 못하는 차원이 되면 부모의 텍스처로 바뀌고, 고치면 돌아온다. 둘 다 늦게 바뀐
    // 것이다.
    bench.SetTexture(SecondTexture, TextureRenderState::Ready,
                     graphics::TextureDimension::TextureCube);
    refresh(SecondTexture);
    CHECK(revision() == 3 && bench.Info().desc->parameters[WeightsParameter].texture == 0);
    bench.SetTexture(SecondTexture, TextureRenderState::Ready);
    refresh(SecondTexture);
    CHECK(shown() == bench.resources.TextureSlot(SecondTexture) && revision() == 4);

    // 모양이 바뀐 render target은 지워진 채로 온다. 그것으로는 다시 그리지 않는다.
    bench.resources.Ensure(SecondTexture).isRenderTarget = true;
    refresh(SecondTexture);
    CHECK(revision() == 4);
    bench.cache.Release(bench.id);
}

// 실패한 부모를 고쳐 저장하면 런타임 머티리얼도 살아난다.
TEST(WorldIntegration_RuntimeMaterialCacheParentRecovers) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.resources.Ensure(ParentAsset).state = MaterialRenderState::Failed;
    REQUIRE(bench.cache.Acquire(bench.id));
    REQUIRE(bench.Info().state == MaterialRenderState::Failed);
    bench.ParentReady();
    bench.cache.Update();
    CHECK(bench.Info().state == MaterialRenderState::Failed);
    RenderResourceSwap swap(bench.allocator);
    REQUIRE(swap.materials.TryPushBack(ParentAsset));
    bench.cache.NoteRefreshed(swap);
    bench.cache.Update();
    CHECK(bench.Info().state == MaterialRenderState::Ready);
    // 렌더러에 보낸 것이 없으므로 옛 판을 붙잡지 않는다.
    CHECK(!bench.cache.HasPendingRefresh());
}

// 렌더러에 보내지 않는 쪽(UI)만 쓰는 머티리얼이다. 사본마다 번호가 오르고, 부모의 새 판이 오면 옛
// 판을 바로 놓고 새로 만든다. 저장소에서 지워도 옛 판을 붙잡지 않는다.
TEST(WorldIntegration_RuntimeMaterialCacheUnsentCopies) {
    Bench bench;
    REQUIRE(bench.ready);
    CHECK(bench.cache.ValuesRevision(bench.id) == 0);
    bench.ParentReady();
    REQUIRE(bench.cache.Acquire(bench.id));
    bench.cache.Update();
    const uint64 first = bench.cache.ValuesRevision(bench.id);
    REQUIRE((first != 0 && bench.Info().state == MaterialRenderState::Ready));
    bench.cache.Update();
    CHECK(bench.cache.ValuesRevision(bench.id) == first);
    REQUIRE(bench.store.SetScalar(bench.id, bench.parent.Named("Wetness"), 0.5f));
    bench.cache.Update();
    const uint64 second = bench.cache.ValuesRevision(bench.id);
    CHECK(second > first);

    RenderResourceSwap swap(bench.allocator);
    REQUIRE(swap.materials.TryPushBack(ParentAsset));
    bench.cache.NoteRefreshed(swap);
    CHECK(!bench.cache.HasPendingRefresh() && bench.Info().desc == nullptr);
    bench.cache.Update();
    REQUIRE(bench.Info().state == MaterialRenderState::Ready);
    CHECK(bench.cache.ValuesRevision(bench.id) > second);
    CHECK(bench.Info().desc->parameters[WetnessParameter].defaults[0] == 0.5);

    REQUIRE(bench.store.Release(bench.id));
    bench.cache.NoteRefreshed(swap);
    bench.cache.Update();
    CHECK(!bench.cache.HasPendingRefresh());
    bench.cache.Release(bench.id);
}

// 장면이 그 머티리얼을 지웠지만 UI가 계속 쓴다. 지운 것이 렌더러에 닿은 뒤로는 옛 판을 붙잡지
// 않는다.
TEST(WorldIntegration_RuntimeMaterialCacheRemovedFromRenderer) {
    Bench bench;
    REQUIRE(bench.ready);
    bench.ParentReady();
    REQUIRE((bench.cache.Acquire(bench.id) && bench.cache.Acquire(bench.id)));
    bench.cache.Update();
    bench.cache.MarkSent(bench.id);
    bench.cache.Release(bench.id);
    RenderResourceSwap swap(bench.allocator);
    REQUIRE(swap.materials.TryPushBack(ParentAsset));
    bench.cache.NoteRefreshed(swap);
    bench.cache.Update();
    CHECK(bench.cache.HasPendingRefresh());
    bench.cache.MarkRemoved(bench.id);
    CHECK(!bench.cache.HasPendingRefresh());
    bench.cache.Update();
    CHECK(bench.Info().state == MaterialRenderState::Ready);
    bench.cache.MarkRemoved(RuntimeMaterialId{});
    bench.cache.Release(bench.id);
}

} // namespace runtime_material_render_cache_tests_file
