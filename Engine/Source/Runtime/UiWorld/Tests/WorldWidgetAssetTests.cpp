#include "../../InputActions/Tests/InputAssetScene.h"

#include <Core/Diagnostics/LogSystem.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Engine/Engine.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Localization/Loc.h>
#include <TestSupport/Test.h>
#include <UiCore/Rendering/NullUiRenderer.h>
#include <UiCore/Rendering/UiDrawBuffer.h>
#include <UiScreens/Screen.h>
#include <UiWidget/Binding/WidgetEventCatalog.h>
#include <UiWidget/Binding/WidgetEventIds.h>
#include <UiWidget/Controls/CheckBoxWidget.generated.h>
#include <UiWidget/Core/UserWidget.generated.h>
#include <UiWidget/Core/Widget.generated.h>
#include <UiWidget/Core/WidgetAsset.generated.h>
#include <UiWidget/Core/WidgetTree.generated.h>
#include <UiWidget/Text/TextLabelWidget.generated.h>
#include <UiWorld/GameViewportUiSubsystem.h>
#include <UiWorld/WorldWidgetComponent.generated.h>
#include <UiWorld/WorldWidgetSubsystem.h>
#include <World/Actor.generated.h>
#include <World/World.h>

#include "FixedTextShaper.h"

// 월드 위젯에 건 위젯 에셋 시험이다(Docs/Design/UiToolkit 53.11.3절 7항): 막지 않는 준비, 캐시
// 공유, 그만두기, 시작한 뒤 바꾸기, 실패.

namespace rocks::ui {

namespace world_widget_asset_tests_file {

constexpr uint64 DesignLow = 50;
constexpr uint64 OtherDesignLow = 51;
constexpr uint64 EventDesignLow = 52;
constexpr uint64 MissingDesignLow = 53;
constexpr Guid SetEnabledMethod{0x3f1c86d2a95e4b70ull, 0x9d27e4b1c8536fa0ull};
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

// type 위젯 하나(이름 label)를 root로 둔 위젯 에셋을 만든다. bound면 그 체크 상자의 바뀜 사건에
// 게임 메서드(SetEnabledMethod)를 묶는다.
bool AddDesign(input_asset_test::InputAssetScene& scene, uint64 id, StringView label,
               TypeId type = GeneratedType<TextLabelWidget>::Id(), bool bound = false) noexcept {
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
    auto root = widgets.ConstructWidget(source, type, label);
    if (!root || !widgets.SetRoot(source, root.Value().Handle())) {
        return false;
    }

    if (type == GeneratedType<TextLabelWidget>::Id()) {
        auto words = source.ResolveForWrite<TextLabelWidget>(access, root.Value().Handle());
        return words && words.Value().Get().Value()->SetText(Invariant("HP"));
    }

    auto widget = source.Resolve<Widget>(access, root.Value().Handle());
    return widget &&
           (!bound || value.AddEventBinding({widget.Value().Get().Value()->StableId(),
                                             widgetEvents::CheckBoxChanged, SetEnabledMethod,
                                             widgetSignatures::Boolean}));
}

// 쿠킹한 위젯 에셋 둘과, 그것을 읽는 시작한 게임 World다.
struct WidgetAssetBench {
    explicit WidgetAssetBench(bool withLoader = true, bool beginPlay = true) noexcept
        : scene(env), types(allocator), modules(types, allocator), renderer(allocator),
          buffer(allocator), startsPlay(beginPlay) {
        if (!scene.Ready() || !RegisterScreenTypes(env.modules) || !RegisterUiWorldTypes(modules) ||
            !AddDesign(scene, DesignLow, "healthBar") ||
            !AddDesign(scene, OtherDesignLow, "nameTag") ||
            !AddDesign(scene, EventDesignLow, "toggle", GeneratedType<CheckBoxWidget>::Id(),
                       true) ||
            !scene.Start()) {
            return;
        }

        // 순서는 선택 의존이 정한다.
        const WorldSubsystemType subsystems[] = {WorldWidgetSubsystem::Type(),
                                                 ComponentAssetLoader::Type()};
        WorldDesc desc;
        desc.name = "WorldWidgetAssetTests";
        desc.context = {0x574944, 6};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, withLoader ? 2 : 1);
        // 엔진 대신 게임 화면 Subsystem 하나만 있는 바깥 계층이다.
        desc.outerSubsystems = {[](const void* context, SubsystemKey key) noexcept -> void* {
                                    auto* bench = const_cast<WidgetAssetBench*>(
                                        static_cast<const WidgetAssetBench*>(context));
                                    return key == SubsystemKeyOf<GameViewportUiSubsystem>()
                                               ? static_cast<EngineSubsystem*>(&bench->viewports)
                                               : nullptr;
                                },
                                this};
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

        ready = widgets != nullptr && widgets->AttachRenderer(renderer) &&
                (!beginPlay || world->BeginPlay().IsOk());
    }

    ~WidgetAssetBench() noexcept {
        if (world) {
            CHECK(world->Shutdown());
        }

        // World allocator에서 잡은 준비 callback이 여기서 놓인다.
        CHECK(!scene.manager || scene.manager->Pump());
    }

    // 게임이 시작했으면 컴포넌트도 시작한 뒤에 돌려준다(시작은 다음 Tick에 한다).
    ObjectHandle AddComponent() noexcept {
        auto actor = world->SpawnActor<Actor>();
        auto added = actor ? world->AddComponent<WorldWidgetComponent>(actor.Value())
                           : Result<ObjectHandle>::Failure(actor.Error());
        return added && (!startsPlay || Tick()) ? added.Value() : ObjectHandle{};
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

    // 위젯을 그리고 다시 그린 수를 돌려준다.
    uint32 Draw() noexcept {
        buffer.Clear();
        auto drawn = widgets->Draw(++frame, buffer);
        return drawn ? drawn.Value() : 0;
    }

    bool GiveShaper() noexcept {
        auto shaper = SharedPtr<FixedTextShaper>::TryMake(allocator, allocator);
        if (!shaper) {
            return false;
        }

        textShaper = shaper.Value().Get();
        viewports.SetTextShaper(SharedPtr<TextShaper>(Move(shaper.Value())));
        return true;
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
    NullUiRenderer renderer;
    UiDrawBuffer buffer;
    GameViewportUiSubsystem viewports;
    // GiveShaper가 준 셰이퍼다(viewports가 쥔다).
    FixedTextShaper* textShaper = nullptr;
    UniquePtr<World> world;
    WorldWidgetSubsystem* widgets = nullptr;
    uint64 frame = 0;
    bool startsPlay = false;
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
    // 지우기는 프레임 끝에 끝난다.
    REQUIRE(bench.Tick());
    CHECK(!bench.widgets->IsPreparingWidget(destroyed));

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

// 게임이 시작할 때 준비한다. 하위 객체 경로가 저장된 값은 거절한다.
TEST(UiWorld_WidgetAssetStartsWithTheGame) {
    WidgetErrorCounter errors;
    SystemAllocator logAllocator;
    LogSystem logs(logAllocator, ManualWidgetLogs());
    REQUIRE(logs.AddSink(errors));
    REQUIRE(logs.Start());
    LogInstallScope installed(logs);
    WidgetAssetBench bench(true, false);
    REQUIRE(bench.ready);
    const ObjectHandle panel = bench.AddComponent();
    const ObjectHandle broken = bench.AddComponent();
    REQUIRE(bench.SetDesign(panel, DesignLow) && bench.SetDesign(broken, DesignLow));
    // setter가 막으므로 직접 쓴다(저장 파일과 같은 상태).
    REQUIRE(bench.Edit(broken, [](WorldWidgetComponent& widget) noexcept {
        return const_cast<SoftObjectRef<WidgetAsset>&>(widget.GetWidgetAsset())
            .objectPath.TryAssign("Tree");
    }));
    CHECK(!bench.widgets->IsPreparingWidget(panel));

    REQUIRE(bench.world->BeginPlay());
    REQUIRE(bench.Tick());
    CHECK(bench.widgets->IsPreparingWidget(panel) && !bench.widgets->IsPreparingWidget(broken));
    REQUIRE(bench.Load());
    CHECK(bench.Shows(panel, "healthBar") && bench.WidgetOf(broken).IsNull());
    (void)logs.Pump();
    CHECK(errors.count == 1);
}

// 준비하는 중에 World를 끝내도 된다(늦은 준비 callback은 bench가 놓는다).
TEST(UiWorld_WidgetAssetRequestEndsWithTheWorld) {
    WidgetAssetBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle panel = bench.AddComponent();
    REQUIRE(bench.SetDesign(panel, DesignLow));
    REQUIRE(bench.scene.manager->Pump());
    CHECK(bench.widgets->IsPreparingWidget(panel));
}

// 글자는 게임 화면의 글꼴 서비스로 그린다. 서비스가 늦게 와도 그때 그리고, 위젯을 바꾸면 수동 다시
// 그리기여도 새 위젯을 한 번 그린다. Element를 놓으면 다음 그리기가 다시 만든다.
TEST(UiWorld_WidgetAssetDrawsItsText) {
    WidgetAssetBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle panel = bench.AddComponent();
    REQUIRE(bench.Edit(panel, [](WorldWidgetComponent& widget) noexcept {
        widget.SetDrawAtDesiredSize(true);
        widget.SetManualRedraw(true);
        // 이 World에는 플레이어 화면이 없다. 화면 밖으로 보아 다시 그리기를 미루지 않게 한다.
        widget.SetTickWhenOffscreen(true);
        return Result<void>::Success();
    }));
    REQUIRE(bench.SetDesign(panel, DesignLow) && bench.Load());
    CHECK(bench.Draw() == 0 && bench.widgets->Resource(panel).IsNull());
    REQUIRE(bench.GiveShaper());
    CHECK(bench.Draw() == 1 && !bench.widgets->Resource(panel).IsNull());

    const auto sizeOf = [&]() noexcept {
        Vec2 size;
        CHECK(bench.Edit(panel, [&](WorldWidgetComponent& widget) noexcept {
            size = widget.CurrentDrawSize();
            return Result<void>::Success();
        }));
        return size;
    };
    CHECK(sizeOf().x > 0 && sizeOf().y > 0);

    // 새 위젯을 준비하는 동안 앞 위젯의 그림과 크기는 남지 않는다.
    REQUIRE(bench.SetDesign(panel, OtherDesignLow));
    CHECK(bench.widgets->Resource(panel).IsNull() && sizeOf() == Vec2());
    CHECK(bench.Draw() == 0);
    REQUIRE(bench.Load());
    (void)bench.Draw();
    CHECK(!bench.widgets->Resource(panel).IsNull() && sizeOf().x > 0);

    const auto hasElements = [&]() noexcept {
        bool built = false;
        CHECK(bench.Edit(panel, [&](WorldWidgetComponent& widget) noexcept {
            built = static_cast<bool>(widget.WindowRoot());
            return Result<void>::Success();
        }));
        return built;
    };
    CHECK(hasElements());
    bench.widgets->ReleaseElements();
    CHECK(!hasElements() && bench.Shows(panel, "nameTag"));
    REQUIRE(bench.Edit(panel, [](WorldWidgetComponent& widget) noexcept {
        widget.RequestRedraw();
        return Result<void>::Success();
    }));
    (void)bench.Draw();
    CHECK(hasElements());
}

// 월드 위젯은 자기 창을 쓰므로, 글꼴 언어가 바뀌면 InvalidateTextShaping이 그 창의 글자를 다시
// 셰이핑하고 그리게 한다.
TEST(UiWorld_WidgetAssetReshapesItsText) {
    WidgetAssetBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle panel = bench.AddComponent();
    REQUIRE(bench.Edit(panel, [](WorldWidgetComponent& widget) noexcept {
        widget.SetDrawAtDesiredSize(true);
        widget.SetManualRedraw(true);
        return Result<void>::Success();
    }));
    REQUIRE(bench.GiveShaper());
    REQUIRE(bench.SetDesign(panel, DesignLow) && bench.Load());
    REQUIRE(bench.Draw() == 1);
    CHECK(bench.Draw() == 0);
    const uint32 shaped = bench.textShaper->shapes;
    REQUIRE(shaped > 0);

    // 다시 그리기만 해서는 새 글꼴 언어를 보지 않는다.
    bench.textShaper->generation = 1;
    bench.widgets->InvalidateSurfaces();
    CHECK(bench.Draw() == 1);
    CHECK(bench.textShaper->shapes == shaped);
    bench.widgets->InvalidateTextShaping();
    CHECK(bench.Draw() == 1);
    CHECK(bench.textShaper->shapes == shaped + 1);
    CHECK(bench.Draw() == 0);
}

// 게임 메서드를 부르는 사건 결합은 호스트가 준 카탈로그가 있어야 만든다.
TEST(UiWorld_WidgetAssetUsesTheHostEventCatalog) {
    for (uint32 round = 0; round < 2; ++round) {
        const bool given = round == 1;
        SystemAllocator allocator;
        auto catalog = WidgetEventCatalog::CreateStandard(allocator);
        REQUIRE(catalog);
        REQUIRE(catalog.Value().RegisterMethod(SetEnabledMethod, widgetSignatures::Boolean,
                                               &Widget::SetEnabled));
        WidgetAssetBench bench;
        REQUIRE(bench.ready);
        if (given) {
            REQUIRE(bench.widgets->SetEventCatalog(catalog.Value()));
        }

        const ObjectHandle panel = bench.AddComponent();
        REQUIRE(bench.SetDesign(panel, EventDesignLow));
        CHECK(bench.widgets->SetEventCatalog(catalog.Value()).Error() == ErrorCode::Busy);
        REQUIRE(bench.Load());
        CHECK(bench.Shows(panel, "toggle") == given);
        CHECK(!bench.widgets->IsPreparingWidget(panel));
    }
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
