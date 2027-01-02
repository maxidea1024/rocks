#include <Animation/Tests/CompositionTestSupport.h>
#include <Animation/Tests/EventSettingsTestSupport.h>

#include "../../AssetDatabase/Tests/MemoryFileSystem.h"
#include "ChildCompositionTestSupport.h"

#include <AnimationTools/AnimationClipCook.h>
#include <AnimationTools/AnimationCompositionCook.h>
#include <AnimationTools/AnimationNameEditing.h>
#include <AnimationTools/AnimationSlotTag.h>
#include <AnimationTools/AnimationTypeHooks.h>
#include <AnimationTools/ChildAnimationCompositionTag.h>
#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetMount.h>
#include <AssetDatabase/ProjectLayout.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageTags.h>
#include <AssetRuntime/PackageWriter.h>
#include <Base/Compiler.h>
#include <TestSupport/Test.h>

// 애니메이션 컴포지션 쿠킹 시험이다(Docs/Design/AnimationComposition 4.3절 — ACM1): 쿠킹 클립과
// 함께 로드한 쿠킹 컴포지션이 검증을 통과, 규칙 위반·스켈레톤 없음·타입 거부, 클립과 스켈레톤의
// Build 의존, 처리기 등록.
using namespace rocks;
namespace animation_composition_cook_tests_file {

using namespace rocks::composition_test;

namespace {

struct CookedFile {
    explicit CookedFile(Allocator& allocator) noexcept : sink(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

struct CookFixture {
    CookFixture() noexcept
        : registered(env.Ready() && RegisterAnimationTypes(env.modules).IsOk()),
          scene(env, *env.source), bulk(env.allocator), profile(env.allocator),
          entry(env.allocator) {
        ready = registered && scene.ready && profile.id.TryAssign("Windows").IsOk();
    }

    Result<void> Cook(const CookProcessor& processor, const SceneAsset& asset, uint64 id,
                      CookedFile& out) noexcept {
        entry.id = asset_test::FixedId(id);
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = env.source.Get();
        context.access = env.source->OwnerAccess();
        context.package = asset.package;
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = &bulk;
        context.sink = &out.sink;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
        return processor.Cook(context);
    }

    asset_test::AssetEnv env;
    bool registered = false;
    CompositionScene scene;
    MemoryBulkSource bulk;
    TargetProfile profile;
    AssetIndexEntry entry;
    AnimationCompositionCookProcessor processor;
    bool ready = false;
};

} // namespace

// 쿠킹 패키지: 원본이 없는 쿠킹 클립(길이는 표본에서 구한다)과 함께 로드해도 검증을 통과한다.
TEST(AnimationCompositionCook_CookedPackage) {
    CookFixture fixture;
    REQUIRE(fixture.ready);
    CompositionScene& scene = fixture.scene;
    Allocator& allocator = fixture.env.allocator;
    REQUIRE(event_settings_test::RegisterSettings(fixture.env.modules) &&
            event_settings_test::AddAim(fixture.env.types, fixture.env.source->ObjectAllocator(),
                                        scene.Value()->events[1], scene.N("Door")));
    DefaultCookProcessor fallback;
    AnimationClipCookProcessor clipCook;
    CookedFile skeleton(allocator);
    CookedFile swing(allocator);
    CookedFile recover(allocator);
    CookedFile curve(allocator);
    CookedFile composition(allocator);
#if ROCKS_WITH_EDITOR_DATA
    // 편집기에서만 쓰는 연결 방법과 미리 보기 메시는 쿠킹 결과에 남지 않는다.
    constexpr uint64 PreviewMeshId = 0x8106;
    REQUIRE(scene.Value()->previewMesh.TryAssign(asset_test::FixedId(PreviewMeshId), StringView()));
    scene.Value()->sections[1].linkMethod = AnimationLinkMethod::Proportional;
    scene.Value()->sections[1].linkSlot = scene.N("UpperBody");
    scene.Value()->events[0].linkMethod = AnimationLinkMethod::Relative;
    scene.Value()->events[0].linkSlot = scene.N("UpperBody");
#endif
    REQUIRE(fixture.Cook(fallback, scene.skeleton, SkeletonPackageId, skeleton));
    REQUIRE(fixture.Cook(clipCook, scene.swing, SwingPackageId, swing));
    REQUIRE(fixture.Cook(clipCook, scene.recover, RecoverPackageId, recover));
    REQUIRE(fixture.Cook(fallback, scene.curve, CurvePackageId, curve));
    REQUIRE(fixture.Cook(fixture.processor, scene.composition, CompositionPackageId, composition));
    CHECK(composition.warnings.IsEmpty());

    constexpr usize Count = 5;
    Array<uint8> files[Count] = {asset_test::Copy(allocator, skeleton.sink.Bytes()),
                                 asset_test::Copy(allocator, swing.sink.Bytes()),
                                 asset_test::Copy(allocator, recover.sink.Bytes()),
                                 asset_test::Copy(allocator, curve.sink.Bytes()),
                                 asset_test::Copy(allocator, composition.sink.Bytes())};
    ObjectRegistry& target = *fixture.env.target;
    RootRef<Object> roots[Count];
    ObjectHandle handles[Count];
    REQUIRE(asset_test::LoadAll(fixture.env, target, files, PackageKind::Cooked, nullptr, roots,
                                handles));
    auto found = target.FindObject(target.OwnerAccess(), handles[Count - 1], StringView());
    REQUIRE(found);
    const AnimationComposition* loaded =
        asset_test::Pointer<AnimationComposition>(target, found.Value());
    REQUIRE(loaded != nullptr && loaded->clips.Size() == 2);
    const AnimationClip* clip = asset_test::Pointer<AnimationClip>(target, loaded->clips[1]);
    REQUIRE(clip != nullptr);
    CHECK(clip->source.frameCount == 0 && clip->playback.sampleCount == 16);
    CHECK(AnimationClipLength(*clip) == 0.5);
    CHECK(ValidateAnimationComposition(target, target.OwnerAccess(), *loaded));
    REQUIRE(loaded->events.Size() == 2);
    CHECK(loaded->events[0].settings.IsEmpty() &&
          event_settings_test::HasAim(loaded->events[1].settings, scene.N("Door")));
#if ROCKS_WITH_EDITOR_DATA
    CHECK(loaded->previewMesh.IsNull());
    CHECK(loaded->sections[1].name == scene.N("Loop") &&
          loaded->sections[1].linkMethod == AnimationLinkMethod::Absolute &&
          loaded->sections[1].linkSlot.IsNone());
    CHECK(loaded->events[0].name == scene.N("Combo") &&
          loaded->events[0].linkMethod == AnimationLinkMethod::Absolute &&
          loaded->events[0].linkSlot.IsNone());
#endif
}

// 실패: 규칙 위반은 그 위치, 비어 있는 스켈레톤은 MissingDependency, 다른 타입은 TypeMismatch다.
TEST(AnimationCompositionCook_Failures) {
    CookFixture fixture;
    REQUIRE(fixture.ready);
    CompositionScene& scene = fixture.scene;
    Allocator& allocator = fixture.env.allocator;
    scene.Value()->sections[1].startTime = 0.0f;
    CookedFile invalid(allocator);
    CHECK(
        fixture.Cook(fixture.processor, scene.composition, CompositionPackageId, invalid).Error() ==
        ErrorCode::InvalidArgument);
    CHECK(invalid.failure.code == AssetDiagnosticCode::InvalidAnimationComposition &&
          invalid.failure.detail == 1 &&
          invalid.failure.asset == asset_test::FixedId(CompositionPackageId));
    CHECK(invalid.sink.Bytes().IsEmpty());
    scene.Value()->sections[1].startTime = 0.5f;

    // 클립이 짧아지면 다시 쿠킹할 때 드러난다.
    scene.Clip(scene.swing)->source.frameCount = 15;
    CookedFile shorter(allocator);
    CHECK(!fixture.Cook(fixture.processor, scene.composition, CompositionPackageId, shorter));
    CHECK(shorter.failure.code == AssetDiagnosticCode::InvalidAnimationComposition);
    scene.Clip(scene.swing)->source.frameCount = 30;

    CookedFile mismatch(allocator);
    CHECK(fixture.Cook(fixture.processor, scene.swing, SwingPackageId, mismatch).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(mismatch.failure.code == AssetDiagnosticCode::TypeMismatch);

    REQUIRE(scene.SetSkeleton(scene.composition.object, scene.Value(), ObjectHandle{}));
    CookedFile missing(allocator);
    CHECK(!fixture.Cook(fixture.processor, scene.composition, CompositionPackageId, missing));
    CHECK(missing.failure.code == AssetDiagnosticCode::MissingDependency);
}

// 이벤트의 설정이 규칙을 어기면 쿠킹하지 않는다. 스켈레톤의 본까지 본다(8.8절).
TEST(AnimationCompositionCook_EventSettingsRule) {
    CookFixture fixture;
    REQUIRE(fixture.ready);
    CompositionScene& scene = fixture.scene;
    Allocator& allocator = fixture.env.allocator;
    REQUIRE(event_settings_test::RegisterSettings(fixture.env.modules) &&
            event_settings_test::AddAim(fixture.env.types, fixture.env.source->ObjectAllocator(),
                                        scene.Value()->events[1], scene.N("nowhere")));
    const event_settings_test::RuleScope rule(TypeIdOf<event_settings_test::AimEventSettings>(),
                                              &event_settings_test::CheckAim);
    REQUIRE(rule.added);
    CookedFile rejected(allocator);
    CHECK(fixture.Cook(fixture.processor, scene.composition, CompositionPackageId, rejected)
              .Error() == ErrorCode::InvalidArgument);
    CHECK(rejected.failure.code == AssetDiagnosticCode::InvalidAnimationComposition &&
          rejected.failure.detail == 1 &&
          rejected.failure.asset == asset_test::FixedId(CompositionPackageId));
    CHECK(rejected.sink.Bytes().IsEmpty());

    scene.Value()->events[1].settings.Get<event_settings_test::AimEventSettings>()->target =
        scene.N("spine");
    CookedFile accepted(allocator);
    CHECK(fixture.Cook(fixture.processor, scene.composition, CompositionPackageId, accepted));
    CHECK(!accepted.sink.Bytes().IsEmpty());
}

// 커브와 이벤트의 이름이 태그가 된다. 가리키는 커브가 없는 timeStretchCurve도 커브로 센다.
TEST(AnimationCompositionCook_TagsNames) {
    CookFixture fixture;
    REQUIRE(fixture.ready);
    ObjectRegistry& registry = *fixture.env.source;
    NamePool& names = *registry.Names();
    AssetTypeHookTable table(fixture.env.allocator, fixture.env.types);
    Array<AssetTypeHookRegistration> tokens(fixture.env.allocator);
    REQUIRE(RegisterAnimationTypeHooks(nullptr, table, tokens));
    AnimationComposition& value = *fixture.scene.Value();
    value.events.Clear();
    value.curves.Clear();
    ClipEvent event;
    event.name = Intern(names, "Hit");
    ClipCurve curve(registry.ObjectAllocator());
    curve.name = Intern(names, "Smile");
    REQUIRE(value.events.TryPushBack(Move(event)) && value.curves.TryPushBack(Move(curve)));
    value.timeStretchCurve = Intern(names, "Stretch");
    AssetTagSink sink(fixture.env.allocator);
    REQUIRE(table.CollectTags(registry, registry.OwnerAccess(), fixture.scene.composition.object,
                              GeneratedType<AnimationComposition>::Id(),
                              asset_test::FixedId(CompositionPackageId), sink));
    REQUIRE(sink.Tags().Size() == 3u + value.slotTracks.Size());
    CHECK(sink.Tags()[0].key.View() == AnimationNameTagKey(AnimationNameKind::Curve) &&
          sink.Tags()[0].value.View() == "Smile" && sink.Tags()[1].value.View() == "Stretch");
    CHECK(sink.Tags()[2].key.View() == AnimationNameTagKey(AnimationNameKind::Notify) &&
          sink.Tags()[2].value.View() == "Hit");
    CHECK(value.slotTracks.Size() > 0 && sink.Tags()[3].key.View() == AnimationSlotTagKey);

    // 쓰는 슬롯이 없어도 태그가 남는다.
    value.slotTracks.Clear();
    AssetTagSink empty(fixture.env.allocator);
    REQUIRE(table.CollectTags(registry, registry.OwnerAccess(), fixture.scene.composition.object,
                              GeneratedType<AnimationComposition>::Id(),
                              asset_test::FixedId(CompositionPackageId), empty));
    REQUIRE(empty.Tags().Size() == 4u);
    CHECK(empty.Tags()[3].key.View() == AnimationSlotTagKey &&
          empty.Tags()[3].value.View() == NoAnimationSlotTagValue);
    tokens.Clear();
}

// Build 의존: 컴포지션은 스켈레톤, 두 클립, Custom 블렌드 커브다. 비어 있는 클립과 커브는
// 건너뛴다(만들다 만 에셋도 저장해야 한다). 클립은 스켈레톤과 가산 기준 클립이다.
TEST(AnimationCompositionCook_BuildDependencies) {
    CookFixture fixture;
    REQUIRE(fixture.ready);
    CompositionScene& scene = fixture.scene;
    ObjectRegistry& registry = *fixture.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    AssetTypeHookTable table(fixture.env.allocator, fixture.env.types);
    Array<AssetTypeHookRegistration> tokens(fixture.env.allocator);
    REQUIRE(RegisterAnimationTypeHooks(nullptr, table, tokens));
    CHECK(tokens.Size() == 5);
    const TypeId type = GeneratedType<AnimationComposition>::Id();
    const AssetId id = asset_test::FixedId(CompositionPackageId);
    AssetDependencySink full(fixture.env.allocator);
    REQUIRE(
        table.CollectBuildDependencies(registry, access, scene.composition.object, type, id, full));
    REQUIRE(full.Dependencies().Size() == 4);
    CHECK(full.Dependencies()[0].asset == asset_test::FixedId(SkeletonPackageId) &&
          full.Dependencies()[1].asset == asset_test::FixedId(SwingPackageId) &&
          full.Dependencies()[2].asset == asset_test::FixedId(RecoverPackageId) &&
          full.Dependencies()[3].asset == asset_test::FixedId(CurvePackageId));

    // 기준 클립은 컴포지션이 아니라 그것을 가리키는 클립의 의존이다. Custom이 아닌 블렌드의 커브는
    // 의존이 아니다.
    SceneAsset base;
    REQUIRE(scene.CreateClip(BasePackageId, 30, 1.0f, base));
    REQUIRE(scene.MakeAdditive(scene.swing, AdditiveBasePose::Scaled, base.object));
    scene.Value()->blendOut.easing = BlendEasing::Linear;
    AssetDependencySink additive(fixture.env.allocator);
    REQUIRE(table.CollectBuildDependencies(registry, access, scene.composition.object, type, id,
                                           additive));
    REQUIRE(additive.Dependencies().Size() == 3);
    CHECK(additive.Dependencies()[1].asset == asset_test::FixedId(SwingPackageId) &&
          additive.Dependencies()[2].asset == asset_test::FixedId(RecoverPackageId));
    const AssetId swingId = asset_test::FixedId(SwingPackageId);
    AssetDependencySink scaled(fixture.env.allocator);
    REQUIRE(table.CollectBuildDependencies(registry, access, scene.swing.object, ClipType(),
                                           swingId, scaled));
    REQUIRE(scaled.Dependencies().Size() == 2);
    CHECK(scaled.Dependencies()[0].asset == asset_test::FixedId(SkeletonPackageId) &&
          scaled.Dependencies()[1].asset == asset_test::FixedId(BasePackageId));
    // 기준 클립을 쓰지 않는 기준 pose면 참조가 남아 있어도 의존이 아니다.
    REQUIRE(scene.MakeAdditive(scene.swing, AdditiveBasePose::RefPose, base.object));
    AssetDependencySink referencePose(fixture.env.allocator);
    REQUIRE(table.CollectBuildDependencies(registry, access, scene.swing.object, ClipType(),
                                           swingId, referencePose));
    CHECK(referencePose.Dependencies().Size() == 1);

    REQUIRE(asset_test::WithBorrow<AnimationComposition>(
        registry, scene.composition.object, [&](AnimationComposition& value) noexcept {
            return registry
                .SetReferenceAt(access, scene.composition.object, value.clips, 0, ObjectHandle{})
                .IsOk();
        }));
    AssetDependencySink partial(fixture.env.allocator);
    REQUIRE(table.CollectBuildDependencies(registry, access, scene.composition.object, type, id,
                                           partial));
    CHECK(partial.Dependencies().Size() == 2);
    // 뒤의 등록(컴포지션)만 겹쳐도 앞의 등록이 남지 않는다.
    tokens.Clear();
    AssetTypeHooks marker;
    marker.buildDependencies = [](const AssetTypeHookContext&, AssetDependencySink&) noexcept {
        return Result<void>::Success();
    };
    auto occupied = table.Register(type, marker);
    REQUIRE(occupied);
    CHECK(RegisterAnimationTypeHooks(nullptr, table, tokens).Error() == ErrorCode::AlreadyExists);
    CHECK(tokens.IsEmpty());
    CHECK(table.Register(TypeIdOf<AnimationAsset>(), marker));
    CHECK(table.Register(ClipType(), marker));
}

#if ROCKS_WITH_EDITOR_DATA
namespace {

// package를 그 타입 hook의 태그와 함께 저장해 files에 더한다.
bool AddEditorFile(CookFixture& fixture, const AssetTypeHookTable& table, const SceneAsset& asset,
                   TypeId type, uint64 id, StringView name,
                   asset_database_test::MemoryFileSystem& files) noexcept {
    ObjectRegistry& registry = *fixture.env.source;
    Allocator& allocator = fixture.env.allocator;
    AssetTagSink sink(allocator);
    Array<PackageTagInput> inputs(allocator);
    if (!table.CollectTags(registry, registry.OwnerAccess(), asset.object, type,
                           asset_test::FixedId(id), sink)) {
        return false;
    }

    for (const PackageTag& tag : sink.Tags()) {
        if (!inputs.TryPushBack(PackageTagInput{tag.key.View(), tag.value.View()})) {
            return false;
        }
    }

    const auto encoded = WritePackageTags(allocator, inputs.View());
    if (!encoded) {
        return false;
    }

    PackageWriteOptions options = asset_test::EditorOptions();
    options.tags = encoded.Value().View();
    const Array<uint8> bytes = asset_test::Write(allocator, registry, asset.package, options);
    return !bytes.IsEmpty() && files.AddFile(name, bytes.View());
}

bool Contains(Span<const AssetId> assets, uint64 id) noexcept {
    bool isFound = false;
    for (const AssetId asset : assets) {
        isFound = isFound || asset == asset_test::FixedId(id);
    }

    return isFound;
}

} // namespace

// 파생 컴포지션: 합친 내용을 쿠킹하고, 성공하든 실패하든 자식을 비운다.
TEST(AnimationCompositionCook_Child) {
    using namespace rocks::child_composition_test;
    CookFixture fixture;
    REQUIRE(fixture.ready);
    CompositionScene& scene = fixture.scene;
    Allocator& allocator = fixture.env.allocator;
    ObjectRegistry& registry = *fixture.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    SceneAsset child;
    SceneAsset heavy;
    SceneAsset blank;
    REQUIRE(scene.Create<AnimationComposition>(ChildPackageId, child) &&
            scene.Create<AnimationComposition>(OtherPackageId, blank) &&
            scene.CreateClip(HeavyPackageId, 60, 1.0f, heavy));
    AnimationComposition& value =
        *asset_test::Pointer<AnimationComposition>(registry, child.object);
    AnimationComposition& empty =
        *asset_test::Pointer<AnimationComposition>(registry, blank.object);
    REQUIRE(scene.SetSkeleton(blank.object, &empty, scene.skeleton.object) &&
            scene.SetSkeleton(child.object, &value, scene.skeleton.object) &&
            registry.SetReference(access, child.object, value.parent, scene.composition.object) &&
            registry.AddElement(access, child.object, value.substitutions) &&
            value.substitutions[0].source.TryAssign(asset_test::FixedId(SwingPackageId),
                                                    StringView()) &&
            registry.SetElementReference(access, child.object, value.substitutions, 0,
                                         value.substitutions[0].target, heavy.object));

    DefaultCookProcessor fallback;
    AnimationClipCookProcessor clipCook;
    CookedFile skeleton(allocator);
    CookedFile swapped(allocator);
    CookedFile recover(allocator);
    CookedFile curve(allocator);
    CookedFile cooked(allocator);
    REQUIRE(fixture.Cook(fallback, scene.skeleton, SkeletonPackageId, skeleton));
    REQUIRE(fixture.Cook(clipCook, heavy, HeavyPackageId, swapped));
    REQUIRE(fixture.Cook(clipCook, scene.recover, RecoverPackageId, recover));
    REQUIRE(fixture.Cook(fallback, scene.curve, CurvePackageId, curve));
    REQUIRE(fixture.Cook(fixture.processor, child, ChildPackageId, cooked));
    CHECK(DifferentField(empty, value) == StringView() &&
          value.parent.Handle() == scene.composition.object && value.substitutions.Size() == 1);

    // 부모와 바뀐 클립 없이 로드된다.
    constexpr usize Count = 5;
    Array<uint8> files[Count] = {asset_test::Copy(allocator, skeleton.sink.Bytes()),
                                 asset_test::Copy(allocator, swapped.sink.Bytes()),
                                 asset_test::Copy(allocator, recover.sink.Bytes()),
                                 asset_test::Copy(allocator, curve.sink.Bytes()),
                                 asset_test::Copy(allocator, cooked.sink.Bytes())};
    ObjectRegistry& target = *fixture.env.target;
    RootRef<Object> roots[Count];
    ObjectHandle handles[Count];
    REQUIRE(asset_test::LoadAll(fixture.env, target, files, PackageKind::Cooked, nullptr, roots,
                                handles));
    const auto found = target.FindObject(target.OwnerAccess(), handles[Count - 1], StringView());
    REQUIRE(found);
    const AnimationComposition& loaded =
        *asset_test::Pointer<AnimationComposition>(target, found.Value());
    CHECK(!IsChildAnimationComposition(loaded) && loaded.substitutions.IsEmpty());
    REQUIRE(loaded.clips.Size() == 2 && loaded.slotTracks.Size() == 2);
    CHECK(loaded.slotTracks[0].segments[0].clipEndTime == 2.0f &&
          loaded.slotTracks[0].segments[0].playRate == 2.0f);
    CHECK(loaded.sections.Size() == 3 && loaded.events.Size() == 2);
    CHECK(ValidateAnimationComposition(target, target.OwnerAccess(), loaded));

    // 합친 내용이 규칙을 어긴다.
    scene.Value()->rateScale = ClipNaN();
    CookedFile invalid(allocator);
    CHECK(fixture.Cook(fixture.processor, child, ChildPackageId, invalid).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(invalid.failure.code == AssetDiagnosticCode::InvalidAnimationComposition &&
          invalid.sink.Bytes().IsEmpty() && DifferentField(empty, value) == StringView());
    scene.Value()->rateScale = 1.0f;

    // 쓸 수 없는 바꾸기와 부모다.
    scene.Clip(heavy)->rateScale = 0.0f;
    CookedFile substitution(allocator);
    CHECK(!fixture.Cook(fixture.processor, child, ChildPackageId, substitution));
    CHECK(substitution.failure.code == AssetDiagnosticCode::InvalidAnimationComposition &&
          substitution.sink.Bytes().IsEmpty() && DifferentField(empty, value) == StringView());
    scene.Clip(heavy)->rateScale = 1.0f;
    REQUIRE(registry.SetReference(access, child.object, value.parent, child.object));
    CookedFile parent(allocator);
    CHECK(!fixture.Cook(fixture.processor, child, ChildPackageId, parent));
    CHECK(parent.failure.code == AssetDiagnosticCode::InvalidAnimationComposition &&
          parent.sink.Bytes().IsEmpty() && DifferentField(empty, value) == StringView());
}

// 파생 컴포지션의 의존: 부모와 대신 쓰는 클립이 Build 의존이다. 쿠킹할 대상은 지금의 부모에서
// 읽으므로, 자식을 다시 저장하지 않아도 부모가 새로 쓰는 클립이 들어간다.
TEST(AnimationCompositionCook_ChildDependencies) {
    using namespace rocks::child_composition_test;
    using asset_database_test::MemoryFileSystem;
    CookFixture fixture;
    REQUIRE(fixture.ready);
    CompositionScene& scene = fixture.scene;
    Allocator& allocator = fixture.env.allocator;
    ObjectRegistry& registry = *fixture.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    AssetTypeHookTable table(allocator, fixture.env.types);
    Array<AssetTypeHookRegistration> tokens(allocator);
    REQUIRE(RegisterAnimationTypeHooks(nullptr, table, tokens));
    const TypeId type = GeneratedType<AnimationComposition>::Id();
    SceneAsset child;
    SceneAsset heavy;
    SceneAsset quick;
    REQUIRE(scene.Create<AnimationComposition>(ChildPackageId, child) &&
            scene.CreateClip(HeavyPackageId, 60, 1.0f, heavy) &&
            scene.CreateClip(QuickPackageId, 3, 1.0f, quick));
    AnimationComposition& value =
        *asset_test::Pointer<AnimationComposition>(registry, child.object);
    REQUIRE(scene.SetSkeleton(child.object, &value, scene.skeleton.object) &&
            registry.SetReference(access, child.object, value.parent, scene.composition.object) &&
            registry.AddElement(access, child.object, value.substitutions) &&
            registry.AddElement(access, child.object, value.substitutions) &&
            value.substitutions[1].source.TryAssign(asset_test::FixedId(SwingPackageId),
                                                    StringView()) &&
            registry.SetElementReference(access, child.object, value.substitutions, 1,
                                         value.substitutions[1].target, heavy.object));
    AssetDependencySink build(allocator);
    REQUIRE(table.CollectBuildDependencies(registry, access, child.object, type,
                                           asset_test::FixedId(ChildPackageId), build));
    REQUIRE(build.Dependencies().Size() == 3);
    CHECK(build.Dependencies()[0].asset == asset_test::FixedId(SkeletonPackageId) &&
          build.Dependencies()[1].asset == asset_test::FixedId(CompositionPackageId) &&
          build.Dependencies()[2].asset == asset_test::FixedId(HeavyPackageId));

    // 지금의 부모와 자식을 저장하고 id인 것의 의존을 구한다.
    const auto collect = [&](uint64 id, Array<AssetId>& out) noexcept {
        ProjectLayout layout(allocator);
        if (!layout.Initialize(asset_database_test::MemoryRoot, StringView())) {
            return false;
        }

        MemoryFileSystem files(allocator, layout.ContentDirectory(AssetMount::Game));
        AssetIndex index(allocator, layout);
        if (!files.Ready() ||
            !AddEditorFile(fixture, table, scene.composition, type, CompositionPackageId,
                           "Parent.rasset", files) ||
            !AddEditorFile(fixture, table, child, type, ChildPackageId, "Child.rasset", files) ||
            !index.Rebuild(files, PackageReadOptions{})) {
            return false;
        }

        const auto entry = index.FindById(asset_test::FixedId(id));
        return entry &&
               fixture.processor.AppendIndexedCookDependencies(*entry.Value(), index, out).IsOk();
    };
    Array<AssetId> targets(allocator);
    REQUIRE(collect(ChildPackageId, targets));
    CHECK(Contains(targets.View(), HeavyPackageId) && Contains(targets.View(), RecoverPackageId) &&
          Contains(targets.View(), CurvePackageId) && !Contains(targets.View(), SwingPackageId) &&
          !Contains(targets.View(), QuickPackageId) &&
          !Contains(targets.View(), CompositionPackageId));

    // 부모만 새 클립을 쓴다.
    REQUIRE(AddAnimationCompositionClip(registry, access, scene.composition.object, quick.object));
    targets.Clear();
    REQUIRE(collect(ChildPackageId, targets));
    CHECK(Contains(targets.View(), QuickPackageId) && !Contains(targets.View(), SwingPackageId));

    // 부모가 없는 컴포지션은 더하지 않는다.
    targets.Clear();
    REQUIRE(collect(CompositionPackageId, targets));
    CHECK(targets.IsEmpty());
    REQUIRE(registry.SetReference(access, child.object, value.parent, ObjectHandle{}));
    REQUIRE(collect(ChildPackageId, targets));
    CHECK(targets.IsEmpty());
    AssetDependencySink independent(allocator);
    REQUIRE(table.CollectBuildDependencies(registry, access, child.object, type,
                                           asset_test::FixedId(ChildPackageId), independent));
    CHECK(independent.Dependencies().Size() == 1);
    tokens.Clear();
}
#endif // ROCKS_WITH_EDITOR_DATA

// 처리기 등록과 정체성.
TEST(AnimationCompositionCook_Registration) {
    CookFixture fixture;
    REQUIRE(fixture.ready);
    DefaultCookProcessor fallback;
    CookProcessorTable table(fixture.env.allocator, fixture.env.types, fallback);
    CHECK(RegisterAnimationCompositionCookProcessor(nullptr, table).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(RegisterAnimationCompositionCookProcessor(&fixture.processor, table));
    auto found = table.Find(TypeIdOf<AnimationComposition>());
    REQUIRE(found);
    CHECK(found.Value() == &fixture.processor &&
          fixture.processor.Identity().processor == AnimationCompositionCookProcessorId.processor);
}

} // namespace animation_composition_cook_tests_file
