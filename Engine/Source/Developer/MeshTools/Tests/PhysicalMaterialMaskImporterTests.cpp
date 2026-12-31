#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/MemoryBulkSource.h>
#include <Collision/MaterialMaskData.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <MeshTools/Import/PhysicalMaterialMaskImporter.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// 물리 재질 마스크 임포터 시험이다(Docs/Design/PhysicsModule 14.12절 2): 그림 자료만 쓰고 설정은
// 남김, 모르는 색의 경고, 읽지 못하는 파일과 상한, 할당 실패, 임포터 정보.
using namespace rocks;

namespace physical_material_mask_importer_tests_file {

namespace {

constexpr usize TgaHeaderBytes = 18;

// 가짜 임포트 문맥이다(원본 하나, 출력은 미리 만든 마스크, bulk는 메모리).
class MaskImportContext final : public AssetImportContext {
public:
    MaskImportContext(ObjectRegistry& registry, ObjectHandle output, Allocator& allocator,
                      Span<const uint8> file) noexcept
        : bulk(allocator), registry_(registry), access_(registry.OwnerAccess()), output_(output) {
        source_.path = "Mask.tga";
        source_.bytes = file;
    }

    Span<const AssetImportSource> Sources() const noexcept override {
        return Span<const AssetImportSource>(&source_, 1);
    }

    const void* Options() const noexcept override {
        return nullptr;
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
        CHECK(key.IsEmpty() && type == TypeIdOf<PhysicalMaterialMask>());
        return Result<ObjectHandle>::Success(output_);
    }

    Result<BulkDataRef> AddBulk(ObjectHandle target, Array<uint8>&& raw) noexcept override {
        CHECK(target == output_);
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
        return {};
    }

    MemoryBulkSource bulk;
    uint32 outputs = 0;
    uint32 warnings = 0;
    uint32 failures = 0;
    AssetDiagnosticCode warnCode = AssetDiagnosticCode::None;
    AssetDiagnosticCode failCode = AssetDiagnosticCode::None;
    uint64 warnDetail = 0;

private:
    AssetImportSource source_{};
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    ObjectHandle output_;
};

// 마스크 타입을 등록한 registry와 설정을 고친 빈 마스크 하나다. memory는 registry가 쓰는 할당기다.
struct MaskImportScene {
    explicit MaskImportScene(Allocator& memory) noexcept
        : types(allocator), registration(types, allocator), names(allocator) {
        ready = RegisterPhysicsAssetsTypes(registration).IsOk() && names.Initialize().IsOk();
        RegistryOptions options;
        options.names = &names;
        auto made = UniquePtr<ObjectRegistry>::TryMake(allocator, memory, types,
                                                       ContextId{0x4d41534bull, 1}, options);
        ready = ready && made.IsOk();
        if (!ready) {
            return;
        }

        registry = Move(made.Value());
        auto mask = registry->NewObject<PhysicalMaterialMask>(registry->OwnerAccess(),
                                                              TypeIdOf<PhysicalMaterialMask>());
        ready = mask.IsOk();
        if (ready) {
            output = mask.Value().Handle();
            root = Move(mask.Value());
            PhysicalMaterialMask* asset = Mask();
            ready = asset != nullptr;
            if (ready) {
                asset->uvChannel = 2;
                asset->addressX = MaterialMaskAddress::Clamp;
                asset->addressY = MaterialMaskAddress::Mirror;
            }
        }
    }

    ~MaskImportScene() noexcept {
        root.Reset();
        registry.Reset();
        CHECK(registration.Unregister());
    }

    PhysicalMaterialMask* Mask() noexcept {
        auto borrowed =
            registry->ResolveForWrite<PhysicalMaterialMask>(registry->OwnerAccess(), output);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    // 설정이 남아 있는지다.
    bool KeepsSettings() noexcept {
        const PhysicalMaterialMask* mask = Mask();
        return mask != nullptr && mask->uvChannel == 2 &&
               mask->addressX == MaterialMaskAddress::Clamp &&
               mask->addressY == MaterialMaskAddress::Mirror;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    UniquePtr<ObjectRegistry> registry;
    ObjectHandle output{};
    RootRef<PhysicalMaterialMask> root;
    bool ready = false;
};

// 위 행부터 있는 24 bit TGA다. bgr는 픽셀마다 파랑·초록·빨강이다.
Array<uint8> MakeTga(Allocator& allocator, uint32 width, uint32 height,
                     Span<const uint8> bgr) noexcept {
    uint8 header[TgaHeaderBytes] = {};
    header[2] = 2;
    header[12] = static_cast<uint8>(width & 0xFF);
    header[13] = static_cast<uint8>(width >> 8);
    header[14] = static_cast<uint8>(height & 0xFF);
    header[15] = static_cast<uint8>(height >> 8);
    header[16] = 24;
    header[17] = 0x20;
    Array<uint8> file(allocator);
    CHECK(file.TryAppend(Span<const uint8>(header)) && file.TryAppend(bgr));
    return file;
}

} // namespace

TEST(PhysicalMaterialMaskImporter_Info) {
    const PhysicalMaterialMaskImporter importer;
    const AssetImporterInfo& info = importer.Info();
    CHECK(info.name == PhysicalMaterialMaskImporterName && info.fillsExistingAsset);
    CHECK(info.outputType == TypeIdOf<PhysicalMaterialMask>());
    CHECK(info.extensions.IsEmpty() && info.readableExtensions.Size() == 5);
}

TEST(PhysicalMaterialMaskImporter_WritesTexelsOnly) {
    SystemAllocator allocator;
    MaskImportScene scene(allocator);
    REQUIRE(scene.ready);
    // 위 행 빨강·초록, 아래 행 파랑·흰색이다.
    const uint8 bgr[] = {0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255};
    const Array<uint8> file = MakeTga(allocator, 2, 2, bgr);
    MaskImportContext context(*scene.registry, scene.output, allocator, file.View());
    PhysicalMaterialMaskImporter importer;
    REQUIRE(importer.Import(context));
    CHECK(context.failures == 0 && context.warnings == 0 && context.outputs == 1);
    PhysicalMaterialMask* mask = scene.Mask();
    REQUIRE(mask != nullptr);
    CHECK(mask->width == 2 && mask->height == 2 && mask->HasMask() && mask->Validate() &&
          scene.KeepsSettings());
    auto cells = context.bulk.ReadBulk(mask->cells);
    REQUIRE(cells);
    auto data = mask->MakeMaskData(allocator, cells.Value());
    REQUIRE(data && data.Value());
    CHECK(data.Value()->ColorAt(0.25, 0.25) == static_cast<uint8>(MaterialMaskColor::Red) &&
          data.Value()->ColorAt(0.75, 0.25) == static_cast<uint8>(MaterialMaskColor::Green) &&
          data.Value()->ColorAt(0.25, 0.75) == static_cast<uint8>(MaterialMaskColor::Blue) &&
          data.Value()->ColorAt(0.75, 0.75) == static_cast<uint8>(MaterialMaskColor::White));

    // 다시 임포트하면 크기와 텍셀만 바뀐다. 여덟 색이 아닌 텍셀은 경고와 수다.
    const uint8 other[] = {128, 128, 128, 0, 0, 255, 90, 10, 200};
    const Array<uint8> second = MakeTga(allocator, 3, 1, other);
    MaskImportContext again(*scene.registry, scene.output, allocator, second.View());
    REQUIRE(importer.Import(again));
    mask = scene.Mask();
    REQUIRE(mask != nullptr);
    CHECK(mask->width == 3 && mask->height == 1 && mask->Validate() && scene.KeepsSettings());
    CHECK(again.failures == 0 && again.warnings == 1 &&
          again.warnCode == AssetDiagnosticCode::UnknownMaskColors && again.warnDetail == 2);
}

// 실패하면 출력을 청하지 않고 마스크는 그대로다.
TEST(PhysicalMaterialMaskImporter_RejectsBadFiles) {
    SystemAllocator allocator;
    MaskImportScene scene(allocator);
    REQUIRE(scene.ready);
    const auto rejects = [&](Span<const uint8> file, ErrorCode error) noexcept {
        MaskImportContext context(*scene.registry, scene.output, allocator, file);
        PhysicalMaterialMaskImporter importer;
        auto done = importer.Import(context);
        const PhysicalMaterialMask* mask = scene.Mask();
        return !done && done.Error() == error && context.failures == 1 &&
               context.failCode == AssetDiagnosticCode::InvalidSource && context.outputs == 0 &&
               mask != nullptr && !mask->HasMask() && scene.KeepsSettings();
    };
    const uint8 red[] = {0, 0, 255};
    const Array<uint8> cut = MakeTga(allocator, 4, 4, red);
    CHECK(rejects(cut.View(), ErrorCode::CorruptData));

    Array<uint8> row(allocator);
    REQUIRE(row.TryResize(static_cast<usize>(MaxMaterialMaskSize + 1) * 3));
    const Array<uint8> wide = MakeTga(allocator, MaxMaterialMaskSize + 1, 1, row.View());
    CHECK(rejects(wide.View(), ErrorCode::CapacityExceeded));
}

TEST(PhysicalMaterialMaskImporter_AllocationFailures) {
    SystemAllocator allocator;
    test::NFailAllocator failing(allocator);
    MaskImportScene scene(failing);
    REQUIRE(scene.ready);
    const uint8 bgr[] = {0, 0, 255, 0, 255, 0};
    const Array<uint8> file = MakeTga(allocator, 2, 1, bgr);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        MaskImportContext context(*scene.registry, scene.output, failing, file.View());
        PhysicalMaterialMaskImporter importer;
        failing.FailOnAttempt(attempt);
        auto done = importer.Import(context);
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        if (done) {
            CHECK(!failed);
            break;
        }

        const PhysicalMaterialMask* mask = scene.Mask();
        CHECK(done.Error() == ErrorCode::OutOfMemory && mask != nullptr && !mask->HasMask());
        ++failures;
    }

    CHECK(failures > 0);
}

} // namespace physical_material_mask_importer_tests_file
