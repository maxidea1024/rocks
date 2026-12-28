#pragma once

#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetCooker/CookRun.h>
#include <AssetRuntime/PackageTags.h>
#include <Core/Text/StringBuilder.h>
#include <ContentHashing/ContentHasher.h>

// 쿠킹 실행 시험의 공용 장면이다(Docs/Design/AssetSystem 10.2절 결정 7 "A4c 구현 세부" — A4c2,
// 22.4.2절 5 AS5f2 취소): 메모리 프로젝트·색인·집합·처리기 표·대상·키와 메모리 출력 sink다. 쿠킹
// 실행 시험(CookRunTests.cpp)과 취소 시험(CookRunCancelTests.cpp)이 같이 쓴다.
namespace rocks::editor_set_test {

// 읽기 전용(모르는 커스텀 버전) 패키지의 id다.
inline constexpr uint64 CookRunReadOnlyId = 2810;
// Soft 장면: NeverCook X, SoftA(Soft → Leaf, bundle Ui = Leaf), SoftB(Soft → X)다.
inline constexpr uint64 CookRunNeverXId = 2812;
inline constexpr uint64 CookRunSoftAId = 2813;
inline constexpr uint64 CookRunSoftBId = 2814;
inline const uint64 CookRunAllIds[] = {BaseId, DerivedId, HeroId,   VillainId,
                                       LeafId, CycleAId,  CycleBId, HubId};

// 출력 하나의 사본이다.
struct CookRunRecord {
    explicit CookRunRecord(Allocator& allocator) noexcept
        : bytes(allocator), sidecar(allocator), optional(allocator), path(allocator),
          dependencies(allocator) {
    }

    AssetId asset{};
    TypeId type{};
    Array<uint8> bytes;
    ContentHash hash{};
    ContentHash cookKey{};
    ContentHash contentHash{};
    uint64 bulkRawBytes = 0;
    Array<uint8> sidecar;
    ContentHash sidecarHash{};
    Array<uint8> optional;
    ContentHash optionalHash{};
    uint32 flags = 0;
    String path;
    Array<CookedManifestDependency> dependencies;
    usize bundles = 0;
};

// 메모리 출력이다(failAt번째 Put이 실패 — 0은 끔).
class CookRunOutput final : public CookOutputSink {
public:
    explicit CookRunOutput(Allocator& allocator) noexcept : records(allocator) {
    }

    Result<void> Put(const CookedPackage& package) noexcept override {
        ++puts;
        if (puts == failAt) {
            return Result<void>::Failure(ErrorCode::Busy);
        }

        CookRunRecord record(records.GetAllocator());
        record.asset = package.asset;
        record.type = package.type;
        record.hash = package.hash;
        record.cookKey = package.cookKey;
        record.contentHash = package.contentHash;
        record.bulkRawBytes = package.bulkRawBytes;
        record.sidecarHash = package.sidecarHash;
        record.optionalHash = package.optionalSidecarHash;
        record.flags = package.flags;
        record.bundles = package.bundles.Size();
        if (!record.bytes.TryAppend(package.bytes) || !record.sidecar.TryAppend(package.sidecar) ||
            !record.optional.TryAppend(package.optionalSidecar) ||
            !record.path.TryAssign(package.pathHint) ||
            !record.dependencies.TryAppend(package.dependencies)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return records.TryPushBack(Move(record));
    }

    const CookRunRecord* Of(uint64 id) const noexcept {
        for (const CookRunRecord& record : records) {
            if (record.asset == FixedId(id)) {
                return &record;
            }
        }

        return nullptr;
    }

    usize PositionOf(uint64 id) const noexcept {
        for (usize index = 0; index < records.Size(); ++index) {
            if (records[index].asset == FixedId(id)) {
                return index;
            }
        }

        return records.Size();
    }

    Array<CookRunRecord> records;
    uint32 puts = 0;
    uint32 failAt = 0;
};

// 실행 장면이다: 메모리 프로젝트(Sources 여덟 + 선택 읽기 전용 패키지)·색인·집합·처리기 표·대상·키.
struct CookRunScene {
    // fallback이 있으면 기본 처리기 대신 표의 fallback으로 쓴다.
    CookRunScene(AssetEnv& sceneEnv, bool withReadOnly, const CookProcessor* fallback,
                 bool withSoft) noexcept
        : env(sceneEnv), sources(env.allocator), project(env.allocator),
          set(env.allocator, Config(env, project)), settings(env.allocator),
          engineContent(env.allocator),
          table(env.allocator, env.types, fallback != nullptr ? *fallback : defaultProcessor),
          targets(env.allocator), keys(env.allocator), profile(env.allocator) {
        ready = MakeSources(env, sources) && project.ready && project.files.Ready() &&
                project.files.AddFile("Base.rasset", sources.base.View()) &&
                project.files.AddFile("Derived.rasset", sources.derived.View()) &&
                project.files.AddDirectory("Characters") &&
                project.files.AddFile("Characters/Hero.rasset", sources.hero.View()) &&
                project.files.AddFile("Characters/Villain.rasset", sources.villain.View()) &&
                project.files.AddFile("Leaf.rasset", sources.leaf.View()) &&
                project.files.AddFile("CycleA.rasset", sources.cycleA.View()) &&
                project.files.AddFile("CycleB.rasset", sources.cycleB.View()) &&
                project.files.AddFile("Hub.rasset", sources.hub.View()) &&
                (!withReadOnly || AddReadOnly()) && (!withSoft || AddSoft()) && project.Rebuild() &&
                set.Initialize() && profile.id.TryAssign("Windows") && Push("/Game/");
    }

    bool AddReadOnly() noexcept {
        RootRef<Package> package;
        if (MakeAsset<TestAsset>(*env.source, CookRunReadOnlyId, package).IsNull()) {
            return false;
        }

        PackageWriteOptions options = EditorOptions();
        options.customVersions = UnknownCustomVersions;
        const Array<uint8> bytes = Write(env.allocator, *env.source, package.Handle(), options);
        return !bytes.IsEmpty() && project.files.AddFile("ReadOnly.rasset", bytes.View());
    }

    // soft 참조 하나와 태그를 가진 TestAsset 패키지를 file에 쓴다(softTarget 0이면 참조 없음).
    bool AddSoftAsset(StringView file, uint64 id, uint64 softTarget,
                      Span<const PackageTagInput> tags) noexcept {
        RootRef<Package> package;
        const ObjectHandle asset = MakeAsset<TestAsset>(*env.source, id, package);
        TestAsset* value = Pointer<TestAsset>(*env.source, asset);
        if (value == nullptr ||
            (softTarget != 0 && !value->soft.TryAssign(FixedId(softTarget), ""))) {
            return false;
        }

        auto tagBytes = WritePackageTags(env.allocator, tags);
        if (!tagBytes) {
            return false;
        }

        PackageWriteOptions options = EditorOptions();
        options.tags = tagBytes.Value().View();
        const Array<uint8> bytes = Write(env.allocator, *env.source, package.Handle(), options);
        return !bytes.IsEmpty() && project.files.AddFile(file, bytes.View());
    }

    bool AddSoft() noexcept {
        auto leafText = TryFormat(env.allocator, "{}", FixedId(LeafId));
        if (!leafText) {
            return false;
        }

        const PackageTagInput bundle[] = {{"Bundle.Ui", leafText.Value().View()}};
        return project.files.AddDirectory("Never") && project.files.AddDirectory("Soft") &&
               AddSoftAsset("Never/X.rasset", CookRunNeverXId, 0, {}) &&
               AddSoftAsset("Soft/SoftA.rasset", CookRunSoftAId, LeafId, bundle) &&
               AddSoftAsset("Soft/SoftB.rasset", CookRunSoftBId, CookRunNeverXId, {});
    }

    bool Push(StringView path) noexcept {
        String value(env.allocator);
        return value.TryAssign(path) && settings.alwaysCook.TryPushBack(Move(value));
    }

    // 대상과 키를 계산한다(키 오류 없음을 요구하지 않는다 — 시험이 본다).
    bool Prepare() noexcept {
        return Compute(nullptr);
    }

    // Prepare와 같되 대상 계산이 처리기의 판정과 더한 의존을 본다.
    bool PrepareWithProcessors() noexcept {
        return Compute(&table);
    }

    bool Compute(const CookProcessorTable* processors) noexcept {
        CookTargetRequest targetRequest;
        targetRequest.index = &project.index;
        targetRequest.types = &env.types;
        targetRequest.settings = &settings;
        targetRequest.engineContent = &engineContent;
        targetRequest.processors = processors;
        targetRequest.profile = processors != nullptr ? &profile : nullptr;
        if (!ComputeCookTargets(env.allocator, targetRequest, targets)) {
            return false;
        }

        CookKeyRequest keyRequest;
        keyRequest.index = &project.index;
        keyRequest.files = &project.files;
        keyRequest.types = &env.types;
        keyRequest.processors = &table;
        keyRequest.targets = &targets;
        keyRequest.profileSettings = ProfileHash();
        return static_cast<bool>(ComputeCookKeys(env.allocator, keyRequest, keys));
    }

    static ContentHash ProfileHash() noexcept {
        return ContentHasher::Hash(Span<const uint8>(reinterpret_cast<const uint8*>("Windows"), 7));
    }

    CookRunRequest Request(CookOutputSink& output) noexcept {
        CookRunRequest request;
        request.index = &project.index;
        request.packages = &set;
        request.processors = &table;
        request.targets = &targets;
        request.keys = &keys;
        request.profile = &profile;
        request.profileSettings = ProfileHash();
        request.output = &output;
        return request;
    }

    AssetEnv& env;
    Sources sources;
    Project project;
    EditorPackageSet set;
    CookSettings settings;
    EngineContentSettings engineContent;
    DefaultCookProcessor defaultProcessor;
    CookProcessorTable table;
    CookTargetSet targets;
    CookKeySet keys;
    TargetProfile profile;
    bool ready = false;
};

inline bool CookRunSameBytes(const Array<uint8>& left, const Array<uint8>& right) noexcept {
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

} // namespace rocks::editor_set_test
