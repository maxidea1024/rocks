#include "ChildCompositionTestSupport.h"
#include "ImportContextTestSupport.h"

#include <AnimationTools/AnimationCompositionImport.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <TestSupport/Test.h>

// 파생 컴포지션 임포트 서비스 시험이다(Docs/Design/UnrealExchange 21.9절): 부모와 바꿀 클립만
// 쓰고, 독립 컴포지션과 서로 바뀌고, 합친 내용을 검증한다.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
namespace child_animation_composition_import_tests_file {

using namespace rocks::child_composition_test;

namespace {

constexpr uint64 OutputPackageId = 0x8120;
constexpr AssetId MissingAsset{Guid{0x4d49535300000000ull, 46}};

// 부모, 바꿀 클립, 빈 출력이 있는 장면이다. 에셋은 자기 id로 연다.
struct ImportScene {
    ImportScene() noexcept
        : ready(env.Ready() && RegisterAnimationTypes(env.modules).IsOk()), rig(env) {
        ready =
            ready && rig.ready && rig.scene.Create<AnimationComposition>(OutputPackageId, output);
        if (!ready) {
            return;
        }

        CompositionScene& scene = rig.scene;
        assets[0] = {scene.SkeletonValue()->Id(), scene.skeleton.object};
        assets[1] = {scene.Value()->Id(), scene.composition.object};
        assets[2] = {scene.Clip(scene.swing)->Id(), scene.swing.object};
        assets[3] = {scene.Clip(scene.recover)->Id(), scene.recover.object};
        assets[4] = {scene.Clip(rig.heavy)->Id(), rig.heavy.object};
        assets[5] = {rig.Child()->Id(), rig.child.object};
        assets[6] = {Output()->Id(), output.object};
        items[0] = {assets[2].id, assets[4].id};
        spec.skeleton = assets[0].id;
        spec.parent = assets[1].id;
        spec.substitutions = items;
    }

    AnimationComposition* Output() noexcept {
        return asset_test::Pointer<AnimationComposition>(rig.registry, output.object);
    }

    import_test::FakeImportContext Context(bool reimport) noexcept {
        return {rig.registry, env.allocator, assets, output.object, reimport};
    }

    // 출력에 부모에서 오는 내용이 없는지 본다.
    bool IsBare() noexcept {
        const AnimationComposition& made = *Output();
        return made.clips.IsEmpty() && made.slotTracks.IsEmpty() && made.sections.IsEmpty() &&
               made.events.IsEmpty() && made.eventTracks.IsEmpty() && made.curves.IsEmpty() &&
               made.autoBlendOut && made.rateScale == 1.0f && made.blendIn.boneProfile.IsNone();
    }

    asset_test::AssetEnv env;
    bool ready = false;
    ChildScene rig;
    SceneAsset output;
    import_test::FakeImportContext::Asset assets[7];
    CompositionImportSubstitution items[1];
    AnimationCompositionImportSpec spec;
};

// 독립 컴포지션의 명세다.
struct StandaloneSpec {
    explicit StandaloneSpec(const ImportScene& test) noexcept
        : segments{{test.assets[2].id, 0.0f, 1.0f, 1.0f, 1}} {
        event.time = 0.5f;
        event.name = "Hit";
        spec.skeleton = test.assets[0].id;
        spec.tracks = Span<const CompositionImportTrack>(&track, 1);
        spec.sections = Span<const CompositionImportSection>(&section, 1);
        spec.events = Span<const ClipImportEvent>(&event, 1);
        spec.rateScale = 2.0f;
    }

    StandaloneSpec(const StandaloneSpec&) = delete;
    StandaloneSpec& operator=(const StandaloneSpec&) = delete;

    CompositionImportSegment segments[1];
    CompositionImportTrack track{"DefaultSlot", segments};
    CompositionImportSection section{"Only", 0.0f, ""};
    ClipImportEvent event;
    AnimationCompositionImportSpec spec;
};

} // namespace

// 부모와 바꿀 클립만 쓴다. 합쳐서 읽으면 바꾼 클립이 나온다.
TEST(ChildCompositionImport_FillsTheLink) {
    ImportScene test;
    REQUIRE(test.ready);
    auto context = test.Context(false);
    AnimationCompositionDiagnostic issue;
    REQUIRE(ImportAnimationComposition(context, test.output.object, test.spec, &issue));
    CHECK(context.failCount == 0 && context.warnings.IsEmpty() &&
          issue.issue == AnimationCompositionIssue::None);
    const AnimationComposition& made = *test.Output();
    CompositionScene& scene = test.rig.scene;
    CHECK(made.parent.Handle() == scene.composition.object &&
          made.skeleton.Handle() == scene.skeleton.object && test.IsBare());
    REQUIRE(made.substitutions.Size() == 1);
    CHECK(made.substitutions[0].source.asset == test.assets[2].id &&
          made.substitutions[0].target.Handle() == test.rig.heavy.object);

    const auto read = ReadMergedAnimationComposition(
        test.rig.registry, test.rig.registry.OwnerAccess(), test.output.object,
        AnimationCompositionReader::CreateLambda([&](const AnimationComposition& merged) noexcept {
            CHECK(merged.clips.Size() == 2 && merged.clips.View()[0] == test.rig.heavy.object &&
                  merged.clips.View()[1] == scene.recover.object);
            return Result<void>::Success();
        }));
    CHECK(read);
}

// 독립 컴포지션과 자식이 서로 바뀐다. 부모와 바꾸기는 늘 명세 값이고, 자식이던 출력에는 지킬 설정이
// 없다.
TEST(ChildCompositionImport_Reimport) {
    ImportScene test;
    REQUIRE(test.ready);
    const StandaloneSpec alone(test);
    {
        auto context = test.Context(false);
        REQUIRE(ImportAnimationComposition(context, test.output.object, alone.spec));
        CHECK(!IsChildAnimationComposition(*test.Output()) && !test.IsBare());
    }

    {
        // 설정을 보존하는 재임포트여도 부모에서 오는 필드는 비운다.
        auto context = test.Context(true);
        REQUIRE(ImportAnimationComposition(context, test.output.object, test.spec));
        CHECK(IsChildAnimationComposition(*test.Output()) && test.IsBare() &&
              test.Output()->substitutions.Size() == 1);
    }

    {
        // 바꾸기를 다시 쓰고 쌓지 않는다.
        test.items[0].target = test.assets[3].id;
        auto context = test.Context(true);
        REQUIRE(ImportAnimationComposition(context, test.output.object, test.spec));
        REQUIRE(test.Output()->substitutions.Size() == 1);
        CHECK(test.Output()->substitutions[0].target.Handle() == test.rig.scene.recover.object);
    }

    {
        auto context = test.Context(true);
        REQUIRE(ImportAnimationComposition(context, test.output.object, alone.spec));
        const AnimationComposition& made = *test.Output();
        CHECK(!IsChildAnimationComposition(made) && made.substitutions.IsEmpty());
        CHECK(made.events.Size() == 1 && made.rateScale == 2.0f && made.clips.Size() == 1);
    }

    {
        // 이제는 독립 컴포지션이라 보존한다.
        test.Output()->rateScale = 3.0f;
        auto context = test.Context(true);
        REQUIRE(ImportAnimationComposition(context, test.output.object, alone.spec));
        CHECK(test.Output()->rateScale == 3.0f);
    }
}

// 쓸 수 없는 부모와 규칙을 어긴 바꾸기는 경고다.
TEST(ChildCompositionImport_WarnsAboutIssues) {
    ImportScene test;
    REQUIRE(test.ready);
    const auto warns = [&](AnimationCompositionIssue expected) noexcept {
        auto context = test.Context(true);
        AnimationCompositionDiagnostic issue;
        return ImportAnimationComposition(context, test.output.object, test.spec, &issue) &&
               issue.issue == expected && context.failCount == 0 && context.warnings.Size() == 1 &&
               context.warnings[0].code == AssetDiagnosticCode::AnimationCompositionNotPlayable;
    };
    // 부모에 부모가 있다.
    test.spec.parent = test.assets[5].id;
    CHECK(warns(AnimationCompositionIssue::Parent));
    test.spec.parent = test.assets[1].id;
    REQUIRE(test.rig.scene.MakeAdditive(test.rig.heavy, AdditiveBasePose::RefPose, {}));
    CHECK(warns(AnimationCompositionIssue::Substitution));
}

// 만들 수 없는 명세는 실패한다. 출력은 바뀌지 않는다.
TEST(ChildCompositionImport_Rejects) {
    ImportScene test;
    REQUIRE(test.ready);
    const auto rejects = [&](AssetDiagnosticCode code, uint64 detail) noexcept {
        auto context = test.Context(false);
        const bool failed = !ImportAnimationComposition(context, test.output.object, test.spec);
        return failed && context.failCount == 1 && context.failCode == code &&
               context.failDetail == detail && test.Output()->parent.Handle().IsNull() &&
               test.Output()->substitutions.IsEmpty();
    };
    const AssetId parent = test.spec.parent;
    test.spec.parent = test.assets[2].id;
    CHECK(rejects(AssetDiagnosticCode::TypeMismatch, 1));
    test.spec.parent = MissingAsset;
    CHECK(rejects(AssetDiagnosticCode::MissingDependency, 0));
    test.spec.parent = test.assets[6].id;
    CHECK(rejects(AssetDiagnosticCode::InvalidSetting, 0));
    test.spec.parent = parent;

    test.items[0].target = test.assets[0].id;
    CHECK(rejects(AssetDiagnosticCode::TypeMismatch, 2));
    test.items[0].target = {};
    CHECK(rejects(AssetDiagnosticCode::InvalidSetting, 0));
    test.items[0] = {AssetId{}, test.assets[4].id};
    CHECK(rejects(AssetDiagnosticCode::InvalidSetting, 0));
    test.items[0].source = test.assets[2].id;
    test.spec.skeleton = {};
    CHECK(rejects(AssetDiagnosticCode::InvalidSetting, 0));
}

} // namespace child_animation_composition_import_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
