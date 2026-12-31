#include "ExchangeMaterialMaskTestSupport.h"

#include <AssetDatabase/AssetImporter.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/Package.h>
#include <Base/InitializerList.h>
#include <Collision/MaterialMaskColor.h>
#include <Collision/MaterialMaskData.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <UnrealExchange/UnrealExchangeFormat.h>
#include <UnrealExchange/UnrealExchangeImportOptions.h>
#include <UnrealExchange/UnrealPhysicalMaterialMaskImporter.h>

// 교환 물리 재질 마스크 임포터를 메모리 문맥에서 바로 부르는 시험이다(Docs/Design/UnrealExchange
// 19.7절): 그림의 색과 자리, mip과 형식, 모르는 색, 설정, 그림이 없는 마스크, 형식 위반, 할당 실패.
using namespace rocks;
using namespace rocks::exchange_test;
namespace exchange_physical_material_mask_importer_tests_file {

namespace {

constexpr StringView MaskPath = "/Game/P/PMM.PMM";
constexpr StringView WrapSettings =
    R"({"AssetImportData": null, "UVChannelIndex": 0, "AddressX": "TA_Wrap", )"
    R"("AddressY": "TA_Wrap"})";
constexpr StringView EditedSettings =
    R"({"AssetImportData": null, "UVChannelIndex": 3, "AddressX": "TA_Clamp", )"
    R"("AddressY": "TA_Mirror"})";
constexpr usize MaxMips = 4;

uint8 Color(MaterialMaskColor color) noexcept {
    return static_cast<uint8>(color);
}

// 출력 하나를 주고 진단과 bulk를 모으는 임포트 문맥이다.
class MemoryContext final : public AssetImportContext {
public:
    MemoryContext(ObjectRegistry& registry, Span<const AssetImportSource> sources,
                  const UnrealExchangeImportOptions& options, ObjectHandle output,
                  Allocator& allocator) noexcept
        : bulk(allocator), registry_(registry), access_(registry.OwnerAccess()), sources_(sources),
          options_(options), output_(output) {
    }

    Span<const AssetImportSource> Sources() const noexcept override {
        return sources_;
    }

    const void* Options() const noexcept override {
        return &options_;
    }

    bool IsReimport() const noexcept override {
        return true;
    }

    ObjectRegistry& Registry() noexcept override {
        return registry_;
    }

    const ObjectAccessContext& Access() const noexcept override {
        return access_;
    }

    Result<ObjectHandle> Output(StringView key, TypeId type) noexcept override {
        ++outputs;
        const bool known = key.IsEmpty() && type == TypeIdOf<PhysicalMaterialMask>();
        return known ? Result<ObjectHandle>::Success(output_)
                     : Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    Result<BulkDataRef> AddBulk(ObjectHandle, Array<uint8>&& raw) noexcept override {
        return bulk.Add(Move(raw));
    }

    Result<void> Warn(AssetDiagnosticCode code, uint64 detail) noexcept override {
        ++warnings;
        warnCode = code;
        warnDetail = detail;
        return Result<void>::Success();
    }

    Result<void> Fail(AssetDiagnosticCode code, ErrorCode error, uint64) noexcept override {
        ++failures;
        failCode = code;
        return Result<void>::Failure(error);
    }

    Result<void> AddTag(StringView, StringView) noexcept override {
        ++tags;
        return Result<void>::Success();
    }

    Span<const ImportTag> PreviousTags() const noexcept override {
        return {};
    }

    Result<ObjectHandle> OpenAsset(AssetId) noexcept override {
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
        return AssetId{};
    }

    MemoryBulkSource bulk;
    uint32 outputs = 0;
    uint32 warnings = 0;
    uint32 failures = 0;
    uint32 tags = 0;
    AssetDiagnosticCode warnCode = AssetDiagnosticCode::None;
    AssetDiagnosticCode failCode = AssetDiagnosticCode::None;
    uint64 warnDetail = 0;

private:
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    Span<const AssetImportSource> sources_;
    const UnrealExchangeImportOptions& options_;
    ObjectHandle output_;
};

// 임포트 원본이다: 문서와 그림 blob. 자료는 장면이 쥔다.
struct MaskSources {
    explicit MaskSources(Allocator& allocator) noexcept : document(allocator) {
    }

    // mask는 data.mask의 JSON 값이다. mips의 byte를 blob 원본으로 더한다.
    bool Set(StringView settings, StringView mask, Span<const MaskMip> mips) noexcept {
        StringBuilder<2048> data(document.GetAllocator());
        document.Clear();
        if (!data.TryAppendFormat("{{\"mask\": {}}}", mask) ||
            !AppendMaskDocument(MaskPath, settings, data.View(), document)) {
            return false;
        }

        return SetBlobs(mips);
    }

    bool SetBlobs(Span<const MaskMip> mips) noexcept {
        if (mips.Size() > MaxMips) {
            return false;
        }

        items[0].role = UnrealExchangeAssetRole;
        items[0].bytes = Span<const uint8>(reinterpret_cast<const uint8*>(document.View().Data()),
                                           document.View().ByteCount());
        count = 1;
        for (const MaskMip& mip : mips) {
            char hex[ContentHash::HexBytes + 1];
            ContentHasher::Hash(mip.bytes).ToHex(hex);
            FixedStringBuilder role{Span<char>(roles[count - 1])};
            if (!role.TryAppendFormat("{}{}", UnrealExchangeBlobRolePrefix,
                                      StringView(hex, ContentHash::HexBytes))) {
                return false;
            }

            items[count].role = StringView(roles[count - 1], role.View().ByteCount());
            items[count].bytes = mip.bytes;
            ++count;
        }

        return true;
    }

    Span<const AssetImportSource> View() const noexcept {
        return Span<const AssetImportSource>(items, count);
    }

    StringBuilder<4096> document;
    char roles[MaxMips][128] = {};
    AssetImportSource items[MaxMips + 1];
    usize count = 0;
};

// 빈 마스크 하나를 가진 registry다. 객체와 임포터의 할당은 objects를 지난다.
struct MaskScene {
    MaskScene(Allocator& allocator, Allocator& objects) noexcept
        : allocator(allocator), types(allocator), registration(types, allocator), names(allocator),
          options(allocator), sources(allocator) {
        ready = RegisterPhysicsAssetsTypes(registration).IsOk() && names.Initialize().IsOk() &&
                options.objectPath.TryAssign(MaskPath);
        RegistryOptions policy;
        policy.names = &names;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, objects, types,
                                                       ContextId{0x5558313562ull, 1}, policy);
        if (!ready || !made) {
            ready = false;
            return;
        }

        registry = Move(made.Value());
        auto created = registry->NewObject<PhysicalMaterialMask>(registry->OwnerAccess(),
                                                                 TypeIdOf<PhysicalMaterialMask>());
        ready = created.IsOk();
        if (ready) {
            output = created.Value().Handle();
            root = Move(created.Value());
        }
    }

    ~MaskScene() noexcept {
        root.Reset();
        registry.Reset();
        CHECK(registration.Unregister());
    }

    // picture를 그림으로 하는 원본을 둔다.
    bool SetPicture(StringView settings, const MaskPicture& picture) noexcept {
        StringBuilder<2048> mask(allocator);
        return AppendMaskPicture(picture, mask) && sources.Set(settings, mask.View(), picture.mips);
    }

    const PhysicalMaterialMask* Mask() noexcept {
        auto borrowed = registry->Resolve<PhysicalMaterialMask>(registry->OwnerAccess(), output);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    // (x, y) 텍셀의 색 번호가 순서대로 colors인지다(행 우선).
    bool HasColors(MemoryContext& context, Span<const uint8> colors) noexcept {
        const PhysicalMaterialMask* mask = Mask();
        if (mask == nullptr || !mask->HasMask() ||
            colors.Size() != usize{mask->width} * mask->height) {
            return false;
        }

        auto cells = context.bulk.ReadBulk(mask->cells);
        if (!cells) {
            return false;
        }

        auto data = mask->MakeMaskData(allocator, cells.Value());
        if (!data || !data.Value()) {
            return false;
        }

        for (usize index = 0; index < colors.Size(); ++index) {
            const double u = (static_cast<double>(index % mask->width) + 0.5) / mask->width;
            const double v = (static_cast<double>(index / mask->width) + 0.5) / mask->height;
            if (data.Value()->ColorAt(u, v) != colors[index]) {
                return false;
            }
        }

        return true;
    }

    Allocator& allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    UnrealExchangeImportOptions options;
    MaskSources sources;
    UniquePtr<ObjectRegistry> registry;
    RootRef<PhysicalMaterialMask> root;
    ObjectHandle output;
    bool ready = false;
};

constexpr MaskMip FullMip{MaskSizeX, MaskSizeY, Span<const uint8>(MaskPixels)};

} // namespace

// 여덟 색과 자리, 설정 값, 재임포트가 그림과 설정을 함께 바꾸고 null이 그림을 지우는 것이다.
TEST(UnrealExchangePhysicalMaterialMask_ColorsAndSettings) {
    SystemAllocator allocator;
    {
        MaskScene scene(allocator, allocator);
        REQUIRE(scene.ready);
        const MaskMip mips[] = {FullMip};
        MaskPicture picture;
        picture.mips = mips;
        REQUIRE(scene.SetPicture(EditedSettings, picture));
        UnrealPhysicalMaterialMaskImporter importer;
        MemoryContext context(*scene.registry, scene.sources.View(), scene.options, scene.output,
                              allocator);
        REQUIRE(importer.Import(context));
        CHECK(context.failures == 0 && context.warnings == 0 && context.outputs == 1 &&
              context.tags != 0);
        uint8 colors[MaskSizeX * MaskSizeY] = {};
        for (uint32 index = 0; index < MaskSizeX; ++index) {
            colors[index] = static_cast<uint8>(index);
            colors[MaskSizeX + index] = static_cast<uint8>(MaskSizeX - 1 - index);
        }

        CHECK(scene.HasColors(context, colors));
        const PhysicalMaterialMask* mask = scene.Mask();
        REQUIRE(mask != nullptr);
        CHECK(mask->width == MaskSizeX && mask->height == MaskSizeY && mask->uvChannel == 3 &&
              mask->addressX == MaterialMaskAddress::Clamp &&
              mask->addressY == MaterialMaskAddress::Mirror);

        REQUIRE(scene.sources.Set(WrapSettings, "null", {}));
        MemoryContext again(*scene.registry, scene.sources.View(), scene.options, scene.output,
                            allocator);
        REQUIRE(importer.Import(again));
        mask = scene.Mask();
        REQUIRE(mask != nullptr);
        CHECK(again.failures == 0 && again.warnings == 0 && !mask->HasMask() && mask->width == 0 &&
              mask->height == 0 && mask->uvChannel == 0 &&
              mask->addressX == MaterialMaskAddress::Wrap &&
              mask->addressY == MaterialMaskAddress::Wrap && mask->Validate());
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// mip이 여럿이면 mip 0만 쓴다. 회색과 16 bit 그림도 읽고, 여덟 색이 아닌 텍셀은 경고와 수다.
TEST(UnrealExchangePhysicalMaterialMask_PictureFormats) {
    SystemAllocator allocator;
    {
        MaskScene scene(allocator, allocator);
        REQUIRE(scene.ready);
        UnrealPhysicalMaterialMaskImporter importer;

        // mip 0은 2×2 초록이고 mip 1은 빨강이다.
        const uint8 green[] = {0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255, 0, 255};
        const uint8 red[] = {0, 0, 255, 255};
        const MaskMip two[] = {{2, 2, Span<const uint8>(green)}, {1, 1, Span<const uint8>(red)}};
        MaskPicture picture;
        picture.mips = two;
        REQUIRE(scene.SetPicture(WrapSettings, picture));
        MemoryContext mipped(*scene.registry, scene.sources.View(), scene.options, scene.output,
                             allocator);
        REQUIRE(importer.Import(mipped));
        const uint8 allGreen[] = {Color(MaterialMaskColor::Green), Color(MaterialMaskColor::Green),
                                  Color(MaterialMaskColor::Green), Color(MaterialMaskColor::Green)};
        CHECK(mipped.warnings == 0 && scene.HasColors(mipped, allGreen));

        // 회색 8 bit: 흰색, 검정, 중간 회색(색 없음)이다.
        const uint8 gray[] = {255, 0, 128};
        const MaskMip grayMip[] = {{3, 1, Span<const uint8>(gray)}};
        picture = MaskPicture{"G8", "u8", 1, "Linear", grayMip};
        REQUIRE(scene.SetPicture(WrapSettings, picture));
        MemoryContext single(*scene.registry, scene.sources.View(), scene.options, scene.output,
                             allocator);
        REQUIRE(importer.Import(single));
        const uint8 grayColors[] = {Color(MaterialMaskColor::White),
                                    Color(MaterialMaskColor::Black), MaterialMaskNoColor};
        CHECK(scene.HasColors(single, grayColors));
        CHECK(single.failures == 0 && single.warnings == 1 &&
              single.warnCode == AssetDiagnosticCode::UnknownMaskColors && single.warnDetail == 1);

        // 16 bit RGBA(UE 저장 순서도 빨강부터다): 파랑과 노랑.
        const uint8 wide[] = {0,    0,    0,    0,    0xFF, 0xFF, 0xFF, 0xFF,
                              0xFF, 0xFF, 0xFF, 0xFF, 0,    0,    0xFF, 0xFF};
        const MaskMip wideMip[] = {{2, 1, Span<const uint8>(wide)}};
        picture = MaskPicture{"RGBA16", "u16", 4, "Linear", wideMip};
        REQUIRE(scene.SetPicture(WrapSettings, picture));
        MemoryContext deep(*scene.registry, scene.sources.View(), scene.options, scene.output,
                           allocator);
        REQUIRE(importer.Import(deep));
        const uint8 wideColors[] = {Color(MaterialMaskColor::Blue),
                                    Color(MaterialMaskColor::Yellow)};
        CHECK(deep.warnings == 0 && scene.HasColors(deep, wideColors));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 틀린 그림은 출력을 청하기 전에, 틀린 설정은 출력에 쓰다가 실패한다. 진단은 하나다.
TEST(UnrealExchangePhysicalMaterialMask_Rejects) {
    SystemAllocator allocator;
    {
        MaskScene scene(allocator, allocator);
        REQUIRE(scene.ready);
        UnrealPhysicalMaterialMaskImporter importer;
        const auto rejects = [&](AssetDiagnosticCode code, ErrorCode error,
                                 uint32 outputs) noexcept {
            MemoryContext context(*scene.registry, scene.sources.View(), scene.options,
                                  scene.output, allocator);
            auto done = importer.Import(context);
            return !done && done.Error() == error && context.failures == 1 &&
                   context.failCode == code && context.outputs == outputs;
        };

        // data.mask가 없거나 그림 모양이 아니다.
        REQUIRE(AppendMaskDocument(MaskPath, WrapSettings, "{}", scene.sources.document) &&
                scene.sources.SetBlobs({}));
        CHECK(rejects(AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData, 0));
        REQUIRE(scene.sources.Set(WrapSettings, "3", {}));
        CHECK(rejects(AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData, 0));

        // 부동소수 그림이다.
        const uint8 one[] = {0, 0, 0x80, 0x3F};
        const MaskMip floats[] = {{1, 1, Span<const uint8>(one)}};
        const MaskPicture picture{"R32F", "f32", 1, "Linear", floats};
        REQUIRE(scene.SetPicture(WrapSettings, picture));
        CHECK(rejects(AssetDiagnosticCode::UnsupportedSourceFormat, ErrorCode::Unsupported, 0));

        // 층이 둘이거나 UDIM 블록이 둘이다. 첫 그림만 읽지 않고 거부한다.
        const MaskMip full[] = {FullMip};
        MaskPicture layered;
        layered.mips = full;
        layered.layers = 2;
        REQUIRE(scene.SetPicture(WrapSettings, layered));
        CHECK(rejects(AssetDiagnosticCode::UnsupportedSourceLayout, ErrorCode::Unsupported, 0));
        MaskPicture tiled;
        tiled.mips = full;
        tiled.blocks = 2;
        REQUIRE(scene.SetPicture(WrapSettings, tiled));
        CHECK(rejects(AssetDiagnosticCode::UnsupportedSourceLayout, ErrorCode::Unsupported, 0));

        // 한 변이 상한보다 크다.
        Array<uint8> row(allocator);
        REQUIRE(row.TryResize(MaxMaterialMaskSize + 1));
        const MaskMip long_[] = {{MaxMaterialMaskSize + 1, 1, row.View()}};
        const MaskPicture tooLong{"G8", "u8", 1, "Linear", long_};
        REQUIRE(scene.SetPicture(WrapSettings, tooLong));
        CHECK(rejects(AssetDiagnosticCode::InvalidSource, ErrorCode::CapacityExceeded, 0));

        for (const StringView settings :
             {StringView(R"({"UVChannelIndex": 8})"), StringView(R"({"UVChannelIndex": -1})"),
              StringView(R"({"UVChannelIndex": "1"})"), StringView(R"({"AddressX": "TA_MAX"})"),
              StringView(R"({"AddressY": 1})")}) {
            REQUIRE(scene.sources.Set(settings, "null", {}));
            CHECK(rejects(AssetDiagnosticCode::InvalidSource, ErrorCode::CorruptData, 1));
        }
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 할당이 몇 번째에 실패해도 OutOfMemory가 그대로 오고 진단은 없다.
TEST(UnrealExchangePhysicalMaterialMask_AllocationFailures) {
    SystemAllocator allocator;
    {
        test::NFailAllocator failing(allocator);
        MaskScene scene(allocator, failing);
        REQUIRE(scene.ready);
        const MaskMip mips[] = {FullMip};
        MaskPicture picture;
        picture.mips = mips;
        REQUIRE(scene.SetPicture(EditedSettings, picture));
        UnrealPhysicalMaterialMaskImporter importer;
        constexpr uint64 MaxAttempts = 16384;
        uint64 failed = 0;
        bool completed = false;
        for (uint64 attempt = 1; attempt <= MaxAttempts && !completed; ++attempt) {
            MemoryContext context(*scene.registry, scene.sources.View(), scene.options,
                                  scene.output, allocator);
            failing.FailOnAttempt(attempt);
            auto imported = importer.Import(context);
            completed = failing.Attempts() < attempt;
            failing.DisableFailure();
            CHECK(context.failures == 0 &&
                  (imported || (!completed && imported.Error() == ErrorCode::OutOfMemory)));
            failed += imported ? 0 : 1;
        }

        CHECK(completed && failed > 10);
        const PhysicalMaterialMask* mask = scene.Mask();
        REQUIRE(mask != nullptr);
        CHECK(mask->HasMask() && mask->uvChannel == 3);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 표와 임포터 정보다.
TEST(UnrealExchangePhysicalMaterialMask_Info) {
    const UnrealPhysicalMaterialMaskImporter importer;
    CHECK(importer.Info().name == UnrealPhysicalMaterialMaskImporterName &&
          importer.Info().version == 1 &&
          importer.Info().outputType == TypeIdOf<PhysicalMaterialMask>() &&
          !importer.Info().fillsExistingAsset);
    const Span<const ExchangeSettingRow> rows = ExchangePhysicalMaterialMaskSettingRows();
    CHECK(rows.Size() == 4);
    for (const ExchangeSettingRow& row : rows) {
        CHECK(row.kind != ExchangeSettingKind::Unsupported && row.ueKey != "MaskTexture");
    }
}

} // namespace exchange_physical_material_mask_importer_tests_file
