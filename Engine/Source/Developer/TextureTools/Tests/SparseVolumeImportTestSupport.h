#pragma once

#include "../../../Runtime/AssetRuntime/Tests/AssetTestSupport.h"
#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/MemoryFileSystem.h"
#include "VdbTestWriter.h"

#include <AssetDatabase/AssetReimportObserver.h>
#include <AssetCooker/AssetCooker.module.generated.h>
#include <AssetDatabase/AssetService.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <ReflectionText/TextAssignments.h>
#include <TestSupport/Test.h>
#include <Texture/SparseVolumeTexture.generated.h>
#include <Texture/SparseVolumeTexture.h>
#include <TextureTools/SparseVolumeTextureImporter.h>
#include <TextureTools/SparseVolumeTextureSourceData.h>

// VDB 임포트 시험 장면이다(Docs/Design/Renderer 48.11절 9 SVT5c): 메모리 파일 시스템 위의 제품
// 에셋 서비스와 임포터 둘, 가져온 원본의 voxel 읽기.
namespace rocks::sparse_volume_import_test {

using asset_database_test::ManualAssetClock;
using asset_database_test::MemoryFileSystem;
using asset_database_test::TempProject;
using vdb_writer_test::MakeVdb;
using vdb_writer_test::TestGrid;

inline constexpr int64 SceneStartTicks = 639000000000000000ll;

// 에셋에 적힌 번호의 형식이다(모르는 번호면 Unknown).
inline graphics::PixelFormat FormatOf(uint8 number) noexcept {
    auto format = graphics::PixelFormatFromNumber(number);
    return format ? format.Value() : graphics::PixelFormat::Unknown;
}

// 열린 채 재임포트의 관찰자다: 쓰기를 막지 않고 센다.
class IgnoreWrites final : public AssetReimportObserver {
public:
    Result<void> OnBeforeWrite(AssetId, ObjectHandle) noexcept override {
        ++writes;
        return Result<void>::Success();
    }

    usize writes = 0;
};

struct ImportScene {
    explicit ImportScene(const char* tag) noexcept
        : types(allocator), registration(types, allocator), names(allocator), root(tag),
          layout(allocator), files(allocator, Initialized(layout, root)), hooks(allocator, types),
          importers(allocator, types), tokens(allocator), clock(SceneStartTicks),
          diagnostics(allocator), result(allocator), warnings(allocator) {
        ready = static_cast<bool>(generated::AssetCooker::RegisterModuleTypes(registration)) &&
                static_cast<bool>(names.Initialize()) && root.made && files.Ready() &&
                files.AddDirectory("Content") && files.AddDirectory("Config") &&
                files.AddDirectory("SourceArt") &&
                static_cast<bool>(
                    RegisterSparseVolumeTextureImporters(&importerSet, importers, tokens)) &&
                static_cast<bool>(lock.Acquire(layout, 0));
        ready = ready && Start(allocator);
    }

    ~ImportScene() noexcept {
        service.Reset();
        tokens.Clear();
        CHECK(registration.Unregister());
    }

    static StringView Initialized(ProjectLayout& layout, const TempProject& project) noexcept {
        return layout.Initialize(project.Root(), StringView()) ? layout.Root() : project.Root();
    }

    // 서비스를 serviceAllocator로 새로 연다(열린 패키지는 버린다).
    bool Start(Allocator& serviceAllocator) noexcept {
        service.Reset();
        AssetServiceConfig config;
        config.packages.types = &types;
        config.packages.files = &files;
        config.packages.hooks = &hooks;
        config.packages.read.engineVersion = asset_test::TestEngineVersion;
        config.packages.registryContext = ContextId{0x53565449ull, 1};
        config.packages.registryOptions.names = &names;
        config.clock = &clock;
        config.importers = &importers;
        auto made = UniquePtr<AssetService>::TryMake(allocator, serviceAllocator, layout, config);
        if (!made) {
            return false;
        }

        service = rocks::Move(made.Value());
        return static_cast<bool>(service->Initialize());
    }

    // SourceArt/<name>에 file을 둔다.
    bool Put(StringView name, Span<const uint8> file) noexcept {
        StringBuilder<64> path(allocator);
        if (!path.TryAppendFormat("SourceArt/{}", name)) {
            return false;
        }

        files.Remove(path.View());
        return files.AddFile(path.View(), file);
    }

    // SourceArt/<name>에 이 grid들의 VDB를 둔다.
    bool PutGrids(StringView name, Span<const TestGrid* const> grids) noexcept {
        const Array<uint8> file = MakeVdb(allocator, grids);
        return Put(name, file.View());
    }

    void Remove(StringView name) noexcept {
        StringBuilder<64> path(allocator);
        CHECK(path.TryAppendFormat("SourceArt/{}", name));
        files.Remove(path.View());
    }

    // `<이름>=<값>` 대입들로 가져온다. 성공하면 asset이 새 에셋이다.
    Result<void> Import(StringView target, StringView name, StringView importer = {},
                        Span<const StringView> settings = {},
                        const AssetImportIds& ids = {}) noexcept {
        StringBuilder<256> file(allocator);
        CHECK(file.TryAppendFormat("{}/SourceArt/{}", layout.Root(), name));
        const AssetImportSourceInput inputs[] = {{DefaultImportSourceRole, file.View()}};
        const Array<reflection_text::TextAssignment> assignments = Assign(settings);
        warnings.Clear();
        failure = {};
        auto imported = service->Import(lock, target, inputs, importer, assignments.View(),
                                        diagnostics, result, &warnings, &failure, ids);
        asset = imported ? result.id : asset;
        return imported;
    }

    Result<void> Reimport(StringView target, Span<const StringView> settings = {}) noexcept {
        const Array<reflection_text::TextAssignment> assignments = Assign(settings);
        warnings.Clear();
        failure = {};
        return service->Reimport(lock, target, {}, assignments.View(), diagnostics, result,
                                 &warnings, &failure);
    }

    // 마지막 결과가 이 진단으로 실패했는지다.
    bool Failed(const Result<void>& outcome, AssetDiagnosticCode code, ErrorCode error,
                uint64 detail = 0) const noexcept {
        return !outcome && outcome.Error() == error && failure.code == code &&
               failure.error == error && failure.detail == detail;
    }

    // asset을 열어(이미 열렸으면 그대로) 텍스처를 준다. 실패하면 null이다.
    SparseVolumeTexture* Open() noexcept {
        auto opened = service->Packages().Open(asset);
        if (!opened) {
            return nullptr;
        }

        ObjectRegistry& registry = service->Packages().Registry();
        const ObjectAccessContext& access = service->Packages().Access();
        auto child = registry.FindChild(access, opened.Value(), "");
        if (!child) {
            return nullptr;
        }

        handle = child.Value();
        auto borrowed = registry.Resolve<SparseVolumeTexture>(access, handle);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    // 연 에셋이 Value 타입이면 그 값이고 아니면 null이다(Open 뒤에 부른다).
    template <typename Value>
    Value* OpenedAs() noexcept {
        auto borrowed =
            service->Packages().Registry().Resolve<Value>(service->Packages().Access(), handle);
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    void Close() noexcept {
        CHECK(service->Packages().Close(asset));
    }

    // texture(연 에셋)의 원본 frame을 푼다.
    bool Decode(const SparseVolumeTexture& texture, usize frame,
                SparseVolumeTextureSource& out) noexcept {
        const EditorPackageInfo* package = service->Packages().Find(asset);
        if (package == nullptr || frame >= texture.sourceFrames.Size()) {
            return false;
        }

        const SparseVolumeTextureSourceFrame& source = texture.sourceFrames[frame];
        auto bytes = package->store->Read(source.bulk);
        SparseVolumeTextureCreateInfo info;
        info.aabbMin = source.aabbMin;
        info.aabbMax = source.aabbMax;
        info.formatA = FormatOf(texture.formatA);
        info.formatB = FormatOf(texture.formatB);
        info.fallbackA = texture.fallbackA;
        info.fallbackB = texture.fallbackB;
        return bytes && DecodeSparseVolumeTextureSource(info, bytes.Value(), out);
    }

    // Content/<name>.rasset의 byte다.
    Array<uint8> Package(StringView name) noexcept {
        StringBuilder<64> path(allocator);
        Array<uint8> copy(allocator);
        CHECK(path.TryAppendFormat("Content/{}.rasset", name) &&
              copy.TryAppend(files.Bytes(path.View())));
        return copy;
    }

    usize PackageCount() const noexcept {
        usize count = 0;
        for (usize at = 0; at < files.NodeCount(); ++at) {
            count += files.NodeName(at).EndsWith(".rasset") ? 1 : 0;
        }

        return count;
    }

    usize Warned(AssetDiagnosticCode code) const noexcept {
        usize count = 0;
        for (const EditorWarning& warning : warnings) {
            count += warning.diagnostic.code == code ? 1 : 0;
        }

        return count;
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    NamePool names;
    TempProject root;
    ProjectLayout layout;
    MemoryFileSystem files;
    AssetTypeHookTable hooks;
    SparseVolumeTextureImporterSet importerSet;
    AssetImporterTable importers;
    Array<AssetImporterRegistration> tokens;
    ManualAssetClock clock;
    AssetDatabaseLock lock;
    UniquePtr<AssetService> service;
    reflection_text::TextDiagnostics diagnostics;
    AssetImportResult result;
    Array<EditorWarning> warnings;
    AssetDiagnostic failure;
    AssetId asset{};
    ObjectHandle handle{};
    bool ready = false;

private:
    Array<reflection_text::TextAssignment> Assign(Span<const StringView> settings) noexcept {
        Array<reflection_text::TextAssignment> list(allocator);
        for (const StringView setting : settings) {
            reflection_text::TextAssignment assignment;
            CHECK(reflection_text::MakeTextAssignment(setting, static_cast<uint32>(list.Size()),
                                                      assignment) &&
                  list.TryPushBack(assignment));
        }

        return list;
    }
};

inline float Component(const Vec4& value, usize index) noexcept {
    const float values[4] = {value.x, value.y, value.z, value.w};
    return values[index];
}

// value를 format으로 썼다 읽은 값이다.
inline float Quantized(graphics::PixelFormat format, float value) noexcept {
    uint8 bytes[16] = {};
    graphics::WriteSparseVolumeVoxel(bytes, 0, format, Vec4(value, value, value, value));
    return graphics::ReadSparseVolumeVoxel(bytes, 0, format).x;
}

// 볼륨 좌표 at에서 칸 slot(속성 × 4 + 성분)의 값이다(mip 0).
inline float Sample(const SparseVolumeTextureSource& source, const IntVec3& at,
                    usize slot) noexcept {
    SparseVolumeTextureAddressing addressing;
    addressing.volumeResolution = source.header.virtualAabbMax;
    addressing.addressX = TextureAddress::Clamp;
    addressing.addressY = TextureAddress::Clamp;
    addressing.addressZ = TextureAddress::Clamp;
    return Component(
        LoadSparseVolumeTextureVoxel(source, at, 0, static_cast<int32>(slot / 4), addressing),
        slot % 4);
}

} // namespace rocks::sparse_volume_import_test
