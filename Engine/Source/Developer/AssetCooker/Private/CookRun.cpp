#include <AssetCooker/CookRun.h>
#include <AssetCooker/CookHardEdges.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/DerivedGeneratorScope.h>
#include <AssetDatabase/WorldObjectSoftReferenceCheck.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Optional.h>
#include <Core/Graph/StrongComponents.h>
#include <ContentHashing/ContentHasher.h>
#include <Platform/Atomics.h>

namespace rocks {

namespace {

constexpr LogCategory LogCookRun{"AssetCooker"};

bool AssetIdLess(AssetId left, AssetId right) noexcept {
    return GuidLess(left.value, right.value);
}

// 대상(AssetId 순)과 AssetId의 양방향 순서다(BinarySearch).
struct TargetOrder {
    bool operator()(const CookTarget& target, AssetId key) const noexcept {
        return AssetIdLess(target.id, key);
    }

    bool operator()(AssetId key, const CookTarget& target) const noexcept {
        return AssetIdLess(key, target.id);
    }
};

// 실행 상태다. 진단 push의 할당 실패는 error_에 두고 끝에서 돌려준다(CookTargets와 같은 방식).
class CookWalk {
public:
    CookWalk(Allocator& allocator, const CookRunRequest& request, CookRunResult& result) noexcept
        : allocator_(allocator), request_(request), result_(result), before_(allocator),
          order_(allocator), check_(allocator), checkEntry_(allocator), warnings_(allocator),
          derived_(allocator), bodyTypes_(allocator) {
    }

    Result<void> Run() noexcept {
        EditorPackageSet& packages = *request_.packages;
        // 쿠킹은 디스크 상태다 — 저장하지 않은 편집이 있으면 거부한다.
        for (usize index = 0; index < packages.Count(); ++index) {
            if (packages.At(index).dirty) {
                return Result<void>::Failure(ErrorCode::Busy);
            }
        }

        if (auto reserved = before_.TryReserve(packages.Count()); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < packages.Count(); ++index) {
            (void)before_.TryPushBack(packages.At(index).id);
        }

        // 로더 대조용 매니페스트 머리다(프로파일 칸 — AS 11.6절 3).
        if (auto assigned = check_.profileId.TryAssign(request_.profile->id.View()); !assigned) {
            return assigned;
        }

        check_.profileSettings = request_.profileSettings;
        check_.cookerVersion = request_.cookerVersion;
        Result<void> run = Order();
        for (usize at = 0; run && at < order_.Size(); ++at) {
            // 패키지를 시작하기 전마다 취소 마커를 본다(처리기 한 번 안은 끊지 않는다 — 22.4.2절
            // 5).
            if (CancelRequested()) {
                run = Result<void>::Failure(ErrorCode::Cancelled);
                break;
            }

            run = CookOne(order_[at]);
        }

        // 멈춰도 이번 쿠킹이 연 패키지는 닫는다(닫기 오류는 원래 오류 뒤에 묻힌다).
        Result<void> closed = packages.CloseOpened(before_.View());
        if (!run) {
            return run;
        }

        if (!closed) {
            return closed;
        }

        if (error_ != ErrorCode::None) {
            return Result<void>::Failure(error_);
        }

        algo::Sort(result_.diagnostics.View(), CookDiagnosticBefore);
        return Result<void>::Success();
    }

private:
    // Acquire: 마커를 세운 스레드가 그 전에 쓴 것을 이 뒤에 본다(취소 요청 쪽 상태).
    bool CancelRequested() const noexcept {
        return request_.cancel != nullptr &&
               request_.cancel->Load<platform::MemoryOrder::Acquire>();
    }

    // 여기 오는 실패는 모두 할당 실패다.
    void Keep(const Result<void>& step) noexcept {
        if (!step) {
            error_ = step.Error();
        }
    }

    // reported: 부르기 전에 원인을 Error 로그로 남겼다(22.11절).
    void Diagnose(AssetDiagnosticCode code, AssetId asset, AssetId related, ErrorCode error,
                  uint32 setting = 0, bool reported = false) noexcept {
        Keep(result_.diagnostics.TryPushBack(
            CookDiagnostic{code, false, asset, related, setting, error, reported}));
    }

    // 이 실행이 따라가는 파생 에셋 선언이다.
    CookDerivedEdges DeclaredEdges() const noexcept {
        return CookDerivedEdges(*request_.index, request_.processors, request_.profile);
    }

    // 대상 번호다(대상은 AssetId 순 — 없으면 algo::NotFound).
    usize TargetIndex(AssetId id) const noexcept {
        return algo::BinarySearch(request_.targets->targets.View(), id, TargetOrder{});
    }

    // 키가 있는 대상의 쿠킹 순서(Hard SCC 역위상 — 의존 먼저, SCC 안은 AssetId 순)다.
    Result<void> Order() noexcept {
        const Array<CookTarget>& targets = request_.targets->targets;
        const usize count = targets.Size();
        Array<uint32> first(allocator_);
        Array<uint32> edges(allocator_);
        const CookDerivedEdges declared = DeclaredEdges();
        if (auto sized = first.TryResize(count + 1); !sized) {
            return sized;
        }

        for (usize at = 0; at < count; ++at) {
            first[at] = static_cast<uint32>(edges.Size());
            auto entry = request_.index->FindById(targets[at].id);
            if (!entry) {
                // 대상은 이 색인의 고유 항목이다(ComputeCookTargets) — 다른 색인의 결과를 넘겼다.
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            auto added = ForEachHardCookEdge(
                declared, *entry.Value(), [&](AssetId dependency) noexcept -> Result<void> {
                    const usize target = TargetIndex(dependency);
                    return target == algo::NotFound
                               ? Result<void>::Success()
                               : edges.TryPushBack(static_cast<uint32>(target));
                });
            if (!added) {
                return added;
            }

            for (const AssetId asset : targets[at].added) {
                const usize target = TargetIndex(asset);
                if (target == algo::NotFound) {
                    continue;
                }

                if (auto pushed = edges.TryPushBack(static_cast<uint32>(target)); !pushed) {
                    return pushed;
                }
            }
        }

        first[count] = static_cast<uint32>(edges.Size());
        if (auto reserved = order_.TryReserve(count); !reserved) {
            return reserved;
        }

        return algo::ForEachStrongComponent(
            allocator_, static_cast<uint32>(count), first.View(), edges.View(),
            [&](Span<const uint32> members, bool) noexcept -> Result<void> {
                const usize begin = order_.Size();
                for (uint32 member : members) {
                    if (request_.keys->keys[member].hasKey &&
                        (request_.reuse.IsEmpty() || request_.reuse[member] == 0)) {
                        (void)order_.TryPushBack(member);
                    }
                }

                algo::Sort(Span<uint32>(order_.Data() + begin, order_.Size() - begin),
                           [](uint32 left, uint32 right) noexcept { return left < right; });
                return Result<void>::Success();
            });
    }

    Result<void> CookOne(uint32 at) noexcept {
        const CookTarget& target = request_.targets->targets[at];
        const CookKey& key = request_.keys->keys[at];
        EditorPackageSet& packages = *request_.packages;
        // Order가 이미 찾은 항목이다.
        const AssetIndexEntry& entry = *request_.index->FindById(target.id).Value();
        if (entry.readOnly) {
            // 더 새 타입·커스텀 버전·섹션의 패키지다 — 지금 스키마로 쓰면 모르는 데이터를 잃는다.
            Diagnose(AssetDiagnosticCode::UnsupportedVersion, target.id, {}, ErrorCode::None);
            return Result<void>::Success();
        }

        // 앞의 대상이 참조만 하려고 연 파생 패키지는 비어 있으므로 여기서 채운다.
        if (const EditorPackageInfo* before = packages.Find(target.id);
            before == nullptr || before->unfilled) {
            ++result_.opens;
            AssetDiagnostic failure;
            auto opened = packages.Open(target.id, nullptr, &failure);
            if (!opened) {
                if (opened.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(opened.Error());
                }

                // 파생 에셋은 실패한 의존을 asset에, 자신을 related에 적는다(24.6절). 진단에는 그
                // 의존을 가리킨다.
                const AssetId related =
                    failure.related == target.id ? failure.asset : failure.related;
                Diagnose(failure.code, target.id, related, opened.Error());
                return Result<void>::Success();
            }
        }

        const EditorPackageInfo& info = *packages.Find(target.id);
        if (const PackageUnresolvedImport* lost = packages.FirstUnresolved(info); lost != nullptr) {
            // null로 이은 import가 있다 — 그대로 쓰면 참조가 빠진 쿠킹 패키지가 된다.
            Diagnose(AssetDiagnosticCode::MissingDependency, target.id, lost->target, lost->error);
            return Release();
        }

        auto processor = request_.processors->Find(entry.type);
        if (!processor) {
            return Result<void>::Failure(processor.Error());
        }

        MemoryPackageSink sink(allocator_);
        MemoryPackageSink sidecar(allocator_);
        MemoryPackageSink optionalSidecar(allocator_);
        AssetDiagnostic failure;
        warnings_.Clear();
        CookContext context;
        context.allocator = &allocator_;
        context.registry = &packages.Registry();
        context.access = packages.Access();
        context.package = info.package;
        context.entry = &entry;
        context.index = request_.index;
        context.excluded = request_.targets->excluded.View();
        context.cookKey = key.cookKey;
        context.profile = request_.profile;
        context.profileSettings = request_.profileSettings;
        context.cookerVersion = request_.cookerVersion;
        context.bulkSource = info.store;
        context.nuggets = request_.nuggets;
        context.verifyNuggets = request_.verifyNuggets;
        context.scheduler = request_.scheduler;
        context.scratch = request_.scratch;
        context.sink = &sink;
        context.sidecar = &sidecar;
        context.optionalSidecar = &optionalSidecar;
        context.failure = &failure;
        context.warnings = &warnings_;
        EditorDependencyOpener dependencies(packages, result_.opens);
        context.dependencies = &dependencies;
        derived_.Clear();
        // 풀리지 않은 선언은 대상 계산이 이미 진단했다.
        auto collected = DeclaredEdges().ForEach(
            target.id, [&](AssetId derived) noexcept { return derived_.TryPushBack(derived); });
        if (!collected) {
            return collected;
        }

        context.derivedAssets = derived_.View();
        context.processors = request_.processors;
        // World 객체를 가리키는 Soft 참조 거부(LevelPackage 4.3절 — 색인과 hook 테이블이 있을 때).
        context.hooks = packages.Hooks();
        Optional<WorldObjectSoftReferenceCheck> softCheck;
        if (request_.index != nullptr && packages.Hooks() != nullptr) {
            softCheck.Emplace(*request_.index, *packages.Hooks());
            context.softReferenceCheck = &softCheck.Value();
        }

        Array<PackageDependencyEntry> resident(allocator_);
        if (auto listed = ListScriptClassAssets(entry, resident); !listed) {
            return listed;
        }

        context.residentDependencies = resident.View();
        bodyTypes_.Clear();
        if (!request_.processors->UnavailableTypes().IsEmpty()) {
            context.bodyTypes = &bodyTypes_;
        }

        auto cooked = processor.Value()->Cook(context);
        if (!cooked && cooked.Error() == ErrorCode::OutOfMemory) {
            return cooked;
        }

        // 처리기 경고는 실패해도 옮긴다(실패 전 경고도 원인 파악에 쓴다). 대상 id로 고정한다.
        for (CookDiagnostic warning : warnings_) {
            warning.warning = true;
            warning.asset = target.id;
            Keep(result_.diagnostics.TryPushBack(warning));
        }

        // 처리기 실패의 detail은 쿠킹 진단 setting으로 옮긴다(MaterialSystem 16절 MAS11 — 예:
        // MaterialTranslationFailed의 첫 오류 코드).
        if (!cooked) {
            // u32를 넘는 detail은 u32 최대로 포화한다(잘라 다른 값이 되지 않게).
            constexpr uint64 SettingMax = NumericLimits<uint32>::Max();
            Diagnose(failure.code, target.id, failure.related, cooked.Error(),
                     static_cast<uint32>(failure.detail > SettingMax ? SettingMax : failure.detail),
                     failure.reported);
            return Release();
        }

        const bool hasContentHash = !(context.contentHash == ContentHash{});
        if (hasContentHash != processor.Value()->HasContentHash()) {
            Log::Error(LogCookRun,
                       "The cook processor of {Path} ({Id}) {Problem} a content hash; the server "
                       "and its clients could not compare this asset",
                       entry.path.View(), target.id,
                       hasContentHash ? "is not expected to give" : "did not give");
            Diagnose(AssetDiagnosticCode::InvalidContentHash, target.id, {},
                     ErrorCode::InvalidArgument, 0, true);
            return Release();
        }

        // 쓴 byte를 쿠킹 패키지로 다시 읽어 검증하고 의존·bulk 크기를 얻는다.
        PackageReadOptions read;
        read.expectedKind = PackageKind::Cooked;
        auto contents = ReadPackage(allocator_, sink.Bytes(), read, nullptr);
        if (!contents) {
            if (contents.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(contents.Error());
            }

            Diagnose(AssetDiagnosticCode::CorruptPackage, target.id, {}, contents.Error());
            return Release();
        }

        auto playable = CheckTypesInGame(entry, contents.Value());
        if (!playable) {
            return Result<void>::Failure(playable.Error());
        }

        if (!playable.Value()) {
            return Release();
        }

        // 매니페스트 의존은 쿠킹 패키지 Dependencies 그대로다(로더가 같은지 대조한다 — AS 11.6절
        // 3). NeverCook·색인에 없는 Soft 대상은 매니페스트 항목이 없어 로드 요청이 NotFound다.
        checkEntry_.dependencies.Clear();
        if (auto reserved =
                checkEntry_.dependencies.TryReserve(contents.Value().dependencies.Size());
            !reserved) {
            return reserved;
        }

        for (const PackageDependencyEntry& dependency : contents.Value().dependencies) {
            (void)checkEntry_.dependencies.TryPushBack(
                CookedManifestDependency{dependency.asset, dependency.kind});
        }

        // 선언한 파생 에셋은 모두 쿠킹 패키지가 참조해야 한다. 빠지면 매니페스트에는 있지만 이
        // 에셋의 어느 부분과도 함께 로드되지 않는다(24.5절). 레벨의 셀은 자기 것을 Soft로 적는다.
        for (AssetId derived : derived_) {
            if (HasLoadDependency(contents.Value().dependencies.View(), derived)) {
                continue;
            }

            Log::Error(LogCookRun,
                       "The cook processor of {Path} ({Id}) did not reference the declared derived "
                       "asset {Derived}",
                       entry.path.View(), target.id, derived);
            Diagnose(AssetDiagnosticCode::MissingDependency, target.id, derived,
                     ErrorCode::InvalidArgument, 0, true);
            return Release();
        }

        uint64 bulkRawBytes = 0;
        for (const PackageBulkEntry& bulk : contents.Value().bulkEntries) {
            // 패키지 밖 entry는 상주 raw 합에 들지 않는다(AssetSystem 20.1 4·21.1 5).
            if (!IsBulkOutsidePackage(bulk.flags)) {
                bulkRawBytes += bulk.rawBytes;
            }
        }

        // 만든 항목을 로더 대조로 확인한다(처리기가 다른 프로파일 값·대표 타입을 썼으면 게시 뒤
        // 로드가 거부할 것을 지금 잡는다).
        const ContentHash hash = ContentHasher::Hash(sink.Bytes());
        checkEntry_.asset = target.id;
        checkEntry_.type = entry.type;
        checkEntry_.packageHash = hash;
        checkEntry_.packageBytes = sink.Bytes().Size();
        checkEntry_.bulkRawBytes = bulkRawBytes;
        // sidecar 칸은 처리기가 쓴 sidecar byte에서 잰다(AssetSystem 20.5 3).
        const Span<const uint8> sidecarBytes = sidecar.Bytes();
        checkEntry_.sidecarBytes = sidecarBytes.Size();
        checkEntry_.sidecarHash =
            sidecarBytes.IsEmpty() ? ContentHash{} : ContentHasher::Hash(sidecarBytes);
        const Span<const uint8> optionalBytes = optionalSidecar.Bytes();
        checkEntry_.optionalSidecarBytes = optionalBytes.Size();
        checkEntry_.optionalSidecarHash =
            optionalBytes.IsEmpty() ? ContentHash{} : ContentHasher::Hash(optionalBytes);
        AssetDiagnostic mismatch;
        if (auto checked =
                CheckCookedPackage(check_, checkEntry_, sink.Bytes(), contents.Value(), &mismatch);
            !checked) {
            Diagnose(AssetDiagnosticCode::CorruptPackage, target.id, mismatch.related,
                     checked.Error());
            return Release();
        }

        CookedPackage package;
        package.asset = target.id;
        package.type = entry.type;
        package.pathHint = entry.path.View();
        package.flags =
            target.primary ? static_cast<uint32>(CookedManifestFlags::PrimaryAsset) : 0u;
        package.bundles = target.bundles.View();
        package.dependencies = checkEntry_.dependencies.View();
        package.bytes = sink.Bytes();
        package.hash = hash;
        package.bulkRawBytes = bulkRawBytes;
        package.sidecar = sidecarBytes;
        package.sidecarHash = checkEntry_.sidecarHash;
        package.optionalSidecar = optionalBytes;
        package.optionalSidecarHash = checkEntry_.optionalSidecarHash;
        package.cookKey = key.cookKey;
        package.contentHash = context.contentHash;
        if (auto put = request_.output->Put(package); !put) {
            return put;
        }

        ++result_.cooked;
        return Release();
    }

    // 쿠킹한 패키지와 본문에 대상의 게임이 모르는 타입이 있으면 타입마다 진단하고 거짓이다
    // (BuildTargets 3.15절 BD66 — 게임은 그 객체를 말없이 뺀다). 오류: 할당 실패.
    Result<bool> CheckTypesInGame(const AssetIndexEntry& entry,
                                  const PackageContents& contents) noexcept {
        const Span<const CookUnavailableType> unavailable = request_.processors->UnavailableTypes();
        if (unavailable.IsEmpty()) {
            return Result<bool>::Success(true);
        }

        for (const PackageTypeVersion& type : contents.summary.types) {
            if (auto pushed = bodyTypes_.TryPushBack(type.type); !pushed) {
                return Result<bool>::Failure(pushed.Error());
            }
        }

        algo::Sort(bodyTypes_.View(), &GuidLess);
        bool available = true;
        for (usize at = 0; at < bodyTypes_.Size(); ++at) {
            const TypeId type = bodyTypes_[at];
            const CookUnavailableType* row = at != 0 && bodyTypes_[at - 1] == type
                                                 ? nullptr
                                                 : FindCookUnavailableType(unavailable, type);
            if (row == nullptr) {
                continue;
            }

            available = false;
            if (row->isPluginEnabled) {
                Log::Error(LogCookRun,
                           "Asset {Asset} contains {Type} from module {Module} of the {Plugin} "
                           "plugin, which is not part of the {Platform} game; move the type to a "
                           "runtime module or remove those objects",
                           entry.path.View(), row->typeName.View(), row->module.View(),
                           row->plugin.View(), request_.profile->id.View());
            } else {
                Log::Error(LogCookRun,
                           "Asset {Asset} contains {Type} from the {Plugin} plugin, which is not "
                           "part of the {Platform} game; enable the plugin for the game or remove "
                           "those objects",
                           entry.path.View(), row->typeName.View(), row->plugin.View(),
                           request_.profile->id.View());
            }

            Diagnose(AssetDiagnosticCode::TypeNotInGame, entry.id, AssetId{type}, ErrorCode::None);
        }

        return Result<bool>::Success(available);
    }

    // entry가 고른 Sparks 클래스가 함수에서 쓰는 에셋을 Hard 의존으로 out에 담는다(AssetId 순·중복
    // 없음 — CookContext::residentDependencies). 색인에서 찾을 수 없는 것은 대상 계산이 이미
    // 거부했다. 그래도 있으면 오류 MissingDependency다.
    Result<void> ListScriptClassAssets(const AssetIndexEntry& entry,
                                       Array<PackageDependencyEntry>& out) noexcept {
        Array<AssetId> assets(allocator_);
        if (auto listed = request_.processors->AppendScriptClassAssets(entry, assets); !listed) {
            return listed;
        }

        algo::Sort(assets.View(),
                   [](AssetId left, AssetId right) noexcept { return AssetIdLess(left, right); });
        for (usize at = 0; at < assets.Size(); ++at) {
            const AssetId asset = assets[at];
            if (asset.IsNull() || asset == entry.id || (at != 0 && assets[at - 1] == asset)) {
                continue;
            }

            if (request_.index == nullptr) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            auto found = request_.index->FindById(asset);
            if (!found) {
                Diagnose(AssetDiagnosticCode::MissingDependency, entry.id, asset, found.Error());
                continue;
            }

            PackageDependencyEntry dependency;
            dependency.asset = asset;
            dependency.kind = PackageDependencyKind::Hard;
            dependency.expectedType = found.Value()->type;
            if (auto pushed = out.TryPushBack(dependency); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // dependencies가 asset을 Hard나 Soft로 참조하는지다.
    static bool HasLoadDependency(Span<const PackageDependencyEntry> dependencies,
                                  AssetId asset) noexcept {
        for (const PackageDependencyEntry& dependency : dependencies) {
            const bool loads = dependency.kind == PackageDependencyKind::Hard ||
                               dependency.kind == PackageDependencyKind::Soft;
            if (loads && dependency.asset == asset) {
                return true;
            }
        }

        return false;
    }

    // 이번 쿠킹이 연 패키지 수가 상한을 넘으면 시작 때 열린 것만 남기고 닫는다.
    Result<void> Release() noexcept {
        EditorPackageSet& packages = *request_.packages;
        if (packages.Count() - before_.Size() <= request_.maxOpenPackages) {
            return Result<void>::Success();
        }

        ++result_.releases;
        return packages.CloseOpened(before_.View());
    }

    Allocator& allocator_;
    const CookRunRequest& request_;
    CookRunResult& result_;
    // 시작 때 열린 패키지 id(id 순)·쿠킹 순서(대상 번호)다.
    Array<AssetId> before_;
    Array<uint32> order_;
    // 로더 대조용 매니페스트 헤더와 항목 scratch다(항목 의존이 출력의 의존 목록이다).
    CookedManifest check_;
    CookedManifestEntry checkEntry_;
    // 처리기 하나의 경고 scratch다(CookContext::warnings).
    Array<CookDiagnostic> warnings_;
    // 처리 중인 대상이 선언한 파생 에셋이다(CookContext::derivedAssets).
    Array<AssetId> derived_;
    // 처리 중인 대상의 쿠킹 결과에 든 타입이다(CookContext::bodyTypes).
    Array<TypeId> bodyTypes_;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace

Result<void> CookPackages(Allocator& allocator, const CookRunRequest& request,
                          CookRunResult& result) noexcept {
    result.diagnostics.Clear();
    result.cooked = 0;
    result.opens = 0;
    result.releases = 0;
    if (request.index == nullptr || request.packages == nullptr || request.processors == nullptr ||
        request.targets == nullptr || request.keys == nullptr || request.profile == nullptr ||
        request.output == nullptr || request.maxOpenPackages == 0 ||
        request.keys->keys.Size() != request.targets->targets.Size() ||
        (!request.reuse.IsEmpty() && request.reuse.Size() != request.targets->targets.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 패키지를 만드는 생성기는 색인을 푼 것과 같은 테이블이어야 한다. 끝나면 이번에 연 패키지가
    // 닫히므로 집합에 파생 에셋이 남지 않는다.
    const DerivedGeneratorScope generators(*request.packages,
                                           request.processors->DerivedGenerators());
    CookWalk walk(allocator, request, result);
    return walk.Run();
}

} // namespace rocks
