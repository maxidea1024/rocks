// 가상 텍스처 에셋의 속성 행과 에셋 칸 좁히기의 시험이다(Docs/Design/VirtualTexture 9.1.2절):
// 단위의 경계, 층의 형식, 저장하기 전의 편집을 따라가는 글, 장치가 없을 때.
#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../../../Runtime/RenderBase/Tests/RecordingDevice.h"
#include "../Private/VirtualTextureDetails.h"
#include "../Private/VirtualTextureInfo.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <GraphicsTypes/PixelFormat.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Localization/TextContext.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Renderer/RuntimeVirtualTextureLayout.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/TerrainModule.h>
#include <TestSupport/Test.h>
#include <UiFramework/Text/TextLabel.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.generated.h>
#include <VirtualTextureTypes/RuntimeVirtualTexture.h>
#include <VirtualTextureTypes/VirtualTextureTypes.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/World.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

namespace rocks::editor::virtual_texture_details_tests_file {

namespace {

using graphics::PixelFormat;
using graphics::PixelFormatCaps;

constexpr PixelFormatCaps EveryCap = PixelFormatCaps::Sampled | PixelFormatCaps::Filterable |
                                     PixelFormatCaps::RenderTarget | PixelFormatCaps::Blendable |
                                     PixelFormatCaps::StorageWrite;

// text가 원문의 언어로 expected인지다.
bool Reads(const Text& text, StringView expected) noexcept {
    auto shown = ResolveText(text, TextContextSnapshot::Source());
    return shown && shown.Value().value.View() == expected;
}

bool Reads(const Result<Text>& text, StringView expected) noexcept {
    return text && Reads(text.Value(), expected);
}

struct DetailsTypes {
    explicit DetailsTypes(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator) {
        REQUIRE(RegisterWorldTypes(registration));
        REQUIRE(RegisterVirtualTextureTypes(registration));
        REQUIRE(RegisterWorldIntegrationTypes(registration));
        REQUIRE(RegisterTerrainTypes(registration));
    }

    ~DetailsTypes() noexcept {
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    TypeRegistry types;
    ModuleRegistration registration;
};

struct DetailsBench {
    DetailsBench() noexcept
        : types(allocator), objects(allocator, types.types, {0x5654, 1}), layouts(allocator),
          rows(allocator), cells(allocator) {
        device.SetPixelFormatCaps(EveryCap);
        device.MutableCaps().features.computeShaders = true;
        device.MutableCaps().features.textureRegionCopyReinterpret = true;
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        REQUIRE(shaper);
        rowUi.shaper = SharedPtr<ui::TextShaper>(shaper.Value());
        rowUi.fontSize = 10.0f;
        REQUIRE(details.Register(layouts, VirtualTextureInfoRows::FindDevice::CreateLambda(
                                              [this]() noexcept -> const graphics::Device* {
                                                  return hasDevice ? &device : nullptr;
                                              })));
        auto made = objects.NewObject<RuntimeVirtualTexture>(
            objects.OwnerAccess(), GeneratedType<RuntimeVirtualTexture>::Id());
        REQUIRE(made);
        target = made.Value().Handle();
        held = Move(made.Value());
    }

    ~DetailsBench() noexcept {
        cells.Clear();
        rows.Clear();
        details.Unregister();
        held.Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    template <class Edit>
    void Change(Edit&& edit) noexcept {
        auto borrowed =
            objects.ResolveForWrite<RuntimeVirtualTexture>(objects.OwnerAccess(), target);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        edit(*value.Value());
    }

    // 등록된 배치를 targets에 부르고 더한 행을 rows에 가져온다.
    void Layout(Span<const ObjectHandle> targets) noexcept {
        const ObjectAccessContext access = objects.OwnerAccess();
        auto type = objects.AcquireType(access, target);
        REQUIRE(type);
        InspectorLayoutBuilder builder(allocator, type.Value(), targets, objects, access);
        builder.SetRowUi(rowUi);
        rows.Clear();
        REQUIRE(layouts.Apply(builder, types.types));
        REQUIRE(builder.TakeCustoms(rows));
    }

    InspectorCustomRow* Row(StringView tag) noexcept {
        for (InspectorLayoutBuilder::Custom& custom : rows) {
            if (custom.tag.View() == tag) {
                return &custom.row;
            }
        }

        return nullptr;
    }

    // tag 행의 값 칸을 만든다. 행이 없거나 보이지 않으면 null이다.
    const ui::TextLabel* Label(StringView tag) noexcept {
        InspectorCustomRow* const row = Row(tag);
        if (row == nullptr || !row->visible.Execute()) {
            return nullptr;
        }

        auto made = row->makeValue.Execute(allocator);
        if (!made || !cells.TryPushBack(made.Value())) {
            return nullptr;
        }

        return static_cast<ui::TextLabel*>(made.Value().Get());
    }

    SystemAllocator allocator;
    render::testing::RecordingDevice device{allocator};
    bool hasDevice = true;
    DetailsTypes types;
    ObjectRegistry objects;
    InspectorClassLayouts layouts;
    VirtualTextureDetails details;
    RootRef<RuntimeVirtualTexture> held;
    ObjectHandle target;
    InspectorRowUi rowUi;
    Array<InspectorLayoutBuilder::Custom> rows;
    // Label이 만든 칸을 쥔다.
    Array<SharedPtr<ui::Element>> cells;
};

RuntimeVirtualTextureValues ValuesOf(uint32 tileCountLog2, VirtualTextureTileSize size) noexcept {
    RuntimeVirtualTextureValues values;
    values.tileCountLog2 = tileCountLog2;
    values.tileSize = size;
    return values;
}

} // namespace

TEST(VirtualTextureInfo_SizeUnits) {
    // 512까지는 texel이고 1024부터 Ki다.
    CHECK(Reads(VirtualTextureSizeText(ValuesOf(0, VirtualTextureTileSize::Texels256)),
                "256 Texels"));
    CHECK(Reads(VirtualTextureSizeText(ValuesOf(1, VirtualTextureTileSize::Texels256)),
                "512 Texels"));
    CHECK(Reads(VirtualTextureSizeText(ValuesOf(2, VirtualTextureTileSize::Texels256)),
                "1 KiTexels"));
    CHECK(Reads(VirtualTextureSizeText(ValuesOf(8, VirtualTextureTileSize::Texels256)),
                "64 KiTexels"));
    CHECK(Reads(VirtualTextureSizeText(ValuesOf(11, VirtualTextureTileSize::Texels256)),
                "512 KiTexels"));
    CHECK(Reads(VirtualTextureSizeText(ValuesOf(12, VirtualTextureTileSize::Texels256)),
                "1 MiTexels"));
    // 칸 하나가 4 byte이고 모든 mip을 센다.
    CHECK(Reads(VirtualTexturePageTableText(ValuesOf(0, VirtualTextureTileSize::Texels64)),
                "1 (0.1 KB)"));
    CHECK(Reads(VirtualTexturePageTableText(ValuesOf(12, VirtualTextureTileSize::Texels64)),
                "4096 (85.3 MB)"));

    // adaptive면 전체가 아니라 테이블 텍스처의 크기다. 타일이 적으면 나누지 않는다.
    RuntimeVirtualTextureValues adaptive = ValuesOf(16, VirtualTextureTileSize::Texels256);
    adaptive.isAdaptive = true;
    CHECK(Reads(VirtualTextureSizeText(adaptive), "16 MiTexels"));
    CHECK(Reads(VirtualTexturePageTableText(adaptive), "2048 (21.3 MB)"));
    adaptive.tileCountLog2 = 20;
    CHECK(Reads(VirtualTexturePageTableText(adaptive), "4096 (85.3 MB)"));
    adaptive.tileCountLog2 = 10;
    CHECK(Reads(VirtualTexturePageTableText(adaptive), "1024 (5.3 MB)"));
}

TEST(VirtualTextureInfo_ByteUnits) {
    constexpr uint64 Kilobyte = 1024;
    constexpr uint64 Megabyte = Kilobyte * 1024;
    constexpr uint64 Gigabyte = Megabyte * 1024;
    constexpr uint64 Terabyte = Gigabyte * 1024;
    CHECK(Reads(VirtualTextureByteText(0), "0.0 KB"));
    // KB는 올림한다.
    CHECK(Reads(VirtualTextureByteText(1), "0.1 KB"));
    CHECK(Reads(VirtualTextureByteText(Kilobyte), "1.0 KB"));
    CHECK(Reads(VirtualTextureByteText(Megabyte - 200), "1023.9 KB"));
    // 반올림해서 1024.0이 되면 다음 단위다.
    CHECK(Reads(VirtualTextureByteText(Megabyte - 1), "1.0 MB"));
    CHECK(Reads(VirtualTextureByteText(Megabyte + Megabyte / 2), "1.5 MB"));
    CHECK(Reads(VirtualTextureByteText(Gigabyte), "1.0 GB"));
    CHECK(Reads(VirtualTextureByteText(47 * Terabyte), "47.0 TB"));
    CHECK(Reads(VirtualTextureByteText(2048 * Terabyte), "2048.0 TB"));
}

TEST(VirtualTextureInfo_PriorityFollowsContent) {
    RuntimeVirtualTextureValues values;
    CHECK(Reads(VirtualTexturePriorityText(values), "High"));
    values.content = VirtualTextureContent::Mask4;
    CHECK(Reads(VirtualTexturePriorityText(values), "Below Normal"));
    values.useCustomPriority = true;
    values.customPriority = VirtualTexturePriority::Highest;
    CHECK(Reads(VirtualTexturePriorityText(values), "Highest"));
}

TEST(VirtualTextureInfo_LayersAndMemory) {
    render::RuntimeVirtualTextureLayout layout;
    layout.pool.tileSize = 256;
    layout.pool.border = 0;
    layout.pool.layerCount = 1;
    layout.pool.layers[0] = PixelFormat::RGBA8Unorm;
    CHECK(
        Reads(VirtualTextureLayersText(layout), graphics::PixelFormatName(layout.pool.layers[0])));

    // 타일 하나가 256 KB다. 2 × 2칸이면 level 0의 넷과 level 1의 하나다.
    RuntimeVirtualTextureValues values = ValuesOf(1, VirtualTextureTileSize::Texels256);
    CHECK(Reads(VirtualTextureMemoryText(values, layout), "1.3 MB"));
    // 거친 level을 빼면 넷만 남는다.
    values.removeLowMips = 1;
    CHECK(Reads(VirtualTextureMemoryText(values, layout), "1.0 MB"));

    layout.pool.layerCount = 2;
    layout.pool.layers[1] = PixelFormat::BC3Unorm;
    CHECK(Reads(VirtualTextureLayersText(layout), "RGBA8Unorm, BC3Unorm"));
}

TEST(VirtualTextureDetails_RowsFollowEdits) {
    DetailsBench bench;
    const ObjectHandle targets[] = {bench.target};
    bench.Layout(targets);
    REQUIRE(bench.rows.Size() == VirtualTextureInfoRowCount);
    CHECK(bench.Row("CurrentPriority")->advanced && !bench.Row("CurrentPriority")->afterFields);
    CHECK(!bench.Row("VirtualTextureSize")->advanced && bench.Row("Memory")->afterFields);

    const ui::TextLabel* const size = bench.Label("VirtualTextureSize");
    const ui::TextLabel* const table = bench.Label("PageTableSize");
    const ui::TextLabel* const layers = bench.Label("Layers");
    const ui::TextLabel* const priority = bench.Label("CurrentPriority");
    const ui::TextLabel* const memory = bench.Label("Memory");
    REQUIRE(memory != nullptr);
    String before(bench.allocator);
    REQUIRE(before.TryAssign(memory->GetText()));
    REQUIRE((size != nullptr && table != nullptr && layers != nullptr && priority != nullptr));
    CHECK(size->GetText() == "64 KiTexels");
    CHECK(table->GetText() == "256 (341.4 KB)");
    CHECK(layers->GetText() == "BC3UnormSrgb, BC3Unorm");
    CHECK(priority->GetText() == "High");

    // 보이는 동안의 편집은 같은 줄의 글을 고친다. 저장하지 않아도 된다.
    bench.Change([](RuntimeVirtualTexture& texture) noexcept {
        texture.tileCountLog2 = 10;
        texture.content = VirtualTextureContent::WorldHeight;
    });
    for (const StringView tag : {StringView("VirtualTextureSize"), StringView("PageTableSize"),
                                 StringView("Layers"), StringView("CurrentPriority")}) {
        CHECK(bench.Row(tag)->visible.Execute());
    }

    CHECK(size->GetText() == "256 KiTexels");
    CHECK(table->GetText() == "1024 (5.3 MB)");
    CHECK(layers->GetText() == "R16Unorm");
    CHECK(priority->GetText() == "Low");
    REQUIRE(bench.Row("Memory")->visible.Execute());
    CHECK(!memory->GetText().IsEmpty() && memory->GetText() != before.View());

    // 만들 수 없는 값이면 셀 것이 없다.
    bench.Change([](RuntimeVirtualTexture& texture) noexcept {
        texture.tileCountLog2 = VirtualTextureMaxAdaptiveTileCountLog2 + 1;
    });
    CHECK(!bench.Row("VirtualTextureSize")->visible.Execute());
    CHECK(!bench.Row("Layers")->visible.Execute());
}

TEST(VirtualTextureDetails_DeviceAndTargets) {
    DetailsBench bench;
    bench.hasDevice = false;
    const ObjectHandle targets[] = {bench.target, bench.target};
    bench.Layout(Span<const ObjectHandle>(targets, 1));
    CHECK(bench.Row("VirtualTextureSize")->visible.Execute());
    CHECK(!bench.Row("Layers")->visible.Execute());
    CHECK(!bench.Row("Memory")->visible.Execute());

    // 장치가 생기면 보인다.
    bench.hasDevice = true;
    CHECK(bench.Row("Layers")->visible.Execute());
    CHECK(bench.Row("Memory")->visible.Execute());

    // 여럿을 고르면 행이 없다.
    bench.Layout(targets);
    CHECK(bench.rows.IsEmpty());

    // 등록을 빼면 배치가 없다. 다시 빼도 된다.
    bench.details.Unregister();
    bench.details.Unregister();
    CHECK(bench.layouts.Size() == 0);
}

TEST(VirtualTextureDetails_NarrowsTheTextureFields) {
    DetailsBench bench;
    const TypeId wanted = GeneratedType<RuntimeVirtualTexture>::Id();
    for (const TypeId user :
         {GeneratedType<BoxComponent>::Id(), GeneratedType<TerrainProxy>::Id()}) {
        auto type = bench.types.types.Acquire(user);
        REQUIRE(type);
        InspectorLayoutBuilder builder(bench.allocator, type.Value(), {}, bench.objects,
                                       bench.objects.OwnerAccess());
        builder.SetRowUi(bench.rowUi);
        REQUIRE(bench.layouts.Apply(builder, bench.types.types));
        CHECK(builder.FieldAssetOf("virtualTextures") == wanted);

        // 이름이 바뀌면 배치가 조용히 빠진다. 그 이름의 필드가 있어야 한다.
        bool isField = false;
        for (TypeId owner = user; owner != TypeId{};) {
            auto lease = bench.types.types.Acquire(owner);
            REQUIRE(lease);
            for (const FieldSchema& field : lease.Value().Schema().fields) {
                const Span<const char> name = EffectiveToolName(field);
                isField = isField || StringView(name.Data(), name.Size()) == "virtualTextures";
            }

            owner = lease.Value().Schema().baseType;
        }

        CHECK(isField);
    }
}

} // namespace rocks::editor::virtual_texture_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
