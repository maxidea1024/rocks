#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PlumeSystemCookTestScene.h"

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetNugget/NuggetRecord.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/InitializerList.h>
#include <Core/Move.h>
#include <Platform/Memory.h>
#include <Plume/PlumeRendererProperties.generated.h>
#include <Plume/PlumeRendererProperties.h>
#include <Plume/PlumeSpriteRendererProperties.generated.h>
#include <Plume/PlumeSpriteRendererProperties.h>
#include <PlumeCook/PlumeCutoutBake.h>
#include <PlumeCook/PlumeEmitterCook.h>
#include <PlumeSchema/PlumeAssetHooks.h>
#include <PlumeTools/PlumeMeshLodCache.h>
#include <Texture/Texture.generated.h>
#include <Texture/Texture.h>
#include <Texture/TextureSource.h>

// PU6b cutout 쿠킹 시험이다(Docs/Design/Plume/10-Renderers/10.13-Pu6bCutoutBake.ko.md 10.13.4·
// 10.13.5·10.13.7절): 이미터 처리기의 타입 검사, 텍스처 없음(빈 배열), 원본 없음(기본 프레임),
// 받지 않는 형식·퇴화 경고, 원본 검사(InvalidSource), cutoutIgnoreSubUv 되풀이, subImageSize 규칙,
// 버전 둘·렌더러 둘 굽기와 편집 값 되돌림, 같은 렌더러 두 참조, 시스템 패키지 안 이미터 사본과
// 따로 패키지 이미터 제외, 너겟 적중·키 공유·손상 적중·대조·적중 경고, 의존 실패
// (MissingDependency), 같은 패키지 텍스처, 등록·설정 키, Build 의존 hook.
namespace rocks::plume_cutout_cook_test {

using namespace rocks::plume_system_cook_test;

namespace {

// 텍스처 에셋 id 아래 값이다(시스템 쿠킹 장면 id 공간 — 1–3은 장면이 쓴다).
constexpr uint64 CutoutTextureLow = 20;
// 두 번째 이미터 버전 id 아래 값이다.
constexpr uint64 CutoutSecondVersionLow = 40;
// 시험 텍스처 한 변(G8)과 그 안의 떨어진 불투명 texel 셋(껍질 삼각형)이다.
constexpr uint32 CutoutTextureSize = 8;
constexpr uint8 CutoutOpaque = 255;
// 편집 객체에 미리 둔 cutout 정점(되돌림 확인)이다.
constexpr float CutoutEditorValue = 0.375f;
// 거대 subImageSize(int32 범위 밖)다.
constexpr double CutoutHugeFrames = 1.0e10;
constexpr uint64 CutoutQuietNanBits = 0x7ff8000000000000ull;
// 프레임당 정점 수다.
constexpr usize CutoutFour = 4;
constexpr usize CutoutEight = 8;
// 처리기 너겟 값 id(정점·경고 칸)와 경고 칸 크기(u32 둘)다.
constexpr uint32 CutoutVerticesValue = 0;
constexpr uint32 CutoutWarningsValue = 1;
constexpr usize CutoutWarningsSize = 2 * sizeof(uint32);
// 너겟 적중 값 시험의 경우다.
enum class CutoutHit {
    Valid,
    ShortVertices,
    MissingWarnings,
    BadWarnings
};

// 열린 패키지와 그 bulk 저장소를 돌려주는 의존 열기다(bulk는 Open 뒤에만 — 실행기와 같다).
class CutoutOpener final : public CookDependencyOpener {
public:
    static constexpr uint32 MaxEntries = 4;

    void Add(AssetId asset, ObjectHandle package, PackageBulkSource* bulk = nullptr) noexcept {
        Need(count_ < MaxEntries, "opener is full");
        assets_[count_] = asset;
        packages_[count_] = package;
        bulks_[count_++] = bulk;
    }

    Result<ObjectHandle> Open(AssetId id, AssetDiagnostic* failure) noexcept override {
        (void)failure;
        ++opened;
        for (uint32 index = 0; index < count_; ++index) {
            if (assets_[index] == id) {
                isOpen_[index] = true;
                return Result<ObjectHandle>::Success(packages_[index]);
            }
        }

        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    PackageBulkSource* BulkSource(AssetId id) noexcept override {
        for (uint32 index = 0; index < count_; ++index) {
            if (assets_[index] == id && isOpen_[index]) {
                return bulks_[index];
            }
        }

        return nullptr;
    }

    uint32 opened = 0;

private:
    AssetId assets_[MaxEntries] = {};
    ObjectHandle packages_[MaxEntries] = {};
    PackageBulkSource* bulks_[MaxEntries] = {};
    bool isOpen_[MaxEntries] = {};
    uint32 count_ = 0;
};

// 디스크 너겟 캐시다(임시 프로젝트).
struct CutoutNuggets {
    explicit CutoutNuggets(Allocator& allocator) noexcept
        : project("plume_cutout_cook_nuggets"), settings(allocator),
          cache(allocator, platform::PhysicalFileSystem(), clock) {
        ready = project.made &&
                static_cast<bool>(settings.localPath.TryAssign(NuggetDefaultLocalPath)) &&
                static_cast<bool>(cache.Open(settings, project.Root()));
    }

    uint64 Hits() const noexcept {
        const NuggetCacheStats stats = cache.Stats();
        return stats.memoryHits + stats.localHits;
    }

    asset_database_test::TempProject project;
    NuggetCacheSettings settings;
    NuggetSystemClock clock;
    NuggetCache cache;
    bool ready = false;
};

// 시스템 쿠킹 장면에 Sprite 렌더러·cutout 텍스처·이미터 처리기를 더한 장면이다.
struct CutoutScene : SystemCookScene {
    CutoutScene() noexcept : textureBulk(env.allocator), pixels(env.allocator) {
        // 떨어진 불투명 texel 셋(이웃 없음 — 껍질 삼각형, 기본 프레임과 다른 결과)이다.
        Need(pixels.TryResize(static_cast<usize>(CutoutTextureSize) * CutoutTextureSize).IsOk(),
             "pixels failed");
        for (usize index = 0; index < pixels.Size(); ++index) {
            pixels[index] = 0;
        }

        pixels[0] = CutoutOpaque;
        pixels[4] = CutoutOpaque;
        pixels[4 * CutoutTextureSize] = CutoutOpaque;
    }

    ~CutoutScene() noexcept {
        texturePackage.Reset();
    }

    AssetId TextureId() const noexcept {
        return SystemCookId(CutoutTextureLow);
    }

    AssetId EmitterId() const noexcept {
        return SystemCookId(SystemCookEmitterLow);
    }

    // version에 Sprite 렌더러를 더한다.
    ObjectHandle AddSprite(ObjectHandle version, StringView name) noexcept {
        const ObjectHandle made = NewInner<PlumeSpriteRendererProperties>(version, name);
        AddRef(version, &PlumeEmitterVersion::renderers, made);
        return made;
    }

    // emitter에 버전을 더한다.
    ObjectHandle AddVersion(StringView name, uint64 low) noexcept {
        const ObjectHandle made = NewInner<PlumeEmitterVersion>(emitter, name);
        AddRef(emitter, &PlumeEmitter::versions, made);
        At<PlumeEmitterVersion>(made).version.id = SystemCookVersion(low);
        return made;
    }

    PlumeSpriteRendererProperties& Sprite(ObjectHandle handle) noexcept {
        return At<PlumeSpriteRendererProperties>(handle);
    }

    // 텍스처 패키지(outer가 null) 또는 outer 안 텍스처를 만들고 원본(G8 pixels)을 둔다.
    ObjectHandle MakeTexture(ObjectHandle outer = ObjectHandle{}) noexcept {
        const ObjectHandle made =
            outer.IsNull() ? NewRepresentative(TextureId(), TypeIdOf<Texture2D>(), texturePackage)
                           : NewInner<Texture2D>(outer, "Cutout");
        MemoryBulkSource& target = outer.IsNull() ? textureBulk : bulk;
        auto added = target.AddCopy(pixels.View());
        Need(static_cast<bool>(added), "texture bulk was not added");
        TextureSource& source = At<Texture2D>(made).source;
        source.format = TextureSourceFormat::G8;
        source.sizeX = CutoutTextureSize;
        source.sizeY = CutoutTextureSize;
        source.numSlices = 1;
        source.numMips = 1;
        source.numLayers = 1;
        source.bulk = added.Value();
        return made;
    }

    void SetTexture(ObjectHandle sprite, ObjectHandle texture) noexcept {
        WithOwner<PlumeSpriteRendererProperties>(sprite, [&](PlumeSpriteRendererProperties&
                                                                 value) noexcept {
            return Objects().SetReference(Access(), sprite, value.cutoutTexture, texture).IsOk();
        });
    }

    // 이미터 패키지(따로 패키지)를 이미터 처리기로 쿠킹한다.
    Result<void> CookEmitter(SystemCookOut& out, CookDependencyOpener* opener,
                             NuggetCache* nuggets = nullptr, bool verify = false) noexcept {
        CookContext context = Context(out, opener, emitterPackage.Handle(), EmitterId());
        context.nuggets = nuggets;
        context.verifyNuggets = verify;
        return emitterProcessor.Cook(context);
    }

    // 로드한 쿠킹 이미터의 version번째 버전 renderer번째 Sprite cutout 정점이다.
    Array<Vec2> LoadedCutout(ObjectHandle loadedEmitter, usize version, usize renderer) noexcept {
        const ObjectAccessContext access = cooked->OwnerAccess();
        ObjectHandle versionHandle{};
        {
            auto borrow = cooked->Resolve<PlumeEmitter>(access, loadedEmitter);
            Need(borrow && borrow.Value().Get(), "cooked emitter was not read");
            versionHandle = borrow.Value().Get().Value()->versions[version];
        }

        ObjectHandle rendererHandle{};
        {
            auto borrow = cooked->Resolve<PlumeEmitterVersion>(access, versionHandle);
            Need(borrow && borrow.Value().Get(), "cooked version was not read");
            rendererHandle = borrow.Value().Get().Value()->renderers[renderer];
        }

        auto borrow = cooked->Resolve<PlumeSpriteRendererProperties>(access, rendererHandle);
        Need(borrow && borrow.Value().Get(), "cooked sprite was not read");
        Array<Vec2> out(env.allocator);
        Need(out.TryAppend(borrow.Value().Get().Value()->cutoutVertices.View()).IsOk(),
             "copy failed");
        return out;
    }

    // 로드한 쿠킹 시스템의 첫 slot 이미터 사본이다.
    ObjectHandle LoadedSlotEmitter(ObjectHandle loadedSystem) noexcept {
        auto borrow = cooked->Resolve<PlumeSystem>(cooked->OwnerAccess(), loadedSystem);
        Need(borrow && borrow.Value().Get(), "cooked system was not read");
        return borrow.Value().Get().Value()->emitters[0].emitter.Handle();
    }

    // pixels를 같은 설정으로 직접 구운 결과다(framesX × framesY 격자).
    Array<Vec2> Direct(int32 framesX, int32 framesY, PlumeCutoutVertexCount count) noexcept {
        PlumeCutoutBakeInput input;
        input.format = TextureSourceFormat::G8;
        input.sizeX = CutoutTextureSize;
        input.sizeY = CutoutTextureSize;
        input.mip0 = pixels.View();
        input.subImagesX = framesX;
        input.subImagesY = framesY;
        input.vertexCount = count;
        Array<Vec2> out(env.allocator);
        Need(static_cast<bool>(BakePlumeCutout(input, out)), "direct bake failed");
        return out;
    }

    MemoryBulkSource textureBulk;
    Array<uint8> pixels;
    RootRef<Package> texturePackage;
    PlumeEmitterCookProcessor emitterProcessor;
};

bool CutoutSame(Span<const Vec2> left, Span<const Vec2> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (!(left[index] == right[index])) {
            return false;
        }
    }

    return true;
}

bool CutoutSameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || platform::MemoryCompare(left.Data(), right.Data(), left.Size()) == 0);
}

bool CutoutIsDefault(Span<const Vec2> vertices, usize perFrame) noexcept {
    const Vec2 square[CutoutFour] = {Vec2(0.0f, 0.0f), Vec2(0.0f, 1.0f), Vec2(1.0f, 1.0f),
                                     Vec2(1.0f, 0.0f)};
    if (vertices.IsEmpty() || vertices.Size() % perFrame != 0) {
        return false;
    }

    for (usize index = 0; index < vertices.Size(); ++index) {
        const usize inFrame = index % perFrame;
        if (!(vertices[index] == square[inFrame < CutoutFour ? inFrame : CutoutFour - 1])) {
            return false;
        }
    }

    return true;
}

bool CutoutHasWarning(const SystemCookOut& out, AssetDiagnosticCode code, AssetId related,
                      uint32 setting) noexcept {
    for (const CookDiagnostic& warning : out.warnings) {
        if (warning.warning && warning.code == code && warning.related == related &&
            warning.setting == setting) {
            return true;
        }
    }

    return false;
}

// 이미터 패키지와 텍스처 패키지, 첫 버전의 Sprite 하나(텍스처 연결)를 만든다.
ObjectHandle CutoutBuildEmitter(CutoutScene& scene, CutoutOpener& opener) noexcept {
    SystemCookShape shape;
    shape.separateEmitter = true;
    shape.callScript = false;
    scene.Build(shape);
    const ObjectHandle sprite = scene.AddSprite(scene.emitterVersion, "Sprite");
    scene.SetTexture(sprite, scene.MakeTexture());
    opener.Add(scene.TextureId(), scene.texturePackage.Handle(), &scene.textureBulk);
    return sprite;
}

// 이미터 처리기 너겟 키(처리기와 같은 성분 — 키 배치를 고정한다)다.
ContentHash CutoutKey(const NuggetCache& nuggets, int32 framesX, int32 framesY,
                      const PlumeSpriteRendererProperties& sprite,
                      const BulkDataRef& bulk) noexcept {
    NuggetKeyWriter writer;
    WriteNuggetKeyHeader(writer, PlumeEmitterCookProcessorId, nuggets.ProjectGeneration());
    writer.WriteU32(PlumeCutoutBakeVersion);
    writer.WriteU64(bulk.rawBytes);
    writer.WriteDigest(bulk.hash);
    writer.WriteU32(static_cast<uint32>(TextureSourceFormat::G8));
    writer.WriteU32(CutoutTextureSize);
    writer.WriteU32(CutoutTextureSize);
    writer.WriteU32(static_cast<uint32>(framesX));
    writer.WriteU32(static_cast<uint32>(framesY));
    writer.WriteU32(static_cast<uint32>(sprite.boundingMode));
    writer.WriteF32(sprite.alphaThreshold);
    writer.WriteU32(static_cast<uint32>(sprite.opacitySourceMode));
    auto key = writer.Finish();
    Need(static_cast<bool>(key), "key failed");
    return key.Value();
}

// key에 정점 count개(모두 value)와 경고 칸(경우에 따라 없음·크기 틀림)을 넣는다.
void CutoutPut(CutoutScene& scene, NuggetCache& nuggets, const ContentHash& key, usize count,
               float value, CutoutHit which) noexcept {
    Array<NuggetValue> stored(scene.env.allocator);
    NuggetValue vertices(scene.env.allocator);
    vertices.id = CutoutVerticesValue;
    for (usize index = 0; index < count; ++index) {
        const Vec2 vertex(value, value);
        const uint8* bytes = reinterpret_cast<const uint8*>(&vertex);
        Need(vertices.bytes.TryAppend(Span<const uint8>(bytes, sizeof(Vec2))).IsOk(),
             "copy failed");
    }

    Need(stored.TryPushBack(Move(vertices)).IsOk(), "push failed");
    if (which != CutoutHit::MissingWarnings) {
        NuggetValue warnings(scene.env.allocator);
        warnings.id = CutoutWarningsValue;
        const usize size =
            which == CutoutHit::BadWarnings ? CutoutWarningsSize - 1 : CutoutWarningsSize;
        Need(warnings.bytes.TryResize(size).IsOk(), "resize failed");
        for (usize index = 0; index < size; ++index) {
            warnings.bytes[index] = 0;
        }

        Need(stored.TryPushBack(Move(warnings)).IsOk(), "push failed");
    }

    const NuggetCachePutResult put = nuggets.Put(
        NuggetCachePut{NuggetBucketPlume, key, Span<NuggetValue>(stored.Data(), stored.Size())});
    Need(!put.failed, "nugget put failed");
}

} // namespace

// 대표 에셋이 이미터가 아니면 TypeMismatch다.
TEST(PlumeEmitterCook_RejectsWrongType) {
    CutoutScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.callScript = false;
    scene.Build(shape);
    SystemCookOut out(scene.env.allocator);
    CookContext context = scene.Context(out, nullptr, ObjectHandle{}, AssetId{});
    auto cooked = scene.emitterProcessor.Cook(context);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::TypeMismatch);
    CHECK(out.failure.code == AssetDiagnosticCode::TypeMismatch);
}

// 굽기: 버전 둘·렌더러 둘(4 정점 1 × 1은 텍스처 패키지, 8 정점 2 × 1은 같은 패키지 텍스처 — 두
// 프레임 모두 떨어진 texel 셋이라 껍질 꼭짓점 그대로)이 직접 굽기와 같은 정점으로 쿠킹 패키지에
// 실리고, 텍스처 없는 Sprite는 편집 값이 있어도 빈 배열이며, 편집 객체는 그대로 돌아온다. 텍스처
// 패키지는 의존 열기로 연다(Build 의존 — bulk는 Open 뒤).
TEST(PlumeEmitterCook_BakesEveryVersionAndRenderer) {
    CutoutScene scene;
    REQUIRE(scene.ready);
    CutoutOpener opener;
    const ObjectHandle first = CutoutBuildEmitter(scene, opener);
    scene.Sprite(first).boundingMode = PlumeCutoutVertexCount::Four;
    const Array<Vec2> four = scene.Direct(1, 1, PlumeCutoutVertexCount::Four);
    const ObjectHandle bare = scene.AddSprite(scene.emitterVersion, "Bare");
    REQUIRE(
        scene.Sprite(bare).cutoutVertices.TryPushBack(Vec2(CutoutEditorValue, CutoutEditorValue)));
    const ObjectHandle version = scene.AddVersion("V2", CutoutSecondVersionLow);
    const ObjectHandle second = scene.AddSprite(version, "Sprite");
    // 왼쪽 프레임 (0,0)·(0,4)·(2,6), 오른쪽 프레임 (4,0)·(4,4)·(6,6) — 프레임 안 좌표가 같다.
    scene.pixels[2 + 6 * CutoutTextureSize] = CutoutOpaque;
    scene.pixels[4 + 4 * CutoutTextureSize] = CutoutOpaque;
    scene.pixels[6 + 6 * CutoutTextureSize] = CutoutOpaque;
    scene.SetTexture(second, scene.MakeTexture(scene.emitter));
    scene.Sprite(second).subImageSize = Vec2d(2.0, 1.0);

    SystemCookOut out(scene.env.allocator);
    REQUIRE(scene.CookEmitter(out, &opener));
    CHECK(out.warnings.IsEmpty());
    CHECK(opener.opened >= 1);
    CHECK(scene.Sprite(first).cutoutVertices.IsEmpty());
    REQUIRE(scene.Sprite(bare).cutoutVertices.Size() == 1);
    CHECK(scene.Sprite(bare).cutoutVertices[0] == Vec2(CutoutEditorValue, CutoutEditorValue));

    const ObjectHandle loaded = scene.Load(out.sink.Bytes());
    const Array<Vec2> eight = scene.Direct(2, 1, PlumeCutoutVertexCount::Eight);
    CHECK(!CutoutIsDefault(four.View(), CutoutFour));
    REQUIRE(eight.Size() == 2 * CutoutEight);
    CHECK(!CutoutIsDefault(eight.View().Slice(0, CutoutEight), CutoutEight));
    CHECK(!CutoutIsDefault(eight.View().Slice(CutoutEight, CutoutEight), CutoutEight));
    CHECK(CutoutSame(scene.LoadedCutout(loaded, 0, 0).View(), four.View()));
    CHECK(scene.LoadedCutout(loaded, 0, 1).IsEmpty());
    CHECK(CutoutSame(scene.LoadedCutout(loaded, 1, 0).View(), eight.View()));
}

// 원본: 없음 → 기본 프레임, G16 → 경고(setting = 형식) + 기본 프레임, slice 2 → InvalidSource
// (InvalidArgument), bulk 크기 불일치 → InvalidSource(CorruptData). 모두 related = 텍스처 패키지.
TEST(PlumeEmitterCook_SourceCases) {
    enum class Case {
        NoSource,
        G16,
        TwoSlices,
        WrongSize
    };
    for (const Case which : {Case::NoSource, Case::G16, Case::TwoSlices, Case::WrongSize}) {
        CutoutScene scene;
        REQUIRE(scene.ready);
        CutoutOpener opener;
        const ObjectHandle sprite = CutoutBuildEmitter(scene, opener);
        TextureSource& source =
            scene.At<Texture2D>(scene.Sprite(sprite).cutoutTexture.Handle()).source;
        switch (which) {
        case Case::NoSource:
            source.format = TextureSourceFormat::Invalid;
            source.bulk = BulkDataRef{};
            break;
        case Case::G16:
            // 같은 byte 수(4 × 8 × 2)라 크기 검사는 통과한다.
            source.format = TextureSourceFormat::G16;
            source.sizeX = CutoutTextureSize / 2;
            break;
        case Case::TwoSlices:
            source.numSlices = 2;
            break;
        case Case::WrongSize:
            source.sizeX = CutoutTextureSize / 2;
            break;
        }

        SystemCookOut out(scene.env.allocator);
        auto cooked = scene.CookEmitter(out, &opener);
        if (which == Case::TwoSlices || which == Case::WrongSize) {
            REQUIRE(!cooked);
            CHECK(cooked.Error() ==
                  (which == Case::TwoSlices ? ErrorCode::InvalidArgument : ErrorCode::CorruptData));
            CHECK(out.failure.code == AssetDiagnosticCode::InvalidSource);
            CHECK(out.failure.related == scene.TextureId());
            continue;
        }

        REQUIRE(cooked);
        CHECK(CutoutHasWarning(out, AssetDiagnosticCode::PlumeCutoutUnsupportedFormat,
                               scene.TextureId(), static_cast<uint32>(TextureSourceFormat::G16)) ==
              (which == Case::G16));
        const ObjectHandle loaded = scene.Load(out.sink.Bytes());
        const Array<Vec2> vertices = scene.LoadedCutout(loaded, 0, 0);
        CHECK(vertices.Size() == CutoutEight);
        CHECK(CutoutIsDefault(vertices.View(), CutoutEight));
    }
}

// 볼록 껍질을 못 만든 프레임(반대각선 줄무늬)은 기본 프레임이고 처리기 경고(setting = 프레임 수)다.
TEST(PlumeEmitterCook_DegenerateHullWarning) {
    CutoutScene scene;
    REQUIRE(scene.ready);
    for (usize index = 0; index < scene.pixels.Size(); ++index) {
        scene.pixels[index] = 0;
    }

    scene.pixels[4] = CutoutOpaque;
    scene.pixels[2 * CutoutTextureSize + 2] = CutoutOpaque;
    scene.pixels[4 * CutoutTextureSize] = CutoutOpaque;
    CutoutOpener opener;
    (void)CutoutBuildEmitter(scene, opener);
    SystemCookOut out(scene.env.allocator);
    REQUIRE(scene.CookEmitter(out, &opener));
    CHECK(CutoutHasWarning(out, AssetDiagnosticCode::PlumeCutoutDegenerateHull, scene.TextureId(),
                           1));
    const ObjectHandle loaded = scene.Load(out.sink.Bytes());
    CHECK(CutoutIsDefault(scene.LoadedCutout(loaded, 0, 0).View(), CutoutEight));
}

// 처리기 경고는 너겟 적중(warm)·대조 쿠킹에서도 같게 나온다(경고 칸이 너겟에 함께 있다):
// 받지 않는 형식(G16)과 퇴화 껍질.
TEST(PlumeEmitterCook_NuggetHitKeepsWarnings) {
    for (const bool degenerate : {false, true}) {
        CutoutScene scene;
        REQUIRE(scene.ready);
        if (degenerate) {
            for (usize index = 0; index < scene.pixels.Size(); ++index) {
                scene.pixels[index] = 0;
            }

            scene.pixels[4] = CutoutOpaque;
            scene.pixels[2 * CutoutTextureSize + 2] = CutoutOpaque;
            scene.pixels[4 * CutoutTextureSize] = CutoutOpaque;
        }

        CutoutOpener opener;
        const ObjectHandle sprite = CutoutBuildEmitter(scene, opener);
        if (!degenerate) {
            TextureSource& source =
                scene.At<Texture2D>(scene.Sprite(sprite).cutoutTexture.Handle()).source;
            source.format = TextureSourceFormat::G16;
            source.sizeX = CutoutTextureSize / 2;
        }

        const AssetDiagnosticCode code = degenerate
                                             ? AssetDiagnosticCode::PlumeCutoutDegenerateHull
                                             : AssetDiagnosticCode::PlumeCutoutUnsupportedFormat;
        const uint32 setting = degenerate ? 1u : static_cast<uint32>(TextureSourceFormat::G16);
        CutoutNuggets nuggets(scene.env.allocator);
        REQUIRE(nuggets.ready);
        SystemCookOut cold(scene.env.allocator);
        REQUIRE(scene.CookEmitter(cold, &opener, &nuggets.cache));
        CHECK(CutoutHasWarning(cold, code, scene.TextureId(), setting));
        const uint64 hits = nuggets.Hits();

        SystemCookOut warm(scene.env.allocator);
        REQUIRE(scene.CookEmitter(warm, &opener, &nuggets.cache));
        CHECK(nuggets.Hits() == hits + 1);
        CHECK(CutoutHasWarning(warm, code, scene.TextureId(), setting));
        CHECK(warm.warnings.Size() == cold.warnings.Size());
        CHECK(CutoutSameBytes(cold.sink.Bytes(), warm.sink.Bytes()));

        SystemCookOut verified(scene.env.allocator);
        REQUIRE(scene.CookEmitter(verified, &opener, &nuggets.cache, true));
        CHECK(CutoutHasWarning(verified, code, scene.TextureId(), setting));
        CHECK(verified.warnings.Size() == cold.warnings.Size());
    }
}

// 같은 렌더러가 두 번 모여도(버전 둘이 한 렌더러를 참조) 한 번만 굽고 교환해 편집 값이 그대로
// 돌아오고, 두 참조 모두 쿠킹 값을 싣는다.
TEST(PlumeEmitterCook_SharedRendererRestores) {
    CutoutScene scene;
    REQUIRE(scene.ready);
    CutoutOpener opener;
    const ObjectHandle sprite = CutoutBuildEmitter(scene, opener);
    REQUIRE(scene.Sprite(sprite).cutoutVertices.TryPushBack(
        Vec2(CutoutEditorValue, CutoutEditorValue)));
    const ObjectHandle version = scene.AddVersion("V2", CutoutSecondVersionLow);
    scene.AddRef(version, &PlumeEmitterVersion::renderers, sprite);
    scene.AddRef(scene.emitterVersion, &PlumeEmitterVersion::renderers, sprite);

    SystemCookOut out(scene.env.allocator);
    REQUIRE(scene.CookEmitter(out, &opener));
    REQUIRE(scene.Sprite(sprite).cutoutVertices.Size() == 1);
    CHECK(scene.Sprite(sprite).cutoutVertices[0] == Vec2(CutoutEditorValue, CutoutEditorValue));
    const ObjectHandle loaded = scene.Load(out.sink.Bytes());
    const Array<Vec2> direct = scene.Direct(1, 1, PlumeCutoutVertexCount::Eight);
    CHECK(CutoutSame(scene.LoadedCutout(loaded, 0, 0).View(), direct.View()));
    CHECK(CutoutSame(scene.LoadedCutout(loaded, 0, 1).View(), direct.View()));
    CHECK(CutoutSame(scene.LoadedCutout(loaded, 1, 0).View(), direct.View()));
}

// cutoutIgnoreSubUv는 1 × 1로 구워 프레임 수만큼 되풀이하고, subImageSize 0.5는 1로 묶이며,
// 비유한·int32 범위 밖은 텍스처가 없는 Sprite여도 InvalidArgument다.
TEST(PlumeEmitterCook_SubUvRules) {
    {
        CutoutScene scene;
        REQUIRE(scene.ready);
        CutoutOpener opener;
        const ObjectHandle sprite = CutoutBuildEmitter(scene, opener);
        scene.Sprite(sprite).cutoutIgnoreSubUv = true;
        scene.Sprite(sprite).boundingMode = PlumeCutoutVertexCount::Four;
        scene.Sprite(sprite).subImageSize = Vec2d(2.0, 2.0);
        const ObjectHandle half = scene.AddSprite(scene.emitterVersion, "Half");
        scene.SetTexture(half, scene.Sprite(sprite).cutoutTexture.Handle());
        scene.Sprite(half).subImageSize = Vec2d(0.5, 0.5);
        SystemCookOut out(scene.env.allocator);
        REQUIRE(scene.CookEmitter(out, &opener));
        const ObjectHandle loaded = scene.Load(out.sink.Bytes());
        const Array<Vec2> one = scene.Direct(1, 1, PlumeCutoutVertexCount::Four);
        const Array<Vec2> repeated = scene.LoadedCutout(loaded, 0, 0);
        REQUIRE(repeated.Size() == 4 * CutoutFour);
        for (usize frame = 0; frame < 4; ++frame) {
            CHECK(CutoutSame(repeated.View().Slice(frame * CutoutFour, CutoutFour), one.View()));
        }

        CHECK(CutoutSame(scene.LoadedCutout(loaded, 0, 1).View(),
                         scene.Direct(1, 1, PlumeCutoutVertexCount::Eight).View()));
    }

    for (const double bad : {platform::BitCast<double>(CutoutQuietNanBits), CutoutHugeFrames}) {
        CutoutScene scene;
        REQUIRE(scene.ready);
        CutoutOpener opener;
        (void)CutoutBuildEmitter(scene, opener);
        const ObjectHandle bare = scene.AddSprite(scene.emitterVersion, "Bare");
        scene.Sprite(bare).subImageSize = Vec2d(1.0, bad);
        SystemCookOut out(scene.env.allocator);
        auto cooked = scene.CookEmitter(out, &opener);
        REQUIRE(!cooked);
        CHECK(cooked.Error() == ErrorCode::InvalidArgument);
    }
}

// 의존: 열기 없음(null)·열 수 없는 텍스처 패키지는 MissingDependency(related = 텍스처 패키지)다.
TEST(PlumeEmitterCook_MissingDependency) {
    CutoutScene scene;
    REQUIRE(scene.ready);
    CutoutOpener opener;
    (void)CutoutBuildEmitter(scene, opener);
    SystemCookOut none(scene.env.allocator);
    auto cooked = scene.CookEmitter(none, nullptr);
    REQUIRE(!cooked);
    CHECK(none.failure.code == AssetDiagnosticCode::MissingDependency);
    CHECK(none.failure.related == scene.TextureId());

    CutoutOpener empty;
    SystemCookOut missing(scene.env.allocator);
    cooked = scene.CookEmitter(missing, &empty);
    REQUIRE(!cooked);
    CHECK(cooked.Error() == ErrorCode::NotFound);
    CHECK(missing.failure.code == AssetDiagnosticCode::MissingDependency);
    CHECK(missing.failure.related == scene.TextureId());
    CHECK(empty.opened == 1);
}

// 같은 패키지 텍스처는 대상 bulk 저장소로 읽는다(의존 열기 없음).
TEST(PlumeEmitterCook_SamePackageTexture) {
    CutoutScene scene;
    REQUIRE(scene.ready);
    SystemCookShape shape;
    shape.separateEmitter = true;
    shape.callScript = false;
    scene.Build(shape);
    const ObjectHandle sprite = scene.AddSprite(scene.emitterVersion, "Sprite");
    scene.SetTexture(sprite, scene.MakeTexture(scene.emitter));
    CutoutOpener opener;
    SystemCookOut out(scene.env.allocator);
    REQUIRE(scene.CookEmitter(out, &opener));
    CHECK(opener.opened == 0);
    const ObjectHandle loaded = scene.Load(out.sink.Bytes());
    CHECK(CutoutSame(scene.LoadedCutout(loaded, 0, 0).View(),
                     scene.Direct(1, 1, PlumeCutoutVertexCount::Eight).View()));
}

// 너겟: 같은 텍스처·설정의 Sprite 둘은 키 하나를 함께 쓰고(저장 한 번), 다시 쿠킹하면 둘 다
// 적중해 같은 쿠킹 패키지이며, 대조 쿠킹도 같다.
TEST(PlumeEmitterCook_NuggetsShareKey) {
    CutoutScene scene;
    REQUIRE(scene.ready);
    CutoutOpener opener;
    const ObjectHandle first = CutoutBuildEmitter(scene, opener);
    const ObjectHandle second = scene.AddSprite(scene.emitterVersion, "Twin");
    scene.SetTexture(second, scene.Sprite(first).cutoutTexture.Handle());
    CutoutNuggets nuggets(scene.env.allocator);
    REQUIRE(nuggets.ready);
    SystemCookOut cold(scene.env.allocator);
    REQUIRE(scene.CookEmitter(cold, &opener, &nuggets.cache));
    CHECK(nuggets.cache.Stats().stored == 1);
    const uint64 hits = nuggets.Hits();

    SystemCookOut warm(scene.env.allocator);
    REQUIRE(scene.CookEmitter(warm, &opener, &nuggets.cache));
    CHECK(nuggets.Hits() == hits + 2);
    CHECK(CutoutSameBytes(cold.sink.Bytes(), warm.sink.Bytes()));

    SystemCookOut verified(scene.env.allocator);
    REQUIRE(scene.CookEmitter(verified, &opener, &nuggets.cache, true));
    CHECK(CutoutSameBytes(cold.sink.Bytes(), verified.sink.Bytes()));
}

// 너겟 적중 값: 정점·경고 칸이 맞으면 그대로 쓰고(굽지 않음), 대조 쿠킹은 다른 값이면
// NuggetMismatch, 정점 크기가 다르거나 경고 칸이 없거나 크기가 틀린 손상 적중은 다시 굽는다.
TEST(PlumeEmitterCook_NuggetHitValues) {
    for (const CutoutHit which : {CutoutHit::Valid, CutoutHit::ShortVertices,
                                  CutoutHit::MissingWarnings, CutoutHit::BadWarnings}) {
        const bool corrupt = which != CutoutHit::Valid;
        CutoutScene scene;
        REQUIRE(scene.ready);
        CutoutOpener opener;
        const ObjectHandle sprite = CutoutBuildEmitter(scene, opener);
        CutoutNuggets nuggets(scene.env.allocator);
        REQUIRE(nuggets.ready);
        const BulkDataRef& bulk =
            scene.At<Texture2D>(scene.Sprite(sprite).cutoutTexture.Handle()).source.bulk;
        const ContentHash key = CutoutKey(nuggets.cache, 1, 1, scene.Sprite(sprite), bulk);
        CutoutPut(scene, nuggets.cache, key,
                  which == CutoutHit::ShortVertices ? CutoutFour - 1 : CutoutEight,
                  CutoutEditorValue, which);

        SystemCookOut out(scene.env.allocator);
        REQUIRE(scene.CookEmitter(out, &opener, &nuggets.cache));
        const ObjectHandle loaded = scene.Load(out.sink.Bytes());
        const Array<Vec2> vertices = scene.LoadedCutout(loaded, 0, 0);
        if (corrupt) {
            CHECK(CutoutSame(vertices.View(),
                             scene.Direct(1, 1, PlumeCutoutVertexCount::Eight).View()));
            continue;
        }

        REQUIRE(vertices.Size() == CutoutEight);
        for (const Vec2& vertex : vertices) {
            CHECK(vertex == Vec2(CutoutEditorValue, CutoutEditorValue));
        }

        SystemCookOut verified(scene.env.allocator);
        auto cooked = scene.CookEmitter(verified, &opener, &nuggets.cache, true);
        REQUIRE(!cooked);
        CHECK(verified.failure.code == AssetDiagnosticCode::NuggetMismatch);
    }
}

// 시스템 패키지 안 slot 이미터 사본의 cutout도 시스템 처리기가 구워 쿠킹 패키지에 싣고 편집 값은
// 돌아온다.
TEST(PlumeSystemCook_BakesSlotEmitterCutout) {
    CutoutScene scene;
    REQUIRE(scene.ready);
    scene.Build();
    const ObjectHandle sprite = scene.AddSprite(scene.emitterVersion, "Sprite");
    scene.SetTexture(sprite, scene.MakeTexture());
    CutoutOpener opener;
    opener.Add(SystemCookId(SystemCookScriptLow), scene.scriptPackage.Handle());
    opener.Add(scene.TextureId(), scene.texturePackage.Handle(), &scene.textureBulk);
    SystemCookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, &opener));
    CHECK(scene.Sprite(sprite).cutoutVertices.IsEmpty());
    const ObjectHandle loaded = scene.Load(out.sink.Bytes());
    const ObjectHandle emitter = scene.LoadedSlotEmitter(loaded);
    REQUIRE(!emitter.IsNull());
    CHECK(CutoutSame(scene.LoadedCutout(emitter, 0, 0).View(),
                     scene.Direct(1, 1, PlumeCutoutVertexCount::Eight).View()));

    // 텍스처 패키지를 열 수 없으면 시스템 쿠킹도 MissingDependency다.
    CutoutOpener scriptOnly;
    scriptOnly.Add(SystemCookId(SystemCookScriptLow), scene.scriptPackage.Handle());
    SystemCookOut missing(scene.env.allocator);
    REQUIRE(!scene.Cook(missing, &scriptOnly));
    CHECK(missing.failure.code == AssetDiagnosticCode::MissingDependency);
    CHECK(missing.failure.related == scene.TextureId());
}

// 시스템 처리기는 시스템 패키지 밖 이미터(따로 패키지)의 cutout을 굽지 않는다 — 텍스처 패키지를
// 열 수 없어도 성공하고 편집 값도 그대로다(그 이미터 패키지 쿠킹 몫).
TEST(PlumeSystemCook_SkipsSeparateEmitterCutout) {
    CutoutScene scene;
    REQUIRE(scene.ready);
    CutoutOpener textures;
    const ObjectHandle sprite = CutoutBuildEmitter(scene, textures);
    REQUIRE(scene.Sprite(sprite).cutoutVertices.TryPushBack(
        Vec2(CutoutEditorValue, CutoutEditorValue)));
    CutoutOpener opener;
    opener.Add(scene.EmitterId(), scene.emitterPackage.Handle());
    SystemCookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(out, &opener));
    REQUIRE(scene.Sprite(sprite).cutoutVertices.Size() == 1);
    CHECK(scene.Sprite(sprite).cutoutVertices[0] == Vec2(CutoutEditorValue, CutoutEditorValue));
    CHECK(opener.opened <= 1);
}

// 등록과 설정 키: 처리기 표에서 PlumeEmitter가 이 처리기를 찾고 null state는 InvalidArgument,
// 설정 키는 굽기 버전과 LOD 값 채우기 버전이다.
TEST(PlumeEmitterCook_RegistersAndSettingsKey) {
    CutoutScene scene;
    REQUIRE(scene.ready);
    DefaultCookProcessor fallback;
    CookProcessorTable table(scene.env.allocator, scene.env.types, fallback);
    REQUIRE(RegisterPlumeEmitterCookProcessor(&scene.emitterProcessor, table));
    auto found = table.Find(TypeIdOf<PlumeEmitter>());
    REQUIRE(found);
    CHECK(found.Value() == &scene.emitterProcessor);
    auto failed = RegisterPlumeEmitterCookProcessor(nullptr, table);
    REQUIRE(!failed);
    CHECK(failed.Error() == ErrorCode::InvalidArgument);

    AssetIndexEntry entry(scene.env.allocator);
    NuggetKeyWriter written;
    scene.emitterProcessor.WriteSettingsKey(written, entry);
    NuggetKeyWriter expected;
    expected.WriteU32(PlumeCutoutBakeVersion);
    expected.WriteU32(PlumeMeshLodCacheVersion);
    auto left = written.Finish();
    auto right = expected.Finish();
    REQUIRE(left && right);
    CHECK(left.Value() == right.Value());
}

// Build 의존 hook: 이미터는 모든 버전 Sprite의 cutout 텍스처 패키지를 더하고(빈 참조 제외),
// 시스템은 패키지 안 slot 이미터 사본의 그것만 더하며(따로 패키지 이미터는 그 패키지 몫), 같은
// 패키지 텍스처는 더하지 않는다.
TEST(PlumeCutoutCook_BuildDependencyHooks) {
    CutoutScene scene;
    REQUIRE(scene.ready);
    CutoutOpener opener;
    (void)CutoutBuildEmitter(scene, opener);
    (void)scene.AddSprite(scene.emitterVersion, "Bare");
    AssetTypeHookTable hooks(scene.env.allocator, scene.env.types);
    Array<AssetTypeHookRegistration> tokens(scene.env.allocator);
    REQUIRE(RegisterPlumeAssetHooks(hooks, tokens));

    AssetDependencySink emitterSink(scene.env.allocator);
    REQUIRE(hooks.CollectBuildDependencies(scene.Objects(), scene.Access(), scene.emitter,
                                           TypeIdOf<PlumeEmitter>(), scene.EmitterId(),
                                           emitterSink));
    REQUIRE(emitterSink.Dependencies().Size() == 1);
    CHECK(emitterSink.Dependencies()[0].asset == scene.TextureId());

    AssetDependencySink separateSink(scene.env.allocator);
    REQUIRE(hooks.CollectBuildDependencies(scene.Objects(), scene.Access(), scene.system,
                                           TypeIdOf<PlumeSystem>(), scene.systemId, separateSink));
    CHECK(separateSink.Dependencies().IsEmpty());

    CutoutScene inside;
    REQUIRE(inside.ready);
    SystemCookShape insideShape;
    insideShape.callScript = false;
    inside.Build(insideShape);
    inside.SetTexture(inside.AddSprite(inside.emitterVersion, "Sprite"), inside.MakeTexture());
    AssetTypeHookTable insideHooks(inside.env.allocator, inside.env.types);
    Array<AssetTypeHookRegistration> insideTokens(inside.env.allocator);
    REQUIRE(RegisterPlumeAssetHooks(insideHooks, insideTokens));
    AssetDependencySink systemSink(inside.env.allocator);
    REQUIRE(insideHooks.CollectBuildDependencies(inside.Objects(), inside.Access(), inside.system,
                                                 TypeIdOf<PlumeSystem>(), inside.systemId,
                                                 systemSink));
    REQUIRE(systemSink.Dependencies().Size() == 1);
    CHECK(systemSink.Dependencies()[0].asset == inside.TextureId());

    CutoutScene local;
    REQUIRE(local.ready);
    SystemCookShape shape;
    shape.separateEmitter = true;
    shape.callScript = false;
    local.Build(shape);
    const ObjectHandle sprite = local.AddSprite(local.emitterVersion, "Sprite");
    local.SetTexture(sprite, local.MakeTexture(local.emitter));
    AssetTypeHookTable localHooks(local.env.allocator, local.env.types);
    Array<AssetTypeHookRegistration> localTokens(local.env.allocator);
    REQUIRE(RegisterPlumeAssetHooks(localHooks, localTokens));
    AssetDependencySink localSink(local.env.allocator);
    REQUIRE(localHooks.CollectBuildDependencies(local.Objects(), local.Access(), local.emitter,
                                                TypeIdOf<PlumeEmitter>(), local.EmitterId(),
                                                localSink));
    CHECK(localSink.Dependencies().IsEmpty());
}

} // namespace rocks::plume_cutout_cook_test

#endif
