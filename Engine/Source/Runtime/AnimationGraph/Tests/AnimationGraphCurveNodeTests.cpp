#include "AnimationGraphPlayTestScene.h"

#include <Animation/BranchFilter.generated.h>
#include <Animation/BranchFilter.h>
#include <AnimationGraph/AnimationGraphEvaluation.h>
#include <AnimationGraph/Nodes/AnimationApplyAdditiveProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationApplyAdditiveProperties.h>
#include <AnimationGraph/Nodes/AnimationLayeredBlendProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationLayeredBlendProperties.h>
#include <AnimationGraph/Nodes/AnimationModifyCurvesProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationModifyCurvesProperties.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.generated.h>
#include <AnimationGraph/Nodes/AnimationPoseLayer.h>
#include <AnimationGraph/Nodes/AnimationRemoveCurvesProperties.generated.h>
#include <AnimationGraph/Nodes/AnimationRemoveCurvesProperties.h>
#include <Base/InitializerList.h>

// 커브 노드와 LOD 상한이다(Docs/Design/AnimationGraph 17.8절).
namespace animation_graph_curve_node_tests {

using namespace animation_graph_play_test;

inline constexpr int32 AlwaysLod = -1;

// 출력 <- 커브 노드 <- 클립 0이다. 클립의 커브는 Smile 0.5와 Blink 0.25로 늘 같다.
struct CurveScene : PlayScene {
    CurveScene() noexcept {
        REQUIRE(ready && AddHold(2.0f) && clips.AddCurve(0, "Smile", 0.5f, 0.5f) &&
                clips.AddCurve(0, "Blink", 0.25f, 0.25f));
        (void)t.Pose(AnimationOutputNodeKey, {1});
    }

    // Smile 하나를 바꾸는 노드다.
    void Modify(AnimationCurveModifyMode mode, float value, float alpha = 1.0f,
                int32 maxLod = AlwaysLod) noexcept {
        const StringView names[] = {"Smile"};
        amount = Float("Alpha", alpha);
        input = Float("Value", value);
        (void)t.Pose(AnimationModifyCurvesNodeKey, {2}, {amount, input});
        ModifyProperties(mode, names, maxLod);
        (void)PlayClip(0);
    }

    void ModifyProperties(AnimationCurveModifyMode mode, Span<const StringView> names,
                          int32 maxLod = AlwaysLod) noexcept {
        Properties<AnimationModifyCurvesProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteEnum("mode", mode) && writer.WriteTextArray("curves", names) &&
                   writer.WriteInteger("maxLod", maxLod);
        });
    }

    void Remove(bool keepOnly, Span<const StringView> names, int32 maxLod = AlwaysLod) noexcept {
        enabled = Param("Enabled", AnimationValueType::Bool, Slot::FromBool(true));
        (void)t.Pose(AnimationRemoveCurvesNodeKey, {2}, {enabled});
        Properties<AnimationRemoveCurvesProperties>([&](NodePropertyWriter& writer) noexcept {
            return writer.WriteBool("keepOnly", keepOnly) &&
                   writer.WriteTextArray("curves", names) && writer.WriteInteger("maxLod", maxLod);
        });
        (void)PlayClip(0);
    }

    bool RunAt(int32 lod) noexcept {
        AnimationGraphStep step;
        step.deltaSeconds = 0.125;
        step.lod = lod;
        return Update(step) && Evaluate() && BuffersAreFree();
    }

    bool Run() noexcept {
        return RunAt(0);
    }

    // 없는 커브는 −1이다.
    float Curve(StringView name) noexcept {
        return poseChannels.curves.Get(N(name), -1.0f);
    }

    AnimationValueRef amount;
    AnimationValueRef input;
    AnimationValueRef enabled;
};

// Smile(0.5)을 바꾼 값이다.
float Modified(AnimationCurveModifyMode mode, float value, float alpha = 1.0f) noexcept {
    CurveScene scene;
    scene.Modify(mode, value, alpha);
    if (!Must(scene.Start() && scene.Run())) {
        return -1.0f;
    }

    // 다른 커브와 자세는 그대로다.
    CHECK(scene.Curve("Blink") == 0.25f && scene.X() == 2.0f);
    return scene.Curve("Smile");
}

TEST(AnimationGraphCurves_ModifyModes) {
    CHECK(Near(Modified(AnimationCurveModifyMode::Add, 0.25f), 0.75f, PlayTolerance));
    CHECK(Near(Modified(AnimationCurveModifyMode::Scale, 3.0f), 1.5f, PlayTolerance));
    CHECK(Near(Modified(AnimationCurveModifyMode::Blend, 2.0f), 2.0f, PlayTolerance));
    // 0.25에서 1까지를 0에서 1로 펴고, 밖은 자른다.
    CHECK(Near(Modified(AnimationCurveModifyMode::Remap, 0.25f), 1.0f / 3.0f, PlayTolerance));
    CHECK(Modified(AnimationCurveModifyMode::Remap, 0.75f) == 0.0f);
    CHECK(Near(Modified(AnimationCurveModifyMode::Remap, -4.0f), 0.9f, PlayTolerance));
    // 1에 가까우면 0.01보다 좁게 펴지 않는다. 0.5는 1보다 작으므로 0이다.
    CHECK(Modified(AnimationCurveModifyMode::Remap, 1.0f) == 0.0f);
}

TEST(AnimationGraphCurves_AlphaBlendsAndIsClamped) {
    CHECK(Near(Modified(AnimationCurveModifyMode::Blend, 2.0f, 0.5f), 1.25f, PlayTolerance));
    CHECK(Near(Modified(AnimationCurveModifyMode::Add, 1.0f, 0.25f), 0.75f, PlayTolerance));
    CHECK(Near(Modified(AnimationCurveModifyMode::Blend, 2.0f, 5.0f), 2.0f, PlayTolerance));
    CHECK(Modified(AnimationCurveModifyMode::Blend, 2.0f, 0.0f) == 0.5f);
    CHECK(Modified(AnimationCurveModifyMode::Blend, 2.0f, -1.0f) == 0.5f);
}

TEST(AnimationGraphCurves_ModifyAddsMissingCurves) {
    CurveScene scene;
    const StringView names[] = {"Frown", "smile"};
    const AnimationValueRef one = scene.t.Constant(1.0f);
    (void)scene.t.Pose(AnimationModifyCurvesNodeKey, {2},
                       {scene.t.Constant(0.5f), one, scene.t.Constant(0.25f)});
    scene.ModifyProperties(AnimationCurveModifyMode::Add, names);
    (void)scene.PlayClip(0);
    REQUIRE(scene.Start() && scene.Run());
    // 없던 커브는 0에서 시작하고, 이름은 대소문자를 가리지 않는다.
    CHECK(Near(scene.Curve("Frown"), 0.5f, PlayTolerance));
    CHECK(Near(scene.Curve("Smile"), 0.625f, PlayTolerance));
    CHECK(scene.poseChannels.curves.Size() == 3);
}

// 핀의 값은 갱신에서 읽는다.
TEST(AnimationGraphCurves_ValuesAreReadByTheUpdate) {
    CurveScene scene;
    scene.Modify(AnimationCurveModifyMode::Blend, 2.0f);
    REQUIRE(scene.Start() && scene.Run());
    scene.Set(scene.input, 3.0f);
    REQUIRE(scene.Evaluate());
    CHECK(scene.Curve("Smile") == 2.0f);
    REQUIRE(scene.Run());
    CHECK(scene.Curve("Smile") == 3.0f);
    // 물어보는 평가도 같다.
    AnimationGraphEvaluation query;
    query.isQuery = true;
    REQUIRE(scene.graph->Evaluate(scene.clips.required, scene.pose, scene.poseChannels, query));
    CHECK(scene.Curve("Smile") == 3.0f && scene.BuffersAreFree());
}

TEST(AnimationGraphCurves_WithoutCurvesThePoseStays) {
    AnimationGraphEvaluation options;
    options.evaluatesCurves = false;
    CurveScene modify;
    modify.Modify(AnimationCurveModifyMode::Blend, 2.0f);
    CurveScene remove;
    remove.Remove(true, {});
    for (CurveScene* scene : {&modify, &remove}) {
        REQUIRE(scene->Start() && scene->Run());
        REQUIRE(scene->graph->Evaluate(scene->clips.required, scene->pose, scene->poseChannels,
                                       options));
        CHECK(scene->poseChannels.curves.Size() == 0 && scene->X() == 2.0f &&
              scene->BuffersAreFree());
    }
}

// 넘친 결과는 쓰지 않고 알린다.
TEST(AnimationGraphCurves_OverflowKeepsTheCurve) {
    constexpr float Large = 1.0e30f;
    CurveScene scene;
    scene.Modify(AnimationCurveModifyMode::Scale, Large);
    REQUIRE(scene.Start() && scene.Run());
    CHECK(Near(scene.Curve("Smile") / Large, 0.5f, PlayTolerance));
    CHECK(!scene.graph->TakeInvalidValue());

    PlayScene overflow;
    REQUIRE(overflow.ready && overflow.AddHold(0.0f) &&
            overflow.clips.AddCurve(0, "Smile", Large, Large));
    (void)overflow.t.Pose(AnimationOutputNodeKey, {1});
    (void)overflow.t.Pose(AnimationModifyCurvesNodeKey, {2},
                          {overflow.t.Constant(1.0f), overflow.t.Constant(Large)});
    overflow.Properties<AnimationModifyCurvesProperties>([](NodePropertyWriter& writer) noexcept {
        const StringView names[] = {"Smile"};
        return writer.WriteEnum("mode", AnimationCurveModifyMode::Scale) &&
               writer.WriteTextArray("curves", names);
    });
    (void)overflow.PlayClip(0);
    REQUIRE(overflow.Start() && overflow.Update(0.125) && overflow.Evaluate());
    CHECK(overflow.poseChannels.curves.Get(overflow.N("Smile")) == Large);
    CHECK(overflow.graph->TakeInvalidValue());
}

TEST(AnimationGraphCurves_RemoveAndKeep) {
    const StringView names[] = {"smile", "Missing"};
    CurveScene remove;
    remove.Remove(false, names);
    REQUIRE(remove.Start() && remove.Run());
    CHECK(remove.Curve("Smile") == -1.0f && remove.Curve("Blink") == 0.25f);
    CHECK(remove.X() == 2.0f);
    remove.Set(remove.enabled, Slot::FromBool(false));
    REQUIRE(remove.Run());
    CHECK(remove.Curve("Smile") == 0.5f);

    CurveScene keep;
    keep.Remove(true, names);
    REQUIRE(keep.Start() && keep.Run());
    CHECK(keep.Curve("Smile") == 0.5f && keep.poseChannels.curves.Size() == 1);
}

TEST(AnimationGraphCurves_EmptyLists) {
    CurveScene remove;
    remove.Remove(false, {});
    REQUIRE(remove.Start() && remove.Run());
    CHECK(remove.poseChannels.curves.Size() == 2);

    CurveScene keep;
    keep.Remove(true, {});
    REQUIRE(keep.Start() && keep.Run());
    CHECK(keep.poseChannels.curves.Size() == 0);

    CurveScene modify;
    (void)modify.t.Pose(AnimationModifyCurvesNodeKey, {2}, {modify.t.Constant(1.0f)});
    modify.ModifyProperties(AnimationCurveModifyMode::Blend, {});
    (void)modify.PlayClip(0);
    REQUIRE(modify.Start() && modify.Run());
    CHECK(modify.Curve("Smile") == 0.5f && modify.poseChannels.curves.Size() == 2);
}

TEST(AnimationGraphCurves_BadPropertiesDoNotLoad) {
    // 대소문자만 다른 이름도 같은 이름이다.
    for (const StringView second : {StringView("SMILE"), StringView()}) {
        const StringView names[] = {"Smile", second};
        CurveScene modify;
        const AnimationValueRef one = modify.t.Constant(1.0f);
        (void)modify.t.Pose(AnimationModifyCurvesNodeKey, {2}, {one, one, one});
        modify.ModifyProperties(AnimationCurveModifyMode::Blend, names);
        (void)modify.PlayClip(0);
        const auto modified = modify.Bind(modify.Memory());
        CHECK(!modified && modified.Error() == ErrorCode::CorruptData);

        CurveScene remove;
        remove.Remove(false, names);
        const auto removed = remove.Bind(remove.Memory());
        CHECK(!removed && removed.Error() == ErrorCode::CorruptData);
    }

    CurveScene scene;
    scene.Modify(AnimationCurveModifyMode::Blend, 1.0f, 1.0f, AlwaysLod - 1);
    const auto bound = scene.Bind(scene.Memory());
    CHECK(!bound && bound.Error() == ErrorCode::CorruptData);
}

// --- LOD 상한 ---

TEST(AnimationGraphCurves_MaxLod) {
    constexpr int32 MaxLod = 1;
    const StringView names[] = {"Smile"};
    CurveScene modify;
    modify.Modify(AnimationCurveModifyMode::Blend, 2.0f, 1.0f, MaxLod);
    CurveScene remove;
    remove.Remove(false, names, MaxLod);
    REQUIRE(modify.Start() && remove.Start());
    for (const int32 lod : {0, MaxLod, MaxLod + 1, 0}) {
        REQUIRE(modify.RunAt(lod) && remove.RunAt(lod));
        const bool changes = lod <= MaxLod;
        CHECK(modify.Curve("Smile") == (changes ? 2.0f : 0.5f));
        CHECK(remove.Curve("Smile") == (changes ? -1.0f : 0.5f));
    }

    // -1은 늘 한다.
    CurveScene always;
    always.Modify(AnimationCurveModifyMode::Blend, 2.0f);
    REQUIRE(always.Start() && always.RunAt(7));
    CHECK(always.Curve("Smile") == 2.0f);
}

// 바탕은 클립 0(x = 2)이고 다른 가지의 클립은 이벤트를 하나씩 낸다. 상한 안팎에서 갱신한 child의
// x와 이벤트의 수를 본다.
struct LodScene : PlayScene {
    LodScene() noexcept {
        REQUIRE(ready && AddHold(2.0f) && AddHold(5.0f) && clips.AddEvent(1, 0.0f, 1.0f));
        (void)t.Pose(AnimationOutputNodeKey, {1});
    }

    // 갱신한 뒤의 이벤트 수다.
    usize EventsAt(int32 lod) noexcept {
        AnimationGraphEventStep events{random};
        AnimationGraphStep step;
        step.deltaSeconds = 0.125;
        step.lod = lod;
        step.events = &events;
        CHECK(Update(step) && Evaluate() && BuffersAreFree());
        return graph->Events().Size();
    }

    void CheckLods() noexcept {
        REQUIRE(Start());
        CHECK(EventsAt(0) == 1 && Near(X(), 5.0f, PlayTolerance));
        // 다른 입력은 갱신하지 않고 바탕을 그대로 넘긴다.
        CHECK(EventsAt(1) == 0 && X() == 2.0f);
        CHECK(EventsAt(0) == 1 && Near(X(), 5.0f, PlayTolerance));
    }
};

TEST(AnimationGraphCurves_MaxLodOfAdditive) {
    LodScene scene;
    (void)scene.t.Pose(AnimationApplyAdditiveNodeKey, {2, 3}, {scene.t.Constant(1.0f)});
    scene.Properties<AnimationApplyAdditiveProperties>(
        [](NodePropertyWriter& writer) noexcept { return writer.WriteInteger("maxLod", 0); });
    (void)scene.PlayClip(0);
    (void)scene.t.Pose(AnimationMakeAdditiveNodeKey, {4, 5}, {}, {},
                       AnimationPoseSpace::LocalAdditive);
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    scene.CheckLods();
}

TEST(AnimationGraphCurves_MaxLodOfLayers) {
    LodScene scene;
    Array<Array<uint8>> branches(scene.Memory());
    REQUIRE(
        branches.TryPushBack(scene.Record<BranchFilter>([](NodePropertyWriter& writer) noexcept {
            return writer.WriteText("boneName", "child").IsOk();
        })));
    Array<Array<uint8>> layers(scene.Memory());
    REQUIRE(layers.TryPushBack(
        scene.Record<AnimationPoseLayer>([&](NodePropertyWriter& writer) noexcept {
            return writer
                .WriteRecordArray("branches", GeneratedType<BranchFilter>::Schema(),
                                  branches.View())
                .IsOk();
        })));
    (void)scene.t.Pose(AnimationLayeredBlendNodeKey, {2, 3}, {scene.t.Constant(1.0f)});
    scene.Properties<AnimationLayeredBlendProperties>([&](NodePropertyWriter& writer) noexcept {
        return writer.WriteRecordArray("layers", GeneratedType<AnimationPoseLayer>::Schema(),
                                       layers.View()) &&
               writer.WriteInteger("maxLod", 0);
    });
    (void)scene.PlayClip(0);
    (void)scene.PlayClip(1);
    scene.CheckLods();
}

} // namespace animation_graph_curve_node_tests
