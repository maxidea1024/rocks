#pragma once

#include "../Private/SmartObjectsSettingsRegistration.h"
#include "SmartObjectAssetTestSupport.h"

#include <Config/Tests/ConfigTestSupport.h>

#include <Base/Compiler.h>
#include <Config/CVar.h>
#include <Config/ConfigContext.h>
#include <Core/Math/Color.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SharedPtr.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <SmartObjects/SmartObjectCollection.generated.h>
#include <SmartObjects/SmartObjectCollection.h>
#include <SmartObjects/SmartObjectDrawComponent.generated.h>
#include <SmartObjects/SmartObjectDrawComponent.h>
#include <SmartObjects/SmartObjectsModule.h>
#include <SmartObjects/Testing/SmartObjectTestSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// 그리기, 편집 World, 콘솔 명령, 시험용 Actor의 시험이 함께 쓰는 환경이다(Docs/Design/SmartObject
// 8.9절).
namespace rocks::smart_object_test {

// 원기둥 하나, 상자 하나, 화살표 하나의 선 수다.
inline constexpr usize LinesPerCylinder = 48;
inline constexpr usize LinesPerBox = 12;
inline constexpr usize LinesPerArrow = 3;
inline constexpr usize LinesPerCircleSlot = LinesPerCylinder + LinesPerArrow;
inline constexpr usize LinesPerBoxSlot = LinesPerBox + LinesPerArrow;
// 화살표의 촉은 선보다 조금 넓다.
inline constexpr double ArrowHeadReach = 10.0;
inline constexpr double DrawTolerance = 1.0e-3;

inline bool Near(const Vec3d& left, const Vec3d& right) noexcept {
    return (left - right).Length() < DrawTolerance;
}

// 색 하나로 그린 선들이다.
struct DrawnLines {
    usize count = 0;
    Vec3d min;
    Vec3d max;
};

// world가 지금 color로 그리는 선이다.
inline DrawnLines LinesOf(World& world, Color color) noexcept {
    const DebugDrawView view;
    auto* const lines = world.GetSubsystem<LineBatchSubsystem>();
    lines->DrawSources(&view);
    DrawnLines drawn;
    for (const BatchedLine& line : lines->SourceBatcher().Lines()) {
        if (line.color != color) {
            continue;
        }

        const Vec3d ends[] = {line.start, line.end};
        for (const Vec3d& end : ends) {
            if (drawn.count == 0 && &end == &ends[0]) {
                drawn.min = end;
                drawn.max = end;
            }

            drawn.min = Vec3d(math::Min(drawn.min.x, end.x), math::Min(drawn.min.y, end.y),
                              math::Min(drawn.min.z, end.z));
            drawn.max = Vec3d(math::Max(drawn.max.x, end.x), math::Max(drawn.max.y, end.y),
                              math::Max(drawn.max.z, end.z));
        }

        ++drawn.count;
    }

    return drawn;
}

// 지금 그리는 모든 선의 수다.
inline usize LineCount(World& world) noexcept {
    const DebugDrawView view;
    auto* const lines = world.GetSubsystem<LineBatchSubsystem>();
    lines->DrawSources(&view);
    return lines->SourceBatcher().Lines().Size();
}

// component를 에디터에서 고르거나 푼다.
inline void Select(World& world, ObjectHandle component, bool selected = true) noexcept {
    world.GetSubsystem<RenderSceneSubsystem>()->SetEditorSelection(
        component, selected ? EditorSelectionMark::Selected : EditorSelectionMark::None);
}

inline Span<const WorldSubsystemType> DrawSubsystems() noexcept {
    static const WorldSubsystemType types[] = {
        LineBatchSubsystem::Type(), RenderSceneSubsystem::Type(), SmartObjectTestSubsystem::Type()};
    return Span<const WorldSubsystemType>(types);
}

// 그린 선을 읽을 수 있는 World다. 정의는 코드가 준다.
struct DrawScene : WorldScene {
    explicit DrawScene(uint32 slots = 1, WorldKind kind = WorldKind::Editor,
                       config::ConfigContext* settings = nullptr) noexcept
        : WorldScene(slots, kind, DrawSubsystems(), settings) {
    }

    bool EditFrame() noexcept {
        return world->UpdateEditorFrame(FrameSeconds).IsOk();
    }

    // 정의의 자리다. Shape를 만들기 전에 고친다.
    SmartObjectSlotDefinition& SlotData(usize index) noexcept {
        return *definitions.Get<SmartObjectSlotDefinition>(definitions.Definition()->slots[index]);
    }

    DrawnLines Lines(Color color) noexcept {
        return LinesOf(*world, color);
    }

    usize Count() noexcept {
        return LineCount(*world);
    }

    // component를 place로 옮긴다.
    bool Place(ObjectHandle component, const Vec3d& place) noexcept {
        return On(component, [&](SmartObjectComponent& value) noexcept {
            return value.SetRelativeLocation(place).IsOk();
        });
    }

    bool IsAt(SmartObjectHandle object, const Vec3d& place) noexcept {
        const auto transform = Objects().ObjectTransform(object);
        return transform && Near(transform.Value().translation, place);
    }
};

#if ROCKS_WITH_EDITOR_DATA

// actor에 자리를 그리는 component를 붙인다. 실패하면 빈 값이다.
inline ObjectHandle AddDrawer(World& world, ObjectHandle actor) noexcept {
    auto added = world.AddComponent<SmartObjectDrawComponent>(actor);
    return added ? added.Value() : ObjectHandle{};
}

// 정의 에셋을 로드하는 편집 World다. 정의에는 자리가 slots개 있다.
struct EditorAssetScene {
    static constexpr uint64 EntityHigh = 0x534d4f454449ull; // "SMOEDI"
    static constexpr uint64 CollectionNumber = 100;

    explicit EditorAssetScene(uint32 slots = 1) noexcept
        : version(slots, true), binding{version.definitions.tags.dictionary} {
        if (!version.ready || !tags::BindNativeTags(version.definitions.tags.dictionary).bound) {
            return;
        }

        const WorldSubsystemType subsystems[] = {
            LineBatchSubsystem::Type(), RenderSceneSubsystem::Type(), ComponentAssetLoader::Type(),
            SmartObjectSubsystem::Type()};
        WorldDesc desc;
        desc.name = "SmartObjectEdit";
        desc.context = {0x534d4f4544574cull, 1}; // "SMOEDWL"
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = WorldKind::Editor;
        desc.objects.names = &version.definitions.env.names;
        desc.tags = &version.definitions.tags.dictionary;
        desc.subsystems = subsystems;
        auto made = UniquePtr<World>::TryMake(allocator, version.definitions.env.allocator,
                                              version.definitions.env.types, desc);
        if (!made || !made.Value()->Initialize() ||
            !made.Value()->GetSubsystem<ComponentAssetLoader>()->BindManager(
                *version.cooked.manager)) {
            return;
        }

        world = Move(made.Value());
        auto created = world->CreateLevel("Edit");
        level = created ? created.Value() : ObjectHandle{};
    }

    ~EditorAssetScene() {
        if (world) {
            CHECK(world->Shutdown());
        }
    }

    EditorAssetScene(const EditorAssetScene&) = delete;
    EditorAssetScene& operator=(const EditorAssetScene&) = delete;

    bool Ready() const noexcept {
        return world.Get() != nullptr && !level.IsNull();
    }

    SmartObjectSubsystem& Objects() noexcept {
        return *world->GetSubsystem<SmartObjectSubsystem>();
    }

    // 로드를 끝내고 한 frame을 돈다.
    bool Settle() noexcept {
        return version.cooked.Settle() && world->UpdateEditorFrame(FrameSeconds).IsOk();
    }

    // 정의를 next의 내용으로 다시 저장하고 새 판의 로드를 끝낸다.
    bool Refresh(const SeatVersion& next) noexcept {
        auto* const loader = world->GetSubsystem<ComponentAssetLoader>();
        if (!next.ready || !version.cooked.Save(next.cooked, DefinitionScene::DefinitionId)) {
            return false;
        }

        loader->RequestChangedAssets();
        return loader->Stats().refreshing != 0 && Settle() && loader->Stats().refreshing == 0;
    }

    static Guid EntityOf(uint64 number) noexcept {
        return Guid{EntityHigh, number};
    }

    // number번 벤치를 place에 놓는다. component에 그 컴포넌트를 둔다. 실패하면 빈 값이다.
    ObjectHandle Put(uint64 number, const Vec3d& place, ObjectHandle& component,
                     uint64 definition = DefinitionScene::DefinitionId) noexcept {
        SpawnParams params;
        params.level = level;
        params.entityGuid = EntityOf(number);
        auto actor = world->SpawnActorDeferred<Actor>(params);
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<SmartObjectComponent>(actor.Value());
        if (!added) {
            return {};
        }

        component = added.Value();
        const bool set = On(component, [&](SmartObjectComponent& value) noexcept {
            SoftObjectRef<SmartObjectDefinition> asset(allocator);
            return value.SetCanBePartOfCollection(true).IsOk() &&
                   value.SetRelativeLocation(place).IsOk() &&
                   asset.TryAssign(asset_test::FixedId(definition), StringView()).IsOk() &&
                   value.SetDefinitionAsset(asset).IsOk();
        });
        const bool ready = set &&
                           world
                               ->With<Actor>(actor.Value(),
                                             [&](Actor& value) noexcept {
                                                 return value.SetRootComponent(component);
                                             })
                               .IsOk() &&
                           world->FinishSpawning(actor.Value()).IsOk();
        return ready ? actor.Value() : ObjectHandle{};
    }

    // 모음 Actor를 놓고 collection에 그 컴포넌트를 둔다. 실패하면 거짓이다.
    bool PutCollection(ObjectHandle& collection) noexcept {
        SpawnParams params;
        params.level = level;
        params.entityGuid = EntityOf(CollectionNumber);
        auto actor = world->SpawnActor<SmartObjectCollection>(params);
        if (!actor) {
            return false;
        }

        auto component = world->With<SmartObjectCollection>(
            actor.Value(), [](SmartObjectCollection& value) noexcept {
                return value.CollectionComponentHandle();
            });
        collection = component ? component.Value() : ObjectHandle{};
        return !collection.IsNull();
    }

    // component로 bool 함수를 부른다. 컴포넌트가 없으면 거짓이다.
    template <class Action>
    bool On(ObjectHandle component, Action&& action) noexcept {
        auto result = world->With<SmartObjectComponent>(component, action);
        return result && result.Value();
    }

    SmartObjectHandle ObjectOf(ObjectHandle component) noexcept {
        SmartObjectHandle object;
        (void)world->With<SmartObjectComponent>(
            component, [&](SmartObjectComponent& value) noexcept { object = value.SmartObject(); });
        return object;
    }

    // component가 지금 쥔 정의의 자리 수다. 정의가 없으면 0이다.
    usize SlotCountOf(ObjectHandle component) noexcept {
        usize count = 0;
        (void)world->With<SmartObjectComponent>(
            component, [&](SmartObjectComponent& value) noexcept {
                count = value.Definition() ? value.Definition()->Slots().Size() : 0;
            });
        return count;
    }

    ConditionLogs logs;
    SystemAllocator allocator;
    SeatVersion version;
    AssetSeatScene::NativeTagBinding binding;
    UniquePtr<World> world;
    ObjectHandle level;
};

#endif

// 콘솔이 쓴 글이다.
struct ConsoleText final : config::ConsoleSink {
    explicit ConsoleText(Allocator& allocator) noexcept : text(allocator) {
    }

    Result<void> Write(StringView value) noexcept override {
        return text.TryAppend(value);
    }

    String text;
};

// 모듈의 CVar와 명령이 있는 콘솔이다. World보다 오래 살아야 한다.
struct SmartObjectConsole {
    SmartObjectConsole() noexcept : context(settings.Context()) {
        auto made = SharedPtr<ConsoleText>::TryMake(allocator, allocator);
        if (!made || !RegisterSmartObjectsTypes(settings.registration) ||
            !RegisterSmartObjectSettings(context) || !context.Sync() ||
            !context.CompleteStartup() || !cvar::CheatsEnabled.Set(true) || !context.Sync()) {
            platform::Fatal("Test console could not be made");
        }

        output = Move(made.Value());
    }

    // line을 돌린 글이다. 다음 부름까지 유효하다. 콘솔이 받지 않으면 Fatal이다.
    StringView Run(StringView line) noexcept {
        output->text.Clear();
        if (!context.ExecuteConsoleLine(line, output) || !context.Sync()) {
            platform::Fatal("Test console line could not be run");
        }

        return output->text.View();
    }

    // "이름 값"으로 CVar를 바꾼다. 콘솔이 값을 받지 않으면 Fatal이다.
    void Set(StringView line) noexcept {
        output->text.Clear();
        const auto done = context.ExecuteConsoleLine(line, output);
        if (!done || done.Value() != config::ConsoleLineResult::Queued || !context.Sync()) {
            platform::Fatal("Test console variable could not be set");
        }
    }

    SystemAllocator allocator;
    test::config::ConfigFixture settings{test::config::DevelopmentRules()};
    config::ConfigContext& context;
    SharedPtr<ConsoleText> output;
};

} // namespace rocks::smart_object_test
