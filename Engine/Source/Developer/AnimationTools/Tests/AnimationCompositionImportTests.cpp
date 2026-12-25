#include <Animation/Tests/CompositionTestSupport.h>

#include <AnimationTools/AnimationCompositionImport.h>
#include <TestSupport/Test.h>

// 애니메이션 컴포지션 임포트 서비스 시험이다(Docs/Design/UnrealExchange 21.5절): 필드 채우기와
// 클립 모으기, 정렬, 검증 위반의 경고, 명세 거부, 재임포트의 교체와 보존.
using namespace rocks;
namespace animation_composition_import_tests_file {

using namespace rocks::composition_test;

namespace {

constexpr AssetId SkeletonAsset{Guid{0x534b454c00000000ull, 41}};
constexpr AssetId SwingAsset{Guid{0x434c495000000000ull, 42}};
constexpr AssetId RecoverAsset{Guid{0x434c495000000000ull, 43}};
constexpr AssetId CurveAsset{Guid{0x4355525600000000ull, 44}};
constexpr AssetId MissingAsset{Guid{0x4d49535300000000ull, 45}};
// 빈 출력 컴포지션의 패키지다.
constexpr uint64 OutputPackageId = 0x8110;

// 가짜 임포트 문맥이다(출력은 미리 만든 컴포지션, OpenAsset은 표, 경고 기록).
class FakeContext final : public AssetImportContext {
public:
    FakeContext(CompositionScene& scene, ObjectHandle output, bool reimport) noexcept
        : warnings(scene.env.allocator), registry_(scene.registry),
          access_(scene.registry.OwnerAccess()), output_(output), reimport_(reimport) {
        const AssetId sceneIds[] = {SkeletonAsset, SwingAsset, RecoverAsset, CurveAsset};
        const ObjectHandle sceneHandles[] = {scene.skeleton.object, scene.swing.object,
                                             scene.recover.object, scene.curve.object};
        for (usize index = 0; index < AssetCount; ++index) {
            ids_[index] = sceneIds[index];
            handles_[index] = sceneHandles[index];
        }
    }

    Span<const AssetImportSource> Sources() const noexcept override {
        return {};
    }

    const void* Options() const noexcept override {
        return nullptr;
    }

    bool IsReimport() const noexcept override {
        return reimport_;
    }

    ObjectRegistry& Registry() noexcept override {
        return registry_;
    }

    const ObjectAccessContext& Access() const noexcept override {
        return access_;
    }

    Result<ObjectHandle> Output(StringView, TypeId) noexcept override {
        return Result<ObjectHandle>::Success(output_);
    }

    Result<BulkDataRef> AddBulk(ObjectHandle, Array<uint8>&&) noexcept override {
        return Result<BulkDataRef>::Failure(ErrorCode::InvalidArgument);
    }

    // 서비스처럼 경고인 코드만 받는다.
    Result<void> Warn(AssetDiagnosticCode code, uint64 detail) noexcept override {
        if (!AssetDiagnosticIsWarning(code)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return warnings.TryPushBack(Warning{code, detail});
    }

    // 서비스는 실패마다 Fail을 한 번 부른다(첫 진단을 남긴다).
    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64 detail) noexcept override {
        ++failCount;
        if (failCount == 1) {
            failCode = code;
            failDetail = detail;
        }

        return Result<void>::Failure(error);
    }

    Result<void> AddTag(StringView, StringView) noexcept override {
        return Result<void>::Success();
    }

    Span<const ImportTag> PreviousTags() const noexcept override {
        return {};
    }

    Result<ObjectHandle> OpenAsset(AssetId asset) noexcept override {
        ++opened;
        for (usize index = 0; index < AssetCount; ++index) {
            if (ids_[index] == asset) {
                return Result<ObjectHandle>::Success(handles_[index]);
            }
        }

        (void)Fail(AssetDiagnosticCode::MissingDependency, ErrorCode::NotFound, 0);
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    Result<ObjectHandle> EditAsset(AssetId) noexcept override {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    usize GroupSize() const noexcept override {
        return 1;
    }

    usize GroupIndex() const noexcept override {
        return 0;
    }

    AssetId MemberAsset(usize) const noexcept override {
        return {};
    }

    struct Warning {
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        uint64 detail = 0;
    };

    Array<Warning> warnings;
    uint32 opened = 0;
    uint32 failCount = 0;
    AssetDiagnosticCode failCode = AssetDiagnosticCode::None;
    uint64 failDetail = 0;

private:
    static constexpr usize AssetCount = 4;

    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    ObjectHandle output_;
    bool reimport_;
    AssetId ids_[AssetCount];
    ObjectHandle handles_[AssetCount];
};

// 모든 칸이 기본값과 다른 명세다. 길이는 DefaultSlot 트랙이 1초 + 0.5초 = 1.5초다(recover의 클립
// 배율은 2).
struct SpecData {
    explicit SpecData(Allocator& allocator) noexcept : glow(allocator) {
        first[0] = {SwingAsset, 0.0f, 1.0f, 1.0f, 1};
        first[1] = {RecoverAsset, 0.0f, 0.5f, -1.0f, 2};
        second[0] = {SwingAsset, 0.25f, 0.75f, 0.5f, 1};
        tracks[0] = {"DefaultSlot", first};
        tracks[1] = {"UpperBody", second};
        // 시작 시간 순이 아니다(서비스가 정렬한다).
        sections[0] = {"End", 1.25f, ""};
        sections[1] = {"Start", 0.0f, "Loop"};
        sections[2] = {"Loop", 0.5f, "Loop"};
        (void)glow.TryAddKey(0.0f, 1.0f);
        curves[0] = {"Glow", true, false, false, &glow};
        events[0].time = 1.0f;
        events[0].duration = 0.5f;
        events[0].track = 1;
        events[0].name = "Trail";
        events[0].type = "TrailState";
        events[0].droppedProperties = 3;
        events[1].time = 0.5f;
        events[1].name = "Combo";
        events[1].immediate = true;
        spec.skeleton = SkeletonAsset;
        spec.tracks = tracks;
        spec.sections = sections;
        spec.curves = curves;
        spec.events = events;
        spec.eventTracks = eventTracks;
        spec.blendIn = {0.125f, BlendEasing::Linear, AssetId{}, CompositionBlendMode::Standard,
                        "FastHead"};
        spec.blendOut = {0.5f, BlendEasing::Custom, CurveAsset, CompositionBlendMode::Inertial,
                         "SoftSpine"};
        spec.blendOutTriggerTime = 0.75f;
        spec.autoBlendOut = false;
        spec.rateScale = 1.5f;
        spec.timeStretchCurve = "Glow";
    }

    CompositionImportSegment first[2];
    CompositionImportSegment second[1];
    CompositionImportTrack tracks[2];
    CompositionImportSection sections[3];
    TangentCurve glow;
    ClipImportCurve curves[1];
    ClipImportEvent events[2];
    StringView eventTracks[2] = {"Gameplay", "Effects"};
    AnimationCompositionImportSpec spec;
};

struct ImportScene {
    ImportScene() noexcept
        : ready(env.Ready() && RegisterAnimationTypes(env.modules).IsOk()),
          scene(env, *env.source) {
        ready = ready && scene.ready && scene.Create<AnimationComposition>(OutputPackageId, output);
    }

    AnimationComposition* Output() noexcept {
        return asset_test::Pointer<AnimationComposition>(*env.source, output.object);
    }

    asset_test::AssetEnv env;
    bool ready = false;
    CompositionScene scene;
    SceneAsset output;
};

} // namespace

// 새 임포트: 같은 클립은 한 번만 넣고 번호로 가리킨다. 섹션과 이벤트를 정렬하고 모든 칸을 옮긴다.
TEST(AnimationCompositionImport_FillsFields) {
    ImportScene test;
    REQUIRE(test.ready);
    SpecData data(test.env.allocator);
    FakeContext context(test.scene, test.output.object, false);
    AnimationCompositionDiagnostic issue;
    issue.index = 7;
    REQUIRE(ImportAnimationComposition(context, test.output.object, data.spec, &issue));
    CHECK(context.failCount == 0 && issue.issue == AnimationCompositionIssue::None &&
          issue.index == AnimationCompositionNoIndex);
    REQUIRE(context.warnings.Size() == 1);
    CHECK(context.warnings[0].code == AssetDiagnosticCode::EventPropertiesDropped &&
          context.warnings[0].detail == 3);

    const AnimationComposition* made = test.Output();
    REQUIRE(made != nullptr);
    CompositionScene& scene = test.scene;
    CHECK(made->skeleton.Handle() == scene.skeleton.object);
    REQUIRE(made->clips.Size() == 2);
    CHECK(made->clips[0] == scene.swing.object && made->clips[1] == scene.recover.object);
    REQUIRE(made->slotTracks.Size() == 2);
    const AnimationCompositionSlotTrack& first = made->slotTracks[0];
    const AnimationCompositionSlotTrack& second = made->slotTracks[1];
    REQUIRE(first.segments.Size() == 2 && second.segments.Size() == 1);
    CHECK(first.slot == scene.N("DefaultSlot") && second.slot == scene.N("UpperBody"));
    CHECK(first.segments[1].clip == 1 && first.segments[1].clipEndTime == 0.5f &&
          first.segments[1].playRate == -1.0f && first.segments[1].loopCount == 2);
    CHECK(second.segments[0].clip == 0 && second.segments[0].clipStartTime == 0.25f);
    REQUIRE(made->sections.Size() == 3);
    CHECK(made->sections[0].name == scene.N("Start") &&
          made->sections[0].nextSection == scene.N("Loop") &&
          made->sections[1].name == scene.N("Loop") && made->sections[1].startTime == 0.5f &&
          made->sections[2].name == scene.N("End") && made->sections[2].nextSection.IsNone());
    REQUIRE(made->events.Size() == 2 && made->eventTracks.Size() == 2);
    CHECK(made->events[0].name == scene.N("Combo") && made->events[0].immediate &&
          made->events[1].name == scene.N("Trail") && !made->events[1].immediate &&
          made->events[1].track == 1 && made->eventTracks[1] == scene.N("Effects"));
    REQUIRE(made->curves.Size() == 1);
    CHECK(made->curves[0].name == scene.N("Glow") && made->curves[0].curve.KeyCount() == 1);
    CHECK(made->blendIn.time == 0.125f && made->blendIn.easing == BlendEasing::Linear &&
          made->blendIn.customCurve.Handle().IsNull() && made->blendOut.time == 0.5f &&
          made->blendOut.easing == BlendEasing::Custom &&
          made->blendOut.customCurve.Handle() == scene.curve.object &&
          made->blendOutTriggerTime == 0.75f && !made->autoBlendOut && made->rateScale == 1.5f &&
          made->timeStretchCurve == scene.N("Glow"));
    CHECK(made->blendIn.mode == CompositionBlendMode::Standard &&
          made->blendIn.boneProfile == scene.N("FastHead") &&
          made->blendOut.mode == CompositionBlendMode::Inertial &&
          made->blendOut.boneProfile == scene.N("SoftSpine"));
}

// 규칙을 어긴 컴포지션도 만든다. 첫 위반이 경고와 진단으로 남는다.
TEST(AnimationCompositionImport_WarnsAboutIssues) {
    ImportScene test;
    REQUIRE(test.ready);
    SpecData data(test.env.allocator);
    data.events[0].droppedProperties = 0;
    // 스켈레톤에 없는 슬롯이다.
    data.tracks[1].slot = "Tail";
    FakeContext context(test.scene, test.output.object, false);
    AnimationCompositionDiagnostic issue;
    REQUIRE(ImportAnimationComposition(context, test.output.object, data.spec, &issue));
    CHECK(issue.issue == AnimationCompositionIssue::UnknownSlot && issue.index == 1);
    REQUIRE(context.warnings.Size() == 1);
    CHECK(context.warnings[0].code == AssetDiagnosticCode::AnimationCompositionNotPlayable &&
          context.warnings[0].detail == 1 && context.failCount == 0);
    CHECK(test.Output()->slotTracks.Size() == 2);

    // 이벤트 트랙 이름이 있으면 이벤트의 트랙은 그 범위 안이어야 한다.
    data.tracks[1].slot = "UpperBody";
    data.spec.eventTracks = Span<const StringView>(data.eventTracks, 1);
    data.spec.replaceSettingsOnReimport = true;
    FakeContext range(test.scene, test.output.object, true);
    REQUIRE(ImportAnimationComposition(range, test.output.object, data.spec, &issue));
    CHECK(issue.issue == AnimationCompositionIssue::Event &&
          issue.clipIssue == ClipIssue::EventTrack && issue.index == 1);

    // 스켈레톤에 없는 블렌드 프로필이다(번호 1 = blendOut).
    data.spec.eventTracks = data.eventTracks;
    data.spec.blendOut.boneProfile = "Missing";
    FakeContext profile(test.scene, test.output.object, true);
    REQUIRE(ImportAnimationComposition(profile, test.output.object, data.spec, &issue));
    CHECK(issue.issue == AnimationCompositionIssue::BlendProfile && issue.index == 1);
    CHECK(test.Output()->blendOut.boneProfile == test.scene.N("Missing"));
}

// 에셋을 만들 수 없는 명세는 실패한다(코드와 detail). 출력은 바뀌지 않는다.
TEST(AnimationCompositionImport_Rejects) {
    ImportScene test;
    REQUIRE(test.ready);
    const auto rejects = [&](const AnimationCompositionImportSpec& spec, AssetDiagnosticCode code,
                             uint64 detail, ObjectHandle output = {}) noexcept {
        const ObjectHandle target = output.IsNull() ? test.output.object : output;
        FakeContext context(test.scene, target, false);
        const bool failed = !ImportAnimationComposition(context, target, spec);
        return failed && context.failCount == 1 && context.failCode == code &&
               context.failDetail == detail && context.warnings.IsEmpty() &&
               test.Output()->slotTracks.IsEmpty() && test.Output()->skeleton.Handle().IsNull();
    };
    Allocator& allocator = test.env.allocator;
    constexpr AssetDiagnosticCode Setting = AssetDiagnosticCode::InvalidSetting;
    constexpr AssetDiagnosticCode Type = AssetDiagnosticCode::TypeMismatch;
    {
        SpecData data(allocator);
        CHECK(rejects(data.spec, Type, 0, test.scene.swing.object));
        data.spec.skeleton = AssetId{};
        CHECK(rejects(data.spec, Setting, 0));
        data.spec.skeleton = SwingAsset;
        CHECK(rejects(data.spec, Type, 0));
        data.spec.skeleton = MissingAsset;
        CHECK(rejects(data.spec, AssetDiagnosticCode::MissingDependency, 0));
    }

    {
        SpecData data(allocator);
        data.spec.tracks = {};
        CHECK(rejects(data.spec, Setting, 0));
    }

    {
        SpecData data(allocator);
        data.spec.sections = {};
        CHECK(rejects(data.spec, Setting, 0));
    }

    {
        // 세그먼트 번호는 모든 트랙을 이어 센다.
        SpecData data(allocator);
        data.second[0].clip = AssetId{};
        CHECK(rejects(data.spec, Setting, 2));
        data.second[0].clip = SkeletonAsset;
        CHECK(rejects(data.spec, Type, 3 + 2));
    }

    {
        SpecData data(allocator);
        data.curves[0].curve = nullptr;
        CHECK(rejects(data.spec, Setting, 0));
    }

    {
        SpecData data(allocator);
        data.spec.blendIn.customCurve = SwingAsset;
        CHECK(rejects(data.spec, Type, 1));
        data.spec.blendIn.customCurve = AssetId{};
        data.spec.blendOut.customCurve = SwingAsset;
        CHECK(rejects(data.spec, Type, 2));
        data.spec.blendOut.customCurve = CurveAsset;
        data.spec.blendOut.boneProfile = StringView("\xFF\xFE", 2);
        CHECK(rejects(data.spec, Setting, 2));
        data.spec.blendIn.boneProfile = StringView("\xFF\xFE", 2);
        CHECK(rejects(data.spec, Setting, 1));
    }

    {
        SpecData data(allocator);
        data.spec.timeStretchCurve = StringView("\xFF\xFE", 2);
        CHECK(rejects(data.spec, Setting, 3));
    }
}

// 재임포트: 트랙·섹션·커브·클립은 늘 명세 값이다. 이벤트와 재생 설정은 표시가 있을 때만 바뀐다.
TEST(AnimationCompositionImport_Reimport) {
    ImportScene test;
    REQUIRE(test.ready);
    CompositionScene& scene = test.scene;
    {
        SpecData data(test.env.allocator);
        FakeContext context(scene, test.output.object, false);
        REQUIRE(ImportAnimationComposition(context, test.output.object, data.spec));
    }

    const CompositionImportSegment segments[] = {{RecoverAsset, 0.0f, 0.25f, 1.0f, 1}};
    const CompositionImportTrack tracks[] = {{"DefaultSlot", segments}};
    const CompositionImportSection sections[] = {{"Only", 0.0f, ""}};
    AnimationCompositionImportSpec spec;
    spec.skeleton = SkeletonAsset;
    spec.tracks = tracks;
    spec.sections = sections;
    // 보존하면 명세의 커브 에셋을 열지 않는다(없는 에셋이어도 된다).
    spec.blendIn.customCurve = MissingAsset;
    FakeContext keeping(scene, test.output.object, true);
    AnimationCompositionDiagnostic issue;
    REQUIRE(ImportAnimationComposition(keeping, test.output.object, spec, &issue));
    // 스켈레톤과 클립 하나만 연다.
    CHECK(keeping.opened == 2 && keeping.failCount == 0);
    // 옛 이벤트가 새 길이(0.125초) 밖에 남는다.
    CHECK(issue.issue == AnimationCompositionIssue::Event);
    const AnimationComposition* made = test.Output();
    REQUIRE(made->clips.Size() == 1 && made->slotTracks.Size() == 1);
    CHECK(made->clips[0] == scene.recover.object && made->slotTracks[0].segments[0].clip == 0);
    CHECK(made->sections.Size() == 1 && made->curves.IsEmpty());
    CHECK(made->events.Size() == 2 && made->eventTracks.Size() == 2 && !made->autoBlendOut &&
          made->rateScale == 1.5f && made->blendOut.customCurve.Handle() == scene.curve.object &&
          made->blendOut.mode == CompositionBlendMode::Inertial &&
          made->blendOut.boneProfile == scene.N("SoftSpine") &&
          made->timeStretchCurve == scene.N("Glow"));

    spec.blendIn.customCurve = AssetId{};
    spec.replaceSettingsOnReimport = true;
    FakeContext replacing(scene, test.output.object, true);
    REQUIRE(ImportAnimationComposition(replacing, test.output.object, spec, &issue));
    CHECK(replacing.warnings.IsEmpty() && issue.issue == AnimationCompositionIssue::None);
    made = test.Output();
    CHECK(made->events.IsEmpty() && made->eventTracks.IsEmpty() && made->autoBlendOut &&
          made->rateScale == 1.0f && made->blendOutTriggerTime == -1.0f &&
          made->blendOut.easing == BlendEasing::Hermite &&
          made->blendOut.customCurve.Handle().IsNull() &&
          made->blendOut.mode == CompositionBlendMode::Standard &&
          made->blendOut.boneProfile.IsNone() && made->timeStretchCurve.IsNone());
}

} // namespace animation_composition_import_tests_file
