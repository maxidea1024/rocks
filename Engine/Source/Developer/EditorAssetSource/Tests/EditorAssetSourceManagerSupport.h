#pragma once

#include "EditorAssetSourceTestSupport.h"

#include <AssetRuntime/AssetManager.h>
#include <Core/Text/StringBuilder.h>

// 원천과 실제 AssetManager를 잇는 시험의 공용 부품이다(AS5d3 단일 AssetManager 시험과 AS5e3 두
// AssetManager 시험이 같이 쓴다): 원천 루트를 읽는 시험 IO(완료 붙잡기), 바로 실행하는 worker,
// 준비 callback 기록, 경로 재사용 장면(Old·Pair·New)과 Base 판 바꾸기.
namespace rocks::editor_source_test {

inline constexpr uint64 OldId = 2950;
inline constexpr uint64 NewId = 2951;
inline constexpr uint64 PairId = 2952;
inline constexpr StringView SpotPath = "Content/Spot.rasset";
inline constexpr StringView PairPath = "Content/Pair.rasset";
inline constexpr StringView BasePathText = "Content/Base.rasset";
inline constexpr StringView BaseHint = "/Game/Base";
inline constexpr StringView HeldWarningText = "changed on disk but stays loaded";
// 한 번의 몰기에서 Tick·Pump를 되풀이하는 상한이다.
inline constexpr uint32 DriveRounds = 64;
// 시험 IO가 메모리 파일 시스템 경로를 만드는 버퍼 byte 수다.
inline constexpr usize SourceIoPathBytes = 256;

// 원천 루트(메모리 파일 시스템)를 읽는 IO다. hold면 완료를 쌓아 두고 Complete가 내보낸다.
// absoluteRoot가 있으면 로더 경로의 그 앞부분을 SourceRoot로 바꿔 읽는다(서비스 CookedRoot는
// 프로젝트 루트 기준 절대 경로다 — 다른 경로는 NotFound).
class SourcePackageIo final : public CookedPackageIo {
public:
    SourcePackageIo(Allocator& allocator,
                    const asset_database_test::MemoryFileSystem& files) noexcept
        : held(allocator), allocator_(allocator), files_(files) {
    }

    Result<void> Begin(CookedPackageRead& read) noexcept override {
        ++begun;
        CookedPackageReadResult result;
        StringBuilder<SourceIoPathBytes> path(allocator_);
        if (!Relative(StringView(read.path, read.pathBytes), path) || !files_.Has(path.View())) {
            result.error = ErrorCode::NotFound;
        } else {
            const Span<const uint8> bytes = files_.Bytes(path.View());
            result.fileBytes = bytes.Size();
            if (bytes.Size() == read.expectedBytes) {
                for (usize at = 0; at < bytes.Size(); ++at) {
                    read.destination[at] = bytes[at];
                }

                Stat(read.sidecarPath, read.sidecarPathBytes, result.sidecarError,
                     result.sidecarFileBytes);
                Stat(read.optionalSidecarPath, read.optionalSidecarPathBytes,
                     result.optionalSidecarError, result.optionalSidecarFileBytes);
            }
        }

        if (hold) {
            if (!held.TryPushBack(Held{&read, result})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            return Result<void>::Success();
        }

        read.complete(read, result);
        return Result<void>::Success();
    }

    void Release(CookedPackageRead&) noexcept override {
        ++released;
    }

    // 쌓인 완료를 모두 내보낸다(로더는 다음 Pump·대기에서 거둔다).
    void Complete() noexcept {
        while (!held.IsEmpty()) {
            Held entry = held[0];
            (void)held.TryRemoveAt(0);
            entry.read->complete(*entry.read, entry.result);
        }
    }

    struct Held {
        CookedPackageRead* read = nullptr;
        CookedPackageReadResult result;
    };

    Array<Held> held;
    bool hold = false;
    uint32 begun = 0;
    uint32 released = 0;
    StringView absoluteRoot{};

private:
    bool Relative(StringView path, StringBuilder<SourceIoPathBytes>& out) const noexcept {
        if (absoluteRoot.IsEmpty()) {
            return static_cast<bool>(out.TryAppend(path));
        }

        if (!path.StartsWith(absoluteRoot, StringComparison::CaseSensitive)) {
            return false;
        }

        const usize rootBytes = absoluteRoot.ByteCount();
        return out.TryAppend(SourceRoot) &&
               out.TryAppend(path.SliceBytes(rootBytes, path.ByteCount() - rootBytes));
    }

    void Stat(const char* path, usize bytes, ErrorCode& error, uint64& size) const noexcept {
        if (path == nullptr) {
            return;
        }

        StringBuilder<SourceIoPathBytes> sidecar(allocator_);
        if (!Relative(StringView(path, bytes), sidecar) || !files_.Has(sidecar.View())) {
            error = ErrorCode::NotFound;
            return;
        }

        size = files_.Bytes(sidecar.View()).Size();
    }

    Allocator& allocator_;
    const asset_database_test::MemoryFileSystem& files_;
};

// 작업을 Run 안에서 바로 실행하는 worker다.
class InlineLoaderWorker final : public AssetLoaderWorker {
public:
    Result<void> Run(Job job, void* context) noexcept override {
        job(context);
        return Result<void>::Success();
    }
};

// 준비 callback 결과다(받은 lease는 쥔다).
struct ManagerReady {
    explicit ManagerReady(Allocator& allocator) noexcept : leases(allocator) {
    }

    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
    Array<AssetLease> leases;
};

inline AssetReadyCallback RecordManagerReady(Allocator& allocator, ManagerReady& ready) noexcept {
    auto made = AssetReadyCallback::TryCreate(
        allocator, [&ready](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            ++ready.calls;
            ready.error = lease ? ErrorCode::None : lease.Error();
            if (lease) {
                (void)ready.leases.TryPushBack(Move(lease.Value()));
            }
        });
    return made ? Move(made.Value()) : AssetReadyCallback();
}

inline AssetRequest ManagerRequestOf(uint64 id) noexcept {
    AssetRequest request;
    request.id = FixedId(id);
    return request;
}

// 시험이 만드는 TestAsset 패키지다(참조는 hardList).
struct ManagerLinked {
    RootRef<Package> package;
    ObjectHandle object;
};

inline bool MakeManagerLinked(SourceScene& scene, uint64 id, ManagerLinked& out) noexcept {
    out.object = MakeAsset<TestAsset>(*scene.env.source, id, out.package);
    return !out.object.IsNull();
}

inline bool PublishManagerLinked(SourceScene& scene, StringView relative,
                                 const ManagerLinked& asset) noexcept {
    const Array<uint8> bytes =
        Write(scene.env.allocator, *scene.env.source, asset.package.Handle(), EditorOptions());
    if (bytes.IsEmpty()) {
        return false;
    }

    scene.project.files.Remove(relative);
    return static_cast<bool>(scene.project.files.AddFile(relative, bytes.View()));
}

// Old(Spot 경로)와 Pair(→ Old)를 쓰고, Replace가 Old를 지우고 New를 Spot 경로에 쓴다.
struct ManagerSpot {
    explicit ManagerSpot(SourceScene& owner) noexcept : scene(owner) {
    }

    bool Seed() noexcept {
        ObjectRegistry& registry = *scene.env.source;
        const bool linked =
            MakeManagerLinked(scene, OldId, old) && MakeManagerLinked(scene, PairId, pair) &&
            MakeManagerLinked(scene, NewId, fresh) &&
            WithBorrow<TestAsset>(registry, pair.object, [&](TestAsset& held) noexcept {
                return static_cast<bool>(registry.AddReference(registry.OwnerAccess(), pair.object,
                                                               held.hardList, old.object));
            });
        return linked && PublishManagerLinked(scene, SpotPath, old) &&
               PublishManagerLinked(scene, PairPath, pair) && scene.Reindex();
    }

    bool Replace() noexcept {
        return PublishManagerLinked(scene, SpotPath, fresh) && scene.Reindex();
    }

    SourceScene& scene;
    ManagerLinked old;
    ManagerLinked pair;
    ManagerLinked fresh;
};

// Base 디스크 판을 태그 하나로 바꾼다(cookKey가 바뀐다).
inline bool ChangeManagerBase(SourceScene& scene, StringView version) noexcept {
    const PackageTagInput tags[] = {{"Rocks.TestVersion", version}};
    scene.project.files.Remove(BasePathText);
    return scene.AddAsset<BaseGameAsset>(BasePathText, BaseId, tags) && scene.Reindex();
}

} // namespace rocks::editor_source_test
