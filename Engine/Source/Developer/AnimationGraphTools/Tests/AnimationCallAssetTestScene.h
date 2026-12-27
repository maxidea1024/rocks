#pragma once

#include "AnimationCallTestScene.h"
#include "AnimationGraphCookTestScene.h"

// 서로 부르는 그래프 에셋 여럿이 있는 시험 장면이다(Docs/Design/AnimationGraph 19.3절).
namespace animation_graph_tools_test {

inline constexpr uint64 FirstCalledPackageId = 0x8130;

// asset이 부르는 쪽이다. 불린 그래프는 AddGraph로 더하고 번호로 가리킨다.
struct CallAssetScene : GraphCookFixture {
    static constexpr usize MaxGraphs = 11;

    CallAssetScene() noexcept {
        opener.Add(GraphPackageId, asset.package);
    }

    // 스켈레톤이 있는 빈 그래프 에셋을 더하고 번호를 돌려준다.
    usize AddGraph() noexcept {
        Must(graphCount < MaxGraphs);
        const usize index = graphCount++;
        const uint64 id = FirstCalledPackageId + index;
        Must(scene.Create<AnimationGraph>(id, graphs[index]) &&
             SetSkeletonOf(graphs[index], scene.skeleton.object));
        opener.Add(id, graphs[index].package);
        return index;
    }

    static Guid GuidOf(usize index) noexcept {
        return AssetGuid(FirstCalledPackageId + index);
    }

    static AssetId IdOf(usize index) noexcept {
        return asset_test::FixedId(FirstCalledPackageId + index);
    }

    // 부르는 그래프들을 차례로 섞어 결과에 잇는다. 비어 있으면 기준 자세다.
    void PutCalls(const blend_test::SceneAsset& target, Span<const Guid> called) noexcept {
        GraphScene content(env);
        Guid shown = content.Add(AnimationReferencePoseNodeKey);
        StringView pin = "Pose";
        constexpr StringView Names[] = {"A", "B", "C", "D"};
        Must(called.Size() <= 4);
        for (usize index = 0; index < called.Size(); ++index) {
            const Guid call = content.Add(AnimationCallGraphNodeKey,
                                          CallOf(env, called[index], {}, {}, Names[index]));
            const Guid blend = content.Add(AnimationTwoWayBlendNodeKey);
            content.Connect(shown, pin, blend, "A");
            content.Connect(call, CallOutputPin, blend, "B");
            shown = blend;
        }

        content.Connect(shown, pin, content.Add(AnimationOutputNodeKey), "Result");
        PutInto(target, content);
    }

    // 참조 배열을 맞춘다.
    bool SyncAll() noexcept {
        bool changed = false;
        bool done = Sync(changed).IsOk();
        for (usize index = 0; index < graphCount; ++index) {
            done = done && SyncOf(graphs[index], changed).IsOk();
        }

        return done;
    }

    // asset이 부르는 그래프로서 graph의 서명을 읽는다.
    Result<void> Signature(usize graph, AnimationGraphSignature& out) noexcept {
        return ReadAnimationGraphSignature(Registry(), Access(), graphs[graph].object,
                                           asset_test::FixedId(GraphPackageId), env.documentNodes,
                                           env.Memory(), out);
    }

    // 재생하는 쪽처럼 에셋에서 자료를 읽는다.
    Result<void> ReadData(AnimationGraphData& out) noexcept {
        return ReadAnimationGraphData(Registry(), Access(), Graph(), out, env.nodes);
    }

    // 서명을 속여 컴파일한 프로그램을 target에 넣는다. 컴파일을 마친 뒤 불린 그래프가 바뀐
    // 것과 같다.
    void ForceProgram(const blend_test::SceneAsset& target, Guid called) noexcept {
        CallDocument content(env);
        content.assets.Clear();
        AnimationGraphSignature signature(env.Memory());
        content.AddCalled(called, signature);
        (void)content.ShowCall({}, {}, called);
        CHECK(content.Compile());
        GraphOf(target).program = Move(content.program);
    }

    blend_test::SceneAsset graphs[MaxGraphs];
    usize graphCount = 0;

private:
    static void Must(bool value) noexcept {
        if (!value) {
            platform::Fatal("Animation call test scene is broken");
        }
    }
};

} // namespace animation_graph_tools_test
