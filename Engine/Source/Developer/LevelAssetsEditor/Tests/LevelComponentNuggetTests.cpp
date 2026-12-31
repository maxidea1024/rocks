#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "../../AssetDatabase/Tests/MemoryFileSystem.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetNugget/NuggetCache.h>
#include <AssetNugget/NuggetCacheSettings.h>
#include <AssetNugget/NuggetKey.h>
#include <AssetNugget/NuggetRecord.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.generated.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <Platform/File.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/CookedComponentFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <string.h>

// 레벨 componentData 행 너겟 시험이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.5절 —
// TNR13c). 시험 레벨: SaveActor 아래 쿠커 형 Component 다섯(행 1 — 이웃 2, 행 2 — 이웃 없음, 행 3 —
// 없는 이웃 9, 행 4 — 의존 에셋 지문, 빈 payload — 쿠킹 byte 없음). 편집 World를 살려 둔 채
// payload를 고쳐 다시 저장하므로 entity·행 키가 그대로다. 처리기 Cook을 직접 불러 쿠커 호출(행 번호
// 집합)과 쿠킹 패키지 byte를 본다: 바뀌지 않은 행 적중, 자기·이웃 byte 변경과 없던 이웃 추가는 그
// 행들만, 쿠커 판·프로필 설정 변경은 전부, 의존 에셋 변경은 그 지문을 쓴 행만 다시 쿠킹한다. verify
// 같은 byte·다른 byte NuggetMismatch, 키 쓰기 실패, Put 실패 Warning(required면 실패), 꼴이 다른
// 적중 Reject. 너겟 없는 쿠킹과 byte가 같다.
using namespace rocks;
using namespace rocks::editor_set_test;
using world_fixture::CookedPayloadComponent;
using world_fixture::SaveActor;

namespace level_component_nugget_tests_file {

namespace {

constexpr uint64 NuggetLevelId = 5307;
// 의존 에셋(두 번째 레벨 패키지)이다.
constexpr uint64 DependencyLevelId = 5308;
// 쿠킹 byte 맨 앞 표지다.
constexpr uint8 NuggetCookedTag = 0xd0;
// 쿠커 키 실패 오류다.
constexpr ErrorCode KeyError = ErrorCode::IoError;
// 행 번호 상한이다(쿠커 기록 칸).
constexpr usize MaxRowIds = 16;
// 쿠커가 기록하는 행 byte 상한이다.
constexpr usize MaxRecordedBytes = 8;
// payload 셋째 byte의 의존 에셋 표지 bit다.
constexpr uint8 UsesDependency = 0x01;
// 없는 이웃 번호다(행 3이 기다린다 — 시험이 더한다).
constexpr uint8 LateNeighbor = 9;

// payload = {행 번호, 이웃 번호(0 = 없음), 표지(bit0 의존 에셋), 덧붙임...}이다.
constexpr uint8 Payload1[] = {1, 2, 0};
constexpr uint8 Payload2[] = {2, 0, 0};
constexpr uint8 Payload3[] = {3, LateNeighbor, 0};
constexpr uint8 Payload4[] = {4, 0, UsesDependency};
// 행 2를 고친 값이다(덧붙임 byte).
constexpr uint8 Payload2Edited[] = {2, 0, 0, 0x77};
constexpr uint8 Payload9[] = {LateNeighbor, 0, 0};
// 쿠커에 가는 행 수다(빈 payload 포함).
constexpr uint32 CookerRows = 5;
// 쿠킹 byte가 있는 행 수다.
constexpr uint32 FilledRows = 4;
// 쿠킹 byte가 있는 행 번호 집합(bit)이다.
constexpr uint32 AllIds = (1u << 1) | (1u << 2) | (1u << 3) | (1u << 4);

Span<const uint8> PayloadOf(const LevelComponentCookRow& row) noexcept {
    // 에디터 byte = 판 byte + payload(WriteNativePayload)다.
    return row.bytes.Size() <= 1 ? Span<const uint8>() : row.bytes.Slice(1, row.bytes.Size() - 1);
}

const LevelComponentCookRow* RowById(Span<const LevelComponentCookRow> rows, uint8 id) noexcept {
    for (const LevelComponentCookRow& row : rows) {
        const Span<const uint8> payload = PayloadOf(row);
        if (!payload.IsEmpty() && payload[0] == id) {
            return &row;
        }
    }

    return nullptr;
}

// 의존 에셋 지문이다(색인 fingerprint — 없으면 false).
bool DependencyFingerprint(const LevelComponentCookInput& input, ContentHash& out) noexcept {
    if (input.index == nullptr) {
        return false;
    }

    auto entry = input.index->FindById(FixedId(DependencyLevelId));
    if (!entry) {
        return false;
    }

    out = entry.Value()->fingerprint.digest;
    return true;
}

// 이웃·의존을 읽는 시험 쿠커다: 키 = 판·자기 hash·이웃 있음 표지와 hash·의존 지문, 쿠킹 byte =
// {표지, 판, payload, 이웃 있음, 이웃 payload, 의존 지문 첫 byte}(unstable이면 호출 수를 덧붙인다 —
// 결정성이 깨진 쿠커). 행 번호마다 쿠킹한 것과 행 색인·byte·hash를 기록한다.
class NeighborCooker final : public LevelComponentDataCooker {
public:
    Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry&,
                               const AssetIndex&) const noexcept override {
        writer.WriteU32(version);
        writer.WriteU32(levelSalt);
        return Result<void>::Success();
    }

    Result<void> WriteComponentKey(NuggetKeyWriter& writer,
                                   const LevelComponentCookInput& input) const noexcept override {
        ++keyCalls;
        keyRowIndex = input.rowIndex;
        if (keyError != ErrorCode::None) {
            return Result<void>::Failure(keyError);
        }

        writer.WriteU32(version);
        writer.WriteDigest(input.row->hash);
        const Span<const uint8> payload = PayloadOf(*input.row);
        if (payload.Size() >= 2 && payload[1] != 0) {
            const LevelComponentCookRow* neighbor = RowById(input.rows, payload[1]);
            writer.WriteBool(neighbor != nullptr);
            if (neighbor != nullptr) {
                writer.WriteDigest(neighbor->hash);
            }
        }

        if (payload.Size() >= 3 && (payload[2] & UsesDependency) != 0) {
            ContentHash fingerprint{};
            if (!DependencyFingerprint(input, fingerprint)) {
                return Result<void>::Failure(ErrorCode::NotFound);
            }

            writer.WriteDigest(fingerprint);
        }

        return Result<void>::Success();
    }

    Result<void> CookComponent(CookContext&, const LevelComponentCookInput& input,
                               Array<uint8>& out) const noexcept override {
        ++calls;
        if (calls == 1) {
            firstRowIndex = input.rowIndex;
        }

        lastRowIndex = input.rowIndex;
        const Span<const uint8> payload = PayloadOf(*input.row);
        if (payload.IsEmpty()) {
            return fillEmpty ? out.TryPushBack(NuggetCookedTag) : Result<void>::Success();
        }

        const uint8 id = payload[0];
        if (id < MaxRowIds) {
            cooked |= 1u << id;
            rowIndexOf[id] = input.rowIndex;
            rowHash[id] = input.row->hash;
            rowBytes[id] = input.row->bytes.Size() < MaxRecordedBytes ? input.row->bytes.Size()
                                                                      : MaxRecordedBytes;
            memcpy(rowByte[id], input.row->bytes.Data(), rowBytes[id]);
        }

        bool written = out.TryPushBack(NuggetCookedTag) &&
                       out.TryPushBack(static_cast<uint8>(version)) && out.TryAppend(payload);
        if (written && payload.Size() >= 2 && payload[1] != 0) {
            const LevelComponentCookRow* neighbor = RowById(input.rows, payload[1]);
            written = out.TryPushBack(static_cast<uint8>(neighbor != nullptr ? 1 : 0)) &&
                      (neighbor == nullptr || out.TryAppend(PayloadOf(*neighbor)));
        }

        if (written && payload.Size() >= 3 && (payload[2] & UsesDependency) != 0) {
            ContentHash fingerprint{};
            written =
                DependencyFingerprint(input, fingerprint) && out.TryPushBack(fingerprint.bytes[0]);
        }

        if (written && unstable) {
            written = out.TryPushBack(static_cast<uint8>(calls)).IsOk();
        }

        return written ? Result<void>::Success() : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> ReportCooked(CookContext& context, const LevelComponentCookInput& input,
                              Span<const uint8> bytes) const noexcept override {
        ++reports;
        CHECK(!bytes.IsEmpty() && bytes[0] == NuggetCookedTag && context.allocator != nullptr);
        CHECK(!PayloadOf(*input.row).IsEmpty());
        return reportError == ErrorCode::None ? Result<void>::Success()
                                              : Result<void>::Failure(reportError);
    }

    // 다음 쿠킹 전 기록을 비운다.
    void Reset() noexcept {
        calls = 0;
        reports = 0;
        keyCalls = 0;
        cooked = 0;
    }

    uint32 version = 1;
    // WriteLevelKey에만 쓰는 쿠커 설정이다(행 키에는 처리기가 넣는다).
    uint32 levelSalt = 0;
    ErrorCode keyError = ErrorCode::None;
    ErrorCode reportError = ErrorCode::None;
    bool unstable = false;
    // 빈 payload 행에도 byte 하나를 낸다(빈 byte 적중의 verify 불일치).
    bool fillEmpty = false;
    mutable uint32 calls = 0;
    mutable uint32 reports = 0;
    mutable uint32 keyCalls = 0;
    mutable uint32 cooked = 0;
    mutable usize firstRowIndex = 0;
    mutable usize lastRowIndex = 0;
    mutable usize keyRowIndex = 0;
    mutable usize rowIndexOf[MaxRowIds] = {};
    mutable ContentHash rowHash[MaxRowIds] = {};
    mutable uint8 rowByte[MaxRowIds][MaxRecordedBytes] = {};
    mutable usize rowBytes[MaxRowIds] = {};
};

// 메시지에 needle이 든 로그 수를 센다.
class NuggetLogCounter final : public RuntimeLogSink {
public:
    explicit NuggetLogCounter(const char* text) noexcept : needle(text) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        const usize bytes = strlen(needle);
        const StringView text = event.message;
        for (usize start = 0; start + bytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, bytes) == 0) {
                ++count;
                break;
            }
        }

        return Result<void>::Success();
    }

    const char* needle = nullptr;
    uint32 count = 0;
};

// 너겟 넣기 실패·꼴이 다른 적중 Warning을 센다.
struct NuggetLogs {
    NuggetLogs() noexcept
        : storing("storing the nugget failed"), storingRequired("storing the required nugget"),
          reading("reading the nugget failed"), readingRequired("reading the required nugget"),
          rejecting("rejecting the nugget failed"),
          rejectingRequired("rejecting the required nugget"),
          conflicts("conflicts with a different value"), shape("does not have the expected shape"),
          logs(logAllocator, Config()), installed(logs) {
        NuggetLogCounter* counters[] = {
            &storing,   &storingRequired,   &reading,   &readingRequired,
            &rejecting, &rejectingRequired, &conflicts, &shape};
        started = logs.Start().IsOk();
        for (NuggetLogCounter* counter : counters) {
            started = started && logs.AddSink(*counter).IsOk();
        }
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    void Pump() noexcept {
        (void)logs.Pump();
    }

    NuggetLogCounter storing;
    NuggetLogCounter storingRequired;
    NuggetLogCounter reading;
    NuggetLogCounter readingRequired;
    NuggetLogCounter rejecting;
    NuggetLogCounter rejectingRequired;
    NuggetLogCounter conflicts;
    NuggetLogCounter shape;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 쿠킹 한 번의 출력이다.
struct NuggetCookOut {
    explicit NuggetCookOut(Allocator& allocator) noexcept
        : sink(allocator), sidecar(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    MemoryPackageSink sidecar;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.IsEmpty() || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

bool SameCook(const NuggetCookOut& left, const NuggetCookOut& right) noexcept {
    return SameBytes(left.sink.Bytes(), right.sink.Bytes()) &&
           SameBytes(left.sidecar.Bytes(), right.sidecar.Bytes());
}

// 레벨 패키지와 편집 World(열어 둔 채 고쳐 저장한다), 의존 레벨, 너겟 캐시다.
struct NuggetCookScene {
    explicit NuggetCookScene(const char* tag) noexcept
        : root(tag), project(env.allocator, root.Root()), hooks(env.allocator, env.types),
          profile(env.allocator), nuggetSettings(env.allocator) {
    }

    bool Start() noexcept {
        if (!env.Ready() || !RegisterWorldTypes(env.modules) ||
            !RegisterLevelAssetsTypes(env.modules) ||
            !generated::WorldTestFixtures::RegisterModuleTypes(env.modules) || !root.made ||
            !project.ready || !project.Rebuild()) {
            return false;
        }

        auto registered = RegisterLevelAssetHooks(hooks);
        if (!registered) {
            return false;
        }

        registration = Move(registered.Value());
        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto made = UniquePtr<EditorPackageSet>::TryMake(env.allocator, env.allocator, config);
        if (!made || !made.Value()->Initialize() || !lock.Acquire(project.layout, 0) ||
            !profile.id.TryAssign("Windows")) {
            return false;
        }

        set = Move(made.Value());
        auto path = ParseLogicalPath(env.allocator, "/Game/Maps/ComponentNugget");
        auto dependency = ParseLogicalPath(env.allocator, "/Game/Maps/ComponentNuggetDependency");
        if (!path || !dependency ||
            !NewLevelAsset(env.allocator, *set, env.types, path.Value(), FixedId(NuggetLevelId)) ||
            !NewLevelAsset(env.allocator, *set, env.types, dependency.Value(),
                           FixedId(DependencyLevelId)) ||
            !TouchDependency() || !BuildShape()) {
            return false;
        }

        const EditorPackageInfo* info = set->Find(FixedId(NuggetLevelId));
        if (info == nullptr) {
            return false;
        }

        package = info->package;
        store = info->store;
        return nuggetSettings.localPath.TryAssign(NuggetDefaultLocalPath) && ReopenNuggets();
    }

    static WorldDesc Desc(const char* name) noexcept {
        WorldDesc desc;
        desc.name = name;
        desc.kind = WorldKind::Editor;
        desc.context = {0x4c4e4743ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        return desc;
    }

    bool BuildShape() noexcept {
        auto made =
            UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, Desc("Nugget"));
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        auto opened = OpenLevel(env.allocator, *set, *world, FixedId(NuggetLevelId));
        if (!opened) {
            return false;
        }

        level = opened.Value().level;
        SpawnParams params;
        params.level = level;
        auto holder = world->SpawnActorDeferred<SaveActor>(params);
        if (!holder) {
            return false;
        }

        actor = holder.Value();
        const Span<const uint8> payloads[] = {Span<const uint8>(Payload1, sizeof(Payload1)),
                                              Span<const uint8>(Payload2, sizeof(Payload2)),
                                              Span<const uint8>(Payload3, sizeof(Payload3)),
                                              Span<const uint8>(Payload4, sizeof(Payload4)),
                                              Span<const uint8>()};
        for (usize index = 0; index < sizeof(payloads) / sizeof(payloads[0]); ++index) {
            auto added = world->AddComponent<CookedPayloadComponent>(actor);
            if (!added || !SetPayload(added.Value(), payloads[index])) {
                return false;
            }

            components[index + 1] = added.Value();
        }

        return world->FinishSpawning(actor) && Save();
    }

    bool SetPayload(ObjectHandle node, Span<const uint8> bytes) noexcept {
        auto written =
            world->With<CookedPayloadComponent>(node, [&](CookedPayloadComponent& value) noexcept {
                value.payload.Clear();
                return value.payload.TryAppend(bytes);
            });
        return written.IsOk();
    }

    bool Save() noexcept {
        return SaveLevel(env.allocator, *set, lock, *world, level, FixedId(NuggetLevelId)).IsOk();
    }

    // 행 id의 payload를 고쳐 저장한다(id는 처음 다섯 Component의 번호 1–4).
    bool Edit(uint8 id, Span<const uint8> payload) noexcept {
        return SetPayload(components[id], payload) && Save();
    }

    // 쿠커 형 Component를 하나 더해 저장한다.
    bool Add(Span<const uint8> payload) noexcept {
        auto added = world->AddComponent<CookedPayloadComponent>(actor);
        return added && SetPayload(added.Value(), payload) && Save();
    }

    // 의존 레벨에 Actor 하나를 더해 저장한다(색인 지문이 바뀐다 — 새 레벨은 저장해야 색인에
    // 들므로 Start도 한 번 부른다).
    bool TouchDependency() noexcept {
        auto made =
            UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, Desc("Dependency"));
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        World& other = *made.Value();
        auto opened = OpenLevel(env.allocator, *set, other, FixedId(DependencyLevelId));
        if (!opened) {
            return false;
        }

        SpawnParams params;
        params.level = opened.Value().level;
        auto spawned = other.SpawnActorDeferred<SaveActor>(params);
        return spawned && other.FinishSpawning(spawned.Value()) &&
               SaveLevel(env.allocator, *set, lock, other, opened.Value().level,
                         FixedId(DependencyLevelId))
                   .IsOk();
    }

    bool DependencyFingerprintOf(ContentHash& out) noexcept {
        auto entry = project.index.FindById(FixedId(DependencyLevelId));
        if (!entry) {
            return false;
        }

        out = entry.Value()->fingerprint.digest;
        return true;
    }

    // 시험 프로젝트의 물리 너겟 캐시를 다시 연다(디스크 항목은 남는다 — Memory 계층만 비운다).
    bool ReopenNuggets() noexcept {
        nuggets.Reset();
        auto made = UniquePtr<NuggetCache>::TryMake(env.allocator, env.allocator,
                                                    platform::PhysicalFileSystem(), clock);
        if (!made) {
            return false;
        }

        nuggets = Move(made.Value());
        return nuggets->Open(nuggetSettings, root.Root()).IsOk();
    }

    // key 항목 파일을 지우고 values로 다시 넣는다(꼴이 다른 적중 값).
    bool Replace(const ContentHash& key, Array<NuggetValue>& values) noexcept {
        String localRoot(env.allocator);
        if (!ResolveNuggetLocalPath(nuggetSettings, root.Root(), localRoot)) {
            return false;
        }

        char hex[ContentHash::HexBytes + 1];
        key.ToHex(hex);
        String path(env.allocator);
        if (!path.TryAppend(localRoot.View()) || !path.TryAppend("/") ||
            !path.TryAppend(StringView(hex, 2)) || !path.TryAppend("/") ||
            !path.TryAppend(StringView(hex, ContentHash::HexBytes)) || !path.TryAppend(".rnug") ||
            !platform::PhysicalFileSystem().Delete(path.View().Data(), path.View().ByteCount()) ||
            !ReopenNuggets()) {
            return false;
        }

        NuggetCachePut put;
        put.bucket = LevelComponentDataNuggetBucket;
        put.key = key;
        put.values = values.View();
        return nuggets->Put(put).status == NuggetStatus::Stored && ReopenNuggets();
    }

    Result<void> Cook(const LevelCookProcessor& processor, NuggetCookOut& out, NuggetCache* cache,
                      bool verify) noexcept {
        auto entry = project.index.FindById(FixedId(NuggetLevelId));
        if (!entry) {
            return Result<void>::Failure(entry.Error());
        }

        profile.bulkCodec = CookBulkCodec::None;
        uint64 opens = 0;
        EditorDependencyOpener opener(*set, opens);
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = &set->Registry();
        context.access = set->Registry().OwnerAccess();
        context.package = package;
        context.entry = entry.Value();
        context.index = &project.index;
        context.hooks = &hooks;
        context.profile = &profile;
        context.profileSettings = profileSettings;
        context.cookerVersion = 1;
        context.bulkSource = store;
        context.sink = &out.sink;
        context.sidecar = &out.sidecar;
        context.failure = &out.failure;
        context.dependencies = &opener;
        context.warnings = &out.warnings;
        context.nuggets = cache;
        context.verifyNuggets = verify;
        return processor.Cook(context);
    }

    AssetEnv env;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    AssetTypeHookRegistration registration;
    TargetProfile profile;
    AssetDatabaseLock lock;
    UniquePtr<EditorPackageSet> set;
    ObjectHandle package{};
    PackageBulkSource* store = nullptr;
    ContentHash profileSettings{};
    UniquePtr<World> world;
    ObjectHandle level{};
    ObjectHandle actor{};
    // 행 번호(1–4, 5 = 빈 payload)의 Component다.
    ObjectHandle components[MaxRowIds] = {};
    NuggetCacheSettings nuggetSettings;
    NuggetSystemClock clock;
    UniquePtr<NuggetCache> nuggets;
};

// 장면·쿠커·처리기를 한 번에 준비한다.
struct NuggetFixture {
    explicit NuggetFixture(const char* tag) noexcept : scene(tag), processor(scene.env.allocator) {
        ready =
            scene.Start() &&
            processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker)
                .IsOk();
    }

    // 쿠킹하고 성공 여부를 돌려준다(쿠커 기록은 비우고 시작한다).
    bool Cook(NuggetCookOut& out, NuggetCache* cache, bool verify) noexcept {
        cooker.Reset();
        return scene.Cook(processor, out, cache, verify).IsOk();
    }

    // 이웃이 없는 행 id의 너겟 키를 처리기와 같은 순서로 만든다(행 기록은 앞선 쿠킹의 것).
    bool RowKey(uint8 id, const NuggetCache& cache, ContentHash& out) noexcept {
        auto entry = scene.project.index.FindById(FixedId(NuggetLevelId));
        if (!entry) {
            return false;
        }

        const TypeId type = GeneratedType<CookedPayloadComponent>::Id();
        NuggetKeyWriter writer;
        WriteNuggetKeyHeader(writer, LevelCookProcessorId, cache.ProjectGeneration());
        writer.WriteGuid(type);
        writer.WriteGuid(type);
        writer.WriteDigest(scene.profileSettings);
        LevelComponentCookRow row;
        row.bytes = Span<const uint8>(cooker.rowByte[id], cooker.rowBytes[id]);
        row.hash = cooker.rowHash[id];
        LevelComponentCookInput input;
        input.row = &row;
        input.rowIndex = cooker.rowIndexOf[id];
        input.cookerType = type;
        input.rows = Span<const LevelComponentCookRow>(&row, 1);
        input.index = &scene.project.index;
        if (!cooker.WriteLevelKey(writer, *entry.Value(), scene.project.index)) {
            return false;
        }

        writer.WriteDigest(row.hash);
        if (!cooker.WriteComponentKey(writer, input)) {
            return false;
        }

        auto key = writer.Finish();
        if (!key) {
            return false;
        }

        out = key.Value();
        return true;
    }

    NuggetCookScene scene;
    NeighborCooker cooker;
    LevelCookProcessor processor;
    bool ready = false;
};

// 값 id들(각 byte 하나)의 너겟 값 목록이다(꼴이 다른 적중 값).
Array<NuggetValue> ShapedValues(Allocator& allocator, Span<const uint32> ids) noexcept {
    Array<NuggetValue> values(allocator);
    for (const uint32 id : ids) {
        NuggetValue value(allocator);
        value.id = id;
        if (!value.bytes.TryPushBack(NuggetCookedTag) || !values.TryPushBack(Move(value))) {
            return Array<NuggetValue>(allocator);
        }
    }

    return values;
}

// 쓰기만 하는 다른 세션으로 key에 values를 넣는다(이 세션은 고정이 없어 Reject가 디스크를 지운다).
bool PutOtherSession(Allocator& allocator, platform::FileSystem& files, NuggetClock& clock,
                     const NuggetCacheSettings& settings, StringView projectRoot,
                     const ContentHash& key, Array<NuggetValue>& values) noexcept {
    NuggetCache other(allocator, files, clock);
    if (!other.Open(settings, projectRoot)) {
        return false;
    }

    NuggetCachePut put;
    put.bucket = LevelComponentDataNuggetBucket;
    put.key = key;
    put.values = values.View();
    return other.Put(put).status == NuggetStatus::Stored;
}

} // namespace

// 바뀌지 않은 행은 적중이다: 두 번째 쿠킹(캐시를 다시 열어 디스크에서)은 쿠커 호출 0이고, 쿠킹
// 패키지 byte가 첫 쿠킹·너겟 없는 쿠킹과 같다(빈 byte 행 포함 — 그 행은 둘 다 없다).
TEST(LevelComponentNugget_HitsUnchangedRows) {
    NuggetFixture fixture("level-component-nugget-hits");
    REQUIRE(fixture.ready);
    NuggetCookOut first(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(first, fixture.scene.nuggets.Get(), false));
    CHECK(fixture.cooker.calls == CookerRows);
    CHECK(fixture.cooker.keyCalls == CookerRows);
    CHECK(fixture.cooker.cooked == AllIds);
    CHECK(fixture.cooker.reports == FilledRows);
    CHECK(fixture.scene.nuggets->Stats().stored == CookerRows);

    REQUIRE(fixture.scene.ReopenNuggets());
    NuggetCookOut second(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(second, fixture.scene.nuggets.Get(), false));
    CHECK(fixture.cooker.calls == 0u);
    CHECK(fixture.cooker.keyCalls == CookerRows);
    // 적중한 행도 알린다.
    CHECK(fixture.cooker.reports == FilledRows);
    CHECK(fixture.scene.nuggets->Stats().localHits == CookerRows);
    CHECK(SameCook(second, first));

    NuggetCookOut plain(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(plain, nullptr, false));
    CHECK(fixture.cooker.calls == CookerRows);
    CHECK(fixture.cooker.keyCalls == 0u);
    CHECK(SameCook(plain, first));
}

// 행 2 payload를 고치면 행 2와 그것을 이웃으로 쓰는 행 1만 다시 쿠킹한다. 행 3이 기다리던 이웃
// 9를 더하면 행 3과 새 행 9만 다시 쿠킹한다. 결과는 너겟 없는 쿠킹과 같다.
TEST(LevelComponentNugget_EditsRecookOnlyAffectedRows) {
    NuggetFixture fixture("level-component-nugget-edits");
    REQUIRE(fixture.ready);
    NuggetCache* cache = fixture.scene.nuggets.Get();
    NuggetCookOut primed(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(primed, cache, false));

    REQUIRE(fixture.scene.Edit(2, Span<const uint8>(Payload2Edited, sizeof(Payload2Edited))));
    NuggetCookOut edited(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(edited, cache, false));
    CHECK(fixture.cooker.cooked == ((1u << 1) | (1u << 2)));
    CHECK(fixture.cooker.calls == 2u);
    CHECK(!SameCook(edited, primed));
    NuggetCookOut editedPlain(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(editedPlain, nullptr, false));
    CHECK(SameCook(edited, editedPlain));

    REQUIRE(fixture.scene.Add(Span<const uint8>(Payload9, sizeof(Payload9))));
    NuggetCookOut added(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(added, cache, false));
    CHECK(fixture.cooker.cooked == ((1u << 3) | (1u << LateNeighbor)));
    CHECK(fixture.cooker.calls == 2u);
    NuggetCookOut addedPlain(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(addedPlain, nullptr, false));
    CHECK(SameCook(added, addedPlain));

    // 다시 쿠킹하면 모두 적중이다.
    NuggetCookOut again(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(again, cache, false));
    CHECK(fixture.cooker.calls == 0u);
    CHECK(SameCook(again, added));
}

// 쿠커 판(WriteComponentKey에 쓰는 값)·WriteLevelKey에만 쓰는 쿠커 설정·프로필 설정을 바꾸면
// 모든 행이 놓친다.
TEST(LevelComponentNugget_KeyInputsMissEverything) {
    NuggetFixture fixture("level-component-nugget-keys");
    REQUIRE(fixture.ready);
    NuggetCache* cache = fixture.scene.nuggets.Get();
    NuggetCookOut primed(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(primed, cache, false));

    fixture.cooker.version = 2;
    NuggetCookOut versioned(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(versioned, cache, false));
    CHECK(fixture.cooker.calls == CookerRows);
    CHECK(fixture.cooker.cooked == AllIds);
    NuggetCookOut versionedAgain(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(versionedAgain, cache, false));
    CHECK(fixture.cooker.calls == 0u);

    // WriteLevelKey에만 쓰는 설정도 행 키에 든다(처리기가 넣는다 — 쿠커가 행 키에 빠뜨려도 낡은
    // byte를 쓰지 않는다).
    fixture.cooker.levelSalt = 1;
    NuggetCookOut salted(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(salted, cache, false));
    CHECK(fixture.cooker.calls == CookerRows);
    CHECK(fixture.cooker.cooked == AllIds);

    fixture.scene.profileSettings = ContentHasher::Hash(Span<const uint8>(Payload1, 1));
    NuggetCookOut profiled(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(profiled, cache, false));
    CHECK(fixture.cooker.calls == CookerRows);
    CHECK(fixture.cooker.cooked == AllIds);
}

// 의존 에셋(두 번째 레벨)을 다시 저장하면 그 지문을 키에 쓴 행 4만 다시 쿠킹한다.
TEST(LevelComponentNugget_DependencyRecooksItsRows) {
    NuggetFixture fixture("level-component-nugget-dependency");
    REQUIRE(fixture.ready);
    NuggetCache* cache = fixture.scene.nuggets.Get();
    NuggetCookOut primed(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(primed, cache, false));

    ContentHash before{};
    ContentHash after{};
    REQUIRE(fixture.scene.DependencyFingerprintOf(before));
    REQUIRE(fixture.scene.TouchDependency());
    REQUIRE(fixture.scene.DependencyFingerprintOf(after));
    REQUIRE(!(before == after));
    NuggetCookOut touched(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(touched, cache, false));
    CHECK(fixture.cooker.cooked == (1u << 4));
    CHECK(fixture.cooker.calls == 1u);
    NuggetCookOut plain(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(plain, nullptr, false));
    CHECK(SameCook(touched, plain));
}

// verify: 같은 byte면 통과(적중 행도 모두 다시 쿠킹 — 빈 byte 행 포함), 다른 byte면
// NuggetMismatch(detail 행 색인 — 빈 byte 적중인데 쿠커가 byte를 내도). 키 쓰기 실패는 그 행 쿠킹
// 실패다. 꼴이 다른 적중 값(값 둘·id 1)은 Reject 뒤 다시 쿠킹한다.
TEST(LevelComponentNugget_VerifyAndFailures) {
    NuggetFixture fixture("level-component-nugget-verify");
    REQUIRE(fixture.ready);
    NuggetLogs logs;
    REQUIRE(logs.started);
    NuggetCache* cache = fixture.scene.nuggets.Get();
    NuggetCookOut primed(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(primed, cache, false));

    NuggetCookOut verified(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(verified, cache, true));
    CHECK(fixture.cooker.calls == CookerRows);
    CHECK(SameCook(verified, primed));

    fixture.cooker.unstable = true;
    NuggetCookOut mismatch(fixture.scene.env.allocator);
    CHECK(!fixture.Cook(mismatch, cache, true));
    CHECK(mismatch.failure.code == AssetDiagnosticCode::NuggetMismatch);
    CHECK(mismatch.failure.error == ErrorCode::InvalidArgument);
    CHECK(mismatch.failure.detail == fixture.cooker.lastRowIndex);
    CHECK(mismatch.failure.asset == FixedId(NuggetLevelId));
    fixture.cooker.unstable = false;

    fixture.cooker.keyError = KeyError;
    NuggetCookOut keyed(fixture.scene.env.allocator);
    CHECK(!fixture.Cook(keyed, cache, false));
    CHECK(keyed.failure.error == KeyError);
    CHECK(keyed.failure.code == AssetDiagnosticCode::None);
    CHECK(keyed.failure.detail == fixture.cooker.keyRowIndex);
    CHECK(fixture.cooker.calls == 0u);
    fixture.cooker.keyError = ErrorCode::None;

    // 알리기의 오류는 그 행 쿠킹 실패다(적중한 행도 같다).
    fixture.cooker.reportError = KeyError;
    NuggetCookOut reported(fixture.scene.env.allocator);
    CHECK(!fixture.Cook(reported, cache, false));
    CHECK(reported.failure.error == KeyError);
    CHECK(reported.failure.code == AssetDiagnosticCode::None);
    CHECK(fixture.cooker.calls == 0u && fixture.cooker.reports == 1u);
    fixture.cooker.reportError = ErrorCode::None;

    // 빈 byte 적중인데 쿠커가 byte를 내면 verify 불일치다.
    fixture.cooker.fillEmpty = true;
    NuggetCookOut filled(fixture.scene.env.allocator);
    CHECK(!fixture.Cook(filled, cache, true));
    CHECK(filled.failure.code == AssetDiagnosticCode::NuggetMismatch);
    CHECK(filled.failure.detail == fixture.cooker.lastRowIndex);
    fixture.cooker.fillEmpty = false;

    // 행 2는 값 둘, 행 4는 id 1 하나로 바꿔 넣는다(꼴이 다른 적중 — Reject 뒤 다시 쿠킹).
    const uint32 twoIds[] = {0, 1};
    const uint32 wrongId[] = {1};
    ContentHash key2{};
    ContentHash key4{};
    REQUIRE(fixture.RowKey(2, *cache, key2));
    REQUIRE(fixture.RowKey(4, *cache, key4));
    Array<NuggetValue> two = ShapedValues(fixture.scene.env.allocator, Span<const uint32>(twoIds));
    Array<NuggetValue> wrong =
        ShapedValues(fixture.scene.env.allocator, Span<const uint32>(wrongId));
    REQUIRE(two.Size() == 2 && wrong.Size() == 1);
    REQUIRE(fixture.scene.Replace(key2, two));
    REQUIRE(fixture.scene.Replace(key4, wrong));
    cache = fixture.scene.nuggets.Get();
    logs.Pump();
    const uint32 shapeBefore = logs.shape.count;
    NuggetCookOut reshaped(fixture.scene.env.allocator);
    REQUIRE(fixture.Cook(reshaped, cache, false));
    logs.Pump();
    CHECK(logs.shape.count == shapeBefore + 2);
    CHECK(fixture.cooker.cooked == ((1u << 2) | (1u << 4)));
    CHECK(fixture.cooker.calls == 2u);
    CHECK(cache->Stats().rejected == 2u);
    CHECK(SameCook(reshaped, primed));
}

// 너겟 넣기 실패(쓰기 오류 파일 시스템)는 Warning이고 결과 byte는 너겟 없는 쿠킹과 같다. required
// 캐시면 그 쿠킹이 실패한다(진단 code None·detail 행 색인).
TEST(LevelComponentNugget_PutFailures) {
    NuggetFixture fixture("level-component-nugget-put");
    REQUIRE(fixture.ready);
    NuggetLogs logs;
    REQUIRE(logs.started);
    Allocator& allocator = fixture.scene.env.allocator;
    NuggetCookOut plain(allocator);
    REQUIRE(fixture.Cook(plain, nullptr, false));

    MemoryFileSystem memory(allocator, fixture.scene.root.Root());
    REQUIRE(memory.Ready());
    NuggetCacheSettings settings(allocator);
    REQUIRE(settings.localPath.TryAssign("Nuggets"));
    {
        NuggetCache cache(allocator, memory, fixture.scene.clock);
        REQUIRE(cache.Open(settings, fixture.scene.root.Root()));
        memory.faults.create = platform::FileStatus{platform::FileCode::AccessDenied, 5};
        logs.Pump();
        const uint32 before = logs.storing.count;
        NuggetCookOut out(allocator);
        REQUIRE(fixture.Cook(out, &cache, false));
        logs.Pump();
        CHECK(logs.storing.count == before + CookerRows);
        CHECK(fixture.cooker.calls == CookerRows);
        CHECK(SameCook(out, plain));
        memory.faults.create = {};
    }

    settings.required = true;
    NuggetCache required(allocator, memory, fixture.scene.clock);
    REQUIRE(required.Open(settings, fixture.scene.root.Root()));
    memory.faults.create = platform::FileStatus{platform::FileCode::AccessDenied, 5};
    logs.Pump();
    const uint32 before = logs.storingRequired.count;
    NuggetCookOut failed(allocator);
    CHECK(!fixture.Cook(failed, &required, false));
    logs.Pump();
    CHECK(logs.storingRequired.count == before + 1);
    CHECK(failed.failure.error != ErrorCode::None);
    CHECK(failed.failure.code == AssetDiagnosticCode::None);
    // Put은 쿠킹 패키지를 다 쓴 뒤 행 순이므로 모든 행을 쿠킹한 뒤 첫 행에서 실패한다.
    CHECK(failed.failure.detail == fixture.cooker.firstRowIndex);
    CHECK(fixture.cooker.calls == CookerRows);
    memory.faults.create = {};
}

// 조회 실패(읽기 오류)는 Warning 뒤 쿠킹하고 required면 실패한다. Reject 실패(지우기 오류)도 같다.
// Reject가 실패해 남은 꼴이 다른 값 위의 Put은 Conflict — 아니면 Warning, verify면
// NuggetMismatch다.
TEST(LevelComponentNugget_CacheFailures) {
    NuggetFixture fixture("level-component-nugget-cache");
    REQUIRE(fixture.ready);
    NuggetLogs logs;
    REQUIRE(logs.started);
    Allocator& allocator = fixture.scene.env.allocator;
    const StringView projectRoot = fixture.scene.root.Root();
    NuggetCookOut plain(allocator);
    REQUIRE(fixture.Cook(plain, nullptr, false));

    MemoryFileSystem memory(allocator, projectRoot);
    REQUIRE(memory.Ready());
    NuggetCacheSettings settings(allocator);
    REQUIRE(settings.localPath.TryAssign("Nuggets"));
    {
        NuggetCache primer(allocator, memory, fixture.scene.clock);
        REQUIRE(primer.Open(settings, projectRoot));
        NuggetCookOut primed(allocator);
        REQUIRE(fixture.Cook(primed, &primer, false));
        CHECK(SameCook(primed, plain));
    }

    // 조회 실패: 읽기마다 실패한다.
    memory.faults.readFailFrom = 0;
    {
        NuggetCache cache(allocator, memory, fixture.scene.clock);
        REQUIRE(cache.Open(settings, projectRoot));
        logs.Pump();
        const uint32 before = logs.reading.count;
        NuggetCookOut out(allocator);
        REQUIRE(fixture.Cook(out, &cache, false));
        logs.Pump();
        CHECK(logs.reading.count == before + CookerRows);
        CHECK(fixture.cooker.calls == CookerRows);
        CHECK(SameCook(out, plain));
    }

    {
        settings.required = true;
        NuggetCache cache(allocator, memory, fixture.scene.clock);
        REQUIRE(cache.Open(settings, projectRoot));
        settings.required = false;
        logs.Pump();
        const uint32 before = logs.readingRequired.count;
        NuggetCookOut out(allocator);
        CHECK(!fixture.Cook(out, &cache, false));
        logs.Pump();
        CHECK(logs.readingRequired.count == before + 1);
        CHECK(out.failure.error != ErrorCode::None);
        CHECK(out.failure.code == AssetDiagnosticCode::None);
        CHECK(out.failure.detail == fixture.cooker.keyRowIndex);
        CHECK(fixture.cooker.calls == 0u);
    }

    memory.faults.readFailFrom = MemoryNoReadLimit;

    // Reject 실패: 다른 세션이 행 2 키에 값 둘을 넣어 두고, 지우기가 실패한다.
    MemoryFileSystem rejecting(allocator, projectRoot);
    REQUIRE(rejecting.Ready());
    ContentHash key2{};
    REQUIRE(fixture.RowKey(2, *fixture.scene.nuggets, key2));
    const uint32 twoIds[] = {0, 1};
    Array<NuggetValue> two = ShapedValues(allocator, Span<const uint32>(twoIds));
    REQUIRE(two.Size() == 2);
    REQUIRE(PutOtherSession(allocator, rejecting, fixture.scene.clock, settings, projectRoot, key2,
                            two));
    rejecting.faults.remove = platform::FileStatus{platform::FileCode::AccessDenied, 5};
    {
        NuggetCache cache(allocator, rejecting, fixture.scene.clock);
        REQUIRE(cache.Open(settings, projectRoot));
        logs.Pump();
        const uint32 rejectBefore = logs.rejecting.count;
        const uint32 conflictBefore = logs.conflicts.count;
        NuggetCookOut out(allocator);
        REQUIRE(fixture.Cook(out, &cache, false));
        logs.Pump();
        CHECK(logs.rejecting.count == rejectBefore + 1);
        // 남은 값 위의 Put은 Conflict — verify가 아니면 Warning이고 결과 byte는 같다.
        CHECK(logs.conflicts.count == conflictBefore + 1);
        CHECK(cache.Stats().conflicts == 1u);
        CHECK(SameCook(out, plain));
    }

    {
        NuggetCache cache(allocator, rejecting, fixture.scene.clock);
        REQUIRE(cache.Open(settings, projectRoot));
        NuggetCookOut out(allocator);
        CHECK(!fixture.Cook(out, &cache, true));
        CHECK(out.failure.code == AssetDiagnosticCode::NuggetMismatch);
        CHECK(out.failure.error == ErrorCode::InvalidArgument);
        CHECK(out.failure.detail == fixture.cooker.rowIndexOf[2]);
    }

    {
        settings.required = true;
        NuggetCache cache(allocator, rejecting, fixture.scene.clock);
        REQUIRE(cache.Open(settings, projectRoot));
        settings.required = false;
        logs.Pump();
        const uint32 before = logs.rejectingRequired.count;
        NuggetCookOut out(allocator);
        CHECK(!fixture.Cook(out, &cache, false));
        logs.Pump();
        CHECK(logs.rejectingRequired.count == before + 1);
        CHECK(out.failure.code == AssetDiagnosticCode::None);
        CHECK(out.failure.detail == fixture.cooker.rowIndexOf[2]);
    }

    rejecting.faults.remove = {};
}

} // namespace level_component_nugget_tests_file
