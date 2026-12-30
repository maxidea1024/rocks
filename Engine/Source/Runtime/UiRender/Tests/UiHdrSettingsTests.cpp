#include <Config/CVarAccess.h>
#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>
#include <UiRender/UiHdrSettings.h>

// render.hdr.ui.* 설정 시험이다(Docs/Design/Renderer 51.8.17절).

namespace ui_hdr_settings_tests_file {

using namespace rocks;

namespace {

// Registry 문맥 ID다(시험 전용 고정 값).
constexpr ContextId UiHdrSettingContext{0x5549484452545354, 1};
constexpr float PaperWhite = 250.0f;

// 초기화한 설정 문맥 하나다. 소멸 순서: 문맥 → Registry → pool → 형식.
struct UiHdrSettingScene {
    UiHdrSettingScene() noexcept
        : types(allocator), names(allocator),
          objects(allocator, types, UiHdrSettingContext, MakeOptions(names)) {
        REQUIRE(names.Initialize());
        auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects,
                                                              config::ConfigContextOptions{});
        REQUIRE(made);
        config = Move(made.Value());
        REQUIRE(config->Initialize());
    }

    ~UiHdrSettingScene() noexcept {
        config = nullptr;
        CHECK(objects.Shutdown(objects.OwnerAccess()));
        CHECK(names.Shutdown());
        CHECK(types.Shutdown());
    }

    static RegistryOptions MakeOptions(NamePool& pool) noexcept {
        RegistryOptions options;
        options.names = &pool;
        return options;
    }

    // 콘솔 층에 값을 넣고 설정을 읽는다. 범위 밖 값은 앞 값을 그대로 둔다.
    ui::UiHdrOutputSettings Assign(StringView name, StringView value) noexcept {
        (void)config->AddAssignment(config::ConfigLayer::Console, "test", name, value);
        CHECK(config->Sync());
        const cvar::SnapshotBinding bound{config->Acquire()};
        return ui::ReadUiHdrOutput(true, PaperWhite, ui::UiHdrEncoding::ScRgb);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    NamePool names;
    ObjectRegistry objects;
    UniquePtr<config::ConfigContext> config;
};

} // namespace

TEST(UiRender_HdrSettingsReadTheOutput) {
    UiHdrSettingScene scene;
    REQUIRE(ui::RegisterUiHdrSettings(*scene.config));
    REQUIRE(scene.config->Sync());
    {
        // UI 흰색은 처음에 paper white를 따른다.
        const cvar::SnapshotBinding bound{scene.config->Acquire()};
        ui::UiHdrOutputSettings expected;
        expected.enabled = true;
        expected.encoding = ui::UiHdrEncoding::ScRgb;
        expected.paperWhiteNits = PaperWhite;
        expected.uiNits = PaperWhite;
        CHECK(ui::ReadUiHdrOutput(true, PaperWhite, ui::UiHdrEncoding::ScRgb) == expected);
        CHECK(!ui::ReadUiHdrOutput(false, PaperWhite, ui::UiHdrEncoding::Hdr10).enabled);
    }

    CHECK(scene.Assign("render.hdr.ui.nits", "120").uiNits == PaperWhite);
    CHECK(scene.Assign("render.hdr.ui.nits_mode", "1").uiNits == 120.0f);
    CHECK(scene.Assign("render.hdr.ui.nits", "20").uiNits == 120.0f);
    CHECK(scene.Assign("render.hdr.ui.level", "1.5").uiLevel == 1.5f);
    CHECK(scene.Assign("render.hdr.ui.level", "11").uiLevel == 1.5f);
    CHECK(scene.Assign("render.hdr.ui.eotf", "1").transfer == ui::UiHdrTransfer::Srgb);
    CHECK(scene.Assign("render.hdr.ui.eotf", "2").transfer == ui::UiHdrTransfer::Srgb);
    CHECK(scene.Assign("render.hdr.ui.blend", "1").blend == ui::UiHdrBlend::Linear);
}

} // namespace ui_hdr_settings_tests_file
