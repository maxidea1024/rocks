#include "TextureImportTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Core/Memory/SystemAllocator.h>
#include <Meta/GeneratedType.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Memory.h>
#include <TestSupport/Test.h>
#include <Texture/Texture.generated.h>
#include <TextureTools/TextureImport.h>

#include <string.h>

// 원본 묶음 재구성 hook 시험이다(Docs/Design/AssetSystem 12.14절 A5j2a — 14.1.103절 대조표):
// 2DArray·CubeArray 잇기(byte 순서·slice·처음 만들기 설정·대입 칸 우선·원본이 있던 배열), 빈 목록,
// 원소 판정(null·원본 없음·크기·형식·sRGB 여부·slice·numLayers·상한·byte 한도), 임포트한 에셋 보호,
// 필드 이름(대소문자), Propagate(바뀐 원소를 가리킬 때만), Volume(기본 타일 식·명시 타일·나머지
// 버림·512 상한·빈 원본 경고·asset-new 기본 원본·Propagate는 타일 유지).
using namespace rocks;
namespace texture_source_rebuild_tests_file {

using texture_import_test::TextureEnv;

namespace {

// hook sink 가짜다(원소 bulk는 공유 MemoryBulkSource — object는 기록만 한다).
class FakeSink final : public AssetSourceRebuildSink {
public:
    explicit FakeSink(Allocator& allocator) noexcept : bulk(allocator), warnings(allocator) {
    }

    Result<Span<const uint8>> ReadBulk(ObjectHandle, const BulkDataRef& ref) noexcept override {
        ++reads;
        if (reads == failReadAt) {
            return Result<Span<const uint8>>::Failure(readError);
        }

        return bulk.ReadBulk(ref);
    }

    Result<BulkDataRef> AddBulk(Array<uint8>&& raw) noexcept override {
        ++adds;
        if (adds == failAddAt) {
            return Result<BulkDataRef>::Failure(addError);
        }

        return bulk.Add(Move(raw));
    }

    bool HasImportRecord() const noexcept override {
        return importRecord;
    }

    AssetSourceRebuildCause Cause() const noexcept override {
        return cause;
    }

    ObjectHandle ChangedSource() const noexcept override {
        return changed;
    }

    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64 detail) noexcept override {
        failCode = code;
        failError = error;
        failDetail = detail;
        return Result<void>::Failure(failReplace != ErrorCode::None ? failReplace : error);
    }

    Result<void> Warn(AssetDiagnosticCode code, uint64 detail) noexcept override {
        if (warnError != ErrorCode::None) {
            return Result<void>::Failure(warnError);
        }

        return warnings.TryPushBack(texture_import_test::SeenWarning{code, detail});
    }

    Result<void> BeforeWrite() noexcept override {
        ++beforeWrites;
        return beforeWriteError == ErrorCode::None ? Result<void>::Success()
                                                   : Result<void>::Failure(beforeWriteError);
    }

    void MarkRebuilt() noexcept override {
        // 쓰기 전에 알렸어야 한다(열린 채 재임포트가 옛 값을 기록한다).
        CHECK(beforeWrites > rebuilds);
        ++rebuilds;
    }

    usize beforeWrites = 0;
    ErrorCode beforeWriteError = ErrorCode::None;

    MemoryBulkSource bulk;
    Array<texture_import_test::SeenWarning> warnings;
    bool importRecord = false;
    AssetSourceRebuildCause cause = AssetSourceRebuildCause::Edit;
    ObjectHandle changed{};
    AssetDiagnosticCode failCode = AssetDiagnosticCode::None;
    ErrorCode failError = ErrorCode::None;
    uint64 failDetail = 0;
    usize reads = 0;
    usize adds = 0;
    usize rebuilds = 0;
    // sink 실패 주입(0·None이면 없음): reads·adds가 이 값이 되는 호출이 그 오류로, Warn은
    // warnError로 실패하고, Fail은 failReplace를 돌려준다(진단은 기록한다).
    usize failReadAt = 0;
    usize failAddAt = 0;
    ErrorCode readError = ErrorCode::IoError;
    ErrorCode addError = ErrorCode::IoError;
    ErrorCode warnError = ErrorCode::None;
    ErrorCode failReplace = ErrorCode::None;
};

// 텍스처 타입·hook 표·객체를 가진 장면이다.
struct RebuildScene {
    RebuildScene() noexcept
        : table(env.allocator, env.types), tokens(env.allocator), roots(env.allocator) {
        ready = env.ready && static_cast<bool>(RegisterTextureTypeHooks(nullptr, table, tokens));
    }

    ~RebuildScene() noexcept {
        roots.Clear();
        tokens.Clear();
    }

    ObjectAccessContext Access() const noexcept {
        return env.objects.OwnerAccess();
    }

    // type 텍스처를 만든다.
    ObjectHandle Make(TypeId type) noexcept {
        auto made = env.objects.NewObject<Texture>(Access(), type);
        if (!made) {
            return {};
        }

        const ObjectHandle handle = made.Value().Handle();
        return roots.TryPushBack(Move(made.Value())) ? handle : ObjectHandle{};
    }

    template <class Fn>
    bool Edit(ObjectHandle handle, Fn&& fn) noexcept {
        auto borrowed = env.objects.ResolveForWrite<Texture>(Access(), handle);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        return value && fn(*value.Value());
    }

    // 원본(format, x, y, slices — byte는 seed 무늬)을 둔 원소를 만든다.
    ObjectHandle Element(FakeSink& sink, TypeId type, TextureSourceFormat format, uint32 x,
                         uint32 y, uint32 slices, uint8 seed, bool srgb = false) noexcept {
        const ObjectHandle handle = Make(type);
        Array<uint8> bytes(env.allocator);
        const usize count = usize{x} * y * slices * TextureSourceTexelBytes(format);
        if (handle.IsNull() || !bytes.TryResize(count)) {
            return {};
        }

        for (usize index = 0; index < count; ++index) {
            bytes[index] = static_cast<uint8>(seed + index);
        }

        auto ref = sink.bulk.Add(Move(bytes));
        if (!ref) {
            return {};
        }

        const BulkDataRef bulk = ref.Value();
        const bool edited = Edit(handle, [&](Texture& texture) noexcept {
            texture.source.format = format;
            texture.source.sizeX = x;
            texture.source.sizeY = y;
            texture.source.numSlices = slices;
            texture.source.bulk = bulk;
            texture.srgb = srgb ? 1 : 0;
            return true;
        });
        return edited ? handle : ObjectHandle{};
    }

    // 배열 owner의 sourceTextures에 handles를 차례로 넣는다(null 포함).
    bool SetList(ObjectHandle owner, bool cube, Span<const ObjectHandle> handles) noexcept {
        auto borrowed = env.objects.ResolveForWrite<Texture>(Access(), owner);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return false;
        }

        for (ObjectHandle handle : handles) {
            Result<void> added = Result<void>::Success();
            if (cube) {
                auto& list = static_cast<TextureCubeArray*>(value.Value())->sourceTextures;
                added = env.objects.InsertReferenceAt(Access(), owner, list, list.Size(), handle);
            } else {
                auto& list = static_cast<Texture2DArray*>(value.Value())->sourceTextures;
                added = env.objects.InsertReferenceAt(Access(), owner, list, list.Size(), handle);
            }

            if (!added) {
                return false;
            }
        }

        return true;
    }

    bool SetSource2D(ObjectHandle owner, ObjectHandle source, int32 tileX, int32 tileY) noexcept {
        auto borrowed = env.objects.ResolveForWrite<Texture>(Access(), owner);
        if (!borrowed) {
            return false;
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return false;
        }

        auto& volume = static_cast<VolumeTexture&>(*value.Value());
        volume.source2DTileSizeX = tileX;
        volume.source2DTileSizeY = tileY;
        return static_cast<bool>(
            env.objects.SetReference(Access(), owner, volume.source2DTexture, source));
    }

    Result<void> Rebuild(ObjectHandle object, Span<const StringView> fields,
                         FakeSink& sink) noexcept {
        auto lease = env.objects.AcquireType(Access(), object);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        return table.RebuildSource(env.objects, Access(), object, lease.Value().Id(), AssetId{},
                                   fields, sink);
    }

    const Texture* Read(ObjectHandle handle) noexcept {
        auto borrowed = env.objects.Resolve<Texture>(Access(), handle);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    TextureEnv env;
    AssetTypeHookTable table;
    Array<AssetTypeHookRegistration> tokens;
    Array<RootRef<Texture>> roots;
    bool ready = false;
};

const StringView SourceTextures[] = {"sourceTextures"};
const StringView Source2D[] = {"source2DTexture"};
const StringView TileSizeY[] = {"source2DTileSizeY"};

} // namespace

// 2DArray 잇기: 원소 둘의 mip 0 byte를 원소 순으로 잇고(4×4 G8 slice 2), 처음 만들기는 첫 원소의
// Compression·LODGroup과 NoMipmaps·PowerOfTwo None·NeverStream을 가져오며(대입 칸은 둔다), 배열
// SRGB는 첫 원소의 sRGB 여부다. 원본이 있던 배열은 설정을 바꾸지 않는다. 필드 이름은 대소문자를
// 무시한다.
TEST(TextureSourceRebuild_ArrayConcat) {
    RebuildScene scene;
    REQUIRE(scene.ready);
    FakeSink sink(scene.env.allocator);
    const ObjectHandle a =
        scene.Element(sink, TypeIdOf<Texture2D>(), TextureSourceFormat::G8, 4, 4, 1, 10, true);
    const ObjectHandle b =
        scene.Element(sink, TypeIdOf<Texture2D>(), TextureSourceFormat::G8, 4, 4, 1, 100, true);
    REQUIRE(!a.IsNull() && !b.IsNull());
    REQUIRE(scene.Edit(a, [](Texture& texture) noexcept {
        texture.compressionSettings = TextureCompressionSettings::Masks;
        texture.lodGroup = TextureGroup::UI;
        return true;
    }));
    const ObjectHandle array = scene.Make(TypeIdOf<Texture2DArray>());
    const ObjectHandle list[] = {a, b};
    REQUIRE(scene.SetList(array, false, list));
    const StringView fields[] = {"SourceTextures", "lodGroup"};
    REQUIRE(scene.Edit(array, [](Texture& texture) noexcept {
        texture.lodGroup = TextureGroup::Skybox;
        return true;
    }));
    // 쓰기를 거부하면 그 오류 그대로이고 배열을 쓰지 않는다.
    sink.beforeWriteError = ErrorCode::PermissionDenied;
    CHECK(scene.Rebuild(array, fields, sink).Error() == ErrorCode::PermissionDenied);
    CHECK(sink.rebuilds == 0 && sink.beforeWrites == 1 && scene.Read(array)->source.numSlices != 2);
    sink.beforeWriteError = ErrorCode::None;
    REQUIRE(scene.Rebuild(array, fields, sink));
    const Texture* made = scene.Read(array);
    REQUIRE(made != nullptr);
    CHECK(made->source.format == TextureSourceFormat::G8 && made->source.sizeX == 4 &&
          made->source.sizeY == 4 && made->source.numSlices == 2 && made->source.numMips == 1 &&
          made->srgb == 1);
    CHECK(made->compressionSettings == TextureCompressionSettings::Masks &&
          made->mipGenSettings == TextureMipGenSettings::NoMipmaps &&
          made->powerOfTwoMode == TexturePowerOfTwoSetting::None &&
          made->lodGroup == TextureGroup::Skybox && made->neverStream == 1);
    auto bytes = sink.bulk.ReadBulk(made->source.bulk);
    REQUIRE(bytes && bytes.Value().Size() == 32);
    CHECK(bytes.Value()[0] == 10 && bytes.Value()[15] == 25 && bytes.Value()[16] == 100 &&
          bytes.Value()[31] == 115);

    // 원본이 있던 배열: 다시 대입해도 설정을 바꾸지 않는다(원소 갱신은 다시 복사한다).
    REQUIRE(scene.Edit(array, [](Texture& texture) noexcept {
        texture.mipGenSettings = TextureMipGenSettings::SimpleAverage;
        texture.neverStream = 0;
        return true;
    }));
    REQUIRE(scene.Edit(b, [](Texture& texture) noexcept {
        texture.srgb = 1;
        return true;
    }));
    REQUIRE(scene.Rebuild(array, SourceTextures, sink));
    made = scene.Read(array);
    REQUIRE(made != nullptr);
    CHECK(made->mipGenSettings == TextureMipGenSettings::SimpleAverage && made->neverStream == 0);

    // 묶음 필드가 없으면 아무것도 하지 않는다.
    const usize adds = sink.adds;
    const StringView other[] = {"label"};
    REQUIRE(scene.Rebuild(array, other, sink));
    CHECK(sink.adds == adds);
}

// CubeArray: 원소 6면 × 2 → slice 12, slice가 6이 아닌 원소는 InvalidSetting(번호), 상한 42개.
TEST(TextureSourceRebuild_CubeArray) {
    RebuildScene scene;
    REQUIRE(scene.ready);
    FakeSink sink(scene.env.allocator);
    const ObjectHandle a =
        scene.Element(sink, TypeIdOf<TextureCube>(), TextureSourceFormat::RGBA8, 2, 2, 6, 1);
    const ObjectHandle b =
        scene.Element(sink, TypeIdOf<TextureCube>(), TextureSourceFormat::RGBA8, 2, 2, 6, 2);
    const ObjectHandle array = scene.Make(TypeIdOf<TextureCubeArray>());
    const ObjectHandle list[] = {a, b};
    REQUIRE(scene.SetList(array, true, list));
    REQUIRE(scene.Rebuild(array, SourceTextures, sink));
    const Texture* made = scene.Read(array);
    REQUIRE(made != nullptr);
    CHECK(made->source.numSlices == 12 && made->source.bulk.rawBytes == 2 * 2 * 4 * 12);

    const ObjectHandle flat =
        scene.Element(sink, TypeIdOf<TextureCube>(), TextureSourceFormat::RGBA8, 2, 2, 1, 3);
    const ObjectHandle bad = scene.Make(TypeIdOf<TextureCubeArray>());
    const ObjectHandle mixed[] = {a, flat};
    REQUIRE(scene.SetList(bad, true, mixed));
    CHECK(scene.Rebuild(bad, SourceTextures, sink).Error() == ErrorCode::InvalidArgument &&
          sink.failCode == AssetDiagnosticCode::InvalidSetting && sink.failDetail == 1);

    // 상한(42 = 256 / 6)을 넘는 43개.
    const ObjectHandle many = scene.Make(TypeIdOf<TextureCubeArray>());
    Array<ObjectHandle> cubes(scene.env.allocator);
    for (usize index = 0; index < 43; ++index) {
        REQUIRE(cubes.TryPushBack(a));
    }

    REQUIRE(scene.SetList(many, true, cubes.View()));
    CHECK(scene.Rebuild(many, SourceTextures, sink).Error() == ErrorCode::InvalidArgument &&
          sink.failCode == AssetDiagnosticCode::InvalidSetting && sink.failDetail == 42);
}

// 원소 mip(12.18 TP5a — UE Texture2DArray.cpp 449–464): mip 사슬을 가진 원소는 mip 0만 복사한다.
TEST(TextureSourceRebuild_ElementMipsUseMip0) {
    RebuildScene scene;
    REQUIRE(scene.ready);
    FakeSink sink(scene.env.allocator);
    const TypeId plane = TypeIdOf<Texture2D>();
    const ObjectHandle first = scene.Element(sink, plane, TextureSourceFormat::G8, 4, 4, 1, 3);
    const ObjectHandle mipped = scene.Make(plane);
    Array<uint8> chain(scene.env.allocator);
    REQUIRE(chain.TryResize(16 + 4 + 1));
    for (usize index = 0; index < chain.Size(); ++index) {
        chain[index] = static_cast<uint8>(100 + index);
    }

    auto ref = sink.bulk.Add(Move(chain));
    REQUIRE(ref);
    REQUIRE(scene.Edit(mipped, [&](Texture& texture) noexcept {
        texture.source.format = TextureSourceFormat::G8;
        texture.source.sizeX = 4;
        texture.source.sizeY = 4;
        texture.source.numSlices = 1;
        texture.source.numMips = 3;
        texture.source.bulk = ref.Value();
        // 첫 원소와 같은 감마(다르면 A5j2b 변환을 탄다).
        texture.srgb = 0;
        return true;
    }));
    const ObjectHandle array = scene.Make(TypeIdOf<Texture2DArray>());
    const ObjectHandle list[] = {first, mipped};
    REQUIRE(scene.SetList(array, false, list));
    REQUIRE(scene.Rebuild(array, SourceTextures, sink));
    const Texture* made = scene.Read(array);
    REQUIRE(made != nullptr);
    CHECK(made->source.numSlices == 2 && made->source.numMips == 1);
    auto bytes = sink.bulk.ReadBulk(made->source.bulk);
    REQUIRE(bytes && bytes.Value().Size() == 32);
    CHECK(bytes.Value()[16] == 100 && bytes.Value()[31] == 115);
}

// 원소 판정: null·원본 없음·numLayers·mip 사슬과 맞지 않는 bulk·byte 한도(할당 전), 빈 목록 → 빈
// 원본, 임포트한 배열 보호. 크기·형식·감마가 다른 원소는 거부하지 않고 A5j2b 변환을
// 탄다(TextureSourceRebuild_ArrayConversion).
TEST(TextureSourceRebuild_ArrayChecks) {
    RebuildScene scene;
    REQUIRE(scene.ready);
    FakeSink sink(scene.env.allocator);
    const TypeId plane = TypeIdOf<Texture2D>();
    const ObjectHandle good = scene.Element(sink, plane, TextureSourceFormat::G8, 4, 4, 1, 1, true);
    const ObjectHandle empty = scene.Make(plane);
    const ObjectHandle layered =
        scene.Element(sink, plane, TextureSourceFormat::G8, 4, 4, 1, 5, true);
    REQUIRE(scene.Edit(layered, [](Texture& texture) noexcept {
        texture.source.numLayers = 2;
        return true;
    }));
    const ObjectHandle mipped =
        scene.Element(sink, plane, TextureSourceFormat::G8, 4, 4, 1, 9, true);
    REQUIRE(scene.Edit(mipped, [](Texture& texture) noexcept {
        texture.source.numMips = 3;
        return true;
    }));
    struct Case {
        ObjectHandle second;
        AssetDiagnosticCode code;
        ErrorCode error;
    };
    const Case cases[] = {
        {ObjectHandle{}, AssetDiagnosticCode::InvalidSetting, ErrorCode::InvalidArgument},
        {empty, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument},
        {layered, AssetDiagnosticCode::UnsupportedSetting, ErrorCode::Unsupported},
        // numMips 3인데 bulk가 mip 0뿐이다(원소 mip은 받지만 bulk는 mip 사슬이어야 한다 — 12.18
        // TP5a).
        {mipped, AssetDiagnosticCode::InvalidSource, ErrorCode::InvalidArgument},
    };
    for (const Case& item : cases) {
        const ObjectHandle array = scene.Make(TypeIdOf<Texture2DArray>());
        const ObjectHandle list[] = {good, item.second};
        REQUIRE(scene.SetList(array, false, list));
        sink.failCode = AssetDiagnosticCode::None;
        CHECK(scene.Rebuild(array, SourceTextures, sink).Error() == item.error &&
              sink.failCode == item.code && sink.failDetail == 1);
        const Texture* left = scene.Read(array);
        REQUIRE(left != nullptr);
        CHECK(left->source.bulk.IsEmpty());
    }

    // G16 + SRGB on은 선형(UE GetGammaSpace)이라 G16 SRGB off와 섞을 수 있고 배열 SRGB는 off다.
    const ObjectHandle g16On =
        scene.Element(sink, plane, TextureSourceFormat::G16, 2, 2, 1, 6, true);
    const ObjectHandle g16Off =
        scene.Element(sink, plane, TextureSourceFormat::G16, 2, 2, 1, 7, false);
    const ObjectHandle linear = scene.Make(TypeIdOf<Texture2DArray>());
    const ObjectHandle pair[] = {g16On, g16Off};
    REQUIRE(scene.SetList(linear, false, pair));
    REQUIRE(scene.Rebuild(linear, SourceTextures, sink));
    const Texture* mixed = scene.Read(linear);
    REQUIRE(mixed != nullptr);
    CHECK(mixed->source.numSlices == 2 && mixed->srgb == 0);

    // byte 한도: 16384² RGBA32F 둘(8 GiB)은 읽기·할당 전에 CapacityExceeded다.
    const ObjectHandle huge = scene.Element(sink, plane, TextureSourceFormat::G8, 1, 1, 1, 8);
    REQUIRE(scene.Edit(huge, [](Texture& texture) noexcept {
        texture.source.format = TextureSourceFormat::RGBA32F;
        texture.source.sizeX = 16384;
        texture.source.sizeY = 16384;
        return true;
    }));
    const ObjectHandle large = scene.Make(TypeIdOf<Texture2DArray>());
    const ObjectHandle twice[] = {huge, huge};
    REQUIRE(scene.SetList(large, false, twice));
    const usize reads = sink.reads;
    CHECK(scene.Rebuild(large, SourceTextures, sink).Error() == ErrorCode::CapacityExceeded &&
          sink.failCode == AssetDiagnosticCode::InvalidSetting && sink.reads == reads);

    // 빈 목록 → 빈 원본, 임포트한 배열은 그대로·묶음 대입은 거부.
    const ObjectHandle cleared = scene.Make(TypeIdOf<Texture2DArray>());
    const ObjectHandle one[] = {good};
    REQUIRE(scene.SetList(cleared, false, one));
    REQUIRE(scene.Rebuild(cleared, SourceTextures, sink));
    const ObjectHandle emptied = scene.Make(TypeIdOf<Texture2DArray>());
    REQUIRE(scene.Edit(emptied, [&](Texture& texture) noexcept {
        texture.source = scene.Read(cleared)->source;
        return true;
    }));
    REQUIRE(scene.Rebuild(emptied, SourceTextures, sink));
    CHECK(scene.Read(emptied)->source.bulk.IsEmpty());
    sink.importRecord = true;
    REQUIRE(scene.Edit(emptied, [&](Texture& texture) noexcept {
        texture.source = scene.Read(cleared)->source;
        return true;
    }));
    REQUIRE(scene.Rebuild(emptied, SourceTextures, sink));
    CHECK(!scene.Read(emptied)->source.bulk.IsEmpty());
    sink.failCode = AssetDiagnosticCode::None;
    CHECK(scene.Rebuild(cleared, SourceTextures, sink).Error() == ErrorCode::InvalidArgument &&
          sink.failCode == AssetDiagnosticCode::InvalidSetting);
    sink.importRecord = false;
}

namespace {

// 배열을 만들어 list로 재구성하고 결과 원본과 byte를 돌려준다(실패면 null).
const Texture* Rebuilt(RebuildScene& scene, FakeSink& sink, bool cube,
                       Span<const ObjectHandle> list, Array<uint8>& bytes) noexcept {
    const ObjectHandle array =
        scene.Make(cube ? TypeIdOf<TextureCubeArray>() : TypeIdOf<Texture2DArray>());
    if (array.IsNull() || !scene.SetList(array, cube, list) ||
        !scene.Rebuild(array, SourceTextures, sink)) {
        return nullptr;
    }

    const Texture* made = scene.Read(array);
    if (made == nullptr) {
        return nullptr;
    }

    auto read = sink.bulk.ReadBulk(made->source.bulk);
    if (!read || !bytes.TryAppend(read.Value())) {
        return nullptr;
    }

    return made;
}

} // namespace

// A5j2b 변환(12.14절): 형식이 다른 원소는 공통 형식(G8 + RGBA8 → RGBA8, 첫 원소는 (L, L, L, 255)
// 복제, 둘째는 byte 그대로), sRGB와 legacy gamma(Pow22)가 섞이면 RGBA32F 선형(SRGB off), 둘 다
// sRGB가 아니면 같은 형식은 byte 그대로(legacy 원소도), G16 선형 + RGBA8 sRGB → RGBA32F, R16F +
// RGBA16F → RGBA16F의 (v, 0, 0, 1), 크기가 다른 2DArray 원소는 최대 X·Y(같은 크기 원소는 byte
// 그대로). CubeArray는 형식이 달라도 받고 크기가 다르면 InvalidSetting이다.
TEST(TextureSourceRebuild_ArrayConversion) {
    RebuildScene scene;
    REQUIRE(scene.ready);
    FakeSink sink(scene.env.allocator);
    const TypeId plane = TypeIdOf<Texture2D>();
    const ObjectHandle gray =
        scene.Element(sink, plane, TextureSourceFormat::G8, 2, 2, 1, 10, true);
    const ObjectHandle rgba =
        scene.Element(sink, plane, TextureSourceFormat::RGBA8, 2, 2, 1, 50, true);
    {
        const ObjectHandle list[] = {gray, rgba};
        Array<uint8> bytes(scene.env.allocator);
        const Texture* made = Rebuilt(scene, sink, false, list, bytes);
        REQUIRE(made != nullptr);
        CHECK(made->source.format == TextureSourceFormat::RGBA8 && made->srgb == 1 &&
              bytes.Size() == 2 * 2 * 4 * 2);
        for (uint32 texel = 0; texel < 4; ++texel) {
            const uint8 value = static_cast<uint8>(10 + texel);
            CHECK(bytes[texel * 4] == value && bytes[texel * 4 + 1] == value &&
                  bytes[texel * 4 + 2] == value && bytes[texel * 4 + 3] == 255);
        }

        for (uint32 index = 0; index < 16; ++index) {
            CHECK(bytes[16 + index] == static_cast<uint8>(50 + index));
        }
    }

    // sRGB + Pow22: 감마가 갈려 RGBA32F 선형이다.
    const ObjectHandle legacy =
        scene.Element(sink, plane, TextureSourceFormat::G8, 2, 2, 1, 20, true);
    REQUIRE(scene.Edit(legacy, [](Texture& texture) noexcept {
        texture.useLegacyGamma = 1;
        return true;
    }));
    {
        const ObjectHandle list[] = {gray, legacy};
        Array<uint8> bytes(scene.env.allocator);
        const Texture* made = Rebuilt(scene, sink, false, list, bytes);
        REQUIRE(made != nullptr);
        CHECK(made->source.format == TextureSourceFormat::RGBA32F && made->srgb == 0 &&
              bytes.Size() == 2 * 2 * 16 * 2);
    }

    // Pow22 + 선형: 둘 다 sRGB가 아니라 같은 형식은 byte 그대로(UE memcpy), SRGB off.
    const ObjectHandle plain = scene.Element(sink, plane, TextureSourceFormat::G8, 2, 2, 1, 30);
    {
        const ObjectHandle list[] = {legacy, plain};
        Array<uint8> bytes(scene.env.allocator);
        const Texture* made = Rebuilt(scene, sink, false, list, bytes);
        REQUIRE(made != nullptr);
        CHECK(made->source.format == TextureSourceFormat::G8 && made->srgb == 0 &&
              bytes.Size() == 8 && bytes[0] == 20 && bytes[3] == 23 && bytes[4] == 30);
    }

    // 크기만 다른 Pow22 원소는 배열 감마(선형)로 재해석해 재표본한다(같은 크기 Pow22 원소의 byte
    // 그대로와 같은 뜻 — 12.14절 A5j2b 3번): 균일 값 20의 2×2 Pow22 원소를 4×2 선형 원소와 묶으면
    // 20 그대로다.
    const ObjectHandle uniform =
        scene.Element(sink, plane, TextureSourceFormat::G8, 2, 2, 1, 0, true);
    REQUIRE(scene.Edit(uniform, [&](Texture& texture) noexcept {
        texture.useLegacyGamma = 1;
        return true;
    }));
    {
        Array<uint8> flat(scene.env.allocator);
        REQUIRE(flat.TryResize(4));
        for (uint8& value : flat) {
            value = 20;
        }

        auto ref = sink.bulk.Add(Move(flat));
        REQUIRE(ref);
        REQUIRE(scene.Edit(uniform, [&](Texture& texture) noexcept {
            texture.source.bulk = ref.Value();
            return true;
        }));
        const ObjectHandle wideLinear =
            scene.Element(sink, plane, TextureSourceFormat::G8, 4, 2, 1, 70);
        const ObjectHandle list[] = {uniform, wideLinear};
        Array<uint8> bytes(scene.env.allocator);
        const Texture* made = Rebuilt(scene, sink, false, list, bytes);
        REQUIRE(made != nullptr);
        CHECK(made->source.format == TextureSourceFormat::G8 && made->srgb == 0 &&
              bytes.Size() == 16);
        bool kept = true;
        for (usize index = 0; index < 8; ++index) {
            kept = kept && bytes[index] == 20;
        }

        CHECK(kept);
    }

    // G16 선형 + RGBA8 sRGB → RGBA32F.
    const ObjectHandle wide16 = scene.Element(sink, plane, TextureSourceFormat::G16, 2, 2, 1, 40);
    {
        const ObjectHandle list[] = {wide16, rgba};
        Array<uint8> bytes(scene.env.allocator);
        const Texture* made = Rebuilt(scene, sink, false, list, bytes);
        REQUIRE(made != nullptr);
        CHECK(made->source.format == TextureSourceFormat::RGBA32F && made->srgb == 0);
    }

    // R16F + RGBA16F → RGBA16F: R16F 원소는 (v, 0, 0, 1)이다.
    const ObjectHandle red = scene.Element(sink, plane, TextureSourceFormat::R16F, 2, 2, 1, 0);
    const ObjectHandle half4 = scene.Element(sink, plane, TextureSourceFormat::RGBA16F, 2, 2, 1, 0);
    {
        const ObjectHandle list[] = {red, half4};
        Array<uint8> bytes(scene.env.allocator);
        const Texture* made = Rebuilt(scene, sink, false, list, bytes);
        REQUIRE(made != nullptr && made->source.format == TextureSourceFormat::RGBA16F);
        constexpr uint16 HalfOne = 0x3C00;
        for (uint32 texel = 0; texel < 4; ++texel) {
            const uint8* out = bytes.Data() + texel * 8;
            const uint16 r = static_cast<uint16>(out[0] | (out[1] << 8));
            const uint16 expected = static_cast<uint16>(texel * 2 | ((texel * 2 + 1) << 8));
            CHECK(r == expected && out[2] == 0 && out[3] == 0 && out[4] == 0 && out[5] == 0 &&
                  static_cast<uint16>(out[6] | (out[7] << 8)) == HalfOne);
        }
    }

    // 크기가 다른 2DArray 원소: 최대 X·Y로, 같은 크기 원소는 byte 그대로.
    const ObjectHandle wide =
        scene.Element(sink, plane, TextureSourceFormat::G8, 4, 2, 1, 60, true);
    {
        const ObjectHandle list[] = {gray, wide};
        Array<uint8> bytes(scene.env.allocator);
        const Texture* made = Rebuilt(scene, sink, false, list, bytes);
        REQUIRE(made != nullptr);
        CHECK(made->source.format == TextureSourceFormat::G8 && made->source.sizeX == 4 &&
              made->source.sizeY == 2 && made->srgb == 1 && bytes.Size() == 4 * 2 * 2);
        for (uint32 index = 0; index < 8; ++index) {
            CHECK(bytes[8 + index] == static_cast<uint8>(60 + index));
        }
    }

    // CubeArray: 형식이 달라도 받고(G8 + RGBA8 → RGBA8), 크기가 다르면 거부한다.
    const ObjectHandle cubeGray =
        scene.Element(sink, TypeIdOf<TextureCube>(), TextureSourceFormat::G8, 2, 2, 6, 1, true);
    const ObjectHandle cubeRgba =
        scene.Element(sink, TypeIdOf<TextureCube>(), TextureSourceFormat::RGBA8, 2, 2, 6, 2, true);
    const ObjectHandle cubeWide =
        scene.Element(sink, TypeIdOf<TextureCube>(), TextureSourceFormat::G8, 4, 4, 6, 3, true);
    {
        const ObjectHandle list[] = {cubeGray, cubeRgba};
        Array<uint8> bytes(scene.env.allocator);
        const Texture* made = Rebuilt(scene, sink, true, list, bytes);
        REQUIRE(made != nullptr);
        CHECK(made->source.format == TextureSourceFormat::RGBA8 && made->source.numSlices == 12 &&
              bytes.Size() == 2 * 2 * 4 * 12);
        const ObjectHandle bad = scene.Make(TypeIdOf<TextureCubeArray>());
        const ObjectHandle mixed[] = {cubeGray, cubeWide};
        REQUIRE(scene.SetList(bad, true, mixed));
        sink.failCode = AssetDiagnosticCode::None;
        CHECK(scene.Rebuild(bad, SourceTextures, sink).Error() == ErrorCode::InvalidArgument &&
              sink.failCode == AssetDiagnosticCode::InvalidSetting && sink.failDetail == 1);
    }
}

// Propagate: 바뀐 원소를 가리키는 배열만 다시 복사하고(대입 필드 없이), 가리키지 않으면 그대로다.
TEST(TextureSourceRebuild_Propagate) {
    RebuildScene scene;
    REQUIRE(scene.ready);
    FakeSink sink(scene.env.allocator);
    const ObjectHandle a =
        scene.Element(sink, TypeIdOf<Texture2D>(), TextureSourceFormat::G8, 2, 2, 1, 1);
    const ObjectHandle other =
        scene.Element(sink, TypeIdOf<Texture2D>(), TextureSourceFormat::G8, 2, 2, 1, 2);
    const ObjectHandle array = scene.Make(TypeIdOf<Texture2DArray>());
    const ObjectHandle list[] = {a};
    REQUIRE(scene.SetList(array, false, list));
    sink.cause = AssetSourceRebuildCause::Propagate;
    sink.changed = other;
    const usize rebuilds = sink.rebuilds;
    REQUIRE(scene.Rebuild(array, {}, sink));
    CHECK(scene.Read(array)->source.bulk.IsEmpty() && sink.rebuilds == rebuilds);
    sink.changed = a;
    REQUIRE(scene.Rebuild(array, {}, sink));
    CHECK(scene.Read(array)->source.numSlices == 1 && !scene.Read(array)->source.bulk.IsEmpty() &&
          sink.rebuilds == rebuilds + 1);
    // 전파는 처음 만들기 설정을 바꾸지 않는다(원본이 비어 있던 배열이어도 — UE
    // UpdateSourceFromSourceTextures(false)).
    CHECK(scene.Read(array)->mipGenSettings != TextureMipGenSettings::NoMipmaps &&
          scene.Read(array)->neverStream == 0);

    // ImportRecord가 있는 묶음은 전파에서 실패시키지 않고 둔다.
    const ObjectHandle imported = scene.Make(TypeIdOf<Texture2DArray>());
    REQUIRE(scene.SetList(imported, false, list));
    sink.importRecord = true;
    REQUIRE(scene.Rebuild(imported, {}, sink));
    CHECK(scene.Read(imported)->source.bulk.IsEmpty());
    sink.importRecord = false;
}

// Volume: 기본 타일(8×8 → 타일 4×4·깊이 4, 10×27 → 타일 5×13·깊이 4 — 정수 나눗셈 경계), 타일 순서
// byte, 명시 타일(2×2 → 깊이 16), 512 상한, 타일 0·음수 → 빈 원본 + SourceCleared, asset-new 기본
// 원본 1×1 RGBA8 (0, 0, 0, 255), 임포트한 Volume 보호, Propagate는 타일을 다시 정하지 않는다.
TEST(TextureSourceRebuild_Volume) {
    RebuildScene scene;
    REQUIRE(scene.ready);
    FakeSink sink(scene.env.allocator);
    const TypeId plane = TypeIdOf<Texture2D>();
    const ObjectHandle atlas = scene.Element(sink, plane, TextureSourceFormat::G8, 8, 8, 1, 0);
    const ObjectHandle volume = scene.Make(TypeIdOf<VolumeTexture>());
    REQUIRE(scene.SetSource2D(volume, atlas, 0, 0));
    REQUIRE(scene.Rebuild(volume, Source2D, sink));
    const Texture* made = scene.Read(volume);
    REQUIRE(made != nullptr);
    const auto* typed = static_cast<const VolumeTexture*>(made);
    CHECK(typed->source2DTileSizeX == 4 && typed->source2DTileSizeY == 4 &&
          made->source.sizeX == 4 && made->source.sizeY == 4 && made->source.numSlices == 4);
    auto bytes = sink.bulk.ReadBulk(made->source.bulk);
    REQUIRE(bytes && bytes.Value().Size() == 64);
    // 타일 1(오른쪽 위)의 첫 texel = 원본 (4, 0) = 4, 타일 2(왼쪽 아래)의 첫 texel = (0, 4) = 32.
    CHECK(bytes.Value()[0] == 0 && bytes.Value()[16] == 4 && bytes.Value()[32] == 32 &&
          bytes.Value()[16 + 5] == 4 + 8 + 1);

    const ObjectHandle odd = scene.Element(sink, plane, TextureSourceFormat::G8, 10, 27, 1, 0);
    REQUIRE(scene.SetSource2D(volume, odd, 0, 0));
    REQUIRE(scene.Rebuild(volume, Source2D, sink));
    made = scene.Read(volume);
    typed = static_cast<const VolumeTexture*>(made);
    CHECK(typed->source2DTileSizeX == 5 && typed->source2DTileSizeY == 13 &&
          made->source.numSlices == 4);

    // 명시 타일(대입한 타일은 다시 정하지 않는다).
    REQUIRE(scene.SetSource2D(volume, atlas, 2, 2));
    const StringView explicitFields[] = {"source2DTexture", "source2DTileSizeX"};
    REQUIRE(scene.Rebuild(volume, explicitFields, sink));
    CHECK(scene.Read(volume)->source.numSlices == 16);

    // 512 상한(64×64를 2×2 타일 → 1024장).
    const ObjectHandle big = scene.Element(sink, plane, TextureSourceFormat::G8, 64, 64, 1, 0);
    REQUIRE(scene.SetSource2D(volume, big, 2, 2));
    const StringView tileField[] = {"source2DTileSizeY"};
    REQUIRE(scene.Rebuild(volume, tileField, sink));
    CHECK(scene.Read(volume)->source.numSlices == 512);

    // 타일 0·음수 → 빈 원본 + 경고.
    const int32 tiles[] = {0, -3};
    for (int32 tile : tiles) {
        sink.warnings.Clear();
        REQUIRE(scene.SetSource2D(volume, atlas, tile, 4));
        REQUIRE(scene.Rebuild(volume, tileField, sink));
        CHECK(scene.Read(volume)->source.bulk.IsEmpty() && sink.warnings.Size() == 1 &&
              sink.warnings[0].code == AssetDiagnosticCode::SourceCleared);
    }

    // Propagate는 지금 타일 그대로(2×2 — 기본 4×4로 바꾸지 않는다).
    REQUIRE(scene.SetSource2D(volume, atlas, 2, 2));
    sink.cause = AssetSourceRebuildCause::Propagate;
    sink.changed = atlas;
    REQUIRE(scene.Rebuild(volume, {}, sink));
    CHECK(scene.Read(volume)->source.numSlices == 16);

    // asset-new 기본 원본.
    sink.cause = AssetSourceRebuildCause::New;
    sink.changed = ObjectHandle{};
    const ObjectHandle fresh = scene.Make(TypeIdOf<VolumeTexture>());
    REQUIRE(scene.Rebuild(fresh, {}, sink));
    const Texture* placeholder = scene.Read(fresh);
    REQUIRE(placeholder != nullptr);
    CHECK(placeholder->source.format == TextureSourceFormat::RGBA8 &&
          placeholder->source.sizeX == 1 && placeholder->source.numSlices == 1);
    auto texel = sink.bulk.ReadBulk(placeholder->source.bulk);
    REQUIRE(texel && texel.Value().Size() == 4);
    CHECK(texel.Value()[0] == 0 && texel.Value()[3] == 255);

    // 디코더 한도(16384)를 넘는 원본 2D는 기본 타일 계산 전에 거부한다.
    {
        const ObjectHandle wide = scene.Element(sink, plane, TextureSourceFormat::G8, 1, 1, 1, 0);
        REQUIRE(scene.Edit(wide, [](Texture& texture) noexcept {
            texture.source.sizeX = 16385;
            return true;
        }));
        const ObjectHandle huge = scene.Make(TypeIdOf<VolumeTexture>());
        REQUIRE(scene.SetSource2D(huge, wide, 0, 0));
        sink.cause = AssetSourceRebuildCause::Edit;
        sink.failCode = AssetDiagnosticCode::None;
        CHECK(scene.Rebuild(huge, Source2D, sink).Error() == ErrorCode::CapacityExceeded &&
              sink.failCode == AssetDiagnosticCode::InvalidSetting);
        sink.cause = AssetSourceRebuildCause::New;
    }

    // 임포트한 Volume: 원본 2D가 없으면 타일 대입이 원본을 지우지 않고, 원본 2D 대입은 거부한다.
    sink.cause = AssetSourceRebuildCause::Edit;
    sink.importRecord = true;
    REQUIRE(scene.Rebuild(fresh, tileField, sink));
    CHECK(!scene.Read(fresh)->source.bulk.IsEmpty());
    REQUIRE(scene.SetSource2D(fresh, atlas, 0, 0));
    sink.failCode = AssetDiagnosticCode::None;
    CHECK(scene.Rebuild(fresh, Source2D, sink).Error() == ErrorCode::InvalidArgument &&
          sink.failCode == AssetDiagnosticCode::InvalidSetting);
    sink.importRecord = false;
}

namespace {

// 할당 실패 전수의 장면 하나다(대상 객체·대입 필드 — sink 까닭도 여기서 정한다).
using RebuildSetup = bool (*)(RebuildScene& scene, FakeSink& sink, ObjectHandle& target,
                              Span<const StringView>& fields);

// hook 한 번의 결과다(성공이면 대상 원본과 그 byte).
struct RebuildOutcome {
    explicit RebuildOutcome(Allocator& allocator) noexcept : bytes(allocator) {
    }

    ErrorCode error = ErrorCode::None;
    TextureSource source;
    Array<uint8> bytes;
    usize warnings = 0;
    usize rebuilds = 0;
};

// 새 장면에서 객체 Registry·sink 할당의 failAt번째를 실패시키고(0이면 없음) hook을 부른다. 시도가
// failAt보다 적었으면 exhausted다. 장면을 만들지 못했거나 할당 실패에 진단을 남겼으면 false다.
bool RunRebuild(RebuildSetup setup, uint64 failAt, RebuildOutcome& out, bool& exhausted) noexcept {
    RebuildScene scene;
    FakeSink sink(scene.env.objectAllocator);
    ObjectHandle target{};
    Span<const StringView> fields;
    if (!scene.ready || !setup(scene, sink, target, fields)) {
        return false;
    }

    scene.env.objectAllocator.FailOnAttempt(failAt);
    const Result<void> done = scene.Rebuild(target, fields, sink);
    exhausted = scene.env.objectAllocator.Attempts() < failAt;
    scene.env.objectAllocator.DisableFailure();
    out.error = done ? ErrorCode::None : done.Error();
    out.warnings = sink.warnings.Size();
    out.rebuilds = sink.rebuilds;
    if (!done) {
        return sink.failCode == AssetDiagnosticCode::None;
    }

    const Texture* made = scene.Read(target);
    if (made == nullptr) {
        return false;
    }

    out.source = made->source;
    if (made->source.bulk.IsEmpty()) {
        return true;
    }

    auto bytes = sink.bulk.ReadBulk(made->source.bulk);
    return bytes && out.bytes.TryAppend(bytes.Value());
}

bool SameOutcome(const RebuildOutcome& a, const RebuildOutcome& b) noexcept {
    return a.error == b.error && a.source.format == b.source.format &&
           a.source.sizeX == b.source.sizeX && a.source.sizeY == b.source.sizeY &&
           a.source.numSlices == b.source.numSlices && a.source.numMips == b.source.numMips &&
           a.source.numLayers == b.source.numLayers && a.warnings == b.warnings &&
           a.rebuilds == b.rebuilds && a.bytes.Size() == b.bytes.Size() &&
           platform::MemoryEquals(a.bytes.Data(), b.bytes.Data(), a.bytes.Size());
}

// setup 장면의 hook을 n번째 할당 실패마다 부르고 OutOfMemory로 끝난 수를 돌려준다.
uint32 SweepRebuild(RebuildSetup setup) noexcept {
    SystemAllocator allocator;
    RebuildOutcome reference(allocator);
    bool exhausted = false;
    const bool ran = RunRebuild(setup, 0, reference, exhausted);
    CHECK(ran && reference.error == ErrorCode::None);
    if (!ran || reference.error != ErrorCode::None) {
        return 0;
    }

    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        RebuildOutcome out(allocator);
        if (!RunRebuild(setup, attempt, out, exhausted)) {
            CHECK(false);
            return failures;
        }

        if (out.error == ErrorCode::None) {
            CHECK(SameOutcome(out, reference));
        } else {
            ++failures;
            CHECK(out.error == ErrorCode::OutOfMemory && !exhausted);
        }

        if (exhausted) {
            return failures;
        }
    }
}

// 2DArray 처음 만들기(G8 4×4 둘 — byte 그대로 잇기).
bool SetupArrayConcat(RebuildScene& scene, FakeSink& sink, ObjectHandle& target,
                      Span<const StringView>& fields) noexcept {
    const TypeId plane = TypeIdOf<Texture2D>();
    const ObjectHandle a = scene.Element(sink, plane, TextureSourceFormat::G8, 4, 4, 1, 10, true);
    const ObjectHandle b = scene.Element(sink, plane, TextureSourceFormat::G8, 4, 4, 1, 100, true);
    target = scene.Make(TypeIdOf<Texture2DArray>());
    const ObjectHandle list[] = {a, b};
    fields = SourceTextures;
    return !a.IsNull() && !b.IsNull() && !target.IsNull() && scene.SetList(target, false, list);
}

// 2DArray 변환(G8 2×2 + RGBA8 4×2 — 공통 형식·최대 크기로 재표본).
bool SetupArrayConvert(RebuildScene& scene, FakeSink& sink, ObjectHandle& target,
                       Span<const StringView>& fields) noexcept {
    const TypeId plane = TypeIdOf<Texture2D>();
    const ObjectHandle a = scene.Element(sink, plane, TextureSourceFormat::G8, 2, 2, 1, 10, true);
    const ObjectHandle b =
        scene.Element(sink, plane, TextureSourceFormat::RGBA8, 4, 2, 1, 50, true);
    target = scene.Make(TypeIdOf<Texture2DArray>());
    const ObjectHandle list[] = {a, b};
    fields = SourceTextures;
    return !a.IsNull() && !b.IsNull() && !target.IsNull() && scene.SetList(target, false, list);
}

// CubeArray(Cube 원소 둘 — slice 12).
bool SetupCubeArray(RebuildScene& scene, FakeSink& sink, ObjectHandle& target,
                    Span<const StringView>& fields) noexcept {
    const TypeId cube = TypeIdOf<TextureCube>();
    const ObjectHandle a =
        scene.Element(sink, cube, TextureSourceFormat::RGBA8, 2, 2, TextureCubeFaces, 1);
    const ObjectHandle b =
        scene.Element(sink, cube, TextureSourceFormat::RGBA8, 2, 2, TextureCubeFaces, 7);
    target = scene.Make(TypeIdOf<TextureCubeArray>());
    const ObjectHandle list[] = {a, b};
    fields = SourceTextures;
    return !a.IsNull() && !b.IsNull() && !target.IsNull() && scene.SetList(target, true, list);
}

// 원소 재임포트 전파(바뀐 원소를 가리키는 2DArray — 대입 필드 없음).
bool SetupArrayPropagate(RebuildScene& scene, FakeSink& sink, ObjectHandle& target,
                         Span<const StringView>& fields) noexcept {
    const ObjectHandle a =
        scene.Element(sink, TypeIdOf<Texture2D>(), TextureSourceFormat::G8, 2, 2, 1, 1);
    target = scene.Make(TypeIdOf<Texture2DArray>());
    const ObjectHandle list[] = {a};
    sink.cause = AssetSourceRebuildCause::Propagate;
    sink.changed = a;
    fields = {};
    return !a.IsNull() && !target.IsNull() && scene.SetList(target, false, list);
}

// Volume 기본 타일(8×8 → 4×4·깊이 4).
bool SetupVolume(RebuildScene& scene, FakeSink& sink, ObjectHandle& target,
                 Span<const StringView>& fields) noexcept {
    const ObjectHandle atlas =
        scene.Element(sink, TypeIdOf<Texture2D>(), TextureSourceFormat::G8, 8, 8, 1, 0);
    target = scene.Make(TypeIdOf<VolumeTexture>());
    fields = Source2D;
    return !atlas.IsNull() && !target.IsNull() && scene.SetSource2D(target, atlas, 0, 0);
}

// Volume 타일 0 → 빈 원본 + SourceCleared 경고(sink 경고 할당).
bool SetupVolumeCleared(RebuildScene& scene, FakeSink& sink, ObjectHandle& target,
                        Span<const StringView>& fields) noexcept {
    const ObjectHandle atlas =
        scene.Element(sink, TypeIdOf<Texture2D>(), TextureSourceFormat::G8, 8, 8, 1, 0);
    target = scene.Make(TypeIdOf<VolumeTexture>());
    fields = TileSizeY;
    return !atlas.IsNull() && !target.IsNull() && scene.SetSource2D(target, atlas, 0, 4);
}

// asset-new Volume 기본 원본(1×1 RGBA8).
bool SetupVolumeNew(RebuildScene& scene, FakeSink& sink, ObjectHandle& target,
                    Span<const StringView>& fields) noexcept {
    target = scene.Make(TypeIdOf<VolumeTexture>());
    sink.cause = AssetSourceRebuildCause::New;
    fields = {};
    return !target.IsNull();
}

} // namespace

// 할당 실패 전수(14.1.103 빌드 때 항목 — 14.1.119 후속 1번): 객체 Registry 할당자(hook의
// ObjectAllocator — 원소 목록·판정 표·잇기·변환)와 sink(bulk 더하기·경고)의 n번째 할당이 실패하면
// hook은 OutOfMemory이고 진단을 남기지 않는다(실패한 편집은 서비스가 패키지를 닫아 버린다 —
// AssetService). 실패가 없으면(시도가 다 쓰이면) 기준과 같은 원본·byte·경고·다시 쓰기 수다. 장면은
// 시도마다 새로 만든다(성공한 시도가 원본을 바꾼다). 장면: 2DArray 잇기·변환, CubeArray, 전파,
// Volume 기본 타일·빈 원본 경고·asset-new 기본 원본.
TEST(TextureSourceRebuild_AllocationFailures) {
    const RebuildSetup setups[] = {SetupArrayConcat,    SetupArrayConvert, SetupCubeArray,
                                   SetupArrayPropagate, SetupVolume,       SetupVolumeCleared,
                                   SetupVolumeNew};
    for (RebuildSetup setup : setups) {
        CHECK(SweepRebuild(setup) > 0);
    }
}

// sink 실패 주입(14.1.119 후속 2번, 12.14절): 2DArray 잇기의 n번째 원소 bulk 읽기가 IoError면
// InvalidSource(그 오류, detail = 원소 번호)이고 OutOfMemory면 진단 없이 OutOfMemory다. bulk 더하기
// 실패는 그 오류 그대로다. 어느 쪽이든 배열 원본은 그대로(비어 있음)다. Volume 빈 원본의 경고 기록
// 실패와 거부 판정의 실패 기록이 돌려준 오류(받은 오류 대신 sink 자신의 것)도 그대로 돌려준다.
TEST(TextureSourceRebuild_SinkFailures) {
    RebuildScene scene;
    REQUIRE(scene.ready);
    FakeSink sink(scene.env.allocator);
    const TypeId plane = TypeIdOf<Texture2D>();
    const ObjectHandle a = scene.Element(sink, plane, TextureSourceFormat::G8, 4, 4, 1, 10);
    const ObjectHandle b = scene.Element(sink, plane, TextureSourceFormat::G8, 4, 4, 1, 100);
    REQUIRE(!a.IsNull() && !b.IsNull());
    const ObjectHandle array = scene.Make(TypeIdOf<Texture2DArray>());
    const ObjectHandle list[] = {a, b};
    REQUIRE(scene.SetList(array, false, list));

    const ErrorCode readErrors[] = {ErrorCode::IoError, ErrorCode::OutOfMemory};
    for (ErrorCode readError : readErrors) {
        for (usize element = 0; element < 2; ++element) {
            sink.reads = 0;
            sink.failReadAt = element + 1;
            sink.readError = readError;
            sink.failCode = AssetDiagnosticCode::None;
            sink.failError = ErrorCode::None;
            auto rebuilt = scene.Rebuild(array, SourceTextures, sink);
            sink.failReadAt = 0;
            CHECK(!rebuilt && rebuilt.Error() == readError);
            if (readError == ErrorCode::OutOfMemory) {
                CHECK(sink.failCode == AssetDiagnosticCode::None &&
                      sink.failError == ErrorCode::None);
            } else {
                CHECK(sink.failCode == AssetDiagnosticCode::InvalidSource &&
                      sink.failError == readError && sink.failDetail == element);
            }

            CHECK(scene.Read(array)->source.bulk.IsEmpty());
        }
    }

    sink.adds = 0;
    sink.failAddAt = 1;
    sink.addError = ErrorCode::Busy;
    auto added = scene.Rebuild(array, SourceTextures, sink);
    sink.failAddAt = 0;
    CHECK(!added && added.Error() == ErrorCode::Busy && scene.Read(array)->source.bulk.IsEmpty());
    REQUIRE(scene.Rebuild(array, SourceTextures, sink));
    CHECK(scene.Read(array)->source.numSlices == 2);

    // 경고 기록 실패(Volume 타일 0 → 빈 원본 + SourceCleared).
    const ObjectHandle atlas = scene.Element(sink, plane, TextureSourceFormat::G8, 8, 8, 1, 0);
    const ObjectHandle volume = scene.Make(TypeIdOf<VolumeTexture>());
    REQUIRE(scene.SetSource2D(volume, atlas, 0, 4));
    sink.warnError = ErrorCode::Busy;
    const StringView tileField[] = {"source2DTileSizeY"};
    auto warned = scene.Rebuild(volume, tileField, sink);
    sink.warnError = ErrorCode::None;
    CHECK(!warned && warned.Error() == ErrorCode::Busy && sink.warnings.IsEmpty());

    // 실패 기록이 돌려준 오류(원본 없는 원소 → InvalidSource, sink는 Busy를 돌려준다).
    const ObjectHandle wide = scene.Make(plane);
    const ObjectHandle mixed = scene.Make(TypeIdOf<Texture2DArray>());
    const ObjectHandle mixedList[] = {a, wide};
    REQUIRE(scene.SetList(mixed, false, mixedList));
    sink.failReplace = ErrorCode::Busy;
    auto rejected = scene.Rebuild(mixed, SourceTextures, sink);
    sink.failReplace = ErrorCode::None;
    CHECK(!rejected && rejected.Error() == ErrorCode::Busy &&
          sink.failCode == AssetDiagnosticCode::InvalidSource && sink.failDetail == 1);
}

} // namespace texture_source_rebuild_tests_file
