#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../../Developer/ToolElements/Tests/ToolElementsTestShaper.h"
#include "../Private/RenderTargetMemoryRow.h"
#include "../Private/TextureBytesText.h"
#include "../Private/TextureDetailsLayout.h"

#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Inspector/InspectorLayoutBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <TestSupport/Test.h>
#include <Texture/RenderTargetTexture.generated.h>
#include <Texture/RenderTargetTexture.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <UiFramework/Text/TextLabel.h>

// 텍스처 편집기 세부의 render target 몫이다(Docs/Design/RenderTargetTexture.ko.md 4.3절·8장): 원본
// 행이 없고, 한 변이 2048을 넘으면 메모리 경고 줄이 보이며, 저장하기 전의 편집을 따라간다.
namespace render_target_details_tests_file {

using namespace rocks;
using editor::InspectorLayoutBuilder;
using editor::TextureDetailsLayout;
using Row = TextureDetailsLayout::Row;

namespace {

// 텍스처 타입을 등록해 둔다(registry보다 오래 산다).
struct TextureTypes {
    explicit TextureTypes(Allocator& allocator) noexcept
        : types(allocator), registration(types, allocator) {
        REQUIRE(RegisterTextureTypes(registration));
    }

    ~TextureTypes() noexcept {
        CHECK(registration.Unregister());
        CHECK(types.Shutdown());
    }

    TypeRegistry types;
    ModuleRegistration registration;
};

struct DetailsBench {
    DetailsBench() noexcept : types(allocator), objects(allocator, types.types, {0x5254, 2}) {
        auto shaper = SharedPtr<ui::test::ToolElementsTestShaper>::TryMake(allocator, allocator);
        REQUIRE(shaper);
        rowUi.shaper = SharedPtr<ui::TextShaper>(shaper.Value());
        rowUi.fontSize = 10.0f;
    }

    ~DetailsBench() noexcept {
        held.Reset();
        CHECK(objects.Shutdown(objects.OwnerAccess()));
    }

    // T를 만들어 대상으로 삼는다.
    template <class T>
    void Make() noexcept {
        auto made = objects.NewObject<Texture>(objects.OwnerAccess(), TypeIdOf<T>());
        REQUIRE(made);
        target = made.Value().Handle();
        held = Move(made.Value());
    }

    template <class T, class Edit>
    void Change(Edit&& edit) noexcept {
        auto borrowed = objects.ResolveForWrite<T>(objects.OwnerAccess(), target);
        REQUIRE(borrowed);
        auto value = borrowed.Value().Get();
        REQUIRE(value);
        edit(*value.Value());
    }

    // 배치 함수를 한 번 부르고 사용자 정의 행을 가져온다.
    void Customize(TextureDetailsLayout& layout,
                   Array<InspectorLayoutBuilder::Custom>& rows) noexcept {
        const ObjectAccessContext access = objects.OwnerAccess();
        auto type = objects.AcquireType(access, target);
        REQUIRE(type);
        const ObjectHandle targets[] = {target};
        InspectorLayoutBuilder builder(allocator, type.Value(), targets, objects, access);
        builder.SetRowUi(rowUi);
        const editor::InspectorInstanceLayout instance = layout.MakeLayout();
        REQUIRE(instance.customize.Execute(builder));
        REQUIRE(builder.TakeCustoms(rows));
    }

    SystemAllocator allocator;
    TextureTypes types;
    ObjectRegistry objects;
    RootRef<Texture> held;
    ObjectHandle target;
    editor::InspectorRowUi rowUi;
};

} // namespace

TEST(RenderTargetDetails_RowsAndMemoryWarning) {
    DetailsBench bench;
    bench.Make<RenderTargetTexture2D>();
    TextureDetailsLayout layout;
    Array<InspectorLayoutBuilder::Custom> rows(bench.allocator);
    bench.Customize(layout, rows);
    CHECK(!layout.ShowsRow(Row::ImportedSize) && !layout.ShowsRow(Row::SourceFormat));
    CHECK(layout.ShowsRow(Row::DisplayedSize) && layout.ShowsRow(Row::ResourceSize));
    // 경고 줄과 정보 행 넷이다.
    REQUIRE(rows.Size() == 5);
    CHECK(rows[0].tag.View() == "MemoryWarning");
    REQUIRE(rows[0].row.visible.IsBound() && rows[0].row.makeWholeRow.IsBound());
    CHECK(!rows[0].row.visible.Execute());

    // 2048까지는 조용하고, 넘으면 저장하기 전에도 보인다.
    bench.Change<RenderTargetTexture2D>([](RenderTargetTexture2D& value) noexcept {
        value.sizeX = 2048;
        value.sizeY = 2048;
    });
    CHECK(!rows[0].row.visible.Execute());
    bench.Change<RenderTargetTexture2D>(
        [](RenderTargetTexture2D& value) noexcept { value.sizeY = 4096; });
    CHECK(rows[0].row.visible.Execute());

    auto made = rows[0].row.makeWholeRow.Execute(bench.allocator);
    REQUIRE(made);
    auto* label = static_cast<ui::TextLabel*>(made.Value().Get());
    CHECK(label->GetText() == "Large render target: 64.0 MB of GPU memory");

    // 보이는 동안의 편집은 같은 줄의 글을 고친다.
    bench.Change<RenderTargetTexture2D>([](RenderTargetTexture2D& value) noexcept {
        value.targetFormat = RenderTargetTextureFormat::RGBA8;
    });
    CHECK(rows[0].row.visible.Execute());
    CHECK(label->GetText() == "Large render target: 32.0 MB of GPU memory");
    // 함께 쓸 수 없는 설정을 고르는 동안에도 줄이 남는다.
    bench.Change<RenderTargetTexture2D>([](RenderTargetTexture2D& value) noexcept {
        value.targetFormat = RenderTargetTextureFormat::RGBA8Srgb;
        value.supportsStorage = true;
    });
    CHECK(rows[0].row.visible.Execute());
    CHECK(label->GetText() == "Large render target: 32.0 MB of GPU memory");
}

TEST(RenderTargetDetails_PlainTextureKeepsSourceRows) {
    DetailsBench bench;
    bench.Make<Texture2D>();
    TextureDetailsLayout layout;
    Array<InspectorLayoutBuilder::Custom> rows(bench.allocator);
    bench.Customize(layout, rows);
    REQUIRE(rows.Size() == 6);
    CHECK(rows[0].tag.View() == "ImportedSize");
    CHECK(layout.ShowsRow(Row::ImportedSize) && layout.ShowsRow(Row::SourceFormat));
}

TEST(RenderTargetDetails_WarnsEachWideDimension) {
    RenderTargetTextureDesc desc;
    desc.sizeX = 2048;
    desc.sizeY = 2048;
    CHECK(!editor::WarnsRenderTargetMemory(desc));
    desc.sizeX = 2049;
    CHECK(editor::WarnsRenderTargetMemory(desc));
    desc.dimension = TextureDimension::TextureCube;
    desc.sizeX = 4096;
    desc.sizeY = 4096;
    CHECK(editor::WarnsRenderTargetMemory(desc));
}

} // namespace render_target_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
