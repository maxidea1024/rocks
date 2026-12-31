#include <Animation/Tests/BlendTestSupport.h>
#include <AssetRuntime/AssetDiagnosticCode.h>

#include <AnimationTools/AnimationBlendImport.h>
#include <Base/Compiler.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include "ImportContextTestSupport.h"

// 애니메이션 블렌드 임포트 서비스 시험이다(Docs/Design/UnrealExchange 23.5절): 필드 채우기와 클립
// 모으기, 검증 위반의 경고, 명세 거부, 재임포트의 교체와 보존, 축 수의 변경, 할당 실패.
using namespace rocks;
namespace animation_blend_import_tests_file {

using namespace rocks::blend_test;

namespace {

constexpr AssetId SkeletonAsset{Guid{0x534b454c00000000ull, 51}};
constexpr AssetId SwingAsset{Guid{0x434c495000000000ull, 52}};
constexpr AssetId RecoverAsset{Guid{0x434c495000000000ull, 53}};
constexpr AssetId MissingAsset{Guid{0x4d49535300000000ull, 54}};
constexpr AssetId PreviewMeshAsset{Guid{0x4d45534800000000ull, 55}};
// 빈 출력 블렌드의 패키지다.
constexpr uint64 OutputPackageId = 0x8112;

// 장면의 에셋을 여는 가짜 문맥이다.
struct SceneAssets {
    explicit SceneAssets(const BlendScene& scene) noexcept
        : assets{{SkeletonAsset, scene.skeleton.object},
                 {SwingAsset, scene.swing.object},
                 {RecoverAsset, scene.recover.object}} {
    }

    import_test::FakeImportContext::Asset assets[3];
};

struct FakeContext final : private SceneAssets, public import_test::FakeImportContext {
    FakeContext(BlendScene& scene, ObjectHandle output, bool reimport) noexcept
        : SceneAssets(scene),
          FakeImportContext(scene.registry, scene.env.allocator, assets, output, reimport) {
    }
};

// 모든 칸이 기본값과 다른 명세다. BlendScene의 정상 블렌드와 같은 값이다.
struct SpecData {
    SpecData() noexcept {
        axes[0].name = "Speed";
        axes[0].max = MaxSpeed;
        axes[0].gridDivisions = 6;
        axes[0].snapToGrid = true;
        axes[0].smoothing = AnimationBlendSmoothing::Exponential;
        axes[0].smoothingTime = 0.25f;
        axes[0].maxSpeed = 1200.0f;
        axes[1].name = "Direction";
        axes[1].min = -MaxAngle;
        axes[1].max = MaxAngle;
        axes[1].wrapInput = true;
        axes[1].smoothingTime = 0.5f;
        axes[1].dampingRatio = 0.75f;
        samples[0].clip = SwingAsset;
        samples[1].clip = RecoverAsset;
        samples[1].position = Vec2(MaxSpeed, 0.0f);
        samples[1].rateScale = -1.5f;
        samples[2].clip = SwingAsset;
        samples[2].position = Vec2(0.0f, MaxAngle);
        samples[2].singleFrameTime = 0.5f;
        spec.skeleton = SkeletonAsset;
        spec.axes = axes;
        spec.samples = samples;
        spec.useGrid = true;
        spec.diagonal = AnimationBlendDiagonal::Radial;
        spec.rateAxis = AnimationBlendRateAxis::First;
        spec.weightSpeed = 2.0f;
        spec.weightEaseInOut = false;
        spec.boneWeightSpeeds = bones;
        spec.meshSpaceBoneBlend = true;
        spec.loop = false;
        spec.markerSync = false;
        spec.matchMarkerPhases = true;
        spec.eventMode = AnimationBlendEventMode::AllSamples;
        samples[1].includeInAnalyzeAll = false;
        analysis[0].function = AnimationBlendAnalysisFunction::Velocity;
        analysis[0].axis = AnimationBlendAnalysisAxis::MinusX;
        analysis[0].bone = "head";
        analysis[0].space = AnimationBlendAnalysisSpace::Moving;
        analysis[0].spaceBone = "spine";
        analysis[0].startFraction = 0.25f;
        analysis[0].endFraction = 0.5f;
        analysis[1].function = AnimationBlendAnalysisFunction::DeltaOrientation;
        analysis[1].angle = AnimationBlendAnalysisAngle::Yaw;
        analysis[1].socket = "Muzzle";
        analysis[1].spaceSocket = "Hips";
        analysis[1].boneForward = AnimationBlendAnalysisAxis::PlusZ;
        analysis[1].boneRight = AnimationBlendAnalysisAxis::MinusY;
        analysis[1].characterForward = AnimationBlendAnalysisAxis::PlusX;
        analysis[1].characterUp = AnimationBlendAnalysisAxis::MinusZ;
        analysis[1].yawFrom = AnimationBlendAnalysisYaw::PointDirection;
        spec.analysis = analysis;
        spec.previewMesh = PreviewMeshAsset;
        spec.previewBaseClip = MissingAsset;
    }

    BlendImportAxis axes[2];
    BlendImportSample samples[3];
    BlendImportBoneSpeed bones[2] = {{"head", 4.0f}, {"spine", 0.0f}};
    BlendImportAnalysis analysis[2];
    AnimationBlendImportSpec spec;
};

struct ImportScene {
    ImportScene() noexcept
        : ready(env.Ready() && RegisterAnimationTypes(env.modules).IsOk()),
          scene(env, *env.source) {
        ready = ready && scene.ready && scene.Create<AnimationBlend>(OutputPackageId, output);
    }

    AnimationBlend* Output() noexcept {
        return asset_test::Pointer<AnimationBlend>(*env.source, output.object);
    }

    asset_test::AssetEnv env;
    bool ready = false;
    BlendScene scene;
    SceneAsset output;
};

// 재생 설정이 같은지 본다(축과 표본은 보지 않는다).
bool SameSettings(const AnimationBlend& a, const AnimationBlend& b) noexcept {
    if (a.boneWeightSpeeds.Size() != b.boneWeightSpeeds.Size()) {
        return false;
    }

    for (usize index = 0; index < a.boneWeightSpeeds.Size(); ++index) {
        if (a.boneWeightSpeeds[index].bone != b.boneWeightSpeeds[index].bone ||
            a.boneWeightSpeeds[index].speed != b.boneWeightSpeeds[index].speed) {
            return false;
        }
    }

    return a.useGrid == b.useGrid && a.diagonal == b.diagonal && a.rateAxis == b.rateAxis &&
           a.weightSpeed == b.weightSpeed && a.weightEaseInOut == b.weightEaseInOut &&
           a.boneProfile == b.boneProfile && a.boneProfileSpeed == b.boneProfileSpeed &&
           a.meshSpaceBoneBlend == b.meshSpaceBoneBlend && a.loop == b.loop &&
           a.markerSync == b.markerSync && a.matchMarkerPhases == b.matchMarkerPhases &&
           a.eventMode == b.eventMode;
}

// 축, 표본, 재생 설정이 모두 같은지 본다.
bool SameBlend(const AnimationBlend& a, const AnimationBlend& b) noexcept {
    if (a.axes.Size() != b.axes.Size() || a.samples.Size() != b.samples.Size() ||
        a.clips.Size() != b.clips.Size() || a.skeleton.Handle() != b.skeleton.Handle()) {
        return false;
    }

    for (usize index = 0; index < a.axes.Size(); ++index) {
        if (!SameAxis(a.axes[index], b.axes[index])) {
            return false;
        }
    }

    for (usize index = 0; index < a.samples.Size(); ++index) {
        if (!SameSample(a.samples[index], b.samples[index])) {
            return false;
        }
    }

    for (usize index = 0; index < a.clips.Size(); ++index) {
        if (a.clips[index] != b.clips[index]) {
            return false;
        }
    }

    return SameSettings(a, b);
}

} // namespace

// 새 임포트: 모든 칸을 옮긴다. 같은 클립은 한 번만 넣고 표본이 번호로 가리킨다.
TEST(AnimationBlendImport_FillsFields) {
    ImportScene test;
    REQUIRE(test.ready);
    SpecData data;
    FakeContext context(test.scene, test.output.object, false);
    AnimationBlendDiagnostic issue;
    issue.index = 7;
    REQUIRE(ImportAnimationBlend(context, test.output.object, data.spec, &issue));
    CHECK(context.failCount == 0 && context.warnings.IsEmpty() &&
          issue.issue == AnimationBlendIssue::None && issue.index == AnimationBlendNoIndex);
    // 스켈레톤과 서로 다른 클립 둘만 연다.
    CHECK(context.opened == 3);
    const AnimationBlend* made = test.Output();
    REQUIRE(made != nullptr);
    CHECK(SameBlend(*made, *test.scene.Blend()));
#if ROCKS_WITH_EDITOR_DATA
    CHECK(made->axes[0].snapToGrid && !made->axes[1].snapToGrid);
    CHECK(made->samples[0].includeInAnalyzeAll && !made->samples[1].includeInAnalyzeAll);
    // 약한 참조라 없는 에셋이어도 열지 않고 적는다. 분석 설정은 BlendScene의 것과 같다.
    CHECK(made->previewMesh.asset == PreviewMeshAsset && made->previewMesh.objectPath.IsEmpty() &&
          made->previewBaseClip.asset == MissingAsset);
    REQUIRE(test.scene.FillEditorFields() && made->analysis.Size() == 2);
    CHECK(SameAnalysis(made->analysis[0], test.scene.Blend()->analysis[0]) &&
          SameAnalysis(made->analysis[1], test.scene.Blend()->analysis[1]));
#endif
}

// 명세의 기본값은 에셋의 기본값과 같다. 표본이 없어도 만들고 경고한다. 본별 프로필도 옮긴다.
TEST(AnimationBlendImport_DefaultsAndProfile) {
    ImportScene test;
    REQUIRE(test.ready);
    const BlendImportAxis axis;
    AnimationBlendImportSpec spec;
    spec.skeleton = SkeletonAsset;
    spec.axes = Span<const BlendImportAxis>(&axis, 1);
    FakeContext context(test.scene, test.output.object, false);
    AnimationBlendDiagnostic issue;
    REQUIRE(ImportAnimationBlend(context, test.output.object, spec, &issue));
    CHECK(issue.issue == AnimationBlendIssue::NoSamples);
    REQUIRE(context.warnings.Size() == 1);
    CHECK(context.warnings[0].code == AssetDiagnosticCode::AnimationBlendNotPlayable &&
          context.warnings[0].detail == 0 && context.failCount == 0);
    const AnimationBlend plain(test.env.allocator);
    const AnimationBlend* made = test.Output();
    REQUIRE(made->axes.Size() == 1);
    CHECK(SameAxis(made->axes[0], AnimationBlendAxis{}) && made->samples.IsEmpty() &&
          made->clips.IsEmpty() && SameSettings(*made, plain));
#if ROCKS_WITH_EDITOR_DATA
    CHECK(made->previewMesh.IsNull() && made->previewBaseClip.IsNull() && made->analysis.IsEmpty());
#endif

    const BlendImportSample sample{SwingAsset};
    spec.samples = Span<const BlendImportSample>(&sample, 1);
    spec.boneProfile = "FastHead";
    spec.boneProfileSpeed = 8.0f;
    spec.replaceSettingsOnReimport = true;
    FakeContext profile(test.scene, test.output.object, true);
    REQUIRE(ImportAnimationBlend(profile, test.output.object, spec, &issue));
    CHECK(profile.warnings.IsEmpty() && issue.issue == AnimationBlendIssue::None);
    made = test.Output();
    CHECK(made->boneProfile == test.scene.N("FastHead") && made->boneProfileSpeed == 8.0f);
}

// 규칙을 어긴 블렌드도 만든다. 첫 위반이 경고와 진단으로 남는다.
TEST(AnimationBlendImport_WarnsAboutIssues) {
    ImportScene test;
    REQUIRE(test.ready);
    SpecData data;
    data.samples[1].position.x = MaxSpeed * 2.0f;
    FakeContext context(test.scene, test.output.object, false);
    AnimationBlendDiagnostic issue;
    REQUIRE(ImportAnimationBlend(context, test.output.object, data.spec, &issue));
    CHECK(issue.issue == AnimationBlendIssue::SamplePosition && issue.index == 1);
    REQUIRE(context.warnings.Size() == 1);
    CHECK(context.warnings[0].code == AssetDiagnosticCode::AnimationBlendNotPlayable &&
          context.warnings[0].detail == 1 && context.failCount == 0);
    CHECK(test.Output()->samples.Size() == 3);

    // 스켈레톤에 없는 프로필이다. issue를 받지 않아도 경고한다.
    data.samples[1].position.x = MaxSpeed;
    data.spec.boneWeightSpeeds = {};
    data.spec.boneProfile = "Missing";
    data.spec.replaceSettingsOnReimport = true;
    FakeContext profile(test.scene, test.output.object, true);
    REQUIRE(ImportAnimationBlend(profile, test.output.object, data.spec));
    CHECK(profile.warnings.Size() == 1);
    CHECK(test.Output()->boneProfile == test.scene.N("Missing"));
}

// 에셋을 만들 수 없는 명세는 실패한다(코드와 detail). 출력은 바뀌지 않는다.
TEST(AnimationBlendImport_Rejects) {
    ImportScene test;
    REQUIRE(test.ready);
    const auto rejects = [&](const AnimationBlendImportSpec& spec, AssetDiagnosticCode code,
                             uint64 detail, ObjectHandle output = {}) noexcept {
        const ObjectHandle target = output.IsNull() ? test.output.object : output;
        FakeContext context(test.scene, target, false);
        const bool failed = !ImportAnimationBlend(context, target, spec);
        return failed && context.failCount == 1 && context.failCode == code &&
               context.failDetail == detail && context.warnings.IsEmpty() &&
               test.Output()->axes.IsEmpty() && test.Output()->skeleton.Handle().IsNull();
    };
    constexpr AssetDiagnosticCode Setting = AssetDiagnosticCode::InvalidSetting;
    constexpr AssetDiagnosticCode Type = AssetDiagnosticCode::TypeMismatch;
    const StringView broken("\xFF\xFE", 2);
    {
        SpecData data;
        CHECK(rejects(data.spec, Type, 0, test.scene.swing.object));
        data.spec.skeleton = AssetId{};
        CHECK(rejects(data.spec, Setting, 0));
        data.spec.skeleton = SwingAsset;
        CHECK(rejects(data.spec, Type, 0));
        data.spec.skeleton = MissingAsset;
        CHECK(rejects(data.spec, AssetDiagnosticCode::MissingDependency, 0));
    }

    {
        SpecData data;
        data.spec.axes = {};
        CHECK(rejects(data.spec, Setting, 0));
        const BlendImportAxis three[3];
        data.spec.axes = three;
        CHECK(rejects(data.spec, Setting, 0));
        // 분석 설정이 축보다 많다.
        data.spec.axes = Span<const BlendImportAxis>(data.axes, 1);
        CHECK(rejects(data.spec, Setting, 0));
    }

    {
        SpecData data;
        data.samples[2].clip = AssetId{};
        CHECK(rejects(data.spec, Setting, 2));
        data.samples[2].clip = SkeletonAsset;
        CHECK(rejects(data.spec, Type, 1 + 2));
        data.samples[2].clip = MissingAsset;
        CHECK(rejects(data.spec, AssetDiagnosticCode::MissingDependency, 0));
    }

    {
        SpecData data;
#if ROCKS_WITH_EDITOR_DATA
        data.analysis[1].spaceSocket = broken;
        CHECK(rejects(data.spec, Setting, 1));
#endif
        data.spec.boneProfile = broken;
        CHECK(rejects(data.spec, Setting, 0));
        data.bones[1].bone = broken;
        CHECK(rejects(data.spec, Setting, 1));
        data.axes[1].name = broken;
        CHECK(rejects(data.spec, Setting, 1));
    }
}

// 재임포트: 클립·표본·축의 범위는 늘 명세 값이다. 재생 설정과 축의 완화는 표시가 있을 때만 바뀐다.
TEST(AnimationBlendImport_Reimport) {
    ImportScene test;
    REQUIRE(test.ready);
    {
        SpecData data;
        FakeContext context(test.scene, test.output.object, false);
        REQUIRE(ImportAnimationBlend(context, test.output.object, data.spec));
    }

    BlendImportAxis axes[2];
    axes[0].name = "Velocity";
    axes[0].max = 300.0f;
    axes[1].max = 90.0f;
    const BlendImportSample samples[] = {{RecoverAsset, Vec2(300.0f, 0.0f)}};
    AnimationBlendImportSpec spec;
    spec.skeleton = SkeletonAsset;
    spec.axes = axes;
    spec.samples = samples;
    // 보존하면 명세의 이름을 만들지도 않는다(틀린 이름이어도 된다).
    spec.boneProfile = StringView("\xFF\xFE", 2);
    FakeContext keeping(test.scene, test.output.object, true);
    AnimationBlendDiagnostic issue;
    REQUIRE(ImportAnimationBlend(keeping, test.output.object, spec, &issue));
    CHECK(keeping.failCount == 0 && keeping.warnings.IsEmpty() &&
          issue.issue == AnimationBlendIssue::None);
    const AnimationBlend* made = test.Output();
    REQUIRE(made->clips.Size() == 1 && made->samples.Size() == 1 && made->axes.Size() == 2);
    CHECK(made->clips[0] == test.scene.recover.object && made->samples[0].clip == 0);
    CHECK(made->axes[0].name == test.scene.N("Velocity") && made->axes[0].max == 300.0f &&
          made->axes[0].gridDivisions == 4 && made->axes[1].name.IsNone() &&
          made->axes[1].min == 0.0f && !made->axes[1].wrapInput);
    CHECK(made->axes[0].smoothing == AnimationBlendSmoothing::Exponential &&
          made->axes[0].smoothingTime == 0.25f && made->axes[0].maxSpeed == 1200.0f &&
          made->axes[1].smoothingTime == 0.5f && made->axes[1].dampingRatio == 0.75f);
    CHECK(SameSettings(*made, *test.scene.Blend()));
#if ROCKS_WITH_EDITOR_DATA
    CHECK(made->previewMesh.asset == PreviewMeshAsset &&
          made->previewBaseClip.asset == MissingAsset && made->analysis.Size() == 2);
#endif

    spec.boneProfile = {};
    spec.replaceSettingsOnReimport = true;
    FakeContext replacing(test.scene, test.output.object, true);
    REQUIRE(ImportAnimationBlend(replacing, test.output.object, spec, &issue));
    CHECK(replacing.warnings.IsEmpty() && issue.issue == AnimationBlendIssue::None);
    made = test.Output();
    const AnimationBlend plain(test.env.allocator);
    CHECK(SameSettings(*made, plain) &&
          made->axes[0].smoothing == AnimationBlendSmoothing::Spring &&
          made->axes[0].smoothingTime == 0.0f && made->axes[1].dampingRatio == 1.0f);
#if ROCKS_WITH_EDITOR_DATA
    CHECK(made->previewMesh.IsNull() && made->previewBaseClip.IsNull() && made->analysis.IsEmpty());
#endif
}

// 축 수가 바뀌는 재임포트: 완화는 명세 값이고, 없어진 축을 가리키는 rateAxis는 None이 된다. 첫 축을
// 가리키면 남는다.
TEST(AnimationBlendImport_ReimportAxisCount) {
    constexpr AnimationBlendRateAxis RateAxes[] = {AnimationBlendRateAxis::First,
                                                   AnimationBlendRateAxis::Second};
    for (const AnimationBlendRateAxis rateAxis : RateAxes) {
        ImportScene test;
        REQUIRE(test.ready);
        SpecData data;
        data.axes[1].wrapInput = false;
        data.spec.rateAxis = rateAxis;
        FakeContext first(test.scene, test.output.object, false);
        REQUIRE(ImportAnimationBlend(first, test.output.object, data.spec));

        BlendImportAxis axis;
        axis.smoothingTime = 0.125f;
        const BlendImportSample sample{SwingAsset};
        AnimationBlendImportSpec spec;
        spec.skeleton = SkeletonAsset;
        spec.axes = Span<const BlendImportAxis>(&axis, 1);
        spec.samples = Span<const BlendImportSample>(&sample, 1);
        FakeContext fewer(test.scene, test.output.object, true);
        AnimationBlendDiagnostic issue;
        REQUIRE(ImportAnimationBlend(fewer, test.output.object, spec, &issue));
        CHECK(fewer.warnings.IsEmpty() && issue.issue == AnimationBlendIssue::None);
        const AnimationBlend* made = test.Output();
        REQUIRE(made->axes.Size() == 1);
        CHECK(made->axes[0].smoothing == AnimationBlendSmoothing::Spring &&
              made->axes[0].smoothingTime == 0.125f && made->axes[0].maxSpeed == 0.0f);
        CHECK(made->rateAxis == (rateAxis == AnimationBlendRateAxis::First
                                     ? AnimationBlendRateAxis::First
                                     : AnimationBlendRateAxis::None));
        CHECK(made->useGrid && made->weightSpeed == 2.0f);
#if ROCKS_WITH_EDITOR_DATA
        // 없어진 축의 분석 설정은 지운다.
        REQUIRE(made->analysis.Size() == 1);
        CHECK(made->analysis[0].function == AnimationBlendAnalysisFunction::Velocity);
#endif
    }
}

// 재임포트한 축이 입력을 감싸게 되면 보존한 rateAxis를 None으로 바꾼다. 격자 설정은 그대로다.
TEST(AnimationBlendImport_ReimportWrappedRateAxis) {
    ImportScene test;
    REQUIRE(test.ready);
    SpecData data;
    FakeContext first(test.scene, test.output.object, false);
    REQUIRE(ImportAnimationBlend(first, test.output.object, data.spec));
    CHECK(test.Output()->rateAxis == AnimationBlendRateAxis::First);

    data.axes[0].wrapInput = true;
    FakeContext again(test.scene, test.output.object, true);
    AnimationBlendDiagnostic issue;
    REQUIRE(ImportAnimationBlend(again, test.output.object, data.spec, &issue));
    CHECK(again.warnings.IsEmpty() && issue.issue == AnimationBlendIssue::None);
    CHECK(test.Output()->rateAxis == AnimationBlendRateAxis::None && test.Output()->useGrid);
}

// 스켈레톤이 빈 출력은 재임포트라도 첫 임포트로 본다(설정이 명세 값이다).
TEST(AnimationBlendImport_ReimportEmptyOutput) {
    ImportScene test;
    REQUIRE(test.ready);
    SpecData data;
    FakeContext context(test.scene, test.output.object, true);
    REQUIRE(ImportAnimationBlend(context, test.output.object, data.spec));
    CHECK(SameBlend(*test.Output(), *test.scene.Blend()));
}

// 할당 실패: 모든 할당 위치에서 OutOfMemory로 실패하고, 다시 부르면 온전한 결과가 된다.
TEST(AnimationBlendImport_AllocationFailures) {
    asset_test::AssetEnv env;
    REQUIRE(env.Ready() && RegisterAnimationTypes(env.modules).IsOk());
    test::NFailAllocator failing(env.allocator);
    auto registry = MakeRegistry(env, failing, &env.names);
    REQUIRE(registry);
    BlendScene scene(env, *registry.Value());
    REQUIRE(scene.ready);
    SceneAsset output;
    REQUIRE(scene.Create<AnimationBlend>(OutputPackageId, output));
    SpecData data;
    data.spec.replaceSettingsOnReimport = true;
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        FakeContext context(scene, output.object, failures != 0);
        failing.FailOnAttempt(attempt);
        auto imported = ImportAnimationBlend(context, output.object, data.spec);
        failing.DisableFailure();
        if (imported) {
            CHECK(context.failCount == 0 && context.warnings.IsEmpty());
            break;
        }

        REQUIRE(imported.Error() == ErrorCode::OutOfMemory && context.failCount == 1 &&
                context.failCode == AssetDiagnosticCode::None);
        ++failures;
    }

    // 축, 클립 목록 둘, 표본, 본별 속도, 참조 배열, 검증의 임시 배열이다.
    CHECK(failures >= 5);
    CHECK(SameBlend(*asset_test::Pointer<AnimationBlend>(*registry.Value(), output.object),
                    *scene.Blend()));
}

} // namespace animation_blend_import_tests_file
