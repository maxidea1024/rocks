#include "FontManagerRig.h"

#include <Base/InitializerList.h>
#include <Localization/CultureTag.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 글꼴 에셋을 실행용 조합 기술로 바꾸는 시험이다(Docs/Design/Font 13.8절 C). 글꼴 라이브러리를 쓰지
// 않으므로 원본은 아무 byte다.
using namespace rocks;
namespace font_asset_provider_tests_file {

namespace {

using asset_test::FixedId;
using font_test::CookedAsset;
using font_test::CookFace;
using font_test::CookFont;
using font_test::FontAssetScene;
using font_test::FontManagerRig;
using font_test::FontRigOptions;
using font_test::SavedFonts;
using Policy = FontLoadingPolicy;
using Placement = PackageBulkPlacement;
using DataKind = text::FontFaceDataKind;

// 해시 블록 셋에 걸친다.
constexpr usize SourceBytes = 150'000;
constexpr uint64 SecondFacePackage = 0x0f11;
constexpr uint64 SecondFontPackage = 0x0f13;

// 글꼴 원본인 척하는 byte다.
struct Source {
    explicit Source(uint32 seed = 1) noexcept : bytes(allocator) {
        asset_test::FillIncompressible(bytes, SourceBytes, seed);
    }

    Span<const uint8> View() const noexcept {
        return bytes.View();
    }

    SystemAllocator allocator;
    Array<uint8> bytes;
};

// face 하나를 "Regular"로 쓰는 글꼴의 장면이다.
struct SimpleFont : FontAssetScene {
    explicit SimpleFont(Policy policy = Policy::LazyLoad) noexcept {
        if (ready) {
            EditFace().loadingPolicy = policy;
            AddDefaultEntry("Regular");
        }
    }
};

const text::FontFaceDesc& FirstFace(const UniquePtr<ResolvedFontSpec>& spec) noexcept {
    return spec->Composite().defaultTypeface[0].face;
}

const text::FontFaceData& FirstData(const UniquePtr<ResolvedFontSpec>& spec) noexcept {
    return *FirstFace(spec).data;
}

ErrorCode LoadError(const text::FontFaceData& data) noexcept {
    auto loaded = data.Load();
    return loaded ? ErrorCode::None : loaded.Error();
}

bool Holds(const text::FontFaceData& data, Span<const uint8> expected) noexcept {
    auto loaded = data.Load();
    return loaded && asset_test::SameBytes(loaded.Value(), expected);
}

// Stream 자료의 [offset, offset + size)가 expected의 그 자리와 같은지다.
bool ReadsPart(const text::FontFaceData& data, Span<const uint8> expected, usize offset,
               usize size) noexcept {
    SystemAllocator allocator;
    Array<uint8> bytes(allocator);
    return bytes.TryResize(size) && data.BeginReads() && data.Read(offset, bytes.View()) &&
           asset_test::SameBytes(bytes.View(), expected.Slice(offset, size));
}

ErrorCode ResolveError(FontAssetProvider& provider, const AssetLease& lease) noexcept {
    auto spec = provider.Resolve(lease);
    return spec ? ErrorCode::None : spec.Error();
}

} // namespace

// 읽는 방법은 패키지와 정책이 정한다. 처음 쓸 때까지 sidecar를 읽지 않고, 에셋이 내려간 뒤에도
// 읽는다.
TEST(FontAssetProvider_ReadsAsThePackageAndPolicySay) {
    struct Row {
        Placement placement;
        Policy policy;
        bool hasSource;
        DataKind kind;
    };
    const Row rows[] = {
        {Placement::Package, Policy::LazyLoad, true, DataKind::Memory},
        {Placement::Package, Policy::Stream, true, DataKind::Memory},
        {Placement::Sidecar, Policy::LazyLoad, true, DataKind::Deferred},
        {Placement::Sidecar, Policy::Inline, true, DataKind::Deferred},
        {Placement::Sidecar, Policy::Stream, true, DataKind::Stream},
        {Placement::Package, Policy::LazyLoad, false, DataKind::Absent},
        {Placement::Package, Policy::Stream, false, DataKind::Absent},
    };
    const Source source;
    for (const Row& row : rows) {
        SimpleFont scene(row.policy);
        const CookedAsset assets[] = {
            CookFace(scene, row.hasSource ? source.View() : Span<const uint8>(), row.placement),
            CookFont(scene)};
        REQUIRE(scene.ready);
        FontManagerRig rig;
        REQUIRE(rig.Start(assets));
        FontAssetProvider provider(rig.env.allocator, rig.Manager());
        const UniquePtr<ResolvedFontSpec> spec = rig.Resolve(provider);
        REQUIRE(spec);
        REQUIRE(rig.Drain());
        CHECK(!rig.rig.IsLoaded(FontAssetScene::FacePackage));
        CHECK(rig.streamed.reads == 0 && provider.LiveFaceCount() == 1);

        const text::FontFaceData& data = FirstData(spec);
        REQUIRE(data.Kind() == row.kind);
        CHECK(data.ByteCount() == (row.hasSource ? SourceBytes : 0));
        if (row.kind == DataKind::Absent) {
            CHECK(LoadError(data) == ErrorCode::Unsupported);
            continue;
        }

        if (row.kind == DataKind::Stream) {
            CHECK(LoadError(data) == ErrorCode::Unsupported);
            CHECK(ReadsPart(data, source.View(), 100, 16));
            CHECK(rig.streamed.reads == 1);
            // 이미 읽은 블록은 다시 읽지 않는다.
            CHECK(ReadsPart(data, source.View(), 300, 16) && rig.streamed.reads == 1);
            CHECK(ReadsPart(data, source.View(), 0, SourceBytes));
        } else {
            CHECK(Holds(data, source.View()));
        }

        // 전체를 가진 자료는 다시 읽지 않는다. Stream은 처음 읽은 블록만 가지고 있다.
        const uint32 reads = rig.streamed.reads;
        CHECK((reads == 0) == (row.kind == DataKind::Memory));
        CHECK(row.kind == DataKind::Stream ? ReadsPart(data, source.View(), 200, 16)
                                           : Holds(data, source.View()));
        CHECK(rig.streamed.reads == reads);

        // 기다린 읽기는 FontFace의 이름으로 남는다.
        AssetManagerSnapshot snapshot(rig.env.allocator);
        REQUIRE(rig.Manager().Describe(snapshot));
        const AssetLoaderSnapshot& loader = snapshot.loader;
        if (reads != 0) {
            REQUIRE(loader.recentSyncWaitCount != 0);
            const AssetLoaderSyncWait& last =
                loader.recentSyncWaits[loader.recentSyncWaitCount - 1];
            CHECK(last.asset == FixedId(FontAssetScene::FacePackage));
            CHECK(StringView(last.site) == "FontAssetSource::Read");
        }
    }
}

// 조합의 모든 값이 옮겨지고, 같은 FontFace는 자료 하나를 함께 쓴다.
TEST(FontAssetProvider_CopiesTheComposite) {
    const Source source;
    SimpleFont scene;
    REQUIRE(scene.ready);
    FontFace& face = scene.EditFace();
    face.hinting = FontHinting::AutoLight;
    face.layoutMethod = FontLayoutMethod::BoundingBox;
    face.overrideAscent = true;
    face.ascentOverride = 20;
    face.descentOverride = 30;
    face.distanceField.enabled = true;
    scene.AddDefaultEntry("Bold", 2);
    CompositeFontDesc& composite = scene.EditFont().compositeFont;
    scene.AddEntry<Font>(scene.font, composite.fallbackTypeface.typeface, "Any", scene.face, 1);
    composite.fallbackTypeface.scalingFactor = 0.5f;
    const ObjectHandle hangul = scene.AddSub("Hangul");
    const ObjectHandle kana = scene.AddSub("Kana");
    REQUIRE(scene.ready);
    scene.AddEntry<FontSubTypeface>(hangul, scene.EditSub(hangul).typeface, "Regular", scene.face,
                                    3);
    scene.AddEntry<FontSubTypeface>(kana, scene.EditSub(kana).typeface, "Regular", scene.face, 4);
    FontSubTypeface& sub = scene.EditSub(hangul);
    sub.scalingFactor = 1.25f;
    REQUIRE(sub.characterRanges.TryPushBack(FontCodePointRange(0xAC00, 0xD7A3)));
    REQUIRE(sub.characterRanges.TryPushBack(FontCodePointRange(0x1100, 0x11FF)));
    REQUIRE(sub.cultures.TryPushBack(scene.Intern("ko")));
    REQUIRE(sub.cultures.TryPushBack(scene.Intern("ko-KP")));
    REQUIRE(scene.EditSub(kana).characterRanges.TryPushBack(FontCodePointRange(0x3040, 0x30FF)));

    // 같은 face를 쓰는 다른 글꼴이다.
    RootRef<Object> secondPackage;
    ObjectHandle secondFont;
    REQUIRE(scene.AddPackage(SecondFontPackage, TypeIdOf<Font>(), secondPackage, secondFont));
    Font* second = asset_test::Pointer<Font>(scene.Registry(), secondFont);
    REQUIRE(second != nullptr);
    scene.AddEntry<Font>(secondFont, second->compositeFont.defaultTypeface, "Other", scene.face);
    const CookedAsset assets[] = {CookFace(scene, source.View(), Placement::Sidecar),
                                  CookFont(scene),
                                  CookFont(scene, SecondFontPackage, secondPackage.Handle())};
    REQUIRE(scene.ready);

    FontManagerRig rig;
    REQUIRE(rig.Start(assets));
    FontAssetProvider provider(rig.env.allocator, rig.Manager());
    UniquePtr<ResolvedFontSpec> spec = rig.Resolve(provider);
    REQUIRE(spec);
    REQUIRE(rig.Drain());
    CHECK(!spec->UsesHostDefault());
    const text::CompositeFontSpec& made = spec->Composite();
    const text::FontFaceData* shared = FirstFace(spec).data.Get();
    const auto holds = [&](Span<const text::CompositeTypefaceEntry> typeface, usize index,
                           StringView name, int32 subFace) noexcept {
        if (index >= typeface.Size()) {
            return false;
        }

        const text::CompositeTypefaceEntry& entry = typeface[index];
        const text::FontFaceDesc& desc = entry.face;
        return entry.name == name && desc.subFaceIndex == subFace && desc.data.Get() == shared &&
               desc.hinting == text::FontHinting::AutoLight &&
               desc.layoutMethod == text::FontLayoutMethod::BoundingBox && desc.overrideAscent &&
               desc.ascentOverride == 20 && !desc.overrideDescent && desc.descentOverride == 0 &&
               desc.distanceField.enabled;
    };
    CHECK(made.defaultTypeface.Size() == 2 && holds(made.defaultTypeface, 0, "Regular", 0) &&
          holds(made.defaultTypeface, 1, "Bold", 2));
    CHECK(made.fallbackTypeface.Size() == 1 && holds(made.fallbackTypeface, 0, "Any", 1));
    CHECK(made.fallbackScalingFactor == 0.5f && made.lastResort.data.Get() == nullptr);
    REQUIRE(made.subTypefaces.Size() == 2);
    const text::CompositeSubTypeface& korean = made.subTypefaces[0];
    CHECK(korean.typeface.Size() == 1 && holds(korean.typeface, 0, "Regular", 3));
    CHECK(korean.scalingFactor == 1.25f);
    REQUIRE(korean.ranges.Size() == 2 && korean.cultures.Size() == 2);
    CHECK(korean.ranges[0].first == 0xAC00 && korean.ranges[0].last == 0xD7A3);
    CHECK(korean.ranges[1].first == 0x1100 && korean.ranges[1].last == 0x11FF);
    CHECK(korean.cultures[0] == "ko" && korean.cultures[1] == "ko-KP");
    const text::CompositeSubTypeface& japanese = made.subTypefaces[1];
    CHECK(japanese.typeface.Size() == 1 && holds(japanese.typeface, 0, "Regular", 4));
    CHECK(japanese.scalingFactor == 1.0f && japanese.cultures.IsEmpty());
    REQUIRE(japanese.ranges.Size() == 1);
    CHECK(japanese.ranges[0].first == 0x3040 && japanese.ranges[0].last == 0x30FF);

    // face를 놓지 않은 동안 다시 읽은 다른 글꼴도 같은 자료를 쓴다. 다만 소스는 패키지마다 새로
    // 연다.
    const AssetLease other = rig.Load(SecondFontPackage);
    auto otherSpec = provider.Resolve(other);
    REQUIRE(otherSpec);
    const UniquePtr<ResolvedFontSpec> again = rig.Resolve(provider);
    REQUIRE(again);
    CHECK(FirstFace(again).data.Get() == FirstFace(otherSpec.Value()).data.Get());
    CHECK(FirstFace(again).data.Get() != shared && provider.LiveFaceCount() == 2);
    spec.Reset();
    CHECK(provider.LiveFaceCount() == 1);
}

// 로드된 에셋을 바로 고치면 다음 Resolve가 새 값을 쓰고, 먼저 만든 결과는 그대로다.
TEST(FontAssetProvider_ResolvesEditsMadeInPlace) {
    const Source source;
    SimpleFont scene;
    REQUIRE(scene.ready);
    scene.EditFace().overrideAscent = true;
    scene.EditFace().ascentOverride = 20;
    const CookedAsset assets[] = {CookFace(scene, source.View(), Placement::Sidecar),
                                  CookFont(scene)};
    REQUIRE(scene.ready);
    FontManagerRig rig;
    REQUIRE(rig.Start(assets));
    const AssetLease lease = rig.Load(FontAssetScene::FontPackage);
    REQUIRE(lease.IsValid());
    FontAssetProvider provider(rig.env.allocator, rig.Manager());
    auto lazy = provider.Resolve(lease);
    REQUIRE(lazy);

    ObjectRegistry& registry = rig.Manager().Registry();
    FontFace* face =
        asset_test::Pointer<FontFace>(registry, rig.rig.AssetObject(FontAssetScene::FacePackage));
    Font* font =
        asset_test::Pointer<Font>(registry, rig.rig.AssetObject(FontAssetScene::FontPackage));
    REQUIRE(face != nullptr && font != nullptr);
    face->loadingPolicy = Policy::Stream;
    font->compositeFont.enableAscentDescentOverride = false;
    auto streamed = provider.Resolve(lease);
    REQUIRE(streamed);
    CHECK(FirstData(streamed.Value()).Kind() == DataKind::Stream);
    CHECK(!FirstFace(streamed.Value()).overrideAscent);
    CHECK(FirstFace(streamed.Value()).ascentOverride == 0);
    CHECK(FirstData(lazy.Value()).Kind() == DataKind::Deferred);
    CHECK(FirstFace(lazy.Value()).overrideAscent && FirstFace(lazy.Value()).ascentOverride == 20);
    CHECK(provider.LiveFaceCount() == 2);

    face->loadingPolicy = Policy::Inline;
    auto again = provider.Resolve(lease);
    REQUIRE(again);
    CHECK(&FirstData(again.Value()) == &FirstData(lazy.Value()));
    CHECK(Holds(FirstData(lazy.Value()), source.View()));
    CHECK(ReadsPart(FirstData(streamed.Value()), source.View(), 70'000, 64));
}

// 로드한 글꼴의 face를 다른 에셋으로 바꿔도 된다. 글꼴의 저장된 의존에는 없는 에셋이다.
TEST(FontAssetProvider_ResolvesAFaceSetInPlace) {
    const Source source(1);
    const Source otherSource(2);
    SimpleFont scene;
    REQUIRE(scene.ready);
    RootRef<Object> otherPackage;
    ObjectHandle otherFace;
    REQUIRE(scene.AddPackage(SecondFacePackage, TypeIdOf<FontFace>(), otherPackage, otherFace));
    const CookedAsset assets[] = {CookFace(scene, source.View(), Placement::Sidecar),
                                  CookFace(scene, SecondFacePackage, otherPackage.Handle(),
                                           otherFace, otherSource.View(), Placement::Sidecar),
                                  CookFont(scene)};
    REQUIRE(scene.ready);
    FontManagerRig rig;
    REQUIRE(rig.Start(assets));
    const AssetLease lease = rig.Load(FontAssetScene::FontPackage);
    AssetLease other = rig.Load(SecondFacePackage);
    REQUIRE(lease.IsValid() && other.IsValid());
    ObjectRegistry& registry = rig.Manager().Registry();
    REQUIRE(asset_test::WithBorrow<Font>(registry, lease.Object(), [&](Font& font) noexcept {
        auto& entries = font.compositeFont.defaultTypeface.entries;
        return registry
            .SetElementReference(registry.OwnerAccess(), lease.Object(), entries, 0,
                                 entries[0].face, other.Object())
            .IsOk();
    }));
    // 이제 글꼴의 참조만 새 face를 붙잡는다.
    other = AssetLease();
    REQUIRE(rig.Drain());
    FontAssetProvider provider(rig.env.allocator, rig.Manager());
    auto spec = provider.Resolve(lease);
    REQUIRE(spec);
    CHECK(Holds(FirstData(spec.Value()), otherSource.View()));
}

TEST(FontAssetProvider_RefusesWhatItCannotUse) {
    using Change = void (*)(FontAssetScene&) noexcept;
    struct Row {
        Change change;
        ErrorCode error;
    };
    const Row rows[] = {
        {[](FontAssetScene& scene) noexcept { scene.EditFont().defaultSize = 0; },
         ErrorCode::InvalidArgument},
        {[](FontAssetScene& scene) noexcept { scene.AddDefaultEntry("Regular"); },
         ErrorCode::InvalidArgument},
        {[](FontAssetScene& scene) noexcept { scene.EditFace().ascentOverride = 101; },
         ErrorCode::InvalidArgument},
        {[](FontAssetScene& scene) noexcept {
             scene.EditFont().cacheType = FontCacheType::Prebaked;
         },
         ErrorCode::Unsupported},
    };
    const Source source;
    for (const Row& row : rows) {
        SimpleFont scene;
        REQUIRE(scene.ready);
        row.change(scene);
        const CookedAsset assets[] = {CookFace(scene, source.View(), Placement::Package),
                                      CookFont(scene)};
        REQUIRE(scene.ready);
        FontManagerRig rig;
        REQUIRE(rig.Start(assets));
        FontAssetProvider provider(rig.env.allocator, rig.Manager());
        const AssetLease lease = rig.Load(FontAssetScene::FontPackage);
        REQUIRE(lease.IsValid());
        CHECK(ResolveError(provider, lease) == row.error);
        CHECK(provider.LiveFaceCount() == 0);
        CHECK(ResolveError(provider, rig.Load(FontAssetScene::FacePackage)) ==
              ErrorCode::TypeMismatch);
        CHECK(ResolveError(provider, AssetLease()) == ErrorCode::StaleHandle);
    }

    // 파일의 일부를 읽지 못하는 호스트에서는 sidecar의 원본을 쓰지 못한다.
    SimpleFont scene;
    const CookedAsset assets[] = {CookFace(scene, source.View(), Placement::Sidecar),
                                  CookFont(scene)};
    REQUIRE(scene.ready);
    FontManagerRig rig;
    REQUIRE(rig.Start(assets, FontRigOptions{.streamedIo = false}));
    FontAssetProvider provider(rig.env.allocator, rig.Manager());
    CHECK(ResolveError(provider, rig.Load(FontAssetScene::FontPackage)) == ErrorCode::Unsupported);
}

TEST(FontAssetProvider_DefaultStyleLeavesTheChoiceToTheHost) {
    FontAssetScene scene;
    REQUIRE(scene.ready);
    scene.EditFont().runtimeSource = FontRuntimeSource::DefaultStyle;
    const CookedAsset assets[] = {CookFont(scene)};
    REQUIRE(scene.ready);
    FontManagerRig rig;
    REQUIRE(rig.Start(assets));
    FontAssetProvider provider(rig.env.allocator, rig.Manager());
    const UniquePtr<ResolvedFontSpec> spec = rig.Resolve(provider);
    REQUIRE(spec);
    CHECK(spec->UsesHostDefault() && spec->Composite().defaultTypeface.IsEmpty());
    CHECK(provider.LiveFaceCount() == 0);
}

// 글꼴 서비스가 결과를 쥔 채로 공급자와 AssetManager를 끝낼 수 있다.
TEST(FontAssetProvider_ShutsDownBeforeTheAssets) {
    const Source source;
    for (Policy policy : {Policy::LazyLoad, Policy::Stream}) {
        for (bool used : {false, true}) {
            SimpleFont scene(policy);
            const CookedAsset assets[] = {CookFace(scene, source.View(), Placement::Sidecar),
                                          CookFont(scene)};
            REQUIRE(scene.ready);
            FontManagerRig rig;
            REQUIRE(rig.Start(assets));
            FontAssetProvider provider(rig.env.allocator, rig.Manager());
            const UniquePtr<ResolvedFontSpec> spec = rig.Resolve(provider);
            REQUIRE(spec);
            const text::FontFaceData& data = FirstData(spec);
            const bool stream = policy == Policy::Stream;
            if (used) {
                CHECK(stream ? ReadsPart(data, source.View(), 0, 32) : Holds(data, source.View()));
            }

            AssetLease lease = rig.Load(FontAssetScene::FontPackage);
            provider.Shutdown();
            provider.Shutdown();
            CHECK(ResolveError(provider, lease) == ErrorCode::ShuttingDown);
            CHECK(provider.LiveFaceCount() == 0);
            lease = AssetLease();
            REQUIRE(rig.Manager().Shutdown());
            rig.rig.manager.Reset();
            if (stream) {
                uint8 byte = 0;
                auto read = data.Read(0, Span<uint8>(&byte, 1));
                CHECK(!read && read.Error() == ErrorCode::ShuttingDown);
            } else {
                CHECK(used ? Holds(data, source.View())
                           : LoadError(data) == ErrorCode::ShuttingDown);
            }
        }
    }
}

// 로더의 callback 안에서는 기다릴 수 없다. 잃은 글꼴로 기억하지 않고 나중에 읽는다.
TEST(FontAssetProvider_ReadsLaterWhenItCannotWait) {
    struct Observer final : AssetLoaderObserver {
        void OnSyncWait(const AssetLoaderSyncWait&) noexcept override {
            if (data != nullptr) {
                error = LoadError(*data);
                data = nullptr;
            }
        }

        const text::FontFaceData* data = nullptr;
        ErrorCode error = ErrorCode::None;
    };
    const Source source;
    SimpleFont scene;
    const CookedAsset assets[] = {CookFace(scene, source.View(), Placement::Sidecar),
                                  CookFont(scene)};
    REQUIRE(scene.ready);
    Observer observer;
    FontManagerRig rig;
    rig.rig.config.loader.observer = &observer;
    REQUIRE(rig.Start(assets));
    FontAssetProvider provider(rig.env.allocator, rig.Manager());
    const UniquePtr<ResolvedFontSpec> spec = rig.Resolve(provider);
    REQUIRE(spec);
    REQUIRE(rig.rig.Settle());
    observer.data = &FirstData(spec);
    REQUIRE(rig.Load(FontAssetScene::FontPackage).IsValid());
    CHECK(observer.data == nullptr && observer.error == ErrorCode::Cancelled);
    CHECK(rig.streamed.reads == 0);
    CHECK(Holds(FirstData(spec), source.View()));
}

// 기다리지 않고 읽는다. 읽는 중에 공급자를 끝내면 읽기를 취소하고, AssetManager도 끝낼 수 있다.
TEST(FontAssetProvider_ReadsInTheBackground) {
    const Source source;
    for (bool cancelled : {false, true}) {
        SimpleFont scene;
        const CookedAsset assets[] = {CookFace(scene, source.View(), Placement::Sidecar),
                                      CookFont(scene)};
        REQUIRE(scene.ready);
        FontManagerRig rig;
        REQUIRE(rig.Start(assets));
        FontAssetProvider provider(rig.env.allocator, rig.Manager());
        const UniquePtr<ResolvedFontSpec> spec = rig.Resolve(provider);
        REQUIRE(spec);
        const text::FontFaceData& data = FirstData(spec);
        // 작업을 걸지 못한 것은 잠깐의 실패다.
        rig.rig.worker.failRun = ErrorCode::CapacityExceeded;
        CHECK(data.BeginLoad(nullptr).Error() == ErrorCode::Cancelled);
        rig.rig.worker.failRun = ErrorCode::None;

        rig.streamed.hold = true;
        rig.streamed.completeOnCancel = true;
        auto began = data.BeginLoad(nullptr);
        REQUIRE(began);
        CHECK(!began.Value() && data.IsLoading() && rig.streamed.held.Size() == 1);
        if (cancelled) {
            provider.Shutdown();
            CHECK(!data.IsLoading() && LoadError(data) == ErrorCode::ShuttingDown);
            CHECK(rig.streamed.held.IsEmpty());
        } else {
            rig.streamed.Complete();
            auto ended = data.BeginLoad(nullptr);
            CHECK(ended && ended.Value() && Holds(data, source.View()));
            provider.Shutdown();
        }

        REQUIRE(rig.Manager().Shutdown());
        rig.rig.manager.Reset();
    }
}

// 작업을 걸지 못한 읽기는 그때만 실패한다. 같은 자료로 다시 읽는다.
TEST(FontAssetProvider_ReadsAgainAfterAPassingFailure) {
    const Source source;
    for (ErrorCode failure : {ErrorCode::CapacityExceeded, ErrorCode::OutOfMemory}) {
        for (Policy policy : {Policy::LazyLoad, Policy::Stream}) {
            SimpleFont scene(policy);
            const CookedAsset assets[] = {CookFace(scene, source.View(), Placement::Sidecar),
                                          CookFont(scene)};
            REQUIRE(scene.ready);
            FontManagerRig rig;
            REQUIRE(rig.Start(assets));
            FontAssetProvider provider(rig.env.allocator, rig.Manager());
            const UniquePtr<ResolvedFontSpec> spec = rig.Resolve(provider);
            REQUIRE(spec);
            const text::FontFaceData& data = FirstData(spec);
            const auto reads = [&](usize offset) noexcept {
                return policy == Policy::Stream ? ReadsPart(data, source.View(), offset, 16)
                                                : Holds(data, source.View());
            };
            // 열기 작업을 걸지 못한다.
            rig.rig.worker.failRun = failure;
            CHECK(!reads(100) && !reads(100));
            rig.rig.worker.failRun = ErrorCode::None;
            CHECK(reads(100));
            if (policy == Policy::Stream) {
                // 연 뒤에는 검증 작업을 걸지 못한다.
                rig.rig.worker.failRun = failure;
                CHECK(!reads(SourceBytes - 16));
                rig.rig.worker.failRun = ErrorCode::None;
                CHECK(reads(SourceBytes - 16));
            }
        }
    }
}

// 내용이 같은 메모리 원본은 새 판도 함께 쓴다. 먼저 만든 결과는 그대로다.
TEST(FontAssetProvider_NewVersionSharesTheSameBytes) {
    const Source source;
    SimpleFont first;
    const CookedAsset before[] = {CookFace(first, source.View(), Placement::Package),
                                  CookFont(first)};
    SimpleFont second;
    REQUIRE(first.ready && second.ready);
    second.EditFace().hinting = FontHinting::None;
    const CookedAsset after[] = {CookFace(second, source.View(), Placement::Package),
                                 CookFont(second)};
    REQUIRE(first.ready && second.ready);
    SavedFonts saved;
    REQUIRE(saved.Cook(after));
    FontManagerRig rig;
    REQUIRE(rig.Start(before, FontRigOptions{.refreshable = true}));
    FontAssetProvider provider(rig.env.allocator, rig.Manager());
    const UniquePtr<ResolvedFontSpec> old = rig.Resolve(provider);
    REQUIRE(old);
    REQUIRE(rig.Refresh(saved, FontAssetScene::FacePackage));
    const UniquePtr<ResolvedFontSpec> made = rig.Resolve(provider);
    REQUIRE(made);
    CHECK(FirstFace(old).hinting == text::FontHinting::Default);
    CHECK(FirstFace(made).hinting == text::FontHinting::None);
    CHECK(&FirstData(old) == &FirstData(made) && provider.LiveFaceCount() == 1);
}

// 새 판의 sidecar는 따로 읽고, 옛 결과는 옛 파일을 계속 읽는다.
TEST(FontAssetProvider_NewVersionReadsItsOwnFile) {
    const Source oldSource(1);
    const Source newSource(2);
    SimpleFont first;
    const CookedAsset before[] = {CookFace(first, oldSource.View(), Placement::Sidecar),
                                  CookFont(first)};
    SimpleFont second;
    const CookedAsset after[] = {CookFace(second, newSource.View(), Placement::Sidecar),
                                 CookFont(second)};
    REQUIRE(first.ready && second.ready);
    SavedFonts saved;
    REQUIRE(saved.Cook(after));
    FontManagerRig rig;
    REQUIRE(rig.Start(before, FontRigOptions{.refreshable = true}));
    REQUIRE(rig.AddSidecars(saved.scene));
    FontAssetProvider provider(rig.env.allocator, rig.Manager());
    const UniquePtr<ResolvedFontSpec> old = rig.Resolve(provider);
    REQUIRE(old);
    REQUIRE(rig.Refresh(saved, FontAssetScene::FacePackage));
    const UniquePtr<ResolvedFontSpec> made = rig.Resolve(provider);
    REQUIRE(made);
    CHECK(provider.LiveFaceCount() == 2);
    CHECK(Holds(FirstData(made), newSource.View()));
    CHECK(Holds(FirstData(old), oldSource.View()));
}

// 파일이 없어 잃은 자료는 다시 읽지 않지만, 다시 저장한 판은 그 실패를 물려받지 않는다.
TEST(FontAssetProvider_NewVersionForgetsAMissingFile) {
    const Source source;
    SimpleFont first;
    const CookedAsset before[] = {CookFace(first, source.View(), Placement::Sidecar),
                                  CookFont(first)};
    SimpleFont second;
    REQUIRE(first.ready && second.ready);
    second.EditFace().hinting = FontHinting::None;
    const CookedAsset after[] = {CookFace(second, source.View(), Placement::Sidecar),
                                 CookFont(second)};
    REQUIRE(first.ready && second.ready);
    SavedFonts saved;
    REQUIRE(saved.Cook(after));
    FontManagerRig rig;
    REQUIRE(rig.Start(before, FontRigOptions{.sidecars = false, .refreshable = true}));
    FontAssetProvider provider(rig.env.allocator, rig.Manager());
    const UniquePtr<ResolvedFontSpec> old = rig.Resolve(provider);
    REQUIRE(old);
    CHECK(LoadError(FirstData(old)) == ErrorCode::NotFound);
    REQUIRE(rig.AddSidecars(saved.scene));
    CHECK(LoadError(FirstData(old)) == ErrorCode::NotFound);

    REQUIRE(rig.Refresh(saved, FontAssetScene::FacePackage));
    const UniquePtr<ResolvedFontSpec> made = rig.Resolve(provider);
    REQUIRE(made);
    CHECK(&FirstData(old) != &FirstData(made));
    CHECK(Holds(FirstData(made), source.View()));
    CHECK(LoadError(FirstData(old)) == ErrorCode::NotFound);
}

// FontFace의 언어별 판은 글꼴을 로드할 때 이어진 그대로다.
TEST(FontAssetProvider_UsesTheFaceOfTheCulture) {
    const Source source(1);
    const Source koreanSource(2);
    SimpleFont scene;
    REQUIRE(scene.ready);
    RootRef<Object> koreanPackage;
    ObjectHandle koreanFace;
    REQUIRE(scene.AddPackage(SecondFacePackage, TypeIdOf<FontFace>(), koreanPackage, koreanFace));
    const CookedAsset assets[] = {CookFace(scene, source.View(), Placement::Sidecar),
                                  CookFace(scene, SecondFacePackage, koreanPackage.Handle(),
                                           koreanFace, koreanSource.View(), Placement::Sidecar),
                                  CookFont(scene)};
    REQUIRE(scene.ready);
    for (bool korean : {false, true}) {
        FontManagerRig rig;
        REQUIRE(rig.Start(assets, FontRigOptions{.koreanFace = SecondFacePackage}));
        if (korean) {
            auto culture = CultureTag::Parse("ko");
            REQUIRE(culture && rig.Manager().SetAssetCulture(culture.Value()));
        }

        FontAssetProvider provider(rig.env.allocator, rig.Manager());
        const UniquePtr<ResolvedFontSpec> spec = rig.Resolve(provider);
        REQUIRE(spec);
        CHECK(Holds(FirstData(spec), korean ? koreanSource.View() : source.View()));
    }
}

// 어느 할당이 실패해도 OutOfMemory이고 남는 자료가 없다.
TEST(FontAssetProvider_ReportsOutOfMemory) {
    const Source source;
    for (Placement placement : {Placement::Package, Placement::Sidecar}) {
        SimpleFont scene(Policy::Stream);
        REQUIRE(scene.ready);
        const ObjectHandle sub = scene.AddSub("Hangul");
        REQUIRE(scene.ready);
        scene.AddEntry<FontSubTypeface>(sub, scene.EditSub(sub).typeface, "Regular", scene.face);
        REQUIRE(scene.EditSub(sub).characterRanges.TryPushBack(FontCodePointRange(1, 2)));
        REQUIRE(scene.EditSub(sub).cultures.TryPushBack(scene.Intern("ko")));
        const CookedAsset assets[] = {CookFace(scene, source.View(), placement), CookFont(scene)};
        REQUIRE(scene.ready);
        FontManagerRig rig;
        REQUIRE(rig.Start(assets));
        const AssetLease lease = rig.Load(FontAssetScene::FontPackage);
        REQUIRE(lease.IsValid());
        test::NFailAllocator failing(rig.env.allocator);
        uint64 attempts = 0;
        {
            FontAssetProvider provider(failing, rig.Manager());
            CHECK(ResolveError(provider, lease) == ErrorCode::None);
            attempts = failing.Attempts();
        }

        CHECK(attempts > 5);
        for (uint64 attempt = 1; attempt <= attempts; ++attempt) {
            FontAssetProvider provider(failing, rig.Manager());
            failing.FailOnAttempt(attempt);
            CHECK(ResolveError(provider, lease) == ErrorCode::OutOfMemory);
            failing.DisableFailure();
            CHECK(provider.LiveFaceCount() == 0);
            CHECK(ResolveError(provider, lease) == ErrorCode::None);
        }
    }
}

} // namespace font_asset_provider_tests_file
