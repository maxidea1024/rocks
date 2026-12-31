#include "ExchangeImportTestSupport.h"
#include "ExchangeMeshTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <UnrealExchange/ExchangeAnimationBlend.h>
#include <UnrealExchange/ExchangeBlendSpaceSettings.h>
#include <UnrealExchange/ExchangeServiceKind.h>
#include <UnrealExchange/UnrealBlendSpaceImporter.h>
#include <stdio.h>

// 교환 Blend Space 변환 시험이다(Docs/Design/UnrealExchange 23.6절): 모든 칸의 대응, 네 클래스,
// 설정 표의 행마다의 경고, 뺀 표본, 본별 속도의 두 방식, 거부, 명령의 새 임포트와 재임포트.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_blend_space_tests_file {

namespace {

constexpr AssetId SkeletonId{Guid{0x92, 1}};
constexpr AssetId WalkId{Guid{0x92, 2}};
constexpr AssetId RunId{Guid{0x92, 3}};
constexpr AssetId MeshId{Guid{0x92, 4}};

// UE 기본값과 다른 값으로 채운 2차원 Blend Space다. 경고가 없는 문서다.
constexpr StringView Document = R"({
"settings": {
  "Skeleton": {"objectPath": "/Game/A/Sk.Sk"},
  "InterpolationParam": [
    {"InterpolationTime": 0.25, "DampingRatio": 0.5, "MaxSpeed": 1200,
      "InterpolationType": "BSIT_ExponentialDecay"},
    {"InterpolationTime": 0.5, "DampingRatio": 0.75, "MaxSpeed": 0,
      "InterpolationType": "BSIT_SpringDamper"},
    {"InterpolationTime": 9, "DampingRatio": 9, "MaxSpeed": 9,
      "InterpolationType": "BSIT_Average"}],
  "TargetWeightInterpolationSpeedPerSec": 2, "bTargetWeightInterpolationEaseInOut": false,
  "bAllowMeshSpaceBlending": true, "bLoop": false, "bAllowMarkerBasedSync": false,
  "bShouldMatchSyncPhases": true, "bUseLegacySamplePointAnimationLengthCalculations": false,
  "PreviewBasePose": null, "NotifyTriggerMode": "AllAnimations", "bInterpolateUsingGrid": true,
  "PreferredTriangulationDirection": "Radial", "MirrorDataTable": null,
  "PerBoneBlendMode": "ManualPerBoneOverride",
  "ManualPerBoneOverrides": [
    {"BoneReference": {"BoneName": "head"}, "InterpolationSpeedPerSec": 4},
    {"BoneReference": {"BoneName": "spine"}, "InterpolationSpeedPerSec": 0}],
  "PerBoneBlendProfile": {"BlendProfile": {"objectPath": "/Game/A/Sk.Sk:Fast"},
    "TargetWeightInterpolationSpeedPerSec": 8},
  "BlendParameters": [
    {"DisplayName": "Speed", "Min": 0, "Max": 600, "GridNum": 6, "bSnapToGrid": true,
      "bWrapInput": false},
    {"DisplayName": "Direction", "Min": -180, "Max": 180, "GridNum": 8, "bSnapToGrid": false,
      "bWrapInput": true},
    {"DisplayName": "None", "Min": 0, "Max": 100, "GridNum": 4, "bSnapToGrid": false,
      "bWrapInput": false}],
  "AxisToScaleAnimation": "BSA_X", "bScaleAnimation": false,
  "MetaData": [], "ParentAsset": null, "AssetMappingTable": null, "PreviewPoseAsset": null,
  "PreviewSkeletalMesh": {"objectPath": "/Game/A/Mesh.Mesh"}, "AssetUserData": [],
  "ThumbnailInfo": null},
"data": {
  "axisCount": 2,
  "samples": [
    {"clip": {"objectPath": "/Game/A/Walk.Walk"}, "position": [0, 0], "rateScale": 1,
      "singleFrameTime": null, "mirror": false, "valid": true},
    {"clip": {"objectPath": "/Game/A/Run.Run"}, "position": [600, -180], "rateScale": 1.5,
      "singleFrameTime": 0.25, "mirror": false, "valid": true, "includeInAnalyzeAll": false},
    {"clip": {"objectPath": "/Game/A/Walk.Walk"}, "position": [600, 180], "rateScale": 1,
      "singleFrameTime": null, "mirror": false, "valid": true, "includeInAnalyzeAll": true}],
  "previewBaseClip": {"objectPath": "/Game/A/Run.Run"},
  "analysis": [
    {"function": "Velocity", "bone": "foot", "space": "Moving", "spaceSocket": "Hips",
      "startFraction": 0.25, "endFraction": 0.5, "axis": "MinusX"},
    {"function": "DeltaOrientation", "socket": "Muzzle", "space": "Fixed", "spaceBone": "spine",
      "startFraction": 0, "endFraction": 1, "angle": "Yaw", "boneForward": "PlusZ",
      "boneRight": "MinusY", "characterForward": "PlusX", "characterUp": "MinusZ",
      "yawFrom": "PointDirection"}]}
})";

// 1차원으로 바꾸는 편집이다.
constexpr JsonEdit OneAxis[] = {{"data.axisCount", "1"},
                                {"data.samples.0.position", "[0]"},
                                {"data.samples.1.position", "[600]"},
                                {"data.samples.2.position", "[300]"},
                                {"data.analysis", R"([{"function": "Position"}])"}};

// Document를 편집해 변환한 결과다. references는 옵션이 준 대상이다.
struct Attempt {
    Attempt(Allocator& allocator, MeshEnv& env, Span<const JsonEdit> edits,
            ExchangeClass type = ExchangeClass::BlendSpace) noexcept
        : source(allocator), document(allocator), asset(allocator), references(allocator),
          blend(allocator) {
        StringBuilder<> text(allocator);
        ready = env.registered && source.Parse(Document).Succeeded() &&
                ToText(source.Root(), edits, allocator, text) &&
                document.Parse(text.View()).Succeeded() && Add("/Game/A/Sk.Sk", SkeletonId) &&
                Add("/Game/A/Walk.Walk", WalkId) && Add("/Game/A/Run.Run", RunId) &&
                Add("/Game/A/Mesh.Mesh", MeshId);
        if (!ready) {
            return;
        }

        asset.exchangeClass = type;
        asset.state = ExchangeAssetState::Ready;
        asset.settings = document.Root().Find("settings");
        asset.data = document.Root().Find("data");
        input = {&asset, &references, &env.objects, env.access};
        auto built = blend.Build(input, failure);
        error = built ? ErrorCode::None : built.Error();
    }

    bool Add(StringView path, AssetId id) noexcept {
        String key(references.GetAllocator());
        return key.TryAssign(path) && static_cast<bool>(references.Insert(Move(key), id));
    }

    bool Built() const noexcept {
        return ready && error == ErrorCode::None;
    }

    bool Failed(AssetDiagnosticCode code, ErrorCode expected, uint64 detail) const noexcept {
        return ready && error == expected && failure.code == code && failure.detail == detail;
    }

    // 경고가 그 행의 것 count개뿐인지 본다.
    bool OnlyWarns(uint64 row, usize count) const noexcept {
        bool same = blend.Warnings().Size() == count;
        for (const ExchangeSettingWarning& warning : blend.Warnings()) {
            same = same && warning.code == AssetDiagnosticCode::UnsupportedSetting &&
                   warning.detail == row;
        }

        return same;
    }

    JsonDocument source;
    JsonDocument document;
    ExchangeAsset asset;
    OrderedMap<String, AssetId> references;
    ExchangeAnimationBlendInput input;
    ExchangeAnimationBlend blend;
    ExchangeMeshFailure failure;
    ErrorCode error = ErrorCode::InvalidArgument;
    bool ready = false;
};

uint64 RowOf(StringView key) noexcept {
    const Span<const ExchangeSettingRow> rows = ExchangeBlendSpaceSettingRows();
    for (usize index = 0; index < rows.Size(); ++index) {
        if (rows[index].ueKey == key) {
            return index;
        }
    }

    return ExchangeUnknownSettingDetail;
}

// 명령 시험의 경로다. 클립과 스켈레톤은 golden 묶음의 것을 먼저 임포트해 둔다(길이 1초).
constexpr StringView ClipPath =
    "/Game/RxGolden/SK_Column/SkeletalMeshes/SK_Column_Anim.SK_Column_Anim";
constexpr StringView SkeletonPath =
    "/Game/RxGolden/SK_Column/SkeletalMeshes/SK_Column_Skeleton.SK_Column_Skeleton";
constexpr StringView MiniBundle = "BlendSpace.rxbundle";
constexpr StringView MoveAsset = "/Game/Unreal/Game/A/Move";

// Blend Space 하나의 묶음을 scene 아래에 쓰고 그 절대 경로를 path에 둔다. 두 번째 표본의 클립은
// secondClip이다. 클립은 의존 순서 때문에 /Game/A와 ClipPath 사이 이름만 쓴다.
bool WriteBlendSpace(Scene& scene, StringView secondClip, StringBuilderBase& path) noexcept {
    StringBuilder<4096> asset(scene.allocator);
    const bool missing = secondClip != ClipPath;
    bool written = static_cast<bool>(asset.TryAppend(
        "{\"objectPath\": \"/Game/A/Move.Move\", \"class\": \"BlendSpace1D\", \"ueClass\": "
        "\"/Script/Engine.BlendSpace1D\", \"dependencies\": ["));
    written =
        written && (!missing || asset.TryAppendFormat("{{\"objectPath\": \"{}\", \"class\": "
                                                      "\"AnimSequence\", \"kind\": \"hard\"}}, ",
                                                      secondClip));
    written =
        written &&
        asset.TryAppendFormat(
            "{{\"objectPath\": \"{}\", \"class\": \"AnimSequence\", \"kind\": \"hard\"}}, "
            "{{\"objectPath\": \"{}\", \"class\": \"Skeleton\", \"kind\": \"hard\"}}], "
            "\"diagnostics\": [], \"settings\": {{\"Skeleton\": {{\"objectPath\": \"{}\"}}, "
            "\"TargetWeightInterpolationSpeedPerSec\": 2, \"bScaleAnimation\": true}}, ",
            ClipPath, SkeletonPath, SkeletonPath) &&
        asset.TryAppendFormat(
            "\"data\": {{\"axisCount\": 1, \"samples\": [{{\"clip\": {{\"objectPath\": \"{}\"}}, "
            "\"position\": [0], \"rateScale\": 1, \"singleFrameTime\": null, \"mirror\": false, "
            "\"valid\": true}}, {{\"clip\": {{\"objectPath\": \"{}\"}}, \"position\": [100], "
            "\"rateScale\": 2, \"singleFrameTime\": 0.5, \"mirror\": false, \"valid\": "
            "true}}]}}}}\n",
            ClipPath, secondClip);
    StringBuilder<256> file(scene.allocator);
    StringBuilder<256> manifest(scene.allocator);
    return written && file.TryAppendFormat("{}/assets/Game/A/Move.json", MiniBundle) &&
           scene.WriteText(file.View(), asset.View()) &&
           manifest.TryAppendFormat("{}/bundle.json", MiniBundle) &&
           scene.WriteText(
               manifest.View(),
               "{\"formatVersion\": 2, \"exporter\": {\"plugin\": \"RocksExport\", "
               "\"pluginVersion\": \"1.0.0\", \"engineVersion\": \"5.8.4\", \"engineCommit\": "
               "\"0\"}, \"projectSettings\": {\"substrate\": false, \"retainJpegFormat\": true}, "
               "\"assets\": [{\"objectPath\": \"/Game/A/Move.Move\", \"class\": "
               "\"BlendSpace1D\", \"file\": \"assets/Game/A/Move.json\"}], \"redirects\": []}\n") &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), MiniBundle);
}

// 명령이 0을 돌려주고 출력에 expected가 있는지 본다. 아니면 출력을 남긴다.
bool Ran(const Tool& tool, int32 code, StringView expected) noexcept {
    if (code == 0 && tool.Out(expected)) {
        return true;
    }

    tool.Print("Blend Space import");
    return false;
}

} // namespace

// 문서의 모든 칸이 명세로 옮겨진다.
TEST(UnrealExchangeBlendSpace_Converts) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        Attempt attempt(allocator, env, {});
        REQUIRE(attempt.Built());
        CHECK(attempt.blend.Warnings().IsEmpty());
        const AnimationBlendImportSpec& spec = attempt.blend.Spec();
        CHECK(spec.skeleton == SkeletonId && spec.replaceSettingsOnReimport);
        REQUIRE(spec.axes.Size() == 2);
        const BlendImportAxis& speed = spec.axes[0];
        const BlendImportAxis& direction = spec.axes[1];
        CHECK(speed.name == "Speed" && speed.min == 0.0f && speed.max == 600.0f &&
              speed.gridDivisions == 6 && speed.snapToGrid && !speed.wrapInput);
        CHECK(speed.smoothing == AnimationBlendSmoothing::Exponential &&
              speed.smoothingTime == 0.25f && speed.dampingRatio == 0.5f &&
              speed.maxSpeed == 1200.0f);
        CHECK(direction.name == "Direction" && direction.min == -180.0f &&
              direction.max == 180.0f && direction.gridDivisions == 8 && !direction.snapToGrid &&
              direction.wrapInput);
        CHECK(direction.smoothing == AnimationBlendSmoothing::Spring &&
              direction.smoothingTime == 0.5f && direction.dampingRatio == 0.75f &&
              direction.maxSpeed == 0.0f);
        REQUIRE(spec.samples.Size() == 3);
        CHECK(spec.samples[0].clip == WalkId && !spec.samples[0].singleFrameTime.HasValue() &&
              spec.samples[0].rateScale == 1.0f);
        CHECK(spec.samples[1].clip == RunId && spec.samples[1].position.x == 600.0f &&
              spec.samples[1].position.y == -180.0f && spec.samples[1].rateScale == 1.5f &&
              spec.samples[1].singleFrameTime.ValueOr(-1.0f) == 0.25f);
        CHECK(spec.samples[2].clip == WalkId && spec.samples[2].position.y == 180.0f);
        REQUIRE(spec.boneWeightSpeeds.Size() == 2);
        CHECK(spec.boneWeightSpeeds[0].bone == "head" && spec.boneWeightSpeeds[0].speed == 4.0f &&
              spec.boneWeightSpeeds[1].bone == "spine" && spec.boneWeightSpeeds[1].speed == 0.0f);
        // 고르지 않은 방식의 프로필은 버린다.
        CHECK(spec.boneProfile.IsEmpty() && spec.boneProfileSpeed == 0.0f);
        CHECK(spec.useGrid && spec.diagonal == AnimationBlendDiagonal::Radial &&
              spec.rateAxis == AnimationBlendRateAxis::First && spec.weightSpeed == 2.0f &&
              !spec.weightEaseInOut && spec.meshSpaceBoneBlend && !spec.loop && !spec.markerSync &&
              spec.matchMarkerPhases && spec.eventMode == AnimationBlendEventMode::AllSamples);

        // 한 객체는 한 번만 변환한다. Blend Space가 아닌 에셋은 받지 않는다.
        ExchangeMeshFailure failure;
        CHECK(attempt.blend.Build(attempt.input, failure).Error() == ErrorCode::InvalidArgument);
        attempt.asset.exchangeClass = ExchangeClass::AnimSequence;
        ExchangeAnimationBlend wrong(allocator);
        CHECK(wrong.Build(attempt.input, failure).Error() == ErrorCode::InvalidArgument &&
              failure.code == AssetDiagnosticCode::InvalidSource);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 편집기 전용 값: 미리 보기 에셋, 분석 설정, 분석에 드는지. 없는 키는 기본값이다.
TEST(UnrealExchangeBlendSpace_EditorValues) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        Attempt attempt(allocator, env, {});
        REQUIRE(attempt.Built());
        const AnimationBlendImportSpec& spec = attempt.blend.Spec();
        CHECK(spec.previewMesh == MeshId && spec.previewBaseClip == RunId);
        CHECK(spec.samples[0].includeInAnalyzeAll && !spec.samples[1].includeInAnalyzeAll &&
              spec.samples[2].includeInAnalyzeAll);
        REQUIRE(spec.analysis.Size() == 2);
        const BlendImportAnalysis& speed = spec.analysis[0];
        CHECK(speed.function == AnimationBlendAnalysisFunction::Velocity &&
              speed.axis == AnimationBlendAnalysisAxis::MinusX && speed.bone == "foot" &&
              speed.socket.IsEmpty() && speed.space == AnimationBlendAnalysisSpace::Moving &&
              speed.spaceBone.IsEmpty() && speed.spaceSocket == "Hips" &&
              speed.startFraction == 0.25f && speed.endFraction == 0.5f);
        const BlendImportAnalysis& turn = spec.analysis[1];
        CHECK(turn.function == AnimationBlendAnalysisFunction::DeltaOrientation &&
              turn.angle == AnimationBlendAnalysisAngle::Yaw && turn.bone.IsEmpty() &&
              turn.socket == "Muzzle" && turn.space == AnimationBlendAnalysisSpace::Fixed &&
              turn.spaceBone == "spine");
        CHECK(turn.boneForward == AnimationBlendAnalysisAxis::PlusZ &&
              turn.boneRight == AnimationBlendAnalysisAxis::MinusY &&
              turn.characterForward == AnimationBlendAnalysisAxis::PlusX &&
              turn.characterUp == AnimationBlendAnalysisAxis::MinusZ &&
              turn.yawFrom == AnimationBlendAnalysisYaw::PointDirection);

        const struct {
            StringView value;
            AnimationBlendAnalysisFunction function;
        } functions[] = {{R"("Position")", AnimationBlendAnalysisFunction::Position},
                         {R"("DeltaPosition")", AnimationBlendAnalysisFunction::DeltaPosition},
                         {R"("AngularVelocity")", AnimationBlendAnalysisFunction::AngularVelocity},
                         {R"("Orientation")", AnimationBlendAnalysisFunction::Orientation},
                         {R"("OrientationRate")", AnimationBlendAnalysisFunction::OrientationRate}};
        for (const auto& item : functions) {
            const JsonEdit edit{"data.analysis.0.function", item.value};
            Attempt changed(allocator, env, Span<const JsonEdit>(&edit, 1));
            CHECK(changed.Built() && changed.blend.Warnings().IsEmpty() &&
                  changed.blend.Spec().analysis[0].function == item.function);
        }

        // 플러그인의 함수는 재지 않게 하고 알린다. 다른 축은 그대로다.
        const JsonEdit foreign{"data.analysis.0", R"({"function": "LocomotionVelocity"})"};
        Attempt plugin(allocator, env, Span<const JsonEdit>(&foreign, 1));
        REQUIRE(plugin.Built() && plugin.OnlyWarns(RowOf("AnalysisProperties"), 1));
        CHECK(plugin.blend.Warnings()[0].key == "LocomotionVelocity" &&
              plugin.blend.Spec().analysis.Size() == 2 &&
              plugin.blend.Spec().analysis[0].function == AnimationBlendAnalysisFunction::None &&
              plugin.blend.Spec().analysis[1].function ==
                  AnimationBlendAnalysisFunction::DeltaOrientation);

        // 재는 축이 없거나 이 값이 생기기 전의 묶음이면 비어 있다.
        const JsonEdit unmeasured{"data.analysis", "[null, null]"};
        Attempt none(allocator, env, Span<const JsonEdit>(&unmeasured, 1));
        CHECK(none.Built() && none.blend.Warnings().IsEmpty() &&
              none.blend.Spec().analysis.IsEmpty());
        const JsonEdit old[] = {{"data.analysis", ""},
                                {"data.previewBaseClip", ""},
                                {"settings.PreviewSkeletalMesh", ""},
                                {"data.samples.1.includeInAnalyzeAll", ""}};
        Attempt before(allocator, env, old);
        CHECK(before.Built() && before.blend.Warnings().IsEmpty() &&
              before.blend.Spec().analysis.IsEmpty() && before.blend.Spec().previewMesh.IsNull() &&
              before.blend.Spec().previewBaseClip.IsNull() &&
              before.blend.Spec().samples[1].includeInAnalyzeAll);

        // 없는 미리 보기 에셋은 비우고 알린다.
        const struct {
            JsonEdit edit;
            StringView row;
        } missing[] = {{{"settings.PreviewSkeletalMesh", R"({"objectPath": "/Game/A/Gone.Gone"})"},
                        "PreviewSkeletalMesh"},
                       {{"data.previewBaseClip", R"({"objectPath": "/Game/A/Gone.Gone"})"},
                        "PreviewBasePose"}};
        for (const auto& item : missing) {
            Attempt gone(allocator, env, Span<const JsonEdit>(&item.edit, 1));
            REQUIRE(gone.Built() && gone.blend.Warnings().Size() == 1);
            const ExchangeSettingWarning& warning = gone.blend.Warnings()[0];
            CHECK(warning.code == AssetDiagnosticCode::MissingUnrealDependency &&
                  warning.detail == RowOf(item.row) && warning.key == "/Game/A/Gone.Gone");
            const AnimationBlendImportSpec& left = gone.blend.Spec();
            CHECK(left.previewMesh.IsNull() != left.previewBaseClip.IsNull());
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 네 클래스: 축 수는 클래스가 정한다. 재생 속도를 맞추는 축은 1차원과 2차원이 다른 프로퍼티를 쓴다.
TEST(UnrealExchangeBlendSpace_Classes) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        const struct {
            ExchangeClass type;
            usize axes;
        } cases[] = {{ExchangeClass::BlendSpace, 2},
                     {ExchangeClass::BlendSpace1D, 1},
                     {ExchangeClass::AimOffsetBlendSpace, 2},
                     {ExchangeClass::AimOffsetBlendSpace1D, 1}};
        for (const auto& item : cases) {
            CHECK(IsExchangeBlendSpace(item.type));
            CHECK(ExchangeServiceImporterName(item.type) == UnrealBlendSpaceImporterName);
            const Span<const JsonEdit> edits =
                item.axes == 1 ? Span<const JsonEdit>(OneAxis) : Span<const JsonEdit>();
            Attempt attempt(allocator, env, edits, item.type);
            REQUIRE(attempt.Built());
            CHECK(attempt.blend.Spec().axes.Size() == item.axes &&
                  attempt.blend.Warnings().IsEmpty());
            // 문서의 bScaleAnimation은 거짓, AxisToScaleAnimation은 첫 축이다.
            CHECK(attempt.blend.Spec().rateAxis ==
                  (item.axes == 1 ? AnimationBlendRateAxis::None : AnimationBlendRateAxis::First));

            // 클래스와 맞지 않는 축 수는 깨진 묶음이다.
            const Span<const JsonEdit> wrongEdits =
                item.axes == 1 ? Span<const JsonEdit>() : Span<const JsonEdit>(OneAxis);
            Attempt wrong(allocator, env, wrongEdits, item.type);
            CHECK(wrong.Failed(AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData, 0));
        }

        CHECK(!IsExchangeBlendSpace(ExchangeClass::AnimMontage) &&
              !IsExchangeBlendSpace(ExchangeClass::Unsupported));

        const JsonEdit scaled[] = {OneAxis[0], OneAxis[1], OneAxis[2],
                                   OneAxis[3], OneAxis[4], {"settings.bScaleAnimation", "true"}};
        Attempt single(allocator, env, scaled, ExchangeClass::BlendSpace1D);
        REQUIRE(single.Built());
        CHECK(single.blend.Spec().rateAxis == AnimationBlendRateAxis::First &&
              single.blend.Spec().samples[2].position.x == 300.0f &&
              single.blend.Spec().samples[2].position.y == 0.0f &&
              single.blend.Warnings().IsEmpty());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 이름이 바뀌는 열거 값이 모두 옮겨진다. 없는 설정은 기본값이다.
TEST(UnrealExchangeBlendSpace_Values) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        const struct {
            StringView value;
            AnimationBlendSmoothing smoothing;
        } smoothings[] = {{R"("BSIT_Average")", AnimationBlendSmoothing::Average},
                          {R"("BSIT_Linear")", AnimationBlendSmoothing::Linear},
                          {R"("BSIT_Cubic")", AnimationBlendSmoothing::Cubic},
                          {R"("BSIT_EaseInOut")", AnimationBlendSmoothing::EaseInOut},
                          {R"("BSIT_ExponentialDecay")", AnimationBlendSmoothing::Exponential},
                          {R"("BSIT_SpringDamper")", AnimationBlendSmoothing::Spring}};
        for (const auto& item : smoothings) {
            const JsonEdit edit{"settings.InterpolationParam.0.InterpolationType", item.value};
            Attempt attempt(allocator, env, Span<const JsonEdit>(&edit, 1));
            CHECK(attempt.Built() && attempt.blend.Warnings().IsEmpty() &&
                  attempt.blend.Spec().axes[0].smoothing == item.smoothing);
        }

        const struct {
            StringView value;
            AnimationBlendEventMode mode;
        } modes[] = {{R"("AllAnimations")", AnimationBlendEventMode::AllSamples},
                     {R"("HighestWeightedAnimation")", AnimationBlendEventMode::HighestWeight},
                     {R"("None")", AnimationBlendEventMode::None}};
        for (const auto& item : modes) {
            const JsonEdit edit{"settings.NotifyTriggerMode", item.value};
            Attempt attempt(allocator, env, Span<const JsonEdit>(&edit, 1));
            CHECK(attempt.Built() && attempt.blend.Spec().eventMode == item.mode);
        }

        const struct {
            StringView value;
            AnimationBlendDiagonal diagonal;
        } diagonals[] = {{R"("None")", AnimationBlendDiagonal::None},
                         {R"("Tangential")", AnimationBlendDiagonal::Tangential},
                         {R"("Radial")", AnimationBlendDiagonal::Radial}};
        for (const auto& item : diagonals) {
            const JsonEdit edit{"settings.PreferredTriangulationDirection", item.value};
            Attempt attempt(allocator, env, Span<const JsonEdit>(&edit, 1));
            CHECK(attempt.Built() && attempt.blend.Spec().diagonal == item.diagonal);
        }

        // 둘째 축이 감싸지 않으면 재생 속도를 맞출 수 있다.
        const JsonEdit second[] = {{"settings.AxisToScaleAnimation", R"("BSA_Y")"},
                                   {"settings.BlendParameters.1.bWrapInput", "false"}};
        Attempt scaled(allocator, env, second);
        CHECK(scaled.Built() && scaled.blend.Warnings().IsEmpty() &&
              scaled.blend.Spec().rateAxis == AnimationBlendRateAxis::Second);
        const JsonEdit off{"settings.AxisToScaleAnimation", R"("BSA_None")"};
        Attempt unscaled(allocator, env, Span<const JsonEdit>(&off, 1));
        CHECK(unscaled.Built() && unscaled.blend.Spec().rateAxis == AnimationBlendRateAxis::None);

        const JsonEdit unnamed{"settings.BlendParameters.0.DisplayName", R"("None")"};
        Attempt nameless(allocator, env, Span<const JsonEdit>(&unnamed, 1));
        CHECK(nameless.Built() && nameless.blend.Spec().axes[0].name.IsEmpty());

        const JsonEdit bare{"settings", R"({"Skeleton": {"objectPath": "/Game/A/Sk.Sk"}})"};
        Attempt defaults(allocator, env, Span<const JsonEdit>(&bare, 1));
        REQUIRE(defaults.Built());
        const AnimationBlendImportSpec& spec = defaults.blend.Spec();
        const AnimationBlendImportSpec plain;
        CHECK(defaults.blend.Warnings().IsEmpty() && spec.axes[1].max == 100.0f &&
              spec.axes[1].gridDivisions == 4 && spec.useGrid == plain.useGrid &&
              spec.diagonal == plain.diagonal && spec.weightSpeed == plain.weightSpeed &&
              spec.weightEaseInOut == plain.weightEaseInOut && spec.loop == plain.loop &&
              spec.markerSync == plain.markerSync && spec.eventMode == plain.eventMode);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// Rocks에 없는 설정은 그 행의 경고가 된다.
TEST(UnrealExchangeBlendSpace_Warnings) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        const struct {
            JsonEdit edit;
            StringView row;
        } cases[] = {
            {{"settings.bUseLegacySamplePointAnimationLengthCalculations", "true"},
             "bUseLegacySamplePointAnimationLengthCalculations"},
            {{"settings.MetaData", "[{}]"}, "MetaData"},
            {{"settings.ParentAsset", R"({"objectPath": "/Game/A/P.P"})"}, "ParentAsset"},
            {{"settings.AssetMappingTable", R"({"objectPath": "/Game/A/T.T"})"},
             "AssetMappingTable"},
            {{"settings.BlendParameters.0.GridNum", "0"}, "BlendParameters"},
            {{"settings.AxisToScaleAnimation", R"("BSA_Y")"}, "AxisToScaleAnimation"},
            {{"settings.ManualPerBoneOverrides.1.BoneReference.BoneName", R"("None")"},
             "ManualPerBoneOverrides"},
            {{"settings.ManualPerBoneOverrides.1.BoneReference.BoneName", R"("HEAD")"},
             "ManualPerBoneOverrides"},
        };
        for (const auto& item : cases) {
            Attempt attempt(allocator, env, Span<const JsonEdit>(&item.edit, 1));
            REQUIRE(attempt.Built());
            CHECK(RowOf(item.row) != ExchangeUnknownSettingDetail &&
                  attempt.OnlyWarns(RowOf(item.row), 1));
        }

        const JsonEdit grid{"settings.BlendParameters.0.GridNum", "0"};
        Attempt fixed(allocator, env, Span<const JsonEdit>(&grid, 1));
        CHECK(fixed.Built() && fixed.blend.Spec().axes[0].gridDivisions == 1);
        const JsonEdit wrapped{"settings.AxisToScaleAnimation", R"("BSA_Y")"};
        Attempt unscaled(allocator, env, Span<const JsonEdit>(&wrapped, 1));
        CHECK(unscaled.Built() && unscaled.blend.Spec().rateAxis == AnimationBlendRateAxis::None);
        // 겹친 본은 앞의 것이 남는다.
        const JsonEdit twice{"settings.ManualPerBoneOverrides.1.BoneReference.BoneName",
                             R"("Head")"};
        Attempt first(allocator, env, Span<const JsonEdit>(&twice, 1));
        REQUIRE(first.Built());
        CHECK(first.blend.Spec().boneWeightSpeeds.Size() == 1 &&
              first.blend.Spec().boneWeightSpeeds[0].speed == 4.0f);
        // 0보다 작은 본별 속도는 UE처럼 곧바로 바꾸는 0이고, 뜻이 같으므로 알리지 않는다.
        const JsonEdit below{"settings.ManualPerBoneOverrides.0.InterpolationSpeedPerSec", "-1"};
        Attempt instant(allocator, env, Span<const JsonEdit>(&below, 1));
        REQUIRE(instant.Built());
        CHECK(instant.blend.Spec().boneWeightSpeeds[0].speed == 0.0f &&
              instant.blend.Warnings().Size() == 0);
        const JsonEdit unknown{"settings.NewSetting", "1"};
        Attempt added(allocator, env, Span<const JsonEdit>(&unknown, 1));
        CHECK(added.Built() && added.OnlyWarns(ExchangeUnknownSettingDetail, 1));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 표본: UE가 재생하지 않는 것은 빼고 하나씩 알린다. 반전은 표가 있을 때만 알린다.
TEST(UnrealExchangeBlendSpace_Samples) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        // 유효하지 않은 표본의 클립은 묶음에 없어도 된다.
        const JsonEdit invalid[] = {
            {"data.samples.0.valid", "false"},
            {"data.samples.0.clip", R"({"objectPath": "/Game/A/Gone.Gone"})"},
            {"data.samples.2.valid", "false"},
            {"data.samples.2.clip", "null"}};
        Attempt dropped(allocator, env, invalid);
        REQUIRE(dropped.Built());
        REQUIRE(dropped.blend.Spec().samples.Size() == 1);
        CHECK(dropped.blend.Spec().samples[0].clip == RunId &&
              dropped.OnlyWarns(RowOf("SampleData"), 2));
        CHECK(dropped.blend.Warnings()[0].key == "/Game/A/Gone.Gone" &&
              dropped.blend.Warnings()[1].key == "SampleData");

        const JsonEdit none{"data.samples", "[]"};
        Attempt empty(allocator, env, Span<const JsonEdit>(&none, 1));
        CHECK(empty.Built() && empty.blend.Spec().samples.IsEmpty() &&
              empty.blend.Warnings().IsEmpty());

        const JsonEdit mirrors[] = {
            {"data.samples.0.mirror", "true"},
            {"data.samples.1.mirror", "true"},
            {"settings.MirrorDataTable", R"({"objectPath": "/Game/A/M.M"})"}};
        Attempt mirrored(allocator, env, mirrors);
        CHECK(mirrored.Built() && mirrored.blend.Spec().samples.Size() == 3 &&
              mirrored.OnlyWarns(RowOf("MirrorDataTable"), 1));
        Attempt noTable(allocator, env, Span<const JsonEdit>(mirrors, 2));
        CHECK(noTable.Built() && noTable.blend.Warnings().IsEmpty());
        Attempt noSample(allocator, env, Span<const JsonEdit>(&mirrors[2], 1));
        CHECK(noSample.Built() && noSample.blend.Warnings().IsEmpty());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 본별 프로필: 고른 방식의 값만 쓴다. 다른 스켈레톤의 프로필은 비우고 알린다.
TEST(UnrealExchangeBlendSpace_BoneProfile) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        const JsonEdit mode{"settings.PerBoneBlendMode", R"("BlendProfile")"};
        Attempt own(allocator, env, Span<const JsonEdit>(&mode, 1));
        REQUIRE(own.Built());
        CHECK(own.blend.Warnings().IsEmpty() && own.blend.Spec().boneProfile == "Fast" &&
              own.blend.Spec().boneProfileSpeed == 8.0f &&
              own.blend.Spec().boneWeightSpeeds.IsEmpty());

        const JsonEdit foreign[] = {mode,
                                    {"settings.PerBoneBlendProfile.BlendProfile",
                                     R"({"objectPath": "/Game/A/Other.Other:Fast"})"}};
        Attempt other(allocator, env, foreign);
        CHECK(other.Built() && other.OnlyWarns(RowOf("PerBoneBlendProfile"), 1) &&
              other.blend.Spec().boneProfile.IsEmpty() &&
              other.blend.Spec().boneProfileSpeed == 0.0f);

        const JsonEdit absent[] = {mode, {"settings.PerBoneBlendProfile.BlendProfile", "null"}};
        Attempt none(allocator, env, absent);
        CHECK(none.Built() && none.blend.Warnings().IsEmpty() &&
              none.blend.Spec().boneProfile.IsEmpty() &&
              none.blend.Spec().boneProfileSpeed == 0.0f);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 거부: 옮길 수 없는 표본과 형식 위반(코드, 오류, detail).
TEST(UnrealExchangeBlendSpace_Rejects) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        constexpr AssetDiagnosticCode Bundle = AssetDiagnosticCode::CorruptBundle;
        constexpr AssetDiagnosticCode Source = AssetDiagnosticCode::InvalidSource;
        constexpr ErrorCode Corrupt = ErrorCode::CorruptData;
        const struct {
            JsonEdit edit;
            AssetDiagnosticCode code;
            ErrorCode error;
            uint64 detail;
        } cases[] = {
            {{"data.axisCount", "3"}, Bundle, Corrupt, 0},
            {{"data.axisCount", ""}, Bundle, Corrupt, 0},
            {{"data.samples", "{}"}, Bundle, Corrupt, 0},
            {{"data.samples.1.clip", R"({"objectPath": "/Game/A/Gone.Gone"})"},
             AssetDiagnosticCode::MissingDependency,
             ErrorCode::NotFound,
             1},
            {{"data.samples.1.clip", R"("/Game/A/Run.Run")"}, Bundle, Corrupt, 1},
            {{"data.samples.1.position", "[600]"}, Bundle, Corrupt, 1},
            {{"data.samples.1.position", R"([600, "x"])"}, Bundle, Corrupt, 1},
            {{"data.samples.1.position", ""}, Bundle, Corrupt, 1},
            {{"data.samples.1.rateScale", ""}, Bundle, Corrupt, 1},
            {{"data.samples.1.rateScale", R"("fast")"}, Bundle, Corrupt, 1},
            {{"data.samples.1.singleFrameTime", ""}, Bundle, Corrupt, 1},
            {{"data.samples.1.singleFrameTime", "true"}, Bundle, Corrupt, 1},
            {{"data.samples.1.mirror", ""}, Bundle, Corrupt, 1},
            {{"data.samples.1.valid", "1"}, Bundle, Corrupt, 1},
            {{"settings.BlendParameters", "[]"}, Bundle, Corrupt, RowOf("BlendParameters")},
            {{"settings.BlendParameters.1.Min", R"("x")"},
             Bundle,
             Corrupt,
             RowOf("BlendParameters")},
            {{"settings.InterpolationParam", "[]"}, Bundle, Corrupt, RowOf("InterpolationParam")},
            {{"settings.InterpolationParam.0.MaxSpeed", "true"},
             Bundle,
             Corrupt,
             RowOf("InterpolationParam")},
            {{"settings.InterpolationParam.0.InterpolationType", R"("BSIT_Other")"},
             Source,
             Corrupt,
             0},
            {{"settings.AxisToScaleAnimation", R"("BSA_Z")"}, Source, Corrupt, 0},
            {{"settings.NotifyTriggerMode", "1"}, Source, Corrupt, 0},
            {{"settings.PerBoneBlendMode", R"("Other")"},
             Bundle,
             Corrupt,
             RowOf("PerBoneBlendMode")},
            {{"settings.ManualPerBoneOverrides.0.InterpolationSpeedPerSec", R"("x")"},
             Bundle,
             Corrupt,
             RowOf("ManualPerBoneOverrides")},
            {{"settings.TargetWeightInterpolationSpeedPerSec", "true"},
             Bundle,
             Corrupt,
             RowOf("TargetWeightInterpolationSpeedPerSec")},
            {{"settings.bLoop", "1"}, Bundle, Corrupt, RowOf("bLoop")},
            {{"settings.PreviewSkeletalMesh", R"("/Game/A/Mesh.Mesh")"},
             Bundle,
             Corrupt,
             RowOf("PreviewSkeletalMesh")},
            {{"data.previewBaseClip", "1"}, Bundle, Corrupt, RowOf("PreviewBasePose")},
            {{"data.samples.1.includeInAnalyzeAll", "1"}, Bundle, Corrupt, 1},
            {{"data.analysis", "[null]"}, Bundle, Corrupt, RowOf("AnalysisProperties")},
            {{"data.analysis.0", "1"}, Bundle, Corrupt, RowOf("AnalysisProperties")},
            {{"data.analysis.0.function", ""}, Bundle, Corrupt, RowOf("AnalysisProperties")},
            {{"data.analysis.0.bone", "1"}, Bundle, Corrupt, RowOf("AnalysisProperties")},
            {{"data.analysis.0.axis", R"("PlusW")"}, Bundle, Corrupt, RowOf("AnalysisProperties")},
            {{"data.analysis.1.endFraction", R"("x")"},
             Bundle,
             Corrupt,
             RowOf("AnalysisProperties")},
            {{"settings.bInterpolateUsingGrid", "1"},
             Bundle,
             Corrupt,
             RowOf("bInterpolateUsingGrid")},
        };
        for (const auto& item : cases) {
            Attempt attempt(allocator, env, Span<const JsonEdit>(&item.edit, 1));
            const bool failed = attempt.Failed(item.code, item.error, item.detail);
            CHECK(failed);
            if (!failed) {
                printf("    Blend Space %.*s: error %d code %s detail %llu\n",
                       static_cast<int>(item.edit.path.ByteCount()), item.edit.path.Data(),
                       static_cast<int>(attempt.error), AssetDiagnosticName(attempt.failure.code),
                       static_cast<unsigned long long>(attempt.failure.detail));
            }
        }

        const JsonEdit broken[] = {{"settings.PerBoneBlendMode", R"("BlendProfile")"},
                                   {"settings.PerBoneBlendProfile.BlendProfile", R"("Fast")"}};
        Attempt profile(allocator, env, broken);
        CHECK(profile.Failed(Bundle, Corrupt, RowOf("PerBoneBlendProfile")));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// asset-import-unreal: 새로 만들고, 고친 값은 재임포트가 되돌린다. 묶음에 없는 클립을 쓰면
// 실패한다.
TEST(UnrealExchangeBlendSpace_ImportCommand) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "ab7c-command");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<256> only(allocator);
        REQUIRE(only.TryAppendFormat("--only={}", ClipPath));
        const StringView clip[] = {scene.bundle.View(), only.View(), scene.project.View()};
        REQUIRE(Ran(tool, tool.Unreal(clip), "2 created, 0 reimported, 0 failed"));

        StringBuilder<512> bundle(allocator);
        REQUIRE(WriteBlendSpace(scene, ClipPath, bundle));
        const StringView run[] = {bundle.View(), scene.project.View()};
        CHECK(Ran(tool, tool.Unreal(run),
                  "asset-import-unreal: 1 created, 0 reimported, 0 failed, 0 skipped"));
        CHECK(!tool.Error("warning"));
        const StringView info[] = {MoveAsset, scene.project.View()};
        CHECK(Ran(tool, tool.Info(info), "SK_Column_Anim"));
        CHECK(tool.Out("SK_Column_Skeleton") && tool.Out("weightSpeed=2") &&
              tool.Out("rateAxis=First"));
        const StringView importInfo[] = {MoveAsset, "--import", scene.project.View()};
        CHECK(Ran(tool, tool.Info(importInfo), "import.importer=unreal_blend_space 2 current"));

        CHECK(tool.Info(info) == 0);
        String before(allocator);
        REQUIRE(Keep(tool, before));
        const StringView edit[] = {MoveAsset, "weightSpeed=3", scene.project.View()};
        CHECK(Ran(tool, tool.Set(edit), ""));
        CHECK(Ran(tool, tool.Unreal(run),
                  "asset-import-unreal: 0 created, 1 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Info(info) == 0);
        CHECK(StringView(tool.captured.out.View()) == before.View());

        bundle.Clear();
        REQUIRE(WriteBlendSpace(scene, "/Game/Ext/Gone.Gone", bundle));
        CHECK(tool.Unreal(run) != 0 &&
              tool.Out("asset-import-unreal: 0 created, 0 reimported, 1 failed, 0 skipped"));
        CHECK(tool.Error("MissingDependency") && tool.Error("/Game/Ext/Gone.Gone"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_blend_space_tests_file
