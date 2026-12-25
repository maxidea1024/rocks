#pragma once

#include <Ai/Tests/EqsTestSupport.h>

#include <Ai/AiModule.h>
#include <Ai/Eqs/EnvQueryRecord.h>
#include <Ai/Eqs/EqsTestSubsystem.h>
#include <Core/Text/NamePool.h>
#include <EngineAssets/ComponentAssetLoader.h>
#include <Object/ModuleRegistration.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <WorldIntegration/Rendering/RenderSceneSubsystem.h>

// EQS 그리기와 시험용 Pawn의 시험이 함께 쓰는 World다(Docs/Design/AiRuntime 16.6절).
namespace rocks::eqs_test {

// 공 하나의 삼각형 수다(LineBatcher::DrawSolidSphere).
inline constexpr usize TrianglesPerSphere = 20;
inline constexpr float LargeRadius = 30.0f;
inline constexpr float SmallRadius = 6.0f;

// 엔진 없이 만든 World다. 편집 World도 만들 수 있다.
struct DrawWorld {
    explicit DrawWorld(WorldKind kind) noexcept
        : types(allocator), modules(types, allocator), names(allocator) {
        WorldDesc desc;
        desc.name = "EqsDraw";
        desc.context = {0x4551534452415755ull, 1}; // "EQSDRAWU"
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        desc.objects.names = &names;
        const WorldSubsystemType subsystems[] = {
            LineBatchSubsystem::Type(),   DebugTextSubsystem::Type(), RenderSceneSubsystem::Type(),
            ComponentAssetLoader::Type(), AiSystem::Type(),           EnvQueryManager::Type(),
            EqsTestSubsystem::Type()};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems);
        if (!names.Initialize() || !RegisterAiTypes(modules)) {
            return;
        }

        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (made && made.Value()->Initialize() &&
            (kind == WorldKind::Editor || made.Value()->BeginPlay())) {
            world = Move(made.Value());
        }
    }

    ~DrawWorld() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(modules.Unregister().IsOk());
    }

    DrawWorld(const DrawWorld&) = delete;
    DrawWorld& operator=(const DrawWorld&) = delete;

    void Frame() noexcept {
        if (world->Kind() == WorldKind::Editor) {
            CHECK(world->UpdateEditorFrame(FrameSeconds));
        } else {
            CHECK(world->Tick(FrameSeconds));
        }
    }

    // 지금 그려지는 공의 삼각형이다. 다음 부름까지 유효하다.
    Span<const BatchedTriangle> Drawn() noexcept {
        const DebugDrawView view;
        auto* const lines = world->GetSubsystem<LineBatchSubsystem>();
        lines->DrawSources(&view);
        return lines->SourceBatcher().Triangles();
    }

    usize SphereCount() noexcept {
        const usize triangles = Drawn().Size();
        CHECK(triangles % TrianglesPerSphere == 0);
        return triangles / TrianglesPerSphere;
    }

    // 지금 그려지는 글이다. 다음 부름까지 유효하다.
    const DebugTextBatch& Texts() noexcept {
        const DebugDrawView view;
        auto* const texts = world->GetSubsystem<DebugTextSubsystem>();
        texts->DrawSources(&view);
        return texts->SourceBatch();
    }

    usize LabelCount() noexcept {
        return Texts().Labels().Size();
    }

    bool HasLabel(StringView text) noexcept {
        const DebugTextBatch& batch = Texts();
        for (const DebugTextLabel& label : batch.Labels()) {
            if (batch.TextOf(label) == text) {
                return true;
            }
        }

        return false;
    }

    // component를 에디터에서 고르거나 푼다.
    void Select(ObjectHandle component, bool selected) noexcept {
        world->GetSubsystem<RenderSceneSubsystem>()->SetEditorSelection(
            component, selected ? EditorSelectionMark::Selected : EditorSelectionMark::None);
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    UniquePtr<World> world;
};

// center의 공을 그린 삼각형에서 잰 반지름이다. 그런 공이 없으면 0이다.
inline float RadiusAt(Span<const BatchedTriangle> triangles, const Vec3d& center) noexcept {
    constexpr double SearchRadius = 40.0;
    for (const BatchedTriangle& triangle : triangles) {
        const double distance = (triangle.a - center).Length();
        if (distance < SearchRadius) {
            return static_cast<float>(distance);
        }
    }

    return 0.0f;
}

} // namespace rocks::eqs_test
