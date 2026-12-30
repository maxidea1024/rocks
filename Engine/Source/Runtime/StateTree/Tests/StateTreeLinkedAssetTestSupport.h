#pragma once

#include "StateTreeLinkedParameterTestSupport.h"

// 다른 에셋을 부르는 상태의 시험 공용 도움이다(Docs/Design/StateTree 10.10절, SR4d1b): 한 장면에
// 부르는 에셋과 불리는 에셋을 짓고, 모든 template을 넣어 실행한다.
namespace rocks::state_tree_linked_asset_test {

using namespace state_tree_linked_test;
using state_tree_fixture::ProbeEvaluator;
using state_tree_test::TreeLiveAllocator;

// 전역 노드까지 보는 드나들기다.
inline constexpr uint32 EnterExitGlobals =
    Calls(TestCall::EnterState, TestCall::ExitState, TestCall::TreeStart, TestCall::TreeStop);

// 부르는 에셋 host와 불리는 에셋 asset이 있는 장면이다. 노드와 상태를 만드는 함수는 Use가 정한
// 에셋에 만든다(처음은 host).
struct AssetScene : DelegateScene {
    AssetScene() noexcept : host(tree), asset(scene.Tree(2)) {
    }

    // 뒤이어 만드는 것이 들어갈 에셋을 정한다.
    void Use(ObjectHandle target) noexcept {
        tree = target;
    }

    // target 에셋을 부르는 상태를 만든다(target이 비면 에셋 없는 상태).
    ObjectHandle CallAsset(ObjectHandle parent, StringView name, ObjectHandle target) noexcept {
        const ObjectHandle state = scene.State(tree, name, StateTreeStateType::LinkedAsset);
        if (state.IsNull() || !Point(state, target)) {
            return {};
        }

        return scene.AddChild(parent, state) ? state : ObjectHandle{};
    }

    bool Point(ObjectHandle state, ObjectHandle target) noexcept {
        return asset_test::WithBorrow<StateTreeState>(
            scene.registry, state, [&](StateTreeState& data) noexcept {
                return target.IsNull() ||
                       scene.registry.SetReference(scene.access, state, data.linkedAsset, target)
                           .IsOk();
            });
    }

    SharedPtr<const StateTreeTemplate> BuildOf(ObjectHandle target) noexcept {
        auto built = scene.Build(target);
        return built ? built.Value() : SharedPtr<const StateTreeTemplate>();
    }

    ObjectHandle host;
    ObjectHandle asset;
    // 있으면 AssetRun이 이것의 template도 넣는다.
    ObjectHandle third;
};

// host: 전역 GT, Root[RT]{Call[CT] → asset, B[BT], C[CCT]}. asset: evaluator AE, 전역 AG,
// Fight[FT]{X[XT], Y[YT]}, Other[OT]. 시작하면 Root.Call.Fight.X다.
struct AssetTree : AssetScene {
    AssetTree() noexcept {
        root = Root("Root");
        call = CallAsset(root, "Call", asset);
        b = Child(root, "B");
        c = Child(root, "C");
        gt = Task(ObjectHandle{}, "GT");
        rt = Task(root, "RT");
        ct = Task(call, "CT");
        bt = Task(b, "BT");
        cct = Task(c, "CCT");
        Use(asset);
        fightState = Root("Fight");
        otherState = Root("Other");
        x = Child(fightState, "X");
        y = Child(fightState, "Y");
        ae = Evaluator("AE");
        ag = Task(ObjectHandle{}, "AG");
        ft = Task(fightState, "FT");
        xt = Task(x, "XT");
        yt = Task(y, "YT");
        ot = Task(otherState, "OT");
        Use(host);
        ready = Ready() && !gt.IsNull() && !rt.IsNull() && !ct.IsNull() && !bt.IsNull() &&
                !cct.IsNull() && !ae.IsNull() && !ag.IsNull() && !ft.IsNull() && !xt.IsNull() &&
                !yt.IsNull() && !ot.IsNull();
    }

    // task가 첫 Tick에 result로 끝나게 한다.
    void Finish(ObjectHandle task, StateTreeRunStatus result) noexcept {
        Get<ProbeTask>(task)->tickResult = result;
    }

    ObjectHandle root;
    ObjectHandle call;
    ObjectHandle b;
    ObjectHandle c;
    ObjectHandle fightState;
    ObjectHandle otherState;
    ObjectHandle x;
    ObjectHandle y;
    ObjectHandle gt;
    ObjectHandle rt;
    ObjectHandle ct;
    ObjectHandle bt;
    ObjectHandle cct;
    ObjectHandle ae;
    ObjectHandle ag;
    ObjectHandle ft;
    ObjectHandle xt;
    ObjectHandle yt;
    ObjectHandle ot;
    bool ready = false;
};

// 장면의 에셋마다 지은 template이다.
struct AssetTemplates {
    explicit AssetTemplates(AssetScene& scene) noexcept
        : host(scene.BuildOf(scene.host)), asset(scene.BuildOf(scene.asset)) {
        if (!scene.third.IsNull()) {
            third = scene.BuildOf(scene.third);
        }

        ready = host.Get() != nullptr && asset.Get() != nullptr &&
                (scene.third.IsNull() || third.Get() != nullptr);
    }

    SharedPtr<const StateTreeTemplate> host;
    SharedPtr<const StateTreeTemplate> asset;
    SharedPtr<const StateTreeTemplate> third;
    bool ready = false;
};

// 모든 template을 넣은 실행 하나다.
struct AssetRun : ExecRun {
    // 바로 시작한다.
    explicit AssetRun(AssetScene& scene) noexcept
        : AssetRun(AssetTemplates(scene), scene, scene.scene.env.allocator) {
        started = Starts();
    }

    // 시작하지 않는다.
    AssetRun(const AssetTemplates& templates, AssetScene& scene, Allocator& allocator) noexcept
        : ExecRun(templates.host, allocator, &scene.names.dictionary), asset(templates.asset) {
        ready =
            ready && templates.ready && data.AddLinkedTemplate(templates.asset).IsOk() &&
            (templates.third.Get() == nullptr || data.AddLinkedTemplate(templates.third).IsOk());
    }

    bool Starts() noexcept {
        return ready && context.Start() == StateTreeRunStatus::Running;
    }

    // 활성 경로가 path인지다. 상태 이름은 저마다의 에셋에서 읽는다. 다르면 실제 경로를 시험 실패로
    // 남긴다.
    bool ActiveIs(StringView path) const noexcept {
        char message[state_tree_exec_test::ActivePathBytes];
        FixedStringBuilder text{Span<char>(message, sizeof(message) - 1)};
        const StateTreeActiveStates& active = context.ActiveStates();
        for (uint32 index = 0; index < active.Num(); ++index) {
            const StateTreeTemplate* const templ = data.TemplateOf(active.TreeOf(index));
            if (templ == nullptr) {
                return false;
            }

            if (index != 0) {
                text.Append(".");
            }

            text.Append(templ->StateName(active[index].state));
        }

        if (text.View() == path) {
            return true;
        }

        message[text.View().ByteCount()] = 0;
        test::RecordFailure(message, __FILE__, __LINE__);
        return false;
    }

    // Tick한 뒤에도 돌고 활성 경로가 path인지다.
    bool Ticks(StringView path) noexcept {
        return context.Tick(Step) == StateTreeRunStatus::Running && ActiveIs(path);
    }

    bool Stops() noexcept {
        return context.Stop() == StateTreeRunStatus::Stopped && data.ActiveSlotCount() == 0 &&
               data.GlobalSlotCount() == 0;
    }

    SharedPtr<const StateTreeTemplate> asset;
    bool started = false;
};

// 들어간 task와 시작한 evaluator가 모두 나가고 멈췄는지다.
inline bool Balanced(const TestCallLog& log) noexcept {
    return !log.Overflowed() &&
           log.CountCalls(TestCall::EnterState) == log.CountCalls(TestCall::ExitState) &&
           log.CountCalls(TestCall::TreeStart) == log.CountCalls(TestCall::TreeStop);
}

// 시작해 기록을 비우고 한 번 Tick한 뒤에도 돌고 활성 경로가 path이며, 그 Tick의 드나들기가
// calls인지다.
inline bool TickGives(AssetScene& scene, StringView path, StringView calls) noexcept {
    AssetRun run(scene);
    if (!run.started) {
        return false;
    }

    scene.log.Clear();
    const bool reached = run.Ticks(path);
    const bool called = CallsAre(scene.log, calls, EnterExitGlobals);
    return reached && called && run.Stops();
}

} // namespace rocks::state_tree_linked_asset_test
