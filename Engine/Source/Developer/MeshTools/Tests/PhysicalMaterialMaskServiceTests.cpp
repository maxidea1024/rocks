#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/MemoryFileSystem.h"

#include <AssetDatabase/AssetService.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Collision/MaterialMaskData.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <MeshTools/Import/PhysicalMaterialMaskImporter.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <PhysicsAssets/PhysicalMaterialMask.generated.h>
#include <PhysicsAssets/PhysicalMaterialMask.h>
#include <PhysicsAssets/PhysicsAssetsTypes.h>
#include <ReflectionText/TextAssignments.h>
#include <TestSupport/Test.h>

// 물리 재질 마스크를 에셋 서비스로 들이는 시험이다(Docs/Design/PhysicsModule 14.12절): 새 임포트,
// 사용자가 고친 값이 남는 재임포트, 빈 마스크 채우기, 실패한 재임포트가 파일을 그대로 둠.
using namespace rocks;

namespace physical_material_mask_service_tests_file {

namespace {

using asset_database_test::ManualAssetClock;
using asset_database_test::MemoryFileSystem;
using asset_database_test::TempProject;

constexpr int64 MaskSceneStartTicks = 639000000000000000ll;
constexpr usize MaskTgaHeaderBytes = 18;
constexpr StringView MaskFile = "SourceArt/Mask.tga";
constexpr StringView MaskPath = "/Game/Mask";
constexpr StringView MaskPackage = "Content/Mask.rasset";

// 위 행 빨강·초록, 아래 행 파랑·흰색이다(파랑, 초록, 빨강 순).
constexpr uint8 FourColors[] = {0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255};
// 검정, 모르는 색, 노랑이다.
constexpr uint8 ThreeTexels[] = {0, 0, 0, 90, 10, 200, 0, 255, 255};

// 연 마스크의 값이다.
struct MaskValues {
    uint32 uvChannel = 0;
    MaterialMaskAddress addressX = MaterialMaskAddress::Wrap;
    MaterialMaskAddress addressY = MaterialMaskAddress::Wrap;
    uint32 width = 0;
    uint32 height = 0;
    // 왼쪽 위 텍셀의 색 번호다.
    uint8 firstColor = 0;
};

// 메모리 파일 시스템 위의 에셋 서비스와 마스크 임포터다.
struct MaskServiceScene {
    explicit MaskServiceScene(const char* tag) noexcept
        : types(allocator), registration(types, allocator), names(allocator), root(tag),
          layout(allocator), files(allocator, Initialized(layout, root)), hooks(allocator, types),
          importers(allocator, types), tokens(allocator), clock(MaskSceneStartTicks),
          diagnostics(allocator), result(allocator), warnings(allocator) {
        ready = RegisterPhysicsAssetsTypes(registration).IsOk() && names.Initialize().IsOk() &&
                root.made && files.Ready() && files.AddDirectory("Content") &&
                files.AddDirectory("Config") && files.AddDirectory("SourceArt") &&
                RegisterPhysicalMaterialMaskImporter(&importer, importers, tokens).IsOk() &&
                lock.Acquire(layout, 0).IsOk();
        if (!ready) {
            return;
        }

        AssetServiceConfig config;
        config.packages.types = &types;
        config.packages.files = &files;
        config.packages.hooks = &hooks;
        config.packages.read.engineVersion = asset_test::TestEngineVersion;
        config.packages.registryContext = ContextId{0x4d41534bull, 2};
        config.packages.registryOptions.names = &names;
        config.clock = &clock;
        config.importers = &importers;
        auto made = UniquePtr<AssetService>::TryMake(allocator, allocator, layout, config);
        ready = made.IsOk();
        if (ready) {
            service = Move(made.Value());
            ready = service->Initialize().IsOk();
        }
    }

    ~MaskServiceScene() noexcept {
        service.Reset();
        tokens.Clear();
        CHECK(registration.Unregister());
    }

    static StringView Initialized(ProjectLayout& layout, const TempProject& project) noexcept {
        return layout.Initialize(project.Root(), StringView()) ? layout.Root() : project.Root();
    }

    // MaskFile에 위 행부터 있는 24 bit TGA를 둔다.
    bool PutMask(uint32 width, uint32 height, Span<const uint8> bgr) noexcept {
        uint8 header[MaskTgaHeaderBytes] = {};
        header[2] = 2;
        header[12] = static_cast<uint8>(width);
        header[14] = static_cast<uint8>(height);
        header[16] = 24;
        header[17] = 0x20;
        Array<uint8> file(allocator);
        files.Remove(MaskFile);
        return file.TryAppend(Span<const uint8>(header)) && file.TryAppend(bgr) &&
               files.AddFile(MaskFile, file.View());
    }

    // MaskFile을 새 에셋 MaskPath로 들인다.
    Result<void> Import() noexcept {
        const String file = Absolute();
        const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, file.View()}};
        warnings.Clear();
        return service->Import(lock, MaskPath, inputs, PhysicalMaterialMaskImporterName, {},
                               diagnostics, result, &warnings, &failure);
    }

    // 다시 임포트한다. withSource면 MaskFile을 원본으로 준다(기록이 없는 에셋의 첫 임포트).
    Result<void> Reimport(bool withSource = false) noexcept {
        const String file = Absolute();
        const AssetImportSourceInput inputs[] = {{StringView(), file.View()}};
        warnings.Clear();
        failure = {};
        return service->Reimport(lock, MaskPath,
                                 withSource ? Span<const AssetImportSourceInput>(inputs)
                                            : Span<const AssetImportSourceInput>(),
                                 {}, diagnostics, result, &warnings, &failure);
    }

    // `<이름>=<값>` 하나를 고쳐 저장한다.
    bool Set(StringView text) noexcept {
        reflection_text::TextAssignment assignment;
        return reflection_text::MakeTextAssignment(text, 0, assignment) &&
               service->Set(lock, MaskPath,
                            Span<const reflection_text::TextAssignment>(&assignment, 1), false,
                            diagnostics) &&
               Close(result.id);
    }

    bool Close(AssetId id) noexcept {
        return service->Packages().Find(id) == nullptr || service->Packages().Close(id);
    }

    // 저장한 마스크를 열어 값을 읽고 닫는다.
    bool Read(AssetId id, MaskValues& out) noexcept {
        EditorPackageSet& set = service->Packages();
        auto opened = set.Open(id);
        const EditorPackageInfo* package = opened ? set.Find(id) : nullptr;
        if (package == nullptr) {
            return false;
        }

        const bool read = ReadOpen(*package, opened.Value(), out);
        return Close(id) && read;
    }

    usize Warned(AssetDiagnosticCode code) const noexcept {
        usize count = 0;
        for (const EditorWarning& warning : warnings) {
            count += warning.diagnostic.code == code ? 1 : 0;
        }

        return count;
    }

    Array<uint8> PackageBytes() noexcept {
        Array<uint8> copy(allocator);
        CHECK(copy.TryAppend(files.Bytes(MaskPackage)));
        return copy;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    TempProject root;
    ProjectLayout layout;
    MemoryFileSystem files;
    AssetTypeHookTable hooks;
    PhysicalMaterialMaskImporter importer;
    AssetImporterTable importers;
    Array<AssetImporterRegistration> tokens;
    ManualAssetClock clock;
    AssetDatabaseLock lock;
    UniquePtr<AssetService> service;
    reflection_text::TextDiagnostics diagnostics;
    AssetImportResult result;
    Array<EditorWarning> warnings;
    AssetDiagnostic failure;
    bool ready = false;

private:
    String Absolute() noexcept {
        String path(allocator);
        CHECK(path.TryAppend(layout.Root()) && path.TryAppend("/") && path.TryAppend(MaskFile));
        return path;
    }

    bool ReadOpen(const EditorPackageInfo& info, ObjectHandle package, MaskValues& out) noexcept {
        ObjectRegistry& registry = service->Packages().Registry();
        const ObjectAccessContext& access = service->Packages().Access();
        auto child = registry.FindChild(access, package, "");
        if (!child) {
            return false;
        }

        auto borrowed = registry.Resolve<PhysicalMaterialMask>(access, child.Value());
        if (!borrowed) {
            return false;
        }

        auto mask = borrowed.Value().Get();
        if (!mask) {
            return false;
        }

        const PhysicalMaterialMask& value = *mask.Value();
        out.uvChannel = value.uvChannel;
        out.addressX = value.addressX;
        out.addressY = value.addressY;
        out.width = value.width;
        out.height = value.height;
        if (!value.HasMask()) {
            return true;
        }

        auto cells = info.store->Read(value.cells);
        if (!cells) {
            return false;
        }

        auto data = value.MakeMaskData(allocator, cells.Value());
        if (!data || !data.Value()) {
            return false;
        }

        out.firstColor = data.Value()->ColorAt(0.5 / value.width, 0.5 / value.height);
        return true;
    }
};

} // namespace

// 새로 들인 마스크의 설정을 고친 뒤 바뀐 그림으로 재임포트하면 그림만 바뀐다. 읽지 못하는 그림은
// 파일을 그대로 둔다.
TEST(PhysicalMaterialMaskService_ReimportKeepsSettings) {
    MaskServiceScene scene("mask-service");
    REQUIRE(scene.ready && scene.PutMask(2, 2, FourColors));
    REQUIRE(scene.Import());
    const AssetId id = scene.result.id;
    CHECK(scene.result.outputs.IsEmpty() && scene.Close(id) &&
          scene.Warned(AssetDiagnosticCode::UnknownMaskColors) == 0);
    MaskValues values;
    REQUIRE(scene.Read(id, values));
    CHECK(values.width == 2 && values.height == 2 && values.uvChannel == 0 &&
          values.firstColor == static_cast<uint8>(MaterialMaskColor::Red));

    REQUIRE(scene.Set("uvChannel=2") && scene.Set("addressX=Mirror"));
    REQUIRE(scene.PutMask(3, 1, ThreeTexels));
    REQUIRE(scene.Reimport());
    CHECK(scene.result.id == id && scene.Close(id) &&
          scene.Warned(AssetDiagnosticCode::UnknownMaskColors) == 1);
    REQUIRE(scene.Read(id, values));
    CHECK(values.width == 3 && values.height == 1 && values.uvChannel == 2 &&
          values.addressX == MaterialMaskAddress::Mirror &&
          values.addressY == MaterialMaskAddress::Wrap &&
          values.firstColor == static_cast<uint8>(MaterialMaskColor::Black));

    // 픽셀이 모자란 그림이다.
    const Array<uint8> before = scene.PackageBytes();
    REQUIRE(scene.PutMask(4, 4, ThreeTexels));
    auto failed = scene.Reimport();
    CHECK(!failed && failed.Error() == ErrorCode::CorruptData &&
          scene.failure.code == AssetDiagnosticCode::InvalidSource);
    const Array<uint8> after = scene.PackageBytes();
    CHECK(!before.IsEmpty() && asset_test::SameBytes(before.View(), after.View()));
}

// 새 에셋 메뉴로 만든 빈 마스크에 그림을 넣는다("Import..."). 먼저 고친 설정과 id가 남고,
// 다음부터는 원본을 주지 않아도 다시 임포트한다.
TEST(PhysicalMaterialMaskService_FillsEmptyMask) {
    MaskServiceScene scene("mask-service-empty");
    REQUIRE(scene.ready && scene.PutMask(2, 2, FourColors));
    auto made =
        scene.service->New(scene.lock, "PhysicalMaterialMask", MaskPath, {}, scene.diagnostics);
    REQUIRE(made);
    const AssetId id = made.Value();
    scene.result.id = id;
    REQUIRE(scene.Close(id) && scene.Set("addressY=Clamp"));
    MaskValues values;
    REQUIRE(scene.Read(id, values));
    CHECK(values.width == 0 && values.height == 0);

    REQUIRE(scene.Reimport(true));
    CHECK(scene.result.id == id && scene.result.outputs.IsEmpty() && scene.Close(id));
    REQUIRE(scene.Read(id, values));
    CHECK(values.width == 2 && values.height == 2 &&
          values.addressY == MaterialMaskAddress::Clamp &&
          values.firstColor == static_cast<uint8>(MaterialMaskColor::Red));

    REQUIRE(scene.PutMask(3, 1, ThreeTexels));
    REQUIRE(scene.Reimport());
    CHECK(scene.Close(id));
    REQUIRE(scene.Read(id, values));
    CHECK(values.width == 3 && values.addressY == MaterialMaskAddress::Clamp);
}

} // namespace physical_material_mask_service_tests_file
