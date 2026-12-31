#include <Animation/Tests/BlendTestSupport.h>

#include <AnimationTools/AnimationBlendCook.h>
#include <AnimationTools/AnimationClipCook.h>
#include <AnimationTools/AnimationTypeHooks.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/PackageWriter.h>
#include <Base/Compiler.h>
#include <TestSupport/Test.h>

// 애니메이션 블렌드 쿠킹 시험이다(Docs/Design/AnimationBlend 3.2, 3.3절): 쿠킹 클립과 함께 로드한
// 쿠킹 블렌드가 검증을 통과, 규칙 위반·스켈레톤 없음·타입 거부, Build 의존, 처리기 등록.
using namespace rocks;
namespace animation_blend_cook_tests_file {

using namespace rocks::blend_test;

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
    BlendScene scene;
    MemoryBulkSource bulk;
    TargetProfile profile;
    AssetIndexEntry entry;
    AnimationBlendCookProcessor processor;
    bool ready = false;
};

} // namespace

// 쿠킹 패키지: 원본이 없는 쿠킹 클립(길이는 표본에서 구한다)과 함께 로드해도 검증을 통과한다. 한
// 장의 시간은 클립의 끝이고, 그 클립은 원본과 다른 frame rate로 쿠킹한다.
TEST(AnimationBlendCook_CookedPackage) {
    CookFixture fixture;
    REQUIRE(fixture.ready);
    BlendScene& scene = fixture.scene;
    scene.Blend()->samples[2].singleFrameTime = 1.0f;
#if ROCKS_WITH_EDITOR_DATA
    REQUIRE(scene.FillEditorFields());
#endif
    auto cookedRate = FrameRate::TryCreate(24, 1);
    REQUIRE(cookedRate);
    scene.Clip(scene.swing)->targetFrameRate.defaultRate = cookedRate.Value();
    Allocator& allocator = fixture.env.allocator;
    DefaultCookProcessor fallback;
    AnimationClipCookProcessor clipCook;
    CookedFile skeleton(allocator);
    CookedFile swing(allocator);
    CookedFile recover(allocator);
    CookedFile blend(allocator);
    REQUIRE(fixture.Cook(fallback, scene.skeleton, SkeletonPackageId, skeleton));
    REQUIRE(fixture.Cook(clipCook, scene.swing, SwingPackageId, swing));
    REQUIRE(fixture.Cook(clipCook, scene.recover, RecoverPackageId, recover));
    REQUIRE(fixture.Cook(fixture.processor, scene.blend, BlendPackageId, blend));
    CHECK(blend.warnings.IsEmpty());

    constexpr usize Count = 4;
    Array<uint8> files[Count] = {asset_test::Copy(allocator, skeleton.sink.Bytes()),
                                 asset_test::Copy(allocator, swing.sink.Bytes()),
                                 asset_test::Copy(allocator, recover.sink.Bytes()),
                                 asset_test::Copy(allocator, blend.sink.Bytes())};
    ObjectRegistry& target = *fixture.env.target;
    RootRef<Object> roots[Count];
    ObjectHandle handles[Count];
    REQUIRE(asset_test::LoadAll(fixture.env, target, files, PackageKind::Cooked, nullptr, roots,
                                handles));
    auto found = target.FindObject(target.OwnerAccess(), handles[Count - 1], StringView());
    REQUIRE(found);
    const AnimationBlend* loaded = asset_test::Pointer<AnimationBlend>(target, found.Value());
    REQUIRE(loaded != nullptr && loaded->clips.Size() == 2);
    const AnimationClip* clip = asset_test::Pointer<AnimationClip>(target, loaded->clips[1]);
    REQUIRE(clip != nullptr);
    CHECK(clip->source.frameCount == 0 && clip->playback.sampleCount == 16);
    const AnimationClip* resampled = asset_test::Pointer<AnimationClip>(target, loaded->clips[0]);
    REQUIRE(resampled != nullptr && loaded->samples.Size() > 2);
    CHECK(resampled->source.frameCount == 0 && resampled->playback.sampleCount == 25);
    CHECK(loaded->samples[2].clip == 0 && loaded->samples[2].singleFrameTime == 1.0f);
    CHECK(ValidateAnimationBlend(target, target.OwnerAccess(), *loaded));
#if ROCKS_WITH_EDITOR_DATA
    // 편집기 전용 값은 쿠킹한 패키지에 없다.
    CHECK(loaded->previewMesh.IsNull() && loaded->previewBaseClip.IsNull() &&
          loaded->analysis.IsEmpty() && loaded->samples[1].includeInAnalyzeAll &&
          !loaded->axes[0].snapToGrid);
#endif
}

// 실패: 규칙 위반은 그 위치, 비어 있는 스켈레톤은 MissingDependency, 다른 타입은 TypeMismatch다.
TEST(AnimationBlendCook_Failures) {
    CookFixture fixture;
    REQUIRE(fixture.ready);
    BlendScene& scene = fixture.scene;
    Allocator& allocator = fixture.env.allocator;
    scene.Blend()->samples[1].position.x = -1.0f;
    CookedFile invalid(allocator);
    CHECK(fixture.Cook(fixture.processor, scene.blend, BlendPackageId, invalid).Error() ==
          ErrorCode::InvalidArgument);
    CHECK(invalid.failure.code == AssetDiagnosticCode::InvalidAnimationBlend &&
          invalid.failure.detail == 1 &&
          invalid.failure.asset == asset_test::FixedId(BlendPackageId));
    CHECK(invalid.sink.Bytes().IsEmpty());
    scene.Blend()->samples[1].position.x = MaxSpeed;

    // 클립이 짧아지면 다시 쿠킹할 때 드러난다.
    scene.Clip(scene.swing)->source.frameCount = 10;
    CookedFile shorter(allocator);
    CHECK(!fixture.Cook(fixture.processor, scene.blend, BlendPackageId, shorter));
    CHECK(shorter.failure.code == AssetDiagnosticCode::InvalidAnimationBlend &&
          shorter.failure.detail == 2);
    scene.Clip(scene.swing)->source.frameCount = 30;

    CookedFile mismatch(allocator);
    CHECK(fixture.Cook(fixture.processor, scene.composition, CompositionPackageId, mismatch)
              .Error() == ErrorCode::TypeMismatch);
    CHECK(mismatch.failure.code == AssetDiagnosticCode::TypeMismatch);

    REQUIRE(scene.SetSkeleton(scene.blend.object, scene.Blend(), ObjectHandle{}));
    CookedFile missing(allocator);
    CHECK(!fixture.Cook(fixture.processor, scene.blend, BlendPackageId, missing));
    CHECK(missing.failure.code == AssetDiagnosticCode::MissingDependency);
}

// Build 의존: 스켈레톤과 두 클립이다. 비어 있는 클립은 건너뛴다(만들다 만 에셋도 저장해야 한다).
TEST(AnimationBlendCook_BuildDependencies) {
    CookFixture fixture;
    REQUIRE(fixture.ready);
    BlendScene& scene = fixture.scene;
    ObjectRegistry& registry = *fixture.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    AssetTypeHookTable table(fixture.env.allocator, fixture.env.types);
    Array<AssetTypeHookRegistration> tokens(fixture.env.allocator);
    REQUIRE(RegisterAnimationTypeHooks(nullptr, table, tokens));
    const TypeId type = GeneratedType<AnimationBlend>::Id();
    const AssetId id = asset_test::FixedId(BlendPackageId);
    AssetDependencySink full(fixture.env.allocator);
    REQUIRE(table.CollectBuildDependencies(registry, access, scene.blend.object, type, id, full));
    REQUIRE(full.Dependencies().Size() == 3);
    CHECK(full.Dependencies()[0].asset == asset_test::FixedId(SkeletonPackageId) &&
          full.Dependencies()[1].asset == asset_test::FixedId(SwingPackageId) &&
          full.Dependencies()[2].asset == asset_test::FixedId(RecoverPackageId));

    REQUIRE(asset_test::WithBorrow<AnimationBlend>(
        registry, scene.blend.object, [&](AnimationBlend& value) noexcept {
            return registry
                .SetReferenceAt(access, scene.blend.object, value.clips, 0, ObjectHandle{})
                .IsOk();
        }));
    AssetDependencySink partial(fixture.env.allocator);
    REQUIRE(
        table.CollectBuildDependencies(registry, access, scene.blend.object, type, id, partial));
    REQUIRE(partial.Dependencies().Size() == 2);
    CHECK(partial.Dependencies()[1].asset == asset_test::FixedId(RecoverPackageId));
}

// 처리기 등록과 정체성.
TEST(AnimationBlendCook_Registration) {
    CookFixture fixture;
    REQUIRE(fixture.ready);
    DefaultCookProcessor fallback;
    CookProcessorTable table(fixture.env.allocator, fixture.env.types, fallback);
    CHECK(RegisterAnimationBlendCookProcessor(nullptr, table).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(RegisterAnimationBlendCookProcessor(&fixture.processor, table));
    auto found = table.Find(TypeIdOf<AnimationBlend>());
    REQUIRE(found);
    CHECK(found.Value() == &fixture.processor &&
          fixture.processor.Identity().processor == AnimationBlendCookProcessorId.processor);
}

} // namespace animation_blend_cook_tests_file
