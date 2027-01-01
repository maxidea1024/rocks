#include "CookRunScene.h"

#include <AssetCooker/CookBulkSource.h>
#include <AssetCooker/CookRun.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/PackageRangeReader.h>
#include <AssetRuntime/PackageReader.h>
#include <AssetRuntime/PackageTags.h>
#include <Core/FileError.h>
#include <Core/Text/StringBuilder.h>
#include <TestSupport/NFailAllocator.h>
#include <ContentHashing/ContentHasher.h>

// 쿠킹 실행 시험이다(Docs/Design/AssetSystem 10.2절 결정 6·7, "A4c 구현 세부" — A4c2): 기본
// 처리기로 전체 쿠킹(의존 먼저 순서·Hard 순환·검증된 쿠킹 byte·SHA-256·cookKey·경로 힌트·bulk 크기·
// 의존 목록 — EditorOnly·색인에 없는 Soft·제외 Soft 빼기, EditorOnly 필드 부재(시나리오 11), 원본
// 없이 쿠킹(2)), 두 번 같은 byte(13), 열린 집합 관리(시작 때 열린 패키지 유지·열기 횟수·상한으로
// 한꺼번에 닫기 — 결과 같음), 에셋별 오류 계속(읽기 전용·열기 실패·미해결 import·처리기 실패·깨진
// 출력·로더 대조 실패), 요청 거부(인자·dirty·sink 오류·처리기 조회 오류 — 연 패키지는 닫힘), 할당
// 실패, sidecar 배치(AS 20.5 1–3 — 처리기가 고른 Sidecar bulk의 sidecar byte·칸·로더 대조, 출력이
// 없으면 패키지 안, 쿠킹 bulk 원본의 배치).
using namespace rocks;

namespace cook_run_tests_file {

using namespace rocks::editor_set_test;

namespace {

// Zstd 프로파일의 bulk 정렬이다.
constexpr uint32 ZstdAlignment = 8192;
// 열린 집합 상한 시험의 작은 상한이다.
constexpr usize TinyOpenLimit = 1;

// 대표 타입이 BaseGameAsset 계열이면 실패하는 처리기다(진단 InvalidSetting). reported면 원인을 이미
// 로그로 남겼다고 적는다(22.11절).
class FailingProcessor final : public CookProcessor {
public:
    explicit FailingProcessor(bool reported = false) noexcept : reported_(reported) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0xFA17, 1}, Guid{0xFA17, 2}};
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        context.failure->code = AssetDiagnosticCode::InvalidSetting;
        context.failure->reported = reported_;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

private:
    bool reported_;
};

// from 에셋에 Hard 의존 to를 더하는 처리기다(쿠킹은 기본과 같다).
class AddingProcessor final : public CookProcessor {
public:
    AddingProcessor(uint64 user, uint64 used) noexcept : from(user), to(used) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0xADD1, 1}, Guid{0xADD1, 2}};
    }

    Result<void> AppendCookDependencies(const AssetIndexEntry& entry,
                                        Array<AssetId>& out) const noexcept override {
        return entry.id == FixedId(from) ? out.TryPushBack(FixedId(to)) : Result<void>::Success();
    }

    uint64 from;
    uint64 to;
};

// 다른 프로파일 id로 쿠킹 패키지를 쓰는 처리기다(로더 대조가 잡아야 한다).
class WrongProfileProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0x0B0F, 1}, Guid{0x0B0F, 2}};
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        PackageWriteOptions options;
        options.kind = PackageKind::Cooked;
        options.profileId = "Other";
        options.profileSettings = context.profileSettings;
        options.cookerVersion = context.cookerVersion;
        options.bulkSource = context.bulkSource;
        auto written = WritePackage(*context.allocator, *context.registry, context.access,
                                    context.package, options, *context.sink, context.failure);
        return written ? Result<void>::Success() : Result<void>::Failure(written.Error());
    }
};

// 쿠킹 패키지가 아닌 byte를 쓰고 성공하는 처리기다(검증이 잡아야 한다).
class JunkProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0x7A4C, 1}, Guid{0x7A4C, 2}};
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        const uint8 junk[] = {'J', 'U', 'N', 'K'};
        return context.sink->Append(Span<const uint8>(junk, sizeof(junk)));
    }
};

// 경고 하나를 남기고(asset·warning은 일부러 틀리게 — 실행기가 고친다) 기본 쿠킹을 하거나 실패하는
// 처리기다(12.14절 10번).
class WarningProcessor final : public CookProcessor {
public:
    explicit WarningProcessor(bool fail) noexcept : fail_(fail) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0x3A27, 1}, Guid{0x3A27, 2}};
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        if (context.warnings != nullptr) {
            if (auto pushed = context.warnings->TryPushBack(CookDiagnostic{
                    AssetDiagnosticCode::SrgbIgnored, false, AssetId{}, {}, 0, ErrorCode::None});
                !pushed) {
                return pushed;
            }
        }

        if (fail_) {
            context.failure->code = AssetDiagnosticCode::InvalidSetting;
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        return CookProcessor::Cook(context);
    }

private:
    bool fail_;
};

// 모든 bulk의 배치를 placement(기본 Sidecar)로 바꾸는 bulk 원본이다(읽기는 next).
class AllSidecarSource final : public PackageBulkSource {
public:
    explicit AllSidecarSource(PackageBulkSource* next, PackageBulkPlacement placement =
                                                           PackageBulkPlacement::Sidecar) noexcept
        : next_(next), placement_(placement) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        return next_ != nullptr ? next_->ReadBulk(ref)
                                : Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    Result<PackageStoredBulk> ReadStoredBulk(const BulkDataRef& ref) noexcept override {
        return next_ != nullptr ? next_->ReadStoredBulk(ref)
                                : Result<PackageStoredBulk>::Failure(ErrorCode::NotFound);
    }

    PackageBulkPlacement Placement(const BulkDataRef&) const noexcept override {
        return placement_;
    }

private:
    PackageBulkSource* next_;
    PackageBulkPlacement placement_;
};

// 저장소에 남는 읽기를 거부하고 ReadTransientBulk만 next로 넘기는 bulk 원본이다(감싸는 원본이 큰
// 원본을 메모리에 쌓지 않는지 본다 — AS 7.1절 28 5항).
class TransientOnlySource final : public PackageBulkSource {
public:
    explicit TransientOnlySource(PackageBulkSource& next) noexcept : next_(next) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef&) noexcept override {
        return Result<Span<const uint8>>::Failure(ErrorCode::Unsupported);
    }

    Result<Span<const uint8>> ReadTransientBulk(const BulkDataRef& ref,
                                                Array<uint8>& scratch) noexcept override {
        ++reads;
        return next_.ReadTransientBulk(ref, scratch);
    }

    uint32 reads = 0;

private:
    PackageBulkSource& next_;
};

// 연쇄 원본으로 쓰는 처리기다. 저장 byte를 주지 않으므로 writer가 raw를 읽는다.
class TransientProcessor final : public CookProcessor {
public:
    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0x0B71, 1}, Guid{0x0B71, 2}};
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        if (context.bulkSource == nullptr) {
            return CookProcessor::Cook(context);
        }

        TransientOnlySource source(*context.bulkSource);
        CookChainedBulkSource chained(*context.allocator, &source);
        // sidecar 출력이 없으면 배치를 바꾸는 원본이 한 겹 더 감싼다.
        CookContext write = context;
        write.bulkSource = &chained;
        write.sidecar = nullptr;
        auto cooked = CookProcessor::Cook(write);
        reads_ += source.reads;
        return cooked;
    }

    uint32 Reads() const noexcept {
        return reads_;
    }

private:
    mutable uint32 reads_ = 0;
};

// 모든 bulk를 선택 sidecar에 두는 처리기다(AS 21.1 6 — 출력을 지우면 실행기 기본 쓰기가 Sidecar·
// 패키지로 돌린다).
class OptionalProcessor final : public CookProcessor {
public:
    OptionalProcessor(bool optionalOutput, bool sidecarOutput) noexcept
        : optional_(optionalOutput), sidecar_(sidecarOutput) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0x0B70, 1}, Guid{0x0B70, 2}};
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        AllSidecarSource source(context.bulkSource, PackageBulkPlacement::Optional);
        CookContext write = context;
        write.bulkSource = &source;
        write.optionalSidecar = optional_ ? context.optionalSidecar : nullptr;
        write.sidecar = sidecar_ ? context.sidecar : nullptr;
        return CookProcessor::Cook(write);
    }

private:
    bool optional_;
    bool sidecar_;
};

// 모든 bulk를 sidecar에 두는 처리기다(withOutput이 거짓이면 sidecar 출력을 지운다 — 서버 프로필
// 모양, 기본 쓰기가 패키지 안으로 돌린다).
class SidecarProcessor final : public CookProcessor {
public:
    explicit SidecarProcessor(bool withOutput) noexcept : withOutput_(withOutput) {
    }

    NuggetProcessorId Identity() const noexcept override {
        return NuggetProcessorId{Guid{0x51DE, 1}, Guid{0x51DE, 2}};
    }

    Result<void> Cook(CookContext& context) const noexcept override {
        AllSidecarSource source(context.bulkSource);
        CookContext write = context;
        write.bulkSource = &source;
        write.sidecar = withOutput_ ? context.sidecar : nullptr;
        return CookProcessor::Cook(write);
    }

private:
    bool withOutput_;
};

bool HasDependency(const CookRunRecord& record, uint64 id, PackageDependencyKind kind) noexcept {
    for (const CookedManifestDependency& dependency : record.dependencies) {
        if (dependency.asset == FixedId(id) && dependency.kind == kind) {
            return true;
        }
    }

    return false;
}

} // namespace

// 전체 쿠킹: 대상 여덟이 의존 먼저(Base·Derived → Hero → Villain, CycleA·CycleB 이웃, Hub는 그
// 대상들 뒤) 쿠킹되고 진단이 없다. 출력은 검증된 쿠킹 byte(프로파일 id·쿠커 버전)와 그 SHA-256·키의
// cookKey·논리 경로·대표 타입이다. Hero: 의존 = Base Hard뿐(EditorOnly → Derived와 색인에 없는
// Soft는 빠진다), 쿠킹 import에 Derived 없음(EditorOnly 필드 부재 — 시나리오 11), bulk raw = 픽셀
// byte. 원본 파일 없이 에디터 패키지만으로 쿠킹한다(시나리오 2). 끝나면 연 패키지는 모두 닫힌다.
TEST(CookRun_CooksAllTargets) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookRunScene scene(env, false, nullptr, false);
    REQUIRE(scene.ready && scene.Prepare());
    REQUIRE(scene.targets.targets.Size() == 8);
    for (usize index = 0; index < 8; ++index) {
        CHECK(scene.targets.targets[index].id == FixedId(CookRunAllIds[index]));
    }

    REQUIRE(!scene.keys.HasErrors());
    CookRunOutput output(env.allocator);
    CookRunResult result(env.allocator);
    REQUIRE(result.diagnostics.TryPushBack(CookDiagnostic{}));
    REQUIRE(CookPackages(env.allocator, scene.Request(output), result));
    CHECK(result.diagnostics.IsEmpty() && !result.HasErrors());
    CHECK(result.cooked == 8 && output.records.Size() == 8 && result.releases == 0);
    CHECK(scene.set.Count() == 0);

    // 의존 먼저.
    CHECK(output.PositionOf(BaseId) < output.PositionOf(HeroId));
    CHECK(output.PositionOf(HeroId) < output.PositionOf(VillainId));
    const usize cycleA = output.PositionOf(CycleAId);
    const usize cycleB = output.PositionOf(CycleBId);
    CHECK((cycleA > cycleB ? cycleA - cycleB : cycleB - cycleA) == 1);
    const uint64 hubDeps[] = {BaseId, DerivedId, LeafId, CycleAId, VillainId};
    for (uint64 id : hubDeps) {
        CHECK(output.PositionOf(id) < output.PositionOf(HubId));
    }

    for (const CookRunRecord& record : output.records) {
        PackageReadOptions read;
        read.expectedKind = PackageKind::Cooked;
        auto contents = ReadPackage(env.allocator, record.bytes.View(), read);
        REQUIRE(contents);
        CHECK(contents.Value().summary.profileId.View() == "Windows");
        CHECK(contents.Value().summary.cookerVersion == CookerVersion);
        CHECK(record.hash == ContentHasher::Hash(record.bytes.View()));
        bool keyed = false;
        for (const CookKey& key : scene.keys.keys) {
            keyed = keyed || (key.asset == record.asset && key.cookKey == record.cookKey);
        }

        CHECK(keyed && record.flags == 0 && record.bundles == 0);
        // 매니페스트 의존 = 쿠킹 패키지 Dependencies 그대로(로더 대조 — AS 11.6절 3).
        REQUIRE(record.dependencies.Size() == contents.Value().dependencies.Size());
        for (usize index = 0; index < record.dependencies.Size(); ++index) {
            CHECK(record.dependencies[index].asset == contents.Value().dependencies[index].asset &&
                  record.dependencies[index].kind == contents.Value().dependencies[index].kind);
        }
    }

    const CookRunRecord* hero = output.Of(HeroId);
    REQUIRE(hero != nullptr);
    CHECK(hero->path.View() == "/Game/Characters/Hero" && hero->type == TestAssetType());
    // Hard → Base와 색인에 없는 Soft → SoftOnly(로드가 NotFound)다. EditorOnly → Derived는 없다.
    REQUIRE(hero->dependencies.Size() == 2);
    CHECK(HasDependency(*hero, BaseId, PackageDependencyKind::Hard) &&
          HasDependency(*hero, SoftOnlyId, PackageDependencyKind::Soft));
    CHECK(hero->bulkRawBytes == PixelBytes);
    PackageReadOptions read;
    read.expectedKind = PackageKind::Cooked;
    auto heroContents = ReadPackage(env.allocator, hero->bytes.View(), read);
    REQUIRE(heroContents);
    for (const PackageImportEntry& import : heroContents.Value().imports) {
        CHECK(!(import.asset == FixedId(DerivedId)));
    }

    const CookRunRecord* villain = output.Of(VillainId);
    REQUIRE(villain != nullptr);
    CHECK(HasDependency(*villain, HeroId, PackageDependencyKind::Hard));

    // 키가 없는 대상(Leaf)은 건너뛴다 — 진단은 키 단계 몫이라 실행 진단은 없다.
    CookKeySet partial(env.allocator);
    for (const CookKey& key : scene.keys.keys) {
        CookKey copy = key;
        copy.hasKey = !(key.asset == FixedId(LeafId));
        REQUIRE(partial.keys.TryPushBack(copy));
    }

    CookRunOutput skipped(env.allocator);
    CookRunRequest request = scene.Request(skipped);
    request.keys = &partial;
    REQUIRE(CookPackages(env.allocator, request, result));
    CHECK(result.cooked == 7 && skipped.Of(LeafId) == nullptr && result.diagnostics.IsEmpty());

    // 재사용 표지가 선 대상(Hero)은 열지 않고 건너뛴다(PlanCookReuse — A4d).
    Array<uint8> reuse(env.allocator);
    REQUIRE(reuse.TryResize(scene.targets.targets.Size()));
    for (usize index = 0; index < reuse.Size(); ++index) {
        reuse[index] = scene.targets.targets[index].id == FixedId(HeroId) ? 1 : 0;
    }

    CookRunOutput reused(env.allocator);
    request = scene.Request(reused);
    request.reuse = reuse.View();
    REQUIRE(CookPackages(env.allocator, request, result));
    CHECK(result.cooked == 7 && reused.Of(HeroId) == nullptr && reused.Of(VillainId) != nullptr);
}

// 매니페스트 재료: 의존은 쿠킹 패키지 Dependencies 그대로라 Soft 의존은 색인에 있어도(SoftA → Leaf)
// NeverCook으로 제외됐어도(SoftB → X) 색인에 없어도(Hero → SoftOnly) 남는다. PrimaryAsset 규칙에
// 맞으면 flags PrimaryAsset과 bundle이 실린다. Zstd 프로파일(정렬 8192)은 기본 처리기가 bulk를
// Zstd로, 그 정렬로 쓴다.
TEST(CookRun_ManifestInputsAndProfile) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookRunScene scene(env, false, nullptr, true);
    REQUIRE(scene.ready);
    String never(env.allocator);
    REQUIRE(never.TryAssign("/Game/Never/") && scene.settings.neverCook.TryPushBack(Move(never)));
    scene.settings.cookSoftReferences = true;
    PrimaryAssetRule rule(env.allocator);
    String directory(env.allocator);
    REQUIRE(rule.type.TryAssign("TestAsset") && directory.TryAssign("/Game/Soft/") &&
            rule.directories.TryPushBack(Move(directory)) &&
            scene.settings.primaryAssets.TryPushBack(Move(rule)));
    scene.profile.bulkCodec = CookBulkCodec::Zstd;
    scene.profile.bulkAlignment = ZstdAlignment;
    REQUIRE(scene.Prepare());
    REQUIRE(scene.targets.excluded.Size() == 1 &&
            scene.targets.excluded[0] == FixedId(CookRunNeverXId));
    CookRunOutput output(env.allocator);
    CookRunResult result(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.Request(output), result));
    CHECK(result.diagnostics.IsEmpty());

    const CookRunRecord* softA = output.Of(CookRunSoftAId);
    const CookRunRecord* softB = output.Of(CookRunSoftBId);
    const CookRunRecord* hero = output.Of(HeroId);
    REQUIRE(softA != nullptr && softB != nullptr && hero != nullptr);
    CHECK(softA->dependencies.Size() == 1 &&
          HasDependency(*softA, LeafId, PackageDependencyKind::Soft));
    CHECK(softA->flags == static_cast<uint32>(CookedManifestFlags::PrimaryAsset) &&
          softA->bundles == 1);
    // NeverCook으로 제외된 Soft 대상도 의존 목록에 남는다(쿠킹 패키지와 같아야 한다).
    CHECK(softB->dependencies.Size() == 1 &&
          HasDependency(*softB, CookRunNeverXId, PackageDependencyKind::Soft) &&
          softB->flags == static_cast<uint32>(CookedManifestFlags::PrimaryAsset));
    CHECK(HasDependency(*hero, SoftOnlyId, PackageDependencyKind::Soft));
    CHECK(output.Of(CookRunNeverXId) == nullptr);

    PackageReadOptions read;
    read.expectedKind = PackageKind::Cooked;
    auto contents = ReadPackage(env.allocator, hero->bytes.View(), read);
    REQUIRE(contents);
    CHECK(contents.Value().header.bulkAlignment == ZstdAlignment);
    REQUIRE(!contents.Value().bulkEntries.IsEmpty());
    CHECK(contents.Value().bulkEntries[0].codec == BulkCodec::Zstd);
    CHECK(hero->bulkRawBytes == PixelBytes);
}

// 결정성(시나리오 13): 두 번 쿠킹하면 모든 패키지가 같은 byte다. 열린 집합 상한을 1로 줄여 매번
// 한꺼번에 닫아도(다시 열어도) byte가 같다.
TEST(CookRun_DeterministicBytes) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookRunScene scene(env, false, nullptr, false);
    REQUIRE(scene.ready && scene.Prepare());
    CookRunOutput first(env.allocator);
    CookRunOutput second(env.allocator);
    CookRunOutput tiny(env.allocator);
    CookRunResult result(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.Request(first), result));
    REQUIRE(CookPackages(env.allocator, scene.Request(second), result));
    CookRunRequest small = scene.Request(tiny);
    small.maxOpenPackages = TinyOpenLimit;
    REQUIRE(CookPackages(env.allocator, small, result));
    CHECK(result.releases > 0);
    REQUIRE(first.records.Size() == 8 && second.records.Size() == 8 && tiny.records.Size() == 8);
    for (usize index = 0; index < first.records.Size(); ++index) {
        const CookRunRecord& a = first.records[index];
        const CookRunRecord* b = second.Of(a.asset.value.low);
        const CookRunRecord* c = tiny.Of(a.asset.value.low);
        REQUIRE(b != nullptr && c != nullptr);
        CHECK(CookRunSameBytes(a.bytes, b->bytes) && CookRunSameBytes(a.bytes, c->bytes));
    }
}

// 열린 집합: 시작 때 열린 패키지(Leaf)는 남고 이번 쿠킹이 연 것만 닫힌다. 상한이 넉넉하면 대상
// Open 호출은 아직 열리지 않은 대상만(의존으로 이미 열린 대상은 다시 열지 않는다), 패키지 파일
// 열기는 패키지 수를 넘지 않는다. 상한 1이면 한꺼번에 닫기가 일어나고 Open 호출이 는다.
TEST(CookRun_OpenSetManagement) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookRunScene scene(env, false, nullptr, false);
    REQUIRE(scene.ready && scene.Prepare());
    REQUIRE(scene.set.Open(FixedId(LeafId)));
    CookRunOutput output(env.allocator);
    CookRunResult result(env.allocator);
    const uint32 opensBefore = scene.project.files.opens;
    REQUIRE(CookPackages(env.allocator, scene.Request(output), result));
    CHECK(output.records.Size() == 8 && result.releases == 0);
    CHECK(scene.set.Count() == 1 && scene.set.At(0).id == FixedId(LeafId));
    // Leaf는 이미 열려 있었고 Base·Derived·Hero는 앞 대상이 열면서 함께 열린다.
    CHECK(result.opens < 8);
    CHECK(scene.project.files.opens - opensBefore <= 8);

    CookRunOutput tiny(env.allocator);
    CookRunRequest small = scene.Request(tiny);
    small.maxOpenPackages = TinyOpenLimit;
    CookRunResult tinyResult(env.allocator);
    REQUIRE(CookPackages(env.allocator, small, tinyResult));
    CHECK(tiny.records.Size() == 8 && tinyResult.releases > 0 && tinyResult.opens > result.opens);
    CHECK(scene.set.Count() == 1);
}

// 처리기가 더한 의존도 먼저 쿠킹한다(id 순으로는 뒤인 Hub를 Leaf보다 — Hub가 저장한 Leaf 의존과
// 순환이 되지 않게 Base가 Leaf를 쓴다: Base < Leaf).
TEST(CookRun_AddedDependenciesFirst) {
    AssetEnv env;
    REQUIRE(env.Ready());
    const AddingProcessor adding(BaseId, LeafId);
    CookRunScene plain(env, false, nullptr, false);
    REQUIRE(plain.ready && plain.Prepare());
    CookRunOutput plainOutput(env.allocator);
    CookRunResult plainResult(env.allocator);
    REQUIRE(CookPackages(env.allocator, plain.Request(plainOutput), plainResult));
    CHECK(plainOutput.PositionOf(BaseId) < plainOutput.PositionOf(LeafId));

    // Prepare의 대상 계산은 처리기를 보지 않으므로 여기서 다시 계산한다.
    AssetEnv addedEnv;
    REQUIRE(addedEnv.Ready());
    CookRunScene scene(addedEnv, false, &adding, false);
    REQUIRE(scene.ready);
    REQUIRE(scene.PrepareWithProcessors());
    CookRunOutput output(addedEnv.allocator);
    CookRunResult result(addedEnv.allocator);
    REQUIRE(CookPackages(addedEnv.allocator, scene.Request(output), result));
    CHECK(output.records.Size() == 8 && result.diagnostics.IsEmpty());
    CHECK(output.PositionOf(LeafId) < output.PositionOf(BaseId));
}

// 에셋별 오류는 진단으로 모으고 나머지를 쿠킹한다: 읽기 전용 패키지 UnsupportedVersion, 키 계산 뒤
// 사라진 파일(Leaf) MissingFile, 그것을 Hard로 쓰는 Hub는 의존을 빼고 열려 미해결 import
// MissingDependency(related = Leaf), 처리기 실패(Base 계열 — 그 진단 코드·오류), 깨진 출력(Junk —
// CorruptPackage).
TEST(CookRun_ErrorsContinue) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookRunScene scene(env, true, nullptr, false);
    REQUIRE(scene.ready);
    FailingProcessor failing;
    REQUIRE(scene.table.Register(IdOf<BaseGameAsset>(), failing));
    REQUIRE(scene.Prepare());
    REQUIRE(!scene.keys.HasErrors());
    scene.project.files.Remove("Leaf.rasset");
    CookRunOutput output(env.allocator);
    CookRunResult result(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.Request(output), result));
    CHECK(result.HasErrors());
    bool readOnly = false;
    bool missingFile = false;
    bool unresolved = false;
    usize processorFailures = 0;
    for (const CookDiagnostic& diagnostic : result.diagnostics) {
        readOnly = readOnly || (diagnostic.asset == FixedId(CookRunReadOnlyId) &&
                                diagnostic.code == AssetDiagnosticCode::UnsupportedVersion);
        missingFile = missingFile || (diagnostic.asset == FixedId(LeafId) &&
                                      diagnostic.code == AssetDiagnosticCode::MissingFile &&
                                      diagnostic.error == ErrorCode::NotFound);
        unresolved = unresolved || (diagnostic.asset == FixedId(HubId) &&
                                    diagnostic.code == AssetDiagnosticCode::MissingDependency &&
                                    diagnostic.related == FixedId(LeafId));
        processorFailures += diagnostic.code == AssetDiagnosticCode::InvalidSetting &&
                                     diagnostic.error == ErrorCode::InvalidArgument
                                 ? 1
                                 : 0;
    }

    CHECK(readOnly && missingFile && unresolved && processorFailures == 2);
    CHECK(result.diagnostics.Size() == 5);
    // Hero·Villain·CycleA·CycleB는 쿠킹된다(Base는 처리기가 실패해도 Hero의 Hard 의존으로 열린다).
    const uint64 cooked[] = {HeroId, VillainId, CycleAId, CycleBId};
    for (uint64 id : cooked) {
        CHECK(output.Of(id) != nullptr);
    }

    CHECK(output.records.Size() == 4 && result.cooked == 4 && scene.set.Count() == 0);

    // 깨진 출력: 모든 대상이 CorruptPackage(error = 읽기 오류)다.
    AssetEnv junkEnv;
    REQUIRE(junkEnv.Ready());
    JunkProcessor junk;
    CookRunScene junkScene(junkEnv, false, &junk, false);
    REQUIRE(junkScene.ready && junkScene.Prepare());
    CookRunOutput junkOutput(junkEnv.allocator);
    CookRunResult junkResult(junkEnv.allocator);
    REQUIRE(CookPackages(junkEnv.allocator, junkScene.Request(junkOutput), junkResult));
    CHECK(junkOutput.records.IsEmpty() && junkResult.diagnostics.Size() == 8);
    for (const CookDiagnostic& diagnostic : junkResult.diagnostics) {
        CHECK(diagnostic.code == AssetDiagnosticCode::CorruptPackage &&
              diagnostic.error != ErrorCode::None);
    }

    // 로더 대조 실패: 처리기가 다른 프로파일 id로 쓰면 모든 대상이 CorruptPackage다(게시 뒤 로드가
    // 거부할 것을 쿠킹 때 잡는다).
    AssetEnv wrongEnv;
    REQUIRE(wrongEnv.Ready());
    WrongProfileProcessor wrong;
    CookRunScene wrongScene(wrongEnv, false, &wrong, false);
    REQUIRE(wrongScene.ready && wrongScene.Prepare());
    CookRunOutput wrongOutput(wrongEnv.allocator);
    CookRunResult wrongResult(wrongEnv.allocator);
    REQUIRE(CookPackages(wrongEnv.allocator, wrongScene.Request(wrongOutput), wrongResult));
    CHECK(wrongOutput.records.IsEmpty() && wrongResult.diagnostics.Size() == 8);
    for (const CookDiagnostic& diagnostic : wrongResult.diagnostics) {
        CHECK(diagnostic.code == AssetDiagnosticCode::CorruptPackage &&
              diagnostic.error != ErrorCode::None);
    }
}

// 처리기가 원인을 이미 남겼다고 적은 실패만 진단의 reported가 참이다(22.11절 EPS23). 실행기의 자기
// 진단은 거짓이고, 진단의 순서와 내용은 표시와 상관없이 같다.
TEST(CookRun_CarriesReportedFailures) {
    AssetEnv plainEnv;
    AssetEnv reportedEnv;
    REQUIRE(plainEnv.Ready() && reportedEnv.Ready());
    CookRunScene plainScene(plainEnv, true, nullptr, false);
    CookRunScene reportedScene(reportedEnv, true, nullptr, false);
    REQUIRE(plainScene.ready && reportedScene.ready);
    FailingProcessor plain(false);
    FailingProcessor reported(true);
    REQUIRE(plainScene.table.Register(IdOf<BaseGameAsset>(), plain));
    REQUIRE(reportedScene.table.Register(IdOf<BaseGameAsset>(), reported));
    REQUIRE(plainScene.Prepare() && reportedScene.Prepare());
    plainScene.project.files.Remove("Leaf.rasset");
    reportedScene.project.files.Remove("Leaf.rasset");
    CookRunOutput plainOutput(plainEnv.allocator);
    CookRunOutput reportedOutput(reportedEnv.allocator);
    CookRunResult plainResult(plainEnv.allocator);
    CookRunResult reportedResult(reportedEnv.allocator);
    REQUIRE(CookPackages(plainEnv.allocator, plainScene.Request(plainOutput), plainResult));
    REQUIRE(
        CookPackages(reportedEnv.allocator, reportedScene.Request(reportedOutput), reportedResult));
    REQUIRE(plainResult.diagnostics.Size() == reportedResult.diagnostics.Size());
    usize marked = 0;
    for (usize at = 0; at < plainResult.diagnostics.Size(); ++at) {
        const CookDiagnostic& first = plainResult.diagnostics[at];
        const CookDiagnostic& second = reportedResult.diagnostics[at];
        CHECK(first.code == second.code && first.asset == second.asset &&
              first.related == second.related && first.error == second.error &&
              first.warning == second.warning);
        CHECK(!first.reported);
        CHECK(second.reported == (second.code == AssetDiagnosticCode::InvalidSetting));
        marked += second.reported ? 1 : 0;
    }

    CHECK(marked == 2);
}

// 처리기 경고(12.14절 10번): 경고는 대상 id·warning = true로 실행 진단에 옮겨지고 HasErrors가 세지
// 않는다(모두 쿠킹된다). 실패한 처리기의 앞선 경고도 옮겨지고 오류 진단이 따로 남는다.
TEST(CookRun_ProcessorWarnings) {
    AssetEnv env;
    REQUIRE(env.Ready());
    WarningProcessor warning(false);
    CookRunScene scene(env, false, &warning, false);
    REQUIRE(scene.ready && scene.Prepare());
    CookRunOutput output(env.allocator);
    CookRunResult result(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.Request(output), result));
    CHECK(!result.HasErrors() && result.cooked == 8 && output.records.Size() == 8);
    CHECK(result.diagnostics.Size() == 8);
    for (const CookDiagnostic& diagnostic : result.diagnostics) {
        bool cooked = false;
        for (const CookRunRecord& record : output.records) {
            cooked = cooked || record.asset == diagnostic.asset;
        }

        CHECK(diagnostic.warning && diagnostic.code == AssetDiagnosticCode::SrgbIgnored &&
              !diagnostic.asset.IsNull() && cooked);
    }

    AssetEnv failEnv;
    REQUIRE(failEnv.Ready());
    CookRunScene failScene(failEnv, false, nullptr, false);
    REQUIRE(failScene.ready);
    WarningProcessor failing(true);
    REQUIRE(failScene.table.Register(IdOf<BaseGameAsset>(), failing));
    REQUIRE(failScene.Prepare());
    CookRunOutput failOutput(failEnv.allocator);
    CookRunResult failResult(failEnv.allocator);
    REQUIRE(CookPackages(failEnv.allocator, failScene.Request(failOutput), failResult));
    CHECK(failResult.HasErrors());
    usize warnings = 0;
    usize errors = 0;
    for (const CookDiagnostic& diagnostic : failResult.diagnostics) {
        warnings += diagnostic.warning ? 1 : 0;
        errors +=
            !diagnostic.warning && diagnostic.code == AssetDiagnosticCode::InvalidSetting ? 1 : 0;
    }

    // BaseGameAsset 계열 둘이 각각 경고 하나·오류 하나다(CookRun_ErrorsContinue와 같은 대상).
    CHECK(warnings == 2 && errors == 2);
}

// 요청 거부: 인자 null·상한 0·키 수·재사용 표지 수 다름·다른 색인의 대상 InvalidArgument(결과
// 비움), 시작 때 dirty 패키지 Busy, 출력 sink 오류·처리기 조회 오류는 그대로이고 이번 쿠킹이 연
// 패키지는 닫힌다.
TEST(CookRun_Rejects) {
    AssetEnv env;
    REQUIRE(env.Ready());
    CookRunScene scene(env, false, nullptr, false);
    REQUIRE(scene.ready && scene.Prepare());
    CookRunOutput output(env.allocator);
    CookRunResult result(env.allocator);
    REQUIRE(result.diagnostics.TryPushBack(CookDiagnostic{}));
    result.cooked = 9;
    CookRunRequest request = scene.Request(output);
    request.index = nullptr;
    CHECK(CookPackages(env.allocator, request, result).Error() == ErrorCode::InvalidArgument);
    CHECK(result.diagnostics.IsEmpty() && result.cooked == 0);
    const auto rejects = [&](void (*mutate)(CookRunRequest&)) noexcept {
        CookRunRequest changed = scene.Request(output);
        mutate(changed);
        return CookPackages(env.allocator, changed, result).Error() == ErrorCode::InvalidArgument;
    };
    CHECK(rejects([](CookRunRequest& r) noexcept { r.packages = nullptr; }));
    CHECK(rejects([](CookRunRequest& r) noexcept { r.processors = nullptr; }));
    CHECK(rejects([](CookRunRequest& r) noexcept { r.targets = nullptr; }));
    CHECK(rejects([](CookRunRequest& r) noexcept { r.keys = nullptr; }));
    CHECK(rejects([](CookRunRequest& r) noexcept { r.profile = nullptr; }));
    CHECK(rejects([](CookRunRequest& r) noexcept { r.output = nullptr; }));
    CHECK(rejects([](CookRunRequest& r) noexcept { r.maxOpenPackages = 0; }));
    CookKeySet fewer(env.allocator);
    request = scene.Request(output);
    request.keys = &fewer;
    CHECK(CookPackages(env.allocator, request, result).Error() == ErrorCode::InvalidArgument);
    const uint8 shortReuse[] = {0};
    request = scene.Request(output);
    request.reuse = shortReuse;
    CHECK(CookPackages(env.allocator, request, result).Error() == ErrorCode::InvalidArgument);
    CookTargetSet foreign(env.allocator);
    REQUIRE(foreign.targets.TryEmplaceBack(env.allocator));
    foreign.targets[0].id = FixedId(NowhereId);
    CookKeySet foreignKeys(env.allocator);
    REQUIRE(foreignKeys.keys.TryPushBack(CookKey{}));
    request = scene.Request(output);
    request.targets = &foreign;
    request.keys = &foreignKeys;
    CHECK(CookPackages(env.allocator, request, result).Error() == ErrorCode::InvalidArgument);

    // dirty 패키지.
    REQUIRE(scene.set.Open(FixedId(LeafId)));
    REQUIRE(scene.set.MarkDirty(FixedId(LeafId)));
    CHECK(CookPackages(env.allocator, scene.Request(output), result).Error() == ErrorCode::Busy);
    REQUIRE(scene.set.Close(FixedId(LeafId)));

    // 출력 sink 오류: 그 오류로 멈추고 연 패키지는 닫힌다.
    output.failAt = 3;
    CHECK(CookPackages(env.allocator, scene.Request(output), result).Error() == ErrorCode::Busy);
    CHECK(output.records.Size() == 2 && scene.set.Count() == 0);

    // 처리기 조회 오류(종료한 TypeRegistry의 표).
    TypeRegistry closed(env.allocator);
    REQUIRE(closed.Shutdown());
    CookProcessorTable closedTable(env.allocator, closed, scene.defaultProcessor);
    CookRunOutput fresh(env.allocator);
    request = scene.Request(fresh);
    request.processors = &closedTable;
    CHECK(CookPackages(env.allocator, request, result).Error() == ErrorCode::ShuttingDown);
    CHECK(scene.set.Count() == 0);
}

// sidecar 배치(AS 20.5 2·3): 처리기가 Sidecar를 고르면 실행기가 sidecar byte를 받아 출력에 싣고
// (크기·SHA-256), bulkRawBytes는 패키지 안만 센다(Hero 0). 쿠킹 패키지의 Sidecar 섹션이 출력의
// sidecar와 같고 로더 대조(CheckCookedPackage)를 지난다. 출력이 없으면(서버 프로필 모양) 같은
// 처리기가 패키지 안에 둔다(sidecar 없음, bulkRawBytes = 픽셀). 두 번 쿠킹하면 sidecar byte가 같다.
TEST(CookRun_SidecarPlacement) {
    AssetEnv env;
    REQUIRE(env.Ready());
    const SidecarProcessor streamed(true);
    CookRunScene scene(env, false, &streamed, false);
    REQUIRE(scene.ready && scene.Prepare());
    CookRunOutput output(env.allocator);
    CookRunResult result(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.Request(output), result));
    CHECK(result.diagnostics.IsEmpty());
    const CookRunRecord* hero = output.Of(HeroId);
    REQUIRE(hero != nullptr);
    CHECK(hero->bulkRawBytes == 0 && !hero->sidecar.IsEmpty());
    CHECK(hero->sidecarHash == ContentHasher::Hash(hero->sidecar.View()));
    PackageReadOptions read;
    auto contents = ReadPackage(env.allocator, hero->bytes.View(), read);
    REQUIRE(contents);
    CHECK(contents.Value().sidecarPresent && !contents.Value().bulkSectionPresent);
    CHECK(contents.Value().sidecar.fileBytes == hero->sidecar.Size() &&
          contents.Value().sidecar.hash == hero->sidecarHash);
    for (const PackageBulkEntry& entry : contents.Value().bulkEntries) {
        CHECK(entry.flags == static_cast<uint32>(BulkEntryFlags::Sidecar));
    }

    MemoryPackageRangeReader sidecarReader(hero->sidecar.View());
    uint8 scratch[4096];
    CHECK(
        VerifySidecarFile(sidecarReader, contents.Value(), Span<uint8>(scratch, sizeof(scratch))));
    // bulk 없는 대상은 sidecar도 없다.
    const CookRunRecord* leaf = output.Of(LeafId);
    REQUIRE(leaf != nullptr);
    CHECK(leaf->sidecar.IsEmpty() && leaf->sidecarHash == ContentHash{});

    // 두 번째 쿠킹은 같은 byte다.
    CookRunScene again(env, false, &streamed, false);
    REQUIRE(again.ready && again.Prepare());
    CookRunOutput second(env.allocator);
    CookRunResult secondResult(env.allocator);
    REQUIRE(CookPackages(env.allocator, again.Request(second), secondResult));
    const CookRunRecord* heroAgain = second.Of(HeroId);
    REQUIRE(heroAgain != nullptr);
    CHECK(CookRunSameBytes(hero->bytes, heroAgain->bytes) &&
          CookRunSameBytes(hero->sidecar, heroAgain->sidecar));

    // 출력 없음: 패키지 안.
    const SidecarProcessor packaged(false);
    CookRunScene server(env, false, &packaged, false);
    REQUIRE(server.ready && server.Prepare());
    CookRunOutput serverOutput(env.allocator);
    CookRunResult serverResult(env.allocator);
    REQUIRE(CookPackages(env.allocator, server.Request(serverOutput), serverResult));
    CHECK(serverResult.diagnostics.IsEmpty());
    const CookRunRecord* serverHero = serverOutput.Of(HeroId);
    REQUIRE(serverHero != nullptr);
    CHECK(serverHero->sidecar.IsEmpty() && serverHero->bulkRawBytes == PixelBytes);
}

// 선택 sidecar 배치(AS 21.1 6): 처리기가 Optional을 고르면 실행기가 선택 sidecar byte를 받아 출력에
// 싣고(크기·SHA-256), bulkRawBytes는 패키지 안만 센다(Hero 0). 쿠킹 패키지의 OptionalSidecar 섹션이
// 출력과 같고 로더 대조를 지나며 파일 검증이 통과한다. 선택 출력이 없으면 Sidecar로, sidecar
// 출력도 없으면 패키지 안으로 돌린다.
TEST(CookRun_OptionalPlacement) {
    AssetEnv env;
    REQUIRE(env.Ready());
    const OptionalProcessor optional(true, true);
    CookRunScene scene(env, false, &optional, false);
    REQUIRE(scene.ready && scene.Prepare());
    CookRunOutput output(env.allocator);
    CookRunResult result(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.Request(output), result));
    CHECK(result.diagnostics.IsEmpty());
    const CookRunRecord* hero = output.Of(HeroId);
    REQUIRE(hero != nullptr);
    CHECK(hero->bulkRawBytes == 0 && hero->sidecar.IsEmpty() && !hero->optional.IsEmpty());
    CHECK(hero->optionalHash == ContentHasher::Hash(hero->optional.View()));
    PackageReadOptions read;
    auto contents = ReadPackage(env.allocator, hero->bytes.View(), read);
    REQUIRE(contents);
    CHECK(contents.Value().optionalSidecarPresent && !contents.Value().sidecarPresent);
    CHECK(contents.Value().optionalSidecar.fileBytes == hero->optional.Size() &&
          contents.Value().optionalSidecar.hash == hero->optionalHash);
    for (const PackageBulkEntry& entry : contents.Value().bulkEntries) {
        CHECK(entry.flags == static_cast<uint32>(BulkEntryFlags::Optional));
    }

    MemoryPackageRangeReader reader(hero->optional.View());
    uint8 scratch[4096];
    CHECK(VerifySidecarFile(reader, contents.Value(), Span<uint8>(scratch, sizeof(scratch)),
                            nullptr, SidecarKind::Optional));

    // 선택 출력 없음 → Sidecar, 둘 다 없음 → 패키지 안.
    for (int fallback = 0; fallback < 2; ++fallback) {
        const OptionalProcessor processor(false, fallback == 0);
        CookRunScene other(env, false, &processor, false);
        REQUIRE(other.ready && other.Prepare());
        CookRunOutput otherOutput(env.allocator);
        CookRunResult otherResult(env.allocator);
        REQUIRE(CookPackages(env.allocator, other.Request(otherOutput), otherResult));
        CHECK(otherResult.diagnostics.IsEmpty());
        const CookRunRecord* otherHero = otherOutput.Of(HeroId);
        REQUIRE(otherHero != nullptr);
        CHECK(otherHero->optional.IsEmpty());
        if (fallback == 0) {
            CHECK(!otherHero->sidecar.IsEmpty() && otherHero->bulkRawBytes == 0);
        } else {
            CHECK(otherHero->sidecar.IsEmpty() && otherHero->bulkRawBytes == PixelBytes);
        }
    }
}

// 쿠킹 bulk 원본의 배치(AS 20.5 1): 새 bulk는 Add가 받은 배치(기본 Package), 그 밖 ref는 next의
// 배치, next가 없으면 Package다.
TEST(CookRun_ChainedBulkPlacement) {
    AssetEnv env;
    REQUIRE(env.Ready());
    const uint8 bytes[] = {1, 2, 3};
    AllSidecarSource next(nullptr);
    CookChainedBulkSource chained(env.allocator, &next);
    auto packaged = chained.Add(Span<const uint8>(bytes, sizeof(bytes)));
    auto streamed =
        chained.Add(Span<const uint8>(bytes, sizeof(bytes)), PackageBulkPlacement::Sidecar);
    REQUIRE(packaged && streamed);
    CHECK(chained.Placement(packaged.Value()) == PackageBulkPlacement::Package);
    CHECK(chained.Placement(streamed.Value()) == PackageBulkPlacement::Sidecar);
    BulkDataRef other;
    other.bulkId = 5;
    CHECK(chained.Placement(other) == PackageBulkPlacement::Sidecar);
    CookChainedBulkSource alone(env.allocator, nullptr);
    CHECK(alone.Placement(other) == PackageBulkPlacement::Package);
    auto read = chained.ReadBulk(streamed.Value());
    REQUIRE(read);
    CHECK(read.Value().Size() == sizeof(bytes));
}

// 쿠킹의 감싸는 원본들(연쇄, 배치 바꾸기)은 쥐지 않는 읽기를 그대로 넘긴다.
TEST(CookRun_WrappedSourcesReadTransiently) {
    AssetEnv env;
    REQUIRE(env.Ready());
    const TransientProcessor processor;
    CookRunScene scene(env, false, &processor, false);
    REQUIRE(scene.ready && scene.Prepare());
    CookRunOutput output(env.allocator);
    CookRunResult result(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.Request(output), result));
    CHECK(result.diagnostics.IsEmpty() && processor.Reads() != 0);
    const CookRunRecord* hero = output.Of(HeroId);
    REQUIRE(hero != nullptr);
    CHECK(hero->bulkRawBytes == PixelBytes);
}

// 할당 실패: 실행 allocator(처리기의 쓰기·검증 읽기·순서·의존 목록)와 집합 allocator(열기)의 모든
// 지점에서 OutOfMemory이고 연 패키지는 닫힌다. 지점을 다 지나면 기준과 byte가 같다.
TEST(CookRun_AllocationFailures) {
    AssetEnv env;
    REQUIRE(env.Ready());
    // sidecar 처리기다(Hero의 sidecar sink 할당 지점도 지난다 — AS 20.5 3, bulk 없는 대상은 기본과
    // 같다).
    const SidecarProcessor streamed(true);
    CookRunScene scene(env, false, &streamed, false);
    REQUIRE(scene.ready && scene.Prepare());
    CookRunOutput baseline(env.allocator);
    CookRunResult result(env.allocator);
    REQUIRE(CookPackages(env.allocator, scene.Request(baseline), result));
    REQUIRE(baseline.records.Size() == 8);

    test::NFailAllocator failing(env.allocator);
    uint32 failures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        CookRunOutput output(env.allocator);
        CookRunResult run(failing);
        failing.FailOnAttempt(attempt);
        auto cooked = CookPackages(failing, scene.Request(output), run);
        const bool failed = failing.Attempts() >= attempt;
        failing.DisableFailure();
        CHECK(scene.set.Count() == 0);
        if (!failed) {
            REQUIRE(cooked);
            REQUIRE(output.records.Size() == baseline.records.Size());
            for (usize index = 0; index < output.records.Size(); ++index) {
                CHECK(CookRunSameBytes(output.records[index].bytes, baseline.records[index].bytes));
                CHECK(CookRunSameBytes(output.records[index].sidecar,
                                       baseline.records[index].sidecar));
            }

            break;
        }

        CHECK(cooked.Error() == ErrorCode::OutOfMemory);
        ++failures;
    }

    CHECK(failures >= 20);

    // 집합 allocator: 열기의 할당 실패는 OutOfMemory로 멈춘다(Registry가 삼키는 GC 참조 칸 표
    // 할당만 결과에 드러나지 않는다 — EditorPackageSetTestSupport GcReferenceTableTag). 어느 경우도
    // 연 패키지는 닫힌다.
    TaggedFailAllocator setFailing(env.allocator);
    EditorPackageSet failingSet(setFailing, Config(env, scene.project));
    REQUIRE(failingSet.Initialize());
    uint32 setFailures = 0;
    uint32 closeFailures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        CookRunOutput output(env.allocator);
        CookRunRequest request = scene.Request(output);
        request.packages = &failingSet;
        CookRunResult run(env.allocator);
        setFailing.FailOnAttempt(attempt);
        auto cooked = CookPackages(env.allocator, request, run);
        const bool failed = setFailing.Failed();
        const uint32 tag = setFailing.FailedTag();
        setFailing.DisableFailure();
        if (failingSet.Count() != 0) {
            // 닫기 자체의 할당 실패다 — OutOfMemory이고 다시 닫으면 닫힌다.
            CHECK(!cooked && cooked.Error() == ErrorCode::OutOfMemory);
            REQUIRE(failingSet.CloseOpened(Span<const AssetId>()));
            ++closeFailures;
        }
        if (!failed) {
            REQUIRE(cooked);
            CHECK(output.records.Size() == baseline.records.Size());
            break;
        }

        if (cooked) {
            CHECK(tag == GcReferenceTableTag);
        } else {
            CHECK(cooked.Error() == ErrorCode::OutOfMemory);
            ++setFailures;
        }
    }

    CHECK(setFailures >= 10 && closeFailures >= 1);

    // 진단이 있는 장면(읽기 전용·처리기 실패·사라진 파일·미해결 import)과 시작 때 열린 패키지
    // (CycleA·CycleB): 진단 push·시작 목록 예약을 포함한 모든 지점에서 OutOfMemory, 시작 때 열린
    // 패키지는 남는다.
    AssetEnv errorEnv;
    REQUIRE(errorEnv.Ready());
    FailingProcessor failingProcessor;
    CookRunScene errors(errorEnv, true, nullptr, false);
    REQUIRE(errors.ready);
    REQUIRE(errors.table.Register(IdOf<BaseGameAsset>(), failingProcessor));
    REQUIRE(errors.Prepare());
    errors.project.files.Remove("Leaf.rasset");
    REQUIRE(errors.set.Open(FixedId(CycleAId)));
    const usize openBefore = errors.set.Count();
    CookRunOutput errorBaseline(errorEnv.allocator);
    CookRunResult errorResult(errorEnv.allocator);
    REQUIRE(CookPackages(errorEnv.allocator, errors.Request(errorBaseline), errorResult));
    REQUIRE(errorResult.diagnostics.Size() == 5);
    test::NFailAllocator errorFailing(errorEnv.allocator);
    uint32 errorFailures = 0;
    for (uint64 attempt = 1;; ++attempt) {
        CookRunOutput output(errorEnv.allocator);
        CookRunResult run(errorFailing);
        errorFailing.FailOnAttempt(attempt);
        auto cooked = CookPackages(errorFailing, errors.Request(output), run);
        const bool failed = errorFailing.Attempts() >= attempt;
        errorFailing.DisableFailure();
        CHECK(errors.set.Count() == openBefore);
        if (!failed) {
            REQUIRE(cooked);
            CHECK(run.diagnostics.Size() == 5 &&
                  output.records.Size() == errorBaseline.records.Size());
            break;
        }

        CHECK(cooked.Error() == ErrorCode::OutOfMemory);
        ++errorFailures;
    }

    CHECK(errorFailures >= 10);
}

} // namespace cook_run_tests_file
