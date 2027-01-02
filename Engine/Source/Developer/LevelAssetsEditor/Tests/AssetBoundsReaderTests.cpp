#include "LevelStreamingTestSupport.h"

#include <AssetRuntime/AssetBoundsDataExtension.h>
#include <AssetRuntime/AssetBoundsExtension.h>
#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <LevelAssets/WorldLayerAsset.generated.h>
#include <LevelAssetsEditor/AssetBoundsReader.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 저장이 에셋 크기를 모으고 읽는 AssetBoundsReader 시험이다(Docs/Design/WorldStreaming
// 2.5.1절). 층 에셋에 시험용 크기 확장을 건다: Night는 크기가 있고 Rain은 크기가 없다.
namespace rocks::level_streaming_test::asset_bounds_reader_file {

namespace {

constexpr usize MaxFailedAllocations = 4096;
constexpr Vec3d LayerBoxMin{-10.0, 0.0, 20.0};
constexpr Vec3d LayerBoxMax{30.0, 60.0, 20.0};

// 확장을 부른 수다. 시험마다 처음에 비운다.
usize layerBoundsReads = 0;

Result<bool> ReadLayerBox(Allocator& allocator, ObjectRegistry& registry,
                          const ObjectAccessContext&, ObjectHandle object,
                          Box<double>& box) noexcept {
    ++layerBoundsReads;
    // 원본을 읽는 확장처럼 할당한다.
    Array<uint8> scratch(allocator);
    if (auto grown = scratch.TryResize(1); !grown) {
        return Result<bool>::Failure(grown.Error());
    }

    const auto* layer = Pointer<WorldLayerAsset>(registry, object);
    if (layer == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    if (layer->layerType != WorldLayerType::Runtime) {
        return Result<bool>::Success(false);
    }

    box = Box<double>(LayerBoxMin, LayerBoxMax);
    return Result<bool>::Success(true);
}

constexpr AssetBoundsHook LayerBoundsHook{&ReadLayerBox};

// 층의 종류를 담은 사본이다.
struct LayerBoundsData final : AssetBoundsData {
    WorldLayerType layerType = WorldLayerType::Runtime;
};

Result<SharedPtr<const AssetBoundsData>> ReadLayerData(Allocator& allocator,
                                                       ObjectRegistry& registry,
                                                       const ObjectAccessContext&,
                                                       ObjectHandle object) noexcept {
    using DataResult = Result<SharedPtr<const AssetBoundsData>>;
    const auto* layer = Pointer<WorldLayerAsset>(registry, object);
    auto data = SharedPtr<LayerBoundsData>::TryMake(allocator);
    if (layer == nullptr || !data) {
        return DataResult::Failure(data ? ErrorCode::StaleHandle : data.Error());
    }

    data.Value()->layerType = layer->layerType;
    return DataResult::Success(SharedPtr<const AssetBoundsData>(Move(data.Value())));
}

constexpr AssetBoundsDataHook LayerDataHook{&ReadLayerData};

struct LayerBoundsScene {
    explicit LayerBoundsScene(const char* name) noexcept : scene(name) {
        layerBoundsReads = 0;
        AssetTypeHooks hooks;
        hooks.extension = &LayerBoundsHook;
        hooks.extensionKind = AssetBoundsExtension;
        auto registered = scene.hooks.Register(GeneratedType<WorldLayerAsset>::Id(), hooks);
        if (registered) {
            token = Move(registered.Value());
        }

        ready = scene.ready && token.IsActive() &&
                scene.SaveLayerType(RainId, WorldLayerType::Editor) &&
                scene.set.Close(FixedId(NightId)).IsOk() && scene.set.Close(FixedId(RainId)).IsOk();
    }

    bool IsOpen(uint64 id) noexcept {
        return scene.set.Find(FixedId(id)) != nullptr;
    }

    DescriptorScene scene;
    AssetTypeHookRegistration token;
    bool ready = false;
};

} // namespace

// 여러 번 물은 에셋도 한 번만 읽는다. 크기가 없거나 색인에 없는 에셋은 모르는 채 남고, 읽으려고
// 연 패키지만 닫는다.
TEST(AssetBoundsReader_ReadsEachAssetOnce) {
    LayerBoundsScene layers("streaming-asset-bounds");
    REQUIRE(layers.ready && layers.scene.set.Open(FixedId(RainId)));
    AssetBoundsReader bounds(layers.scene.env.allocator);
    ComponentBounds found;
    for (const uint64 id : {RainId, NightId, MissingLayerId, NightId, RainId}) {
        CHECK(!bounds.Find(FixedId(id), found));
    }

    REQUIRE(bounds.GatherResult());
    REQUIRE(bounds.Read(layers.scene.set, &layers.scene.hooks));
    CHECK(layerBoundsReads == 2);
    CHECK(!layers.IsOpen(NightId) && layers.IsOpen(RainId));

    REQUIRE(bounds.Find(FixedId(NightId), found));
    CHECK(found.origin == (LayerBoxMin + LayerBoxMax) * 0.5);
    CHECK(found.boxExtent == (LayerBoxMax - LayerBoxMin) * 0.5);
    CHECK(found.sphereRadius == found.boxExtent.Length());
    CHECK(!bounds.Find(FixedId(RainId), found) && !bounds.Find(FixedId(MissingLayerId), found));

    // 알아내지 못한 둘 가운데 id가 작은 것이 첫 번째다.
    const AssetBoundsReader::Missing missing = bounds.FindMissing();
    CHECK(missing.count == 2 && missing.error == ErrorCode::NotFound);
    CHECK(missing.first == FixedId(RainId < MissingLayerId ? RainId : MissingLayerId));
}

// 크기를 셈할 사본은 패키지를 닫은 뒤에도 유효하고, 에셋의 타입으로 물어야 받는다. 상자가 없어도
// 사본을 읽었으면 모르는 에셋이 아니다.
TEST(AssetBoundsReader_CopiesTheDataOfItsType) {
    const TypeId layerType = GeneratedType<WorldLayerAsset>::Id();
    LayerBoundsScene layers("streaming-asset-bounds-data");
    REQUIRE(layers.ready);
    AssetTypeHooks hooks;
    hooks.extension = &LayerDataHook;
    hooks.extensionKind = AssetBoundsDataExtension;
    const auto registered = layers.scene.hooks.Register(layerType, hooks);
    REQUIRE(registered);

    AssetBoundsReader bounds(layers.scene.env.allocator);
    ComponentBounds found;
    for (const uint64 id : {RainId, NightId, MissingLayerId}) {
        CHECK(bounds.FindData(FixedId(id), layerType) == nullptr);
    }

    REQUIRE(bounds.GatherResult() && bounds.Read(layers.scene.set, &layers.scene.hooks));
    CHECK(!layers.IsOpen(RainId) && !layers.IsOpen(NightId));
    const auto* const rain =
        static_cast<const LayerBoundsData*>(bounds.FindData(FixedId(RainId), layerType));
    CHECK(rain != nullptr && rain->layerType == WorldLayerType::Editor);
    CHECK(!bounds.Find(FixedId(RainId), found) && bounds.Find(FixedId(NightId), found));
    CHECK(bounds.FindData(FixedId(NightId), layerType) != nullptr);
    CHECK(bounds.FindData(FixedId(NightId), TypeId{1, 2}) == nullptr);
    CHECK(bounds.FindMissing().count == 1 && bounds.FindMissing().first == FixedId(MissingLayerId));
}

// 에셋이 많아 여러 번 나눠 닫아도 모두 읽고, 연 패키지는 남지 않는다.
TEST(AssetBoundsReader_ReadsManyAssets) {
    constexpr uint64 FirstLayer = 5600;
    constexpr uint64 LayerCount = 40;
    LayerBoundsScene layers("streaming-asset-bounds-many");
    REQUIRE(layers.ready);
    AssetBoundsReader bounds(layers.scene.env.allocator);
    ComponentBounds found;
    for (uint64 index = 0; index < LayerCount; ++index) {
        const char suffix[] = {static_cast<char>('A' + index / 10),
                               static_cast<char>('A' + index % 10), 0};
        String path(layers.scene.env.allocator);
        REQUIRE(path.TryAssign("/Game/Layers/Many") && path.TryAppend(suffix));
        const AssetId layer = FixedId(FirstLayer + index);
        auto logical = ParseLogicalPath(layers.scene.env.allocator, path.View());
        REQUIRE(
            logical &&
            layers.scene.set.Create(logical.Value(), GeneratedType<WorldLayerAsset>::Id(), layer) &&
            layers.scene.set.Save(layer, layers.scene.lock, EditorSaveOptions{}) &&
            layers.scene.set.Close(layer));
        CHECK(!bounds.Find(layer, found));
    }

    REQUIRE(bounds.Read(layers.scene.set, &layers.scene.hooks));
    CHECK(layerBoundsReads == LayerCount);
    for (uint64 index = 0; index < LayerCount; ++index) {
        CHECK(bounds.Find(FixedId(FirstLayer + index), found));
        CHECK(!layers.IsOpen(FirstLayer + index));
    }
}

// 확장 표가 없거나 확장이 없는 타입이면 모르는 채 남고 실패가 아니다.
TEST(AssetBoundsReader_NoExtension) {
    LayerBoundsScene layers("streaming-asset-bounds-none");
    REQUIRE(layers.ready);
    layers.token = AssetTypeHookRegistration{};
    const AssetTypeHookTable* tables[] = {nullptr, &layers.scene.hooks};
    for (const AssetTypeHookTable* table : tables) {
        AssetBoundsReader bounds(layers.scene.env.allocator);
        ComponentBounds found;
        CHECK(!bounds.Find(FixedId(NightId), found));
        REQUIRE(bounds.Read(layers.scene.set, table));
        CHECK(!bounds.Find(FixedId(NightId), found));
        CHECK(!layers.IsOpen(NightId));
    }

    CHECK(layerBoundsReads == 0);
}

// 할당이 하나라도 실패하면 OutOfMemory이고, 연 패키지는 남지 않는다.
TEST(AssetBoundsReader_AllocationFailures) {
    LayerBoundsScene layers("streaming-asset-bounds-memory");
    REQUIRE(layers.ready);
    test::NFailAllocator failing(layers.scene.env.allocator);
    bool finished = false;
    for (usize fail = 1; fail <= MaxFailedAllocations && !finished; ++fail) {
        failing.FailOnAttempt(fail);
        AssetBoundsReader bounds(failing);
        ComponentBounds found;
        for (const uint64 id : {NightId, RainId}) {
            CHECK(!bounds.Find(FixedId(id), found));
        }

        auto read = bounds.GatherResult();
        if (read) {
            read = bounds.Read(layers.scene.set, &layers.scene.hooks);
        }

        finished = read.IsOk();
        CHECK(finished || read.Error() == ErrorCode::OutOfMemory);
        CHECK(!finished || (fail > 1 && bounds.Find(FixedId(NightId), found)));
        CHECK(!layers.IsOpen(NightId) && !layers.IsOpen(RainId));
    }

    CHECK(finished);
}

} // namespace rocks::level_streaming_test::asset_bounds_reader_file
