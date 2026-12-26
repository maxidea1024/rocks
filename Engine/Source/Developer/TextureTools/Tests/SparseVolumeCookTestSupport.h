#pragma once

#include "../../AssetDatabase/Tests/MemoryFileSystem.h"
#include "SparseVolumeImportTestSupport.h"

#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <AssetRuntime/Package.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageWriter.h>
#include <Object/ConstructionContext.h>
#include <Platform/File.h>
#include <TextureTools/SparseVolumeTextureBuild.h>
#include <TextureTools/SparseVolumeTextureCook.h>

// SVT 쿠킹 시험 장면이다(Docs/Design/Renderer 48.11절 9 SVT5d): 가져온 에셋을 처리기로 쿠킹하고,
// 쿠킹 패키지를 다시 읽고, 빌더를 직접 불러 기대값을 만든다.
namespace rocks::sparse_volume_cook_test {

using namespace sparse_volume_import_test;

// 쿠킹 한 번의 출력이다.
struct CookOutput {
    explicit CookOutput(Allocator& allocator) noexcept
        : sink(allocator), sidecar(allocator), warnings(allocator) {
    }

    bool Warned(AssetDiagnosticCode code) const noexcept {
        for (const CookDiagnostic& warning : warnings) {
            if (warning.code == code && warning.warning) {
                return true;
            }
        }

        return false;
    }

    MemoryPackageSink sink;
    MemoryPackageSink sidecar;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

// 원본 읽기를 세며 next로 넘긴다.
class CountingBulkSource final : public PackageBulkSource {
public:
    explicit CountingBulkSource(PackageBulkSource& next) noexcept : next_(next) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        ++kept;
        return next_.ReadBulk(ref);
    }

    Result<Span<const uint8>> ReadTransientBulk(const BulkDataRef& ref,
                                                Array<uint8>& scratch) noexcept override {
        ++transient;
        return next_.ReadTransientBulk(ref, scratch);
    }

    // 메모리에 남기는 읽기와 남기지 않는 읽기의 수다.
    usize kept = 0;
    usize transient = 0;

private:
    PackageBulkSource& next_;
};

// 쿠킹 한 번에 바꾸어 주는 것이다.
struct CookWith {
    NuggetCache* nuggets = nullptr;
    bool verify = false;
    // 거짓이면 sidecar 출력을 주지 않는다(streamable도 패키지 안에 들어간다).
    bool sidecar = true;
    PackageBulkSource* bulk = nullptr;
    PackageSink* sink = nullptr;
    Allocator* allocator = nullptr;
};

struct CookScene : ImportScene {
    explicit CookScene(const char* tag) noexcept : ImportScene(tag), profile(allocator) {
        String backend(allocator);
        ready = ready && static_cast<bool>(profile.id.TryAssign("Windows")) &&
                static_cast<bool>(backend.TryAssign("D3D12")) &&
                static_cast<bool>(profile.graphicsBackends.TryPushBack(rocks::Move(backend)));
    }

    PackageBulkSource* Bulk() noexcept {
        const EditorPackageInfo* package = service->Packages().Find(asset);
        return package != nullptr ? package->store : nullptr;
    }

    // 연 asset을 쿠킹한다.
    Result<void> Cook(const SparseVolumeTextureCookProcessor& processor, CookOutput& out,
                      const CookWith& with = {}) noexcept {
        auto opened = service->Packages().Open(asset);
        if (!opened) {
            return Result<void>::Failure(opened.Error());
        }

        AssetIndexEntry entry(allocator);
        entry.id = asset;
        CookContext context;
        context.allocator = with.allocator != nullptr ? with.allocator : &allocator;
        context.registry = &service->Packages().Registry();
        context.access = service->Packages().Access();
        context.package = opened.Value();
        context.entry = &entry;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = with.bulk != nullptr ? with.bulk : Bulk();
        context.nuggets = with.nuggets;
        context.verifyNuggets = with.verify;
        context.sink = with.sink != nullptr ? with.sink : &out.sink;
        context.sidecar = with.sidecar ? &out.sidecar : nullptr;
        context.failure = &out.failure;
        context.warnings = &out.warnings;
        return processor.Cook(context);
    }

    // 원본 frame을 빌더로 직접 만든다.
    bool BuildDirect(const SparseVolumeTexture& texture, usize frame,
                     SparseVolumeTextureFrameData& data, Array<uint8>& streamable) noexcept {
        SparseVolumeTextureSource source(allocator);
        SparseVolumeTextureAddressing addressing;
        addressing.volumeResolution = texture.volumeResolution;
        addressing.addressX = texture.addressX;
        addressing.addressY = texture.addressY;
        addressing.addressZ = texture.addressZ;
        return Decode(texture, frame, source) &&
               BuildSparseVolumeTextureFrame(source, addressing, texture.mipCount, data,
                                             streamable);
    }

    TargetProfile profile;
};

// 쿠킹 패키지 하나를 자기 Registry에 읽은 것이다.
struct CookedPackage {
    explicit CookedPackage(CookScene& scene) noexcept : scene_(scene) {
        RegistryOptions options;
        options.names = &scene.names;
        options.policy.packageNativeType = NativeTypeKey<rocks::Package>();
        options.policy.rejectWorldOnly = true;
        auto made = UniquePtr<ObjectRegistry>::TryMake(
            scene.allocator, scene.allocator, scene.types, ContextId{0x53565443ull, 2}, options);
        if (made) {
            registry_ = rocks::Move(made.Value());
        }
    }

    ~CookedPackage() noexcept {
        root_ = {};
        registry_.Reset();
    }

    // bytes를 읽는다. 실패하면 null이다.
    const SparseVolumeTexture* Load(Span<const uint8> bytes) noexcept {
        Array<uint8> copy(scene_.allocator);
        PackageLoadOptions options;
        options.read.expectedKind = PackageKind::Cooked;
        auto made =
            UniquePtr<PackageLoadState>::TryMake(scene_.allocator, scene_.allocator, *registry_,
                                                 scene_.types, registry_->OwnerAccess(), options);
        if (!made || !copy.TryAppend(bytes) || !made.Value()->Prepare(rocks::Move(copy), nullptr)) {
            return nullptr;
        }

        ConstructionContext transaction(*registry_, registry_->OwnerAccess());
        PackageLoadState* states[1] = {made.Value().Get()};
        ObjectHandle handles[1] = {};
        RootRef<Object> roots[1];
        if (!InstantiatePackages(transaction, Span<PackageLoadState* const>(states, 1), nullptr,
                                 Span<ObjectHandle>(handles), nullptr) ||
            !transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(roots))) {
            return nullptr;
        }

        root_ = rocks::Move(roots[0]);
        package_ = handles[0];
        auto child = registry_->FindChild(registry_->OwnerAccess(), package_, "");
        if (!child) {
            return nullptr;
        }

        auto borrowed =
            registry_->Resolve<SparseVolumeTexture>(registry_->OwnerAccess(), child.Value());
        if (!borrowed) {
            return nullptr;
        }

        auto value = borrowed.Value().Get();
        return value ? value.Value() : nullptr;
    }

    // 패키지 안 bulk의 byte다(없거나 sidecar에 있으면 빈 범위).
    Span<const uint8> Bulk(const BulkDataRef& ref) noexcept {
        auto borrowed = registry_->Resolve<rocks::Package>(registry_->OwnerAccess(), package_);
        if (!borrowed) {
            return {};
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return {};
        }

        auto bytes = value.Value()->BulkBytes(ref);
        return bytes ? bytes.Value() : Span<const uint8>();
    }

private:
    CookScene& scene_;
    UniquePtr<ObjectRegistry> registry_;
    RootRef<Object> root_;
    ObjectHandle package_{};
};

// 임시 폴더의 너겟 캐시다. inMemory면 실패를 넣을 수 있는 메모리 파일 시스템에 둔다.
struct NuggetStore {
    NuggetStore(Allocator& storeAllocator, const char* tag, bool required = false,
                bool inMemory = false) noexcept
        : allocator(storeAllocator), project(tag), settings(storeAllocator), root(storeAllocator) {
        settings.required = required;
        if (inMemory) {
            auto made = UniquePtr<MemoryFileSystem>::TryMake(allocator, allocator, project.Root());
            if (!made || !made.Value()->Ready()) {
                return;
            }

            memory = rocks::Move(made.Value());
        }

        ready = project.made &&
                static_cast<bool>(settings.localPath.TryAssign(NuggetDefaultLocalPath)) &&
                static_cast<bool>(ResolveNuggetLocalPath(settings, project.Root(), root)) &&
                Reopen();
    }

    // 새 캐시 객체로 연다(메모리 계층이 비어 디스크만 본다).
    bool Reopen() noexcept {
        cache.Reset();
        platform::FileSystem& files =
            memory ? static_cast<platform::FileSystem&>(*memory) : platform::PhysicalFileSystem();
        auto made = UniquePtr<NuggetCache>::TryMake(allocator, allocator, files, clock);
        if (!made) {
            return false;
        }

        cache = rocks::Move(made.Value());
        return static_cast<bool>(cache->Open(settings, project.Root()));
    }

    // key의 값을 비우고 이 두 byte로 바꾼다.
    bool Replace(const ContentHash& key, Span<const uint8> resident,
                 Span<const uint8> streamable) noexcept {
        const NuggetCacheGetResult got = cache->Get(NuggetCacheGet{NuggetBucketTexture, key});
        if (got.status != NuggetStatus::Hit ||
            !cache->Reject(NuggetBucketTexture, key, got.digest) || !Reopen()) {
            return false;
        }

        NuggetValue values[2] = {NuggetValue(allocator), NuggetValue(allocator)};
        values[1].id = 1;
        if (!values[0].bytes.TryAppend(resident) || !values[1].bytes.TryAppend(streamable)) {
            return false;
        }

        const NuggetCachePutResult stored =
            cache->Put(NuggetCachePut{NuggetBucketTexture, key, Span<NuggetValue>(values, 2)});
        return stored.status == NuggetStatus::Stored && Reopen();
    }

    Allocator& allocator;
    TempProject project;
    NuggetCacheSettings settings;
    String root;
    NuggetSystemClock clock;
    UniquePtr<MemoryFileSystem> memory;
    UniquePtr<NuggetCache> cache;
    bool ready = false;
};

inline bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 프레임 셋 `<stem>_1.vdb`…를 둔다: 여러 page에 걸친 프레임, 옮겨지고 값이 다른 프레임, 빈 프레임.
inline bool PutSmoke(ImportScene& scene, StringView stem, float scale = 1.0f) noexcept {
    for (int32 frame = 0; frame < 3; ++frame) {
        TestGrid density(scene.allocator, "density");
        TestGrid heat(scene.allocator, "heat");
        heat.background[0] = 0.25f;
        density.transform = Mat4d::Scale(Vec3d(2.0, 2.0, 2.0));
        heat.transform = density.transform;
        for (int32 index = 0; index < 60 && frame < 2; ++index) {
            const IntVec3 at(index % 40 + frame * 8, (index * 7) % 20, (index * 3) % 24);
            density.Voxel(at, scale * static_cast<float>(index + 1) / 60.0f);
            heat.Voxel(at, scale * static_cast<float>(index * (frame + 1)));
        }

        StringBuilder<32> name(scene.allocator);
        const TestGrid* grids[] = {&density, &heat};
        if (!name.TryAppendFormat("{}_{}.vdb", stem, frame + 1) ||
            !scene.PutGrids(name.View(), grids)) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::sparse_volume_cook_test
