#include "ExchangeImportTestSupport.h"
#include "ExchangeMeshTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Memory/SystemAllocator.h>
#include <UnrealExchange/ExchangeAnimMontageSettings.h>
#include <UnrealExchange/ExchangeAnimationComposition.h>
#include <stdio.h>

// 교환 AnimMontage 변환 시험이다(Docs/Design/UnrealExchange 21.6절): 모든 칸의 대응, 설정 표의
// 행마다의 경고, 섹션 연결과 블렌드의 UE식 처리, 거부, 명령의 새 임포트와 재임포트.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_anim_montage_tests_file {

namespace {

constexpr AssetId SkeletonId{Guid{0x91, 1}};
constexpr AssetId SwingId{Guid{0x91, 2}};
constexpr AssetId RecoverId{Guid{0x91, 3}};
constexpr AssetId CurveId{Guid{0x91, 4}};
constexpr AssetId ParentId{Guid{0x91, 5}};
constexpr AssetId HeavyId{Guid{0x91, 6}};

// UE 기본값과 다른 값으로 채운 AnimMontage다. 경고가 없는 문서다.
constexpr StringView Document = R"({
"settings": {
  "Skeleton": {"objectPath": "/Game/A/Sk.Sk"},
  "BlendModeIn": "Standard", "BlendModeOut": "Inertialization",
  "BlendIn": {"CustomCurve": null, "BlendTime": 0.125, "BlendOption": "Linear"},
  "BlendOut": {"CustomCurve": {"objectPath": "/Game/A/Curve.Curve"}, "BlendTime": 0.5,
    "BlendOption": "Custom"},
  "BlendOutTriggerTime": 0.75, "bEnableAutoBlendOut": false, "RateScale": 1.5,
  "SyncGroup": "None", "SyncSlotIndex": 0, "bLoop": false,
  "BlendProfileIn": {"objectPath": "/game/a/Sk.Sk:Fast"}, "BlendProfileOut": null,
  "bEnableRootMotionTranslation": false, "bEnableRootMotionRotation": false,
  "RootMotionRootLock": "RefPose", "MetaData": [], "ParentAsset": null,
  "AssetMappingTable": null, "TimeStretchCurve": {"SamplingRate": 60},
  "TimeStretchCurveName": "MontageTimeStretchCurve", "SequenceLength": 1.5},
"data": {
  "slotTracks": [
    {"slot": "DefaultSlot", "segments": [
      {"clip": {"objectPath": "/Game/A/Swing.Swing"}, "class": "AnimSequence",
        "clipStartTime": 0, "clipEndTime": 1, "playRate": 1, "loopCount": 1},
      {"clip": {"objectPath": "/Game/A/Recover.Recover"}, "class": "AnimSequence",
        "clipStartTime": 0.25, "clipEndTime": 0.5, "playRate": -2, "loopCount": 3}]},
    {"slot": "UpperBody", "segments": [
      {"clip": {"objectPath": "/Game/A/Swing.Swing"}, "class": "AnimSequence",
        "clipStartTime": 0, "clipEndTime": 0.5, "playRate": 0.5, "loopCount": 1}]}],
  "sections": [
    {"name": "Start", "startTime": 0, "nextSection": "loop", "metadataCount": 0},
    {"name": "Loop", "startTime": 0.5, "nextSection": "Loop", "metadataCount": 0,
      "linkMethod": "Absolute", "linkSlot": null},
    {"name": "End", "startTime": 1, "nextSection": null, "metadataCount": 0,
      "linkMethod": "Proportional", "linkSlot": "UpperBody"}],
  "events": [
    {"time": 0.5, "duration": 0, "track": 1, "name": "Combo", "type": null, "triggerChance": 1,
      "triggerOnDedicatedServer": true, "triggerOnFollower": false,
      "triggerWeightThreshold": 0.1, "filterType": "NoFiltering", "filterLod": 0,
      "immediate": true, "linkMethod": "Relative", "linkSlot": "UpperBody",
      "properties": null},
    {"time": 1, "duration": 0.25, "track": 0, "name": "None",
      "type": "/Script/Engine.AnimNotifyState_Trail", "triggerChance": 0.5,
      "triggerOnDedicatedServer": false, "triggerOnFollower": true,
      "triggerWeightThreshold": 0.2, "filterType": "LOD", "filterLod": 2,
      "immediate": false, "properties": {"Width": 1, "Bone": "None"}}],
  "eventTracks": ["Gameplay", "Effects"],
  "curves": [{"name": "Glow", "flags": 4, "curve": {"keys": [], "preInfinityExtrap":
    "RCCE_Constant", "postInfinityExtrap": "RCCE_Constant", "defaultValue": 0.5}}]}
})";

// Document를 편집해 변환한 결과다. references는 옵션이 준 대상이다.
struct Attempt {
    Attempt(Allocator& allocator, MeshEnv& env, Span<const JsonEdit> edits,
            bool withClips = true) noexcept
        : source(allocator), document(allocator), asset(allocator), references(allocator),
          composition(allocator) {
        StringBuilder<> text(allocator);
        ready = env.registered && source.Parse(Document).Succeeded() &&
                ToText(source.Root(), edits, allocator, text) &&
                document.Parse(text.View()).Succeeded() && Add("/Game/A/Sk.Sk", SkeletonId) &&
                Add("/Game/A/Curve.Curve", CurveId) && Add("/Game/A/Base.Base", ParentId) &&
                Add("/Game/A/Heavy.Heavy", HeavyId) &&
                (!withClips || (Add("/Game/A/Swing.Swing", SwingId) &&
                                Add("/Game/A/Recover.Recover", RecoverId)));
        if (!ready) {
            return;
        }

        asset.exchangeClass = ExchangeClass::AnimMontage;
        asset.state = ExchangeAssetState::Ready;
        asset.settings = document.Root().Find("settings");
        asset.data = document.Root().Find("data");
        input = {&asset, &references, &env.objects, env.access};
        auto built = composition.Build(input, failure);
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
        bool same = composition.Warnings().Size() == count;
        for (const ExchangeSettingWarning& warning : composition.Warnings()) {
            same = same && warning.code == AssetDiagnosticCode::UnsupportedSetting &&
                   warning.detail == row;
        }

        return same;
    }

    JsonDocument source;
    JsonDocument document;
    ExchangeAsset asset;
    OrderedMap<String, AssetId> references;
    ExchangeAnimationCompositionInput input;
    ExchangeAnimationComposition composition;
    ExchangeMeshFailure failure;
    ErrorCode error = ErrorCode::InvalidArgument;
    bool ready = false;
};

// 명령 시험의 경로다. 클립과 스켈레톤은 golden 묶음의 것을 먼저 임포트해 둔다(길이 1초).
constexpr StringView ClipPath =
    "/Game/RxGolden/SK_Column/SkeletalMeshes/SK_Column_Anim.SK_Column_Anim";
constexpr StringView SkeletonPath =
    "/Game/RxGolden/SK_Column/SkeletalMeshes/SK_Column_Skeleton.SK_Column_Skeleton";
constexpr StringView MiniBundle = "AnimMontage.rxbundle";
constexpr StringView ComboAsset = "/Game/Unreal/Game/A/Combo";
constexpr StringView ComboFile = "Content/Unreal/Game/A/Combo.rasset";

// AnimMontage 둘(서로를 Hard로 가리킨다)의 묶음을 scene 아래에 쓰고 그 절대 경로를 path에 둔다.
// segmentClass는 Combo의 세그먼트 클래스, blendCurve가 참이면 Combo의 블렌드가 묶음에 없는
// 커브를 가리킨다.
bool WriteAnimMontages(Scene& scene, StringView segmentClass, bool blendCurve,
                       StringBuilderBase& path) noexcept {
    constexpr StringView Names[] = {"Combo", "Other"};
    for (usize index = 0; index < sizeof(Names) / sizeof(Names[0]); ++index) {
        const bool curve = blendCurve && index == 0;
        StringBuilder<4096> asset(scene.allocator);
        StringBuilder<256> file(scene.allocator);
        // 의존은 objectPath 순이다: /Game/A < /Game/Ext < /Game/RxGolden.
        const bool written =
            asset.TryAppendFormat(
                "{{\"objectPath\": \"/Game/A/{}.{}\", \"class\": \"AnimMontage\", \"ueClass\": "
                "\"/Script/Engine.AnimMontage\", \"dependencies\": [{{\"objectPath\": "
                "\"/Game/A/{}.{}\", \"class\": \"AnimMontage\", \"kind\": \"hard\"}}, ",
                Names[index], Names[index], Names[1 - index], Names[1 - index]) &&
            (!curve || asset.TryAppend("{\"objectPath\": \"/Game/Ext/Curve.Curve\", \"class\": "
                                       "\"CurveFloat\", \"kind\": \"hard\"}, ")) &&
            asset.TryAppendFormat(
                "{{\"objectPath\": \"{}\", \"class\": \"AnimSequence\", \"kind\": \"hard\"}}, "
                "{{\"objectPath\": \"{}\", \"class\": \"Skeleton\", \"kind\": \"hard\"}}], "
                "\"diagnostics\": [], \"settings\": {{\"Skeleton\": {{\"objectPath\": \"{}\"}}, "
                "\"RateScale\": 1.5, \"BlendIn\": {{\"CustomCurve\": {}, \"BlendTime\": 0.125, "
                "\"BlendOption\": \"{}\"}}}}, ",
                ClipPath, SkeletonPath, SkeletonPath,
                curve ? StringView("{\"objectPath\": \"/Game/Ext/Curve.Curve\"}")
                      : StringView("null"),
                curve ? StringView("Custom") : StringView("Linear")) &&
            asset.TryAppendFormat(
                "\"data\": {{\"slotTracks\": [{{\"slot\": \"DefaultSlot\", \"segments\": ["
                "{{\"clip\": {{\"objectPath\": \"{}\"}}, \"class\": \"{}\", \"clipStartTime\": "
                "0, \"clipEndTime\": 0.5, \"playRate\": 1, \"loopCount\": 2}}]}}], ",
                ClipPath, index == 0 ? segmentClass : StringView("AnimSequence")) &&
            asset.TryAppend(
                "\"sections\": [{\"name\": \"Opening\", \"startTime\": 0, \"nextSection\": null, "
                "\"metadataCount\": 0}], \"events\": [], \"eventTracks\": [], \"curves\": "
                "[]}}\n") &&
            file.TryAppendFormat("{}/assets/Game/A/{}.json", MiniBundle, Names[index]) &&
            scene.WriteText(file.View(), asset.View());
        if (!written) {
            return false;
        }
    }

    StringBuilder<256> manifest(scene.allocator);
    return manifest.TryAppendFormat("{}/bundle.json", MiniBundle) &&
           scene.WriteText(
               manifest.View(),
               "{\"formatVersion\": 2, \"exporter\": {\"plugin\": \"RocksExport\", "
               "\"pluginVersion\": \"1.0.0\", \"engineVersion\": \"5.8.4\", \"engineCommit\": "
               "\"0\"}, \"projectSettings\": {\"substrate\": false, \"retainJpegFormat\": true}, "
               "\"assets\": [{\"objectPath\": \"/Game/A/Combo.Combo\", \"class\": "
               "\"AnimMontage\", \"file\": \"assets/Game/A/Combo.json\"}, {\"objectPath\": "
               "\"/Game/A/Other.Other\", \"class\": \"AnimMontage\", \"file\": "
               "\"assets/Game/A/Other.json\"}], \"redirects\": []}\n") &&
           path.TryAppendFormat("{}/{}", scene.root.Root(), MiniBundle);
}

// 명령이 0을 돌려주고 출력에 expected가 있는지 본다. 아니면 출력을 남긴다.
bool Ran(const Tool& tool, int32 code, StringView expected) noexcept {
    if (code == 0 && tool.Out(expected)) {
        return true;
    }

    tool.Print("AnimMontage import");
    return false;
}

uint64 RowOf(StringView key) noexcept {
    const Span<const ExchangeSettingRow> rows = ExchangeAnimMontageSettingRows();
    for (usize index = 0; index < rows.Size(); ++index) {
        if (rows[index].ueKey == key) {
            return index;
        }
    }

    return ExchangeUnknownSettingDetail;
}

} // namespace

// 문서의 모든 칸이 명세로 옮겨진다.
TEST(UnrealExchangeAnimMontage_Converts) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        Attempt attempt(allocator, env, {});
        REQUIRE(attempt.Built());
        CHECK(attempt.composition.Warnings().IsEmpty());
        const AnimationCompositionImportSpec& spec = attempt.composition.Spec();
        CHECK(spec.skeleton == SkeletonId && spec.replaceSettingsOnReimport);
        REQUIRE(spec.tracks.Size() == 2);
        REQUIRE(spec.tracks[0].segments.Size() == 2 && spec.tracks[1].segments.Size() == 1);
        CHECK(spec.tracks[0].slot == "DefaultSlot" && spec.tracks[1].slot == "UpperBody");
        const CompositionImportSegment& recover = spec.tracks[0].segments[1];
        CHECK(spec.tracks[0].segments[0].clip == SwingId && recover.clip == RecoverId &&
              recover.clipStartTime == 0.25f && recover.clipEndTime == 0.5f &&
              recover.playRate == -2.0f && recover.loopCount == 3);
        CHECK(spec.tracks[1].segments[0].clip == SwingId &&
              spec.tracks[1].segments[0].playRate == 0.5f);
        REQUIRE(spec.sections.Size() == 3);
        // 섹션 이름은 UE처럼 대소문자를 가리지 않고 잇는다.
        CHECK(spec.sections[0].name == "Start" && spec.sections[0].nextSection == "loop" &&
              spec.sections[1].startTime == 0.5f && spec.sections[1].nextSection == "Loop" &&
              spec.sections[2].nextSection.IsEmpty());
        // 연결 방법과 슬롯이다. 없는 키와 null은 기본값이다.
        CHECK(spec.sections[0].linkMethod == AnimationLinkMethod::Absolute &&
              spec.sections[1].linkMethod == AnimationLinkMethod::Absolute &&
              spec.sections[1].linkSlot.IsEmpty() &&
              spec.sections[2].linkMethod == AnimationLinkMethod::Proportional &&
              spec.sections[2].linkSlot == "UpperBody");
        REQUIRE(spec.events.Size() == 2 && spec.eventTracks.Size() == 2);
        CHECK(spec.events[0].linkMethod == AnimationLinkMethod::Relative &&
              spec.events[0].linkSlot == "UpperBody" &&
              spec.events[1].linkMethod == AnimationLinkMethod::Absolute &&
              spec.events[1].linkSlot.IsEmpty());
        CHECK(spec.events[0].name == "Combo" && spec.events[0].immediate &&
              spec.events[0].type.IsEmpty() && spec.events[0].track == 1);
        CHECK(spec.events[1].name.IsEmpty() && !spec.events[1].immediate &&
              spec.events[1].duration == 0.25f && spec.events[1].droppedProperties == 2 &&
              spec.events[1].filterType == ClipEventFilterType::Lod &&
              spec.events[1].filterLod == 2 && spec.eventTracks[1] == "Effects");
        REQUIRE(spec.curves.Size() == 1);
        CHECK(spec.curves[0].name == "Glow" && spec.curves[0].editable &&
              spec.curves[0].curve != nullptr && spec.curves[0].curve->defaultValue.HasValue());
        CHECK(spec.blendIn.time == 0.125f && spec.blendIn.easing == BlendEasing::Linear &&
              spec.blendIn.customCurve.IsNull() && spec.blendOut.time == 0.5f &&
              spec.blendOut.easing == BlendEasing::Custom && spec.blendOut.customCurve == CurveId);
        CHECK(spec.blendIn.mode == CompositionBlendMode::Standard &&
              spec.blendIn.boneProfile == "Fast" &&
              spec.blendOut.mode == CompositionBlendMode::Inertial &&
              spec.blendOut.boneProfile.IsEmpty());
        CHECK(spec.blendOutTriggerTime == 0.75f && !spec.autoBlendOut && spec.rateScale == 1.5f);

        // 한 객체는 한 번만 변환한다. AnimMontage가 아닌 에셋은 받지 않는다.
        ExchangeMeshFailure failure;
        CHECK(attempt.composition.Build(attempt.input, failure).Error() ==
              ErrorCode::InvalidArgument);
        attempt.asset.exchangeClass = ExchangeClass::AnimSequence;
        ExchangeAnimationComposition wrong(allocator);
        CHECK(wrong.Build(attempt.input, failure).Error() == ErrorCode::InvalidArgument &&
              failure.code == AssetDiagnosticCode::InvalidSource);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// UE의 블렌드 곡선 열다섯 가지가 같은 뜻의 값이 된다.
TEST(UnrealExchangeAnimMontage_BlendOptions) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        const struct {
            StringView option;
            BlendEasing easing;
        } cases[] = {
            {R"("Linear")", BlendEasing::Linear},
            {R"("Cubic")", BlendEasing::Cubic},
            {R"("HermiteCubic")", BlendEasing::Hermite},
            {R"("Sinusoidal")", BlendEasing::Sinusoidal},
            {R"("QuadraticInOut")", BlendEasing::QuadraticInOut},
            {R"("CubicInOut")", BlendEasing::CubicInOut},
            {R"("QuarticInOut")", BlendEasing::QuarticInOut},
            {R"("QuinticInOut")", BlendEasing::QuinticInOut},
            {R"("CircularIn")", BlendEasing::CircularIn},
            {R"("CircularOut")", BlendEasing::CircularOut},
            {R"("CircularInOut")", BlendEasing::CircularInOut},
            {R"("ExpIn")", BlendEasing::ExponentialIn},
            {R"("ExpOut")", BlendEasing::ExponentialOut},
            {R"("ExpInOut")", BlendEasing::ExponentialInOut},
            {R"("Custom")", BlendEasing::Custom},
        };
        for (const auto& item : cases) {
            const JsonEdit edit{"settings.BlendOut.BlendOption", item.option};
            Attempt attempt(allocator, env, Span<const JsonEdit>(&edit, 1));
            REQUIRE(attempt.Built());
            CHECK(attempt.composition.Spec().blendOut.easing == item.easing &&
                  attempt.composition.Warnings().IsEmpty());
        }

        // 커브 없는 Custom은 UE처럼 Linear다.
        const JsonEdit custom{"settings.BlendIn.BlendOption", R"("Custom")"};
        Attempt linear(allocator, env, Span<const JsonEdit>(&custom, 1));
        REQUIRE(linear.Built());
        CHECK(linear.composition.Spec().blendIn.easing == BlendEasing::Linear &&
              linear.OnlyWarns(RowOf("BlendIn"), 1));

        // 커브가 있지만 옮겨지지 않았으면 Custom으로 둔다(임포트 서비스의 검증이 알린다).
        const JsonEdit missing{"settings.BlendOut.CustomCurve",
                               R"({"objectPath": "/Game/A/Gone.Gone"})"};
        Attempt kept(allocator, env, Span<const JsonEdit>(&missing, 1));
        REQUIRE(kept.Built());
        CHECK(kept.composition.Spec().blendOut.easing == BlendEasing::Custom &&
              kept.composition.Spec().blendOut.customCurve.IsNull() &&
              kept.composition.Warnings().IsEmpty());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// Rocks에 없는 설정은 그 행의 경고가 된다. UE가 끝으로 재생하는 끊긴 연결은 비운다.
TEST(UnrealExchangeAnimMontage_Warnings) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        const struct {
            JsonEdit edit;
            StringView row;
        } cases[] = {
            // 다른 스켈레톤의 프로필(앞부분이 같은 이름과 이름이 빈 것도)은 비운다.
            {{"settings.BlendProfileIn", R"({"objectPath": "/Game/A/Sk2.Sk2:P"})"},
             "BlendProfileIn"},
            {{"settings.BlendProfileIn", R"({"objectPath": "/Game/A/Sk.Sk2:P"})"},
             "BlendProfileIn"},
            {{"settings.BlendProfileOut", R"({"objectPath": "/Game/A/Sk.Sk:"})"},
             "BlendProfileOut"},
            {{"settings.BlendProfileOut", R"({"objectPath": "/Game/A/Sk.Sk"})"}, "BlendProfileOut"},
            {{"settings.bEnableRootMotionTranslation", "true"}, "bEnableRootMotionTranslation"},
            {{"settings.bEnableRootMotionRotation", "true"}, "bEnableRootMotionRotation"},
            {{"settings.MetaData", "[{}]"}, "MetaData"},
            {{"data.sections.1.metadataCount", "2"}, "CompositeSections"},
        };
        for (const auto& item : cases) {
            Attempt attempt(allocator, env, Span<const JsonEdit>(&item.edit, 1));
            REQUIRE(attempt.Built());
            CHECK(RowOf(item.row) != ExchangeUnknownSettingDetail &&
                  attempt.OnlyWarns(RowOf(item.row), 1));
        }

        // 이름이 같은 커브가 있어야 시간을 늘인다. 대소문자는 가리지 않는다.
        const JsonEdit stretched{"settings.TimeStretchCurveName", R"("GLOW")"};
        Attempt found(allocator, env, Span<const JsonEdit>(&stretched, 1));
        CHECK(found.Built() && found.composition.Spec().timeStretchCurve == "Glow" &&
              found.composition.Warnings().IsEmpty());
        // 굽기 설정이 기본값과 다르면 알린다. 커브를 쓰지 않으면 상관없다.
        constexpr StringView Bakes[] = {R"({"SamplingRate": 240})",
                                        R"({"CurveValueMinPrecision": 0.05})"};
        for (const StringView bake : Bakes) {
            const JsonEdit edits[] = {stretched, {"settings.TimeStretchCurve", bake}};
            Attempt custom(allocator, env, edits);
            CHECK(custom.Built() && custom.composition.Spec().timeStretchCurve == "Glow" &&
                  custom.OnlyWarns(RowOf("TimeStretchCurve"), 1));
            Attempt unused(allocator, env, Span<const JsonEdit>(&edits[1], 1));
            CHECK(unused.Built() && unused.composition.Warnings().IsEmpty());
        }

        const JsonEdit broken[] = {stretched,
                                   {"settings.TimeStretchCurve", R"({"SamplingRate": "x"})"}};
        Attempt corrupt(allocator, env, broken);
        CHECK(corrupt.Failed(AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData,
                             RowOf("TimeStretchCurve")));
        Attempt missing(allocator, env, {});
        CHECK(missing.Built() && missing.composition.Spec().timeStretchCurve.IsEmpty());

        const JsonEdit foreign{"settings.BlendProfileIn", R"({"objectPath": "/Game/A/B.B:Fast"})"};
        Attempt dropped(allocator, env, Span<const JsonEdit>(&foreign, 1));
        CHECK(dropped.Built() && dropped.composition.Spec().blendIn.boneProfile.IsEmpty());

        const JsonEdit unknown{"settings.NewSetting", "1"};
        Attempt added(allocator, env, Span<const JsonEdit>(&unknown, 1));
        CHECK(added.Built() && added.OnlyWarns(ExchangeUnknownSettingDetail, 1));

        const JsonEdit cut[] = {{"data.sections.0.nextSection", R"("Missing")"},
                                {"data.sections.1.nextSection", R"("None")"}};
        Attempt ended(allocator, env, cut);
        REQUIRE(ended.Built());
        CHECK(ended.composition.Spec().sections[0].nextSection.IsEmpty() &&
              ended.composition.Spec().sections[1].nextSection.IsEmpty() &&
              ended.OnlyWarns(static_cast<uint64>(ExchangeAnimMontageSettingRow::CompositeSections),
                              1));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 파생 AnimMontage(21.9절): 부모와 바꿀 클립, UE가 복사하지 않는 설정만 명세에 남는다.
TEST(UnrealExchangeAnimMontage_Child) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        constexpr JsonEdit Parent{"settings.ParentAsset", R"({"objectPath": "/Game/A/Base.Base"})"};
        // 겹친 항목은 처음 것을, 바꾸지 않는 항목은 빼고 쓴다.
        constexpr JsonEdit Table{"settings.AssetMappingTable",
                                 R"({"subobject": "AssetMappingTable_0",
"class": "/Script/Engine.AssetMappingTable", "properties": {"MappedAssets": [
  {"SourceAsset": {"objectPath": "/Game/A/Swing.Swing"},
   "TargetAsset": {"objectPath": "/Game/A/Heavy.Heavy"}},
  {"SourceAsset": {"objectPath": "/Game/A/Swing.Swing"},
   "TargetAsset": {"objectPath": "/Game/A/Recover.Recover"}},
  {"SourceAsset": {"objectPath": "/Game/A/Recover.Recover"}, "TargetAsset": null},
  {"SourceAsset": null, "TargetAsset": {"objectPath": "/Game/A/Heavy.Heavy"}},
  {"SourceAsset": {"objectPath": "/Game/A/Heavy.Heavy"},
   "TargetAsset": {"objectPath": "/Game/A/Heavy.Heavy"}}]}})"};
        {
            // 내용은 부모의 사본이라 읽지 않는다. 깨져 있어도, 굽기 설정이 달라도 상관없다.
            const JsonEdit edits[] = {Parent,
                                      Table,
                                      {"data.slotTracks", "3"},
                                      {"data.sections", "3"},
                                      {"data.events", "3"},
                                      {"settings.SyncGroup", R"("Feet")"},
                                      {"settings.TimeStretchCurve", R"({"SamplingRate": 240})"},
                                      {"settings.TimeStretchCurveName", R"("GLOW")"}};
            Attempt attempt(allocator, env, edits);
            REQUIRE(attempt.Built());
            CHECK(attempt.composition.Warnings().IsEmpty());
            const AnimationCompositionImportSpec& spec = attempt.composition.Spec();
            CHECK(spec.skeleton == SkeletonId && spec.parent == ParentId &&
                  spec.replaceSettingsOnReimport);
            REQUIRE(spec.substitutions.Size() == 1);
            CHECK(spec.substitutions[0].source == SwingId &&
                  spec.substitutions[0].target == HeavyId);
            CHECK(spec.tracks.IsEmpty() && spec.sections.IsEmpty() && spec.events.IsEmpty() &&
                  spec.eventTracks.IsEmpty() && spec.curves.IsEmpty() && spec.syncGroup.IsEmpty());
            CHECK(!spec.autoBlendOut && spec.blendIn.mode == CompositionBlendMode::Standard &&
                  spec.blendOut.mode == CompositionBlendMode::Inertial &&
                  spec.blendIn.boneProfile == "Fast" && spec.blendOut.boneProfile.IsEmpty() &&
                  spec.timeStretchCurve == "Glow");
        }

        {
            Attempt attempt(allocator, env, Span<const JsonEdit>(&Parent, 1));
            CHECK(attempt.Built() && attempt.composition.Spec().parent == ParentId &&
                  attempt.composition.Spec().substitutions.IsEmpty());
        }

        {
            // 옮겨지지 않은 클립이다.
            const JsonEdit edits[] = {
                Parent, {"settings.AssetMappingTable", R"({"subobject": "T", "properties": {
"MappedAssets": [{"SourceAsset": {"objectPath": "/Game/A/Swing.Swing"},
"TargetAsset": {"objectPath": "/Game/A/Gone.Gone"}}]}})"}};
            Attempt attempt(allocator, env, edits);
            CHECK(attempt.Built() && attempt.composition.Spec().substitutions.IsEmpty() &&
                  attempt.OnlyWarns(RowOf("AssetMappingTable"), 1));
        }

        {
            // 옮겨지지 않은 부모다. UE가 복사해 둔 내용으로 독립 컴포지션이 된다.
            const JsonEdit edits[] = {
                {"settings.ParentAsset", R"({"objectPath": "/Game/A/Gone.Gone"})"}, Table};
            Attempt attempt(allocator, env, edits);
            REQUIRE(attempt.Built());
            const AnimationCompositionImportSpec& spec = attempt.composition.Spec();
            CHECK(spec.parent.IsNull() && spec.substitutions.IsEmpty() && spec.tracks.Size() == 2 &&
                  spec.sections.Size() == 3 && spec.rateScale == 1.5f &&
                  attempt.composition.Warnings().IsEmpty());
        }

        const struct {
            JsonEdit edit;
            StringView row;
        } rejected[] = {
            {{"settings.ParentAsset", "3"}, "ParentAsset"},
            {{"settings.AssetMappingTable", "3"}, "AssetMappingTable"},
            {{"settings.AssetMappingTable", R"({"subobject": "T"})"}, "AssetMappingTable"},
            {{"settings.AssetMappingTable",
              R"({"subobject": "T", "properties": {"MappedAssets": 3}})"},
             "AssetMappingTable"},
            {{"settings.AssetMappingTable",
              R"({"subobject": "T", "properties": {"MappedAssets": [{"SourceAsset": 3}]}})"},
             "AssetMappingTable"},
            {{"settings.AssetMappingTable",
              R"({"subobject": "T", "properties": {"MappedAssets": [{"TargetAsset": 3}]}})"},
             "AssetMappingTable"},
        };
        for (const auto& item : rejected) {
            // 앞의 편집이 이긴다.
            const JsonEdit edits[] = {item.edit, Parent};
            Attempt attempt(allocator, env, edits);
            CHECK(attempt.Failed(AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData,
                                 RowOf(item.row)));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 동기 그룹은 그대로, 슬롯의 번호는 그 트랙의 슬롯 이름으로 옮긴다.
TEST(UnrealExchangeAnimMontage_SyncGroup) {
    SystemAllocator allocator;
    {
        MeshEnv env(allocator);
        const struct {
            StringView group;
            StringView index;
            StringView expectedGroup;
            StringView expectedSlot;
            bool warns = false;
        } cases[] = {
            {R"("Locomotion")", "0", "Locomotion", "DefaultSlot"},
            {R"("Locomotion")", "1", "Locomotion", "UpperBody"},
            {R"("Locomotion")", "2", "Locomotion", "", true},
            {R"("Locomotion")", "-1", "Locomotion", "", true},
            // 그룹이 없으면 슬롯에 뜻이 없다.
            {R"("None")", "1", "", ""},
            {R"("None")", "7", "", ""},
        };
        for (const auto& item : cases) {
            const JsonEdit edits[] = {{"settings.SyncGroup", item.group},
                                      {"settings.SyncSlotIndex", item.index}};
            Attempt attempt(allocator, env, edits);
            REQUIRE(attempt.Built());
            const AnimationCompositionImportSpec& spec = attempt.composition.Spec();
            CHECK(spec.syncGroup == item.expectedGroup && spec.syncSlot == item.expectedSlot);
            CHECK(attempt.OnlyWarns(RowOf("SyncSlotIndex"), item.warns ? 1 : 0));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 거부: 옮길 수 없는 세그먼트와 형식 위반(코드, 오류, detail).
TEST(UnrealExchangeAnimMontage_Rejects) {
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
            // 세그먼트 번호는 모든 트랙을 이어 센다.
            {{"data.slotTracks.1.segments.0.class", R"("AnimComposite")"},
             AssetDiagnosticCode::UnsupportedAsset,
             ErrorCode::Unsupported,
             2},
            {{"data.slotTracks.0.segments.1.clip", "null"}, Source, Corrupt, 1},
            {{"data.slotTracks.0.segments.1.clip", R"("/Game/A/Swing.Swing")"}, Bundle, Corrupt, 1},
            {{"data.slotTracks.0.segments.1.clip", R"({"objectPath": "/Game/A/Gone.Gone"})"},
             AssetDiagnosticCode::MissingDependency,
             ErrorCode::NotFound,
             1},
            {{"data.slotTracks.0.segments.1.class", "null"}, Bundle, Corrupt, 1},
            {{"data.slotTracks.0.segments.1.clipEndTime", ""}, Bundle, Corrupt, 1},
            {{"data.slotTracks.0.segments.1.playRate", R"("fast")"}, Bundle, Corrupt, 1},
            {{"data.slotTracks.0.segments.1.loopCount", "-1"}, Bundle, Corrupt, 1},
            {{"data.slotTracks.1.slot", "1"}, Bundle, Corrupt, 1},
            {{"data.slotTracks.1.segments", "{}"}, Bundle, Corrupt, 1},
            {{"data.slotTracks", ""}, Bundle, Corrupt, 0},
            {{"data.sections", "{}"}, Bundle, Corrupt, 0},
            {{"data.sections.2.name", "null"}, Bundle, Corrupt, 2},
            {{"data.sections.2.startTime", ""}, Bundle, Corrupt, 2},
            {{"data.sections.2.nextSection", "3"}, Bundle, Corrupt, 2},
            {{"data.sections.2.metadataCount", R"("x")"}, Bundle, Corrupt, 2},
            {{"data.events.1.immediate", "1"}, Bundle, Corrupt, 1},
            {{"data.events.0.linkMethod", R"("Free")"}, Bundle, Corrupt, 0},
            {{"data.events.0.linkSlot", "1"}, Bundle, Corrupt, 0},
            {{"data.sections.2.linkMethod", "null"}, Bundle, Corrupt, 2},
            {{"data.sections.2.linkSlot", "{}"}, Bundle, Corrupt, 2},
            {{"data.eventTracks.1", "1"}, Bundle, Corrupt, 1},
            {{"data.curves.0.curve", "null"}, Bundle, Corrupt, 0},
            {{"settings.RateScale", R"("x")"}, Bundle, Corrupt, RowOf("RateScale")},
            {{"settings.BlendOutTriggerTime", "true"},
             Bundle,
             Corrupt,
             RowOf("BlendOutTriggerTime")},
            {{"settings.bEnableAutoBlendOut", "1"}, Bundle, Corrupt, RowOf("bEnableAutoBlendOut")},
            {{"settings.BlendIn.BlendTime", R"("x")"}, Bundle, Corrupt, RowOf("BlendIn")},
            {{"settings.SyncGroup", "1"}, Bundle, Corrupt, RowOf("SyncGroup")},
            {{"settings.SyncSlotIndex", R"("x")"}, Bundle, Corrupt, RowOf("SyncSlotIndex")},
            {{"settings.TimeStretchCurveName", "1"},
             Bundle,
             Corrupt,
             RowOf("TimeStretchCurveName")},
            {{"settings.BlendOut.BlendOption", R"("Bounce")"}, Source, Corrupt, 0},
            {{"settings.BlendOut", "1"}, Source, Corrupt, 0},
            {{"settings.BlendModeIn", R"("Snap")"}, Source, Corrupt, 0},
            {{"settings.BlendProfileIn", R"("Fast")"}, Bundle, Corrupt, RowOf("BlendProfileIn")},
            {{"settings.BlendProfileOut", "{}"}, Bundle, Corrupt, RowOf("BlendProfileOut")},
        };
        for (const auto& item : cases) {
            Attempt attempt(allocator, env, Span<const JsonEdit>(&item.edit, 1));
            const bool failed = attempt.Failed(item.code, item.error, item.detail);
            CHECK(failed);
            if (!failed) {
                printf("    AnimMontage %.*s: error %d code %s detail %llu\n",
                       static_cast<int>(item.edit.path.ByteCount()), item.edit.path.Data(),
                       static_cast<int>(attempt.error), AssetDiagnosticName(attempt.failure.code),
                       static_cast<unsigned long long>(attempt.failure.detail));
            }
        }

        // 옮긴 클립이 하나도 없으면 첫 세그먼트에서 멈춘다.
        Attempt absent(allocator, env, {}, false);
        CHECK(absent.Failed(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, 0));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// asset-import-unreal: 서로 가리키는 AnimMontage 둘을 만들고, 고친 값은 재임포트가 되돌린다. 묶음에
// 없는 블렌드 커브는 경고이고, composite를 쓰는 AnimMontage는 건너뛴다.
TEST(UnrealExchangeAnimMontage_ImportCommand) {
    SystemAllocator allocator;
    {
        REQUIRE(StartExchangeModule());
        Scene scene(allocator, "acm9d-command");
        REQUIRE(scene.ready);
        Tool tool(allocator);
        StringBuilder<256> only(allocator);
        REQUIRE(only.TryAppendFormat("--only={}", ClipPath));
        const StringView clip[] = {scene.bundle.View(), only.View(), scene.project.View()};
        REQUIRE(Ran(tool, tool.Unreal(clip), "2 created, 0 reimported, 0 failed"));

        StringBuilder<512> bundle(allocator);
        REQUIRE(WriteAnimMontages(scene, "AnimSequence", false, bundle));
        const StringView run[] = {bundle.View(), scene.project.View()};
        CHECK(Ran(tool, tool.Unreal(run),
                  "asset-import-unreal: 2 created, 0 reimported, 0 failed, 0 skipped"));
        CHECK(!tool.Error("warning"));
        const StringView info[] = {ComboAsset, scene.project.View()};
        CHECK(Ran(tool, tool.Info(info), "SK_Column_Anim"));
        CHECK(tool.Out("SK_Column_Skeleton") && tool.Out("DefaultSlot") && tool.Out("Opening") &&
              tool.Out("rateScale=1.5"));
        const StringView importInfo[] = {ComboAsset, "--import", scene.project.View()};
        CHECK(Ran(tool, tool.Info(importInfo), "import.importer=unreal_anim_montage 3 current"));

        CHECK(tool.Info(info) == 0);
        String before(allocator);
        REQUIRE(Keep(tool, before));
        const StringView edit[] = {ComboAsset, "rateScale=3", scene.project.View()};
        CHECK(Ran(tool, tool.Set(edit), ""));
        CHECK(Ran(tool, tool.Unreal(run),
                  "asset-import-unreal: 0 created, 2 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Info(info) == 0);
        CHECK(StringView(tool.captured.out.View()) == before.View());

        // 다른 AnimMontage를 가리키는 의존은 임포트 기록에 남지 않는다(먼저 임포트한 쪽만 남는 일이
        // 없게).
        CHECK(scene.FileContains(ComboFile, ClipPath) &&
              !scene.FileContains(ComboFile, "/Game/A/Other.Other"));

        // 묶음에 없는 커브: 임포트하고, 의존과 비어 있는 커브 참조를 경고로 알린다.
        bundle.Clear();
        REQUIRE(WriteAnimMontages(scene, "AnimSequence", true, bundle));
        CHECK(Ran(tool, tool.Unreal(run),
                  "asset-import-unreal: 0 created, 2 reimported, 0 failed, 0 skipped"));
        CHECK(tool.Error("MissingUnrealDependency") && tool.Error("/Game/Ext/Curve.Curve"));
        CHECK(Ran(tool, tool.Info(info), "easing=Custom"));

        // composite를 쓰는 AnimMontage는 건너뛰고, 그것을 가리키는 AnimMontage는 임포트한다.
        bundle.Clear();
        REQUIRE(WriteAnimMontages(scene, "AnimComposite", false, bundle));
        CHECK(Ran(tool, tool.Unreal(run),
                  "asset-import-unreal: 0 created, 1 reimported, 0 failed, 1 skipped"));
        CHECK(tool.Error("UnsupportedAsset"));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace exchange_anim_montage_tests_file
