#pragma once

#include "../Private/Graph/Live/AnimationGraphLiveTarget.h"
#include "AnimationEditsTestSupport.h"
#include "AnimationGraphLivePlayTestBench.h"

#include <AnimationGraph/Nodes/AnimationCallGraphProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationCallGraphProperties.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorFramework/Shell/ShellExtensions.h>
#include <EditorFramework/Shell/ShellTryoutHost.h>
#include <EditorFramework/Shell/ShellTryoutSession.h>
#include <Engine/Engine.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

#include <Base/InitializerList.h>

// 그래프 창이 편집기에서 도는 게임과 다른 창의 캐릭터를 보는 시험이 함께 쓰는
// 장면이다(Docs/Design/AnimationGraph 26.6, 26.7절).
namespace rocks::editor::animation_graph_editor_test_support {

// 시험이 돌리는 게임들이다. 게임마다 Engine과 World가 하나씩이다. 세션의 번호는 다시 쓰지 않는다.
class TryoutGames final : public ShellTryoutHost {
public:
    struct Game {
        UniquePtr<Engine> engine;
        World* world = nullptr;
        uint32 session = 0;
        bool isBusy = false;
        bool isPaused = false;
    };

    TryoutGames(Allocator& allocator, NamePool& names) noexcept
        : allocator_(allocator), names_(names), games_(allocator) {
    }

    ~TryoutGames() noexcept {
        CHECK(Stop());
    }

    bool Start(int32 players = 1) noexcept {
        for (int32 player = 0; player < players; ++player) {
            auto made = UniquePtr<Engine>::TryMake(allocator_, allocator_);
            if (!made) {
                return false;
            }

            EngineConfig config;
            config.modules = &rocks::test::ProcessModules();
            config.registerModuleTypes = [](ModuleRegistration& modules) noexcept {
                return RegisterWorldIntegrationTypes(modules);
            };
            config.sharedNames = &names_;
            config.fixedFrameDeltaSeconds = PlayFrame;
            config.gcWorkers = 0;
            WorldCreateDesc desc;
            desc.name = "AnimationGraphTargets";
            Game game;
            game.engine = Move(made.Value());
            game.session = ++lastSession_;
            if (!game.engine->Initialize(config)) {
                return false;
            }

            auto world = game.engine->CreateWorld(desc);
            game.world = world ? world.Value() : nullptr;
            if (!games_.TryPushBack(Move(game)) || !world) {
                return false;
            }
        }

        return true;
    }

    bool Stop() noexcept {
        bool isStopped = true;
        for (Game& game : games_) {
            isStopped = game.engine->Shutdown().IsOk() && isStopped;
        }

        games_.Clear();
        return isStopped;
    }

    bool Frame() noexcept {
        bool ran = true;
        for (Game& game : games_) {
            ran = game.engine->RunFrame().IsOk() && ran;
        }

        return ran;
    }

    Game& At(usize index) noexcept {
        return games_[index];
    }

    // --- ShellTryoutHost ---
    Result<void> RunInSession(const Delegate<void(Engine&)>& run) noexcept override {
        if (games_.IsEmpty() || games_[0].isBusy) {
            return Result<void>::Failure(games_.IsEmpty() ? ErrorCode::NotReady : ErrorCode::Busy);
        }

        run.Execute(*games_[0].engine);
        return Result<void>::Success();
    }

    Result<void> RunInEverySession(
        const Delegate<void(Engine&, const ShellTryoutSession&)>& run) noexcept override {
        ++visits;
        for (usize index = 0; index < games_.Size(); ++index) {
            if (games_[index].isBusy) {
                return Result<void>::Failure(ErrorCode::Busy);
            }

            run.Execute(*games_[index].engine, {.id = games_[index].session,
                                                .player = static_cast<int32>(index),
                                                .playerCount = static_cast<int32>(games_.Size()),
                                                .isPaused = games_[index].isPaused});
        }

        return games_.IsEmpty() ? Result<void>::Failure(ErrorCode::NotReady)
                                : Result<void>::Success();
    }

    bool EndSessionOf(uint64) noexcept override {
        return true;
    }

    uint32 visits = 0;

private:
    Allocator& allocator_;
    NamePool& names_;
    Array<Game> games_;
    uint32 lastSession_ = 0;
};

struct TargetBench : LivePlayBench {
    static constexpr StringView CallName = "Upper";
    static constexpr StringView OuterPath = "/Game/Outer";
    static constexpr uint64 HeroMeshId = 0x9330;
    static constexpr uint64 GameOuterId = 0x9331;

    TargetBench() noexcept : games(host.allocator, meshes.names) {
        extensions.AttachTryout(&games);
    }

    ~TargetBench() noexcept {
        if (other.content.element) {
            SwapWindow();
            CloseContent();
            SwapWindow();
        }

        extensions.AttachTryout(nullptr);
    }

    // OpenClip의 창에서 미리 보기를 멈춘다. 그래프가 도는 것은 게임뿐이다.
    bool OpenPaused() noexcept {
        return OpenClip() && Pause();
    }

    // 위와 같고 파라미터 Speed가 클립의 빠르기다.
    bool OpenPausedWithSpeed() noexcept {
        if (!OpenScene()) {
            return false;
        }

        clip = AddClip(WalkId);
        const Guid speed = AddParameterNode("Speed", {-700, 0});
        return !(clip == Guid{}) && !(speed == Guid{}) && Connect(speed, "Value", clip, "Rate") &&
               Play() && Pause();
    }

    // 재생하는 창을 멈추고 그 그래프를 inner에 둔다.
    bool Pause() noexcept {
        if (!Run(AnimationPreviewCommand::PlayPause) || !Step()) {
            return false;
        }

        inner = MakeCompiled();
        return static_cast<bool>(inner);
    }

    // graph를 재생하는 캐릭터를 game의 World에 둔다. 후처리로 재생하면 주 그래프는 없다. 실패하면
    // null handle이다.
    ObjectHandle AddHero(usize game, StringView name,
                         const SharedPtr<const AnimationGraphShared>& graph,
                         bool isPostProcess = false) noexcept {
        World& world = *games.At(game).world;
        const auto shared = MakeLoadedMesh();
        auto actor = world.SpawnActor<Actor>();
        if (!shared || !graph || !actor ||
            !world.With<Actor>(actor.Value(),
                               [&](Actor& value) noexcept { return value.SetLabel(name); })) {
            return {};
        }

        auto component = world.AddComponent<SkeletalMeshComponent>(actor.Value());
        SoftObjectRef<SkinnedAsset> mesh(host.allocator);
        SoftObjectRef<AnimationGraph> reference(host.allocator);
        if (!component || !mesh.TryAssign(FixedId(HeroMeshId), {}) ||
            !reference.TryAssign(graph->asset, {})) {
            return {};
        }

        bool isReady = false;
        (void)world.With<SkeletalMeshComponent>(
            component.Value(), [&](SkeletalMeshComponent& hero) noexcept {
                isReady = hero.SetLabel("Body") && hero.SetSkinnedAsset(mesh) &&
                          hero.ApplyLoadedSkinnedMesh(mesh.asset, shared);
                if (isReady && isPostProcess) {
                    isReady = hero.SetPostProcessGraph(reference) &&
                              hero.ApplyLoadedPostProcessGraph(reference.asset, graph);
                } else if (isReady) {
                    isReady = hero.SetAnimationGraph(reference) &&
                              hero.ApplyLoadedAnimationGraph(reference.asset, graph);
                }
            });
        return isReady ? component.Value() : ObjectHandle{};
    }

    // 창의 그래프를 CallName이라는 이름으로 부르고 그 결과를 그대로 내는 그래프다.
    SharedPtr<const AnimationGraphShared> MakeCaller(AssetId asset) noexcept {
        auto made = SharedPtr<AnimationGraphShared>::TryMake(host.allocator, host.allocator);
        if (!made || !inner) {
            return {};
        }

        AnimationGraphShared& graph = *made.Value();
        graph.asset = asset;
        graph.skeleton = FixedId(SkeletonId);
        animation_graph_test::TableBuilder t(host.allocator);
        (void)t.Pose(AnimationOutputNodeKey, {1});
        (void)t.Pose(AnimationCallGraphNodeKey, {});
        t.Properties<AnimationCallGraphProperties>(
            [&](nodegraph::NodePropertyWriter& writer) noexcept {
                return writer.WriteText("name", CallName) &&
                       writer.WriteGuid("graph", inner->asset.value);
            });
        const bool isFilled =
            graph.graphs.TryPushBack(SharedPtr<const AnimationGraphData>(inner, inner.Get())) &&
            t.tables.references.TryPushBack(
                AnimationReference{AnimationReferenceKind::Graph, inner->asset.value});
        auto program =
            LinkAnimationProgram(t.tables, EngineAnimationNodes(), meshes.names, host.allocator);
        CHECK(program);
        if (!isFilled || !program) {
            return {};
        }

        graph.program = Move(program.Value());
        return SharedPtr<const AnimationGraphShared>(made.Value());
    }

    // 게임을 frames 프레임 돌리고 그때마다 화면에 보인다.
    bool RunGames(int32 frames) noexcept {
        for (int32 frame = 0; frame < frames; ++frame) {
            if (!games.Frame() || !Frame()) {
                return false;
            }
        }

        return true;
    }

    // game의 hero를 body(컴포넌트)로 읽거나 바꾼다. body는 bool을 준다.
    template <class Body>
    bool WithHero(ObjectHandle hero, Body&& body, usize game = 0) noexcept {
        bool passed = false;
        const auto entered = games.At(game).world->With<SkeletalMeshComponent>(
            hero, [&](SkeletalMeshComponent& mesh) noexcept { passed = body(mesh); });
        return entered && passed;
    }

    // Viewport에 보이는 캐릭터를 읽거나 바꾼다.
    template <class Body>
    bool WithShown(Body&& body) noexcept {
        bool passed = false;
        const auto entered = Shown().Scene()->GetWorld().With<SkeletalMeshComponent>(
            Shown().ShownCharacter(),
            [&](SkeletalMeshComponent& mesh) noexcept { passed = body(mesh); });
        return entered && passed;
    }

    // 따라 하는 캐릭터의 메시의 로드가 끝났다. 미리 보기의 World에는 로더가 없다.
    bool LoadFollowed() noexcept {
        const auto shared = MakeLoadedMesh();
        return shared && Step() && WithShown([&](SkeletalMeshComponent& mesh) noexcept {
                   return mesh.ApplyLoadedSkinnedMesh(mesh.GetSkinnedAsset().asset, shared).IsOk();
               }) &&
               Step();
    }

    using Targets = Array<AnimationGraphLiveTarget>;

    Targets List() noexcept {
        Targets targets(screen.allocator);
        CHECK(Control().ListTargets(targets));
        return targets;
    }

    // 목록에서 이름이 label인 것을 고른다. 하나가 아니면 거짓이다.
    bool Choose(StringView label) noexcept {
        Targets targets = List();
        AnimationGraphLiveTarget* chosen = nullptr;
        for (AnimationGraphLiveTarget& target : targets) {
            if (Says(target, label)) {
                if (chosen != nullptr) {
                    return false;
                }

                chosen = &target;
            }
        }

        if (chosen == nullptr) {
            return false;
        }

        Control().ChooseTarget(Move(*chosen));
        return Frame();
    }

    bool Says(const AnimationGraphLiveTarget& target, StringView label) noexcept {
        return animation_edits_test_support::ShowsAs(target.Label(screen.allocator), label);
    }

    AnimationGraphLiveTargetKind Kind() noexcept {
        return Control().TargetKind();
    }

    // 지금 창과 다른 창을 바꾼다. bench의 함수는 늘 지금 창을 본다.
    void SwapWindow() noexcept {
        OtherWindow kept{.content = Move(content), .window = graphWindow, .asset = graphAsset};
        content = Move(other.content);
        graphWindow = other.window;
        graphAsset = other.asset;
        other = Move(kept);
    }

    // OpenPaused 뒤에 이 그래프를 부르는 그래프를 다른 창에서 재생한다. 지금 창은 그대로다.
    bool OpenOuter() noexcept {
        SwapWindow();
        const bool opened = OpenMembers(OuterPath) && Watch() && !(AddClip(WalkId) == Guid{}) &&
                            Save() && Settle() && Step(0.0) && LoadMesh() &&
                            Load(MakeCaller(graphAsset)) && Step();
        SwapWindow();
        return opened && Frame();
    }

    struct OtherWindow {
        AssetEditorContent content;
        SharedPtr<AnimationGraphWindow> window;
        AssetId asset{};
    };

    TryoutGames games;
    OtherWindow other;
    // 창의 그래프를 컴파일한 자료다.
    SharedPtr<const AnimationGraphShared> inner;
};

} // namespace rocks::editor::animation_graph_editor_test_support
