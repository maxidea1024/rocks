#include "../../InputActions/Tests/InputAssetScene.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <TestSupport/Test.h>
#include <UiScreens/Screen.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 월드 위젯에 건 위젯 에셋 시험이다(Docs/Design/UiToolkit 53.11.3절 7항): 막지 않는 준비, 캐시
// 공유, 그만두기, 시작한 뒤 바꾸기, 실패.

namespace rocks::ui {

namespace world_widget_asset_tests_file {

constexpr uint64 DesignLow = 50;
constexpr uint64 OtherDesignLow = 51;
constexpr uint64 MissingDesignLow = 52;
constexpr uint32 AssetPumpLimit = 64;
constexpr double AssetStepSeconds = 1.0 / 60.0;

// 월드 위젯이 남긴 Error 수다.
class WidgetErrorCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        count +=
            event.level == LogLevel::Error && event.category == "UiWorld.WorldWidget" ? 1u : 0u;
        return Result<void>::Success();
    }

    Result<void> Flush() noexcept override {
        return Result<void>::Success();
    }

    uint32 count = 0;
};

LogSystemConfig ManualWidgetLogs() noexcept {
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    config.globalMinimum = LogLevel::Warning;
    return config;
}

// 글자 하나(이름 label)를 root로 둔 위젯 에셋을 만든다.
bool AddDesign(input_asset_test::InputAssetScene& scene, uint64 id, StringView label) noexcept {
    const ObjectHandle asset = scene.AddAsset<WidgetAsset>(id);
    ObjectRegistry& source = scene.Source();
    const auto access = source.OwnerAccess();
    ObjectAccessScope scope(access);
    auto design = source.ResolveForWrite<WidgetAsset>(access, asset);
    if (!design) {
        return false;
    }

    WidgetAsset& value = *design.Value().Get().Value();
    value.SetController(ClassRef<UserWidget>::Of<UserWidget>());
    if (!value.Initialize(source)) {
        return false;
    }

    auto tree = source.ResolveForWrite<WidgetTree>(access, value.Tree());
    if (!tree) {
        return false;
    }

    WidgetTree& widgets = *tree.Value().Get().Value();
    auto root = widgets.ConstructWidget(source, GeneratedType<TextLabelWidget>::Id(), label);
    return root && widgets.SetRoot(source, root.Value().Handle());
}

// 쿠킹한 위젯 에셋 둘과, 그것을 읽는 시작한 게임 World다.
struct WidgetAssetBench {
    explicit WidgetAssetBench(bool withLoader = true) noexcept
        : scene(env), types(allocator), modules(types, allocator) {
        if (!scene.Ready() || !RegisterScreenTypes(env.modules) || !RegisterUiWorldTypes(modules) ||
            !AddDesign(scene, DesignLow, "healthBar") ||
            !AddDesign(scene, OtherDesignLow, "nameTag") || !scene.Start()) {
            return;
        }

        // 순서는 선택 의존이 정한다.
        const WorldSubsystemType subsystems[] = {WorldWidgetSubsystem::Type(),
                                                 ComponentAssetLoader::Type()};
        WorldDesc desc;
        desc.name = "WorldWidgetAssetTests";
        desc.context = {0x574944, 6};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, withLoader ? 2 : 1);
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize()) {
            return;
        }

        world = Move(made.Value());
        widgets = world->GetSubsystem<WorldWidgetSubsystem>();
        if (withLoader &&
            !world->GetSubsystem<ComponentAssetLoader>()->BindManager(*scene.manager)) {
            return;
        }

        ready = widgets != nullptr && world->BeginPlay().IsOk();
    }

    ~WidgetAssetBench() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }

        // World allocator에서 잡은 준비 callback이 여기서 놓인다.
        CHECK(!scene.manager || scene.manager->Pump());
    }

    ObjectHandle AddComponent() noexcept {
        auto actor = world->SpawnActor<Actor>();
        auto added = actor ? world->AddComponent<WorldWidgetComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(actor.Error());
        return added ? added.Value() : ObjectHandle{};
    }

    template <typename Change>
    Result<void> Edit(ObjectHandle component, Change&& change) noexcept {
        return world->With<WorldWidgetComponent>(component, change);
    }

    Result<void> SetDesign(ObjectHandle component, uint64 low) noexcept {
        SoftObjectRef<WidgetAsset> design(allocator);
        design.asset = low != 0 ? asset_test::FixedId(low) : AssetId{};
        return Edit(component, [&](WorldWidgetComponent& widget) noexcept {
            return widget.SetWidgetAsset(design);
        });
    }

    Result<void> SetClass(ObjectHandle component, ClassRef<UserWidget> type) noexcept {
        return Edit(component, [&](WorldWidgetComponent& widget) noexcept {
            return widget.SetWidgetClass(type);
        });
    }

    ObjectHandle WidgetOf(ObjectHandle component) noexcept {
        ObjectHandle found;
        (void)Edit(component, [&](WorldWidgetComponent& widget) noexcept {
            found = widget.GetWidget();
            return Result<void>::Success();
        });
        return found;
    }

    // 컴포넌트의 위젯에 이름이 label인 글자가 있는지다.
    bool Shows(ObjectHandle component, StringView label) noexcept {
        ObjectRegistry& objects = world->Objects();
        const auto access = world->Access();
        ObjectAccessScope scope(access);
        auto widget = objects.Resolve<UserWidget>(access, WidgetOf(component));
        if (!widget) {
            return false;
        }

        auto tree = objects.Resolve<WidgetTree>(access, widget.Value().Get().Value()->Tree());
        if (!tree) {
            return false;
        }

        auto found = tree.Value().Get().Value()->FindWidget(objects, label);
        return found && !found.Value().IsNull();
    }

    bool Tick() noexcept {
        return world->Tick(AssetStepSeconds).IsOk();
    }

    // 로더를 끝까지 돌리고(Pump마다 한 단계씩 나아간다) World를 한 번 진행한다.
    bool Load() noexcept {
        for (uint32 round = 0; round < AssetPumpLimit; ++round) {
            if (!scene.manager->Pump()) {
                return false;
            }
        }

        return Tick();
    }

    SystemAllocator allocator;
    asset_test::AssetEnv env;
    input_asset_test::InputAssetScene scene;
    TypeRegistry types;
    ModuleRegistration modules;
    UniquePtr<World> world;
    WorldWidgetSubsystem* widgets = nullptr;
    bool ready = false;
};

// 준비되기 전에는 위젯이 없고, 준비되면 컴포넌트마다 자기 위젯을 갖는다. 한 번 읽은 에셋은 다음
// 컴포넌트가 기다리지 않는다. 멈춘 World에서도 들어온다.
TEST(UiWorld_WidgetAssetAppearsWhenReady) {
    WidgetAssetBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle first = bench.AddComponent();
    const ObjectHandle second = bench.AddComponent();
    REQUIRE(!first.IsNull() && !second.IsNull());
    REQUIRE(bench.SetDesign(first, DesignLow) && bench.SetDesign(second, DesignLow));
    CHECK(bench.widgets->IsPreparingWidget(first) && bench.widgets->IsPreparingWidget(second));
    REQUIRE(bench.Tick());
    CHECK(bench.WidgetOf(first).IsNull());

    bench.world->SetPaused(true);
    REQUIRE(bench.Load());
    CHECK(!bench.widgets->IsPreparingWidget(first));
    CHECK(bench.Shows(first, "healthBar") && bench.Shows(second, "healthBar"));
    CHECK(bench.WidgetOf(first) != bench.WidgetOf(second));

    const ObjectHandle third = bench.AddComponent();
    REQUIRE(!third.IsNull() && bench.SetDesign(third, DesignLow));
    REQUIRE(bench.Tick());
    CHECK(bench.Shows(third, "healthBar"));
}

// 준비하는 동안 위젯을 넣거나 비우거나 컴포넌트를 지우면 그만둔다.
TEST(UiWorld_WidgetAssetRequestStops) {
    WidgetAssetBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle cleared = bench.AddComponent();
    const ObjectHandle given = bench.AddComponent();
    const ObjectHandle destroyed = bench.AddComponent();
    REQUIRE(bench.SetDesign(cleared, DesignLow) && bench.SetDesign(given, DesignLow) &&
            bench.SetDesign(destroyed, DesignLow));

    REQUIRE(bench.Edit(cleared,
                       [](WorldWidgetComponent& widget) noexcept { return widget.SetWidget({}); }));
    ObjectRegistry& objects = bench.world->Objects();
    auto own = objects.NewObject<UserWidget>(bench.world->Access(), ObjectTypeIdOf<UserWidget>());
    REQUIRE(own);
    REQUIRE(bench.Edit(given, [&](WorldWidgetComponent& widget) noexcept {
        return widget.SetWidget(own.Value().Handle());
    }));
    REQUIRE(bench.world->DestroyComponent(destroyed));
    CHECK(!bench.widgets->IsPreparingWidget(cleared) && !bench.widgets->IsPreparingWidget(given));

    REQUIRE(bench.Load());
    CHECK(bench.WidgetOf(cleared).IsNull());
    CHECK(bench.WidgetOf(given) == own.Value().Handle());
    CHECK(bench.widgets->ComponentCount() == 2);
}

// 시작한 뒤 바꾸면 위젯을 새로 만든다. 에셋이 있으면 클래스는 쓰지 않고, 에셋을 비우면 클래스로
// 돌아간다.
TEST(UiWorld_WidgetSourceChangesAfterStart) {
    WidgetAssetBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle panel = bench.AddComponent();
    const auto plain = ClassRef<UserWidget>::Of<UserWidget>();
    REQUIRE(bench.SetClass(panel, plain));
    const ObjectHandle byClass = bench.WidgetOf(panel);
    REQUIRE(!byClass.IsNull());

    // 같은 값은 그대로 둔다.
    REQUIRE(bench.SetClass(panel, plain));
    CHECK(bench.WidgetOf(panel) == byClass);

    REQUIRE(bench.SetDesign(panel, DesignLow));
    CHECK(bench.WidgetOf(panel).IsNull());
    REQUIRE(bench.Load());
    CHECK(bench.Shows(panel, "healthBar"));

    // 읽기 전에 다시 바꾸면 마지막 것만 보인다.
    REQUIRE(bench.SetDesign(panel, OtherDesignLow));
    REQUIRE(bench.SetDesign(panel, DesignLow));
    REQUIRE(bench.SetDesign(panel, OtherDesignLow));
    REQUIRE(bench.Load());
    CHECK(bench.Shows(panel, "nameTag") && !bench.Shows(panel, "healthBar"));

    const ObjectHandle byDesign = bench.WidgetOf(panel);
    REQUIRE(bench.SetClass(panel, {}));
    REQUIRE(bench.SetClass(panel, plain));
    CHECK(bench.WidgetOf(panel) == byDesign);

    REQUIRE(bench.SetDesign(panel, 0));
    CHECK(!bench.WidgetOf(panel).IsNull() && !bench.Shows(panel, "nameTag"));
    REQUIRE(bench.SetClass(panel, {}));
    CHECK(bench.WidgetOf(panel).IsNull());
}

// 읽지 못한 에셋은 Error 한 번을 남기고 위젯 없이 둔다. 클래스로 대신하지 않는다.
TEST(UiWorld_WidgetAssetFailsLoudly) {
    WidgetErrorCounter errors;
    SystemAllocator logAllocator;
    LogSystem logs(logAllocator, ManualWidgetLogs());
    REQUIRE(logs.AddSink(errors));
    REQUIRE(logs.Start());
    LogInstallScope installed(logs);
    WidgetAssetBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle panel = bench.AddComponent();
    REQUIRE(bench.SetDesign(panel, MissingDesignLow));
    REQUIRE(bench.SetClass(panel, ClassRef<UserWidget>::Of<UserWidget>()));
    REQUIRE(bench.Load());
    REQUIRE(bench.Load());
    (void)logs.Pump();
    CHECK(errors.count == 1);
    CHECK(bench.WidgetOf(panel).IsNull() && !bench.widgets->IsPreparingWidget(panel));

    SoftObjectRef<WidgetAsset> inner(bench.allocator);
    inner.asset = asset_test::FixedId(DesignLow);
    REQUIRE(inner.objectPath.TryAssign("Tree"));
    auto refused = bench.Edit(
        panel, [&](WorldWidgetComponent& widget) noexcept { return widget.SetWidgetAsset(inner); });
    CHECK(refused.Error() == ErrorCode::InvalidArgument);
}

// 에셋을 읽을 길이 없는 World다.
TEST(UiWorld_WidgetAssetNeedsAnAssetManager) {
    WidgetAssetBench bench(false);
    REQUIRE(bench.ready);
    const ObjectHandle panel = bench.AddComponent();
    CHECK(bench.SetDesign(panel, DesignLow).Error() == ErrorCode::Unsupported);
    CHECK(bench.WidgetOf(panel).IsNull());
}

} // namespace world_widget_asset_tests_file

} // namespace rocks::ui
