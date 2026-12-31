#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "CookedLevelTestSupport.h"

#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.generated.h>
#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/NumericLimits.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/LevelComponentTable.h>
#include <LevelAssets/LevelEntityLookup.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistryOptions.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>
#include <WorldBody/WorldBody.h>
#include <WorldTestFixtures/CookedComponentFixture.generated.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <string.h>

// 레벨 componentData 행 쿠킹 시험이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.4절 —
// TNR13b2). 시험 레벨: SaveActor 아래 쿠커 형 Component(A), 그 파생(B — base 쿠커), EditorOnly
// 클래스 파생(C — Strip이 뺀다), 쿠커 없는 형 둘(D·D2 — 형마다 Info 하나), 빈 payload(E — 쿠커가
// 빈 byte를 내 행 없음), EditorOnly 필드로만 닿는 Inner(F — 쿠커가 걸렸어도 실리지 않아 버린다),
// EditorOnly Actor 아래 쿠커 형 Component(G — Actor째 Strip). 쿠킹 패키지를 다시 읽어 행 키·형·
// codec·rawBytes·hash·byte를 보고(sidecar Zstd·sidecar None·서버 프로필 패키지 안), 다시 쿠킹하면
// 같은 byte이며, 읽을 때마다 같은 버퍼를 다시 쓰는 bulk 원본으로도 같은 byte다. 거부와 진단(쿠커
// 진단·진단 없는 실패·code만·성공 뒤 진단 비움·hook 없음·형 다름·고아 행·행 읽기 실패·표 위반),
// Strip된 노드의 형 다름은 버림, 쿠커 0이면 행을 읽지 않음, base 사슬 우선순위·다단, 등록과
// cookKey 입력(쿠커 수·형·WriteLevelKey·등록 순서 무관).
using namespace rocks;
using namespace rocks::editor_set_test;
using namespace rocks::cooked_level_test;
using world_fixture::CookedEditorPayloadComponent;
using world_fixture::CookedPayloadChildComponent;
using world_fixture::CookedPayloadComponent;
using world_fixture::EditorMarkerActor;
using world_fixture::NativeInnerComponent;
using world_fixture::NativePayloadComponent;
using world_fixture::NativePayloadObject;
using world_fixture::SaveActor;
namespace level_component_cook_tests_file {

namespace {

constexpr uint64 ComponentLevelId = 5207;
// 쿠커 진단의 원인 에셋이다.
constexpr uint64 CookerRelatedId = 5298;
// 쿠킹 byte 맨 앞 표지다.
constexpr uint8 CookedTag = 0xc0;
// 쿠커가 실패할 때의 오류다.
constexpr ErrorCode CookerError = ErrorCode::IoError;
// 없는 행 키다.
constexpr Guid MissingEntity{0x0e7e0000cc110000ull, 0x77};
// 어느 행보다 뒤인 entity다(고아 행 시험 — 키 순을 지킨다).
constexpr Guid LastEntity{NumericLimits<uint64>::Max(), NumericLimits<uint64>::Max()};

constexpr uint8 PayloadA[] = {0x11, 0x12};
constexpr uint8 PayloadB[] = {0x21};
constexpr uint8 PayloadC[] = {0x31};
constexpr uint8 PayloadD[] = {0x41};
constexpr uint8 PayloadF[] = {0x51};
constexpr uint8 PayloadG[] = {0x71};
constexpr uint8 PayloadInner[] = {0x61};
// 에디터 행 수다(A·B·C·D·D2·E·F·G, carried면 실린 Inner 하나 더).
constexpr usize EditorRows = 8;
// 쿠킹 행 수다(A·B).
constexpr usize CookedRows = 2;

// 시험 쿠커가 파생 Component(B) 행에서 하는 일이다.
enum class ChildMode : uint8 {
    // 다른 행과 같이 쿠킹한다.
    Cook,
    // 진단(error·related)을 두고 실패한다.
    DiagnosedFailure,
    // 진단 없이 실패한다.
    SilentFailure,
    // 진단 code만 두고 실패한다.
    CodeOnlyFailure,
    // 진단을 두고도 쿠킹에 성공한다.
    DiagnosedSuccess,
};

// 시험 쿠커다: 쿠킹 byte = {CookedTag, 에디터 byte...}(에디터 byte = 판 byte + payload), 에디터
// byte가 판 byte뿐이면(빈 payload) 빈 out. 파생 Component 행은 childMode를 따른다. 입력(행·노드·
// 표·찾기)을 확인해 inputOk에 모은다.
class RecordingCooker final : public LevelComponentDataCooker {
public:
    Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry&,
                               const AssetIndex&) const noexcept override {
        if (keyError != ErrorCode::None) {
            return Result<void>::Failure(keyError);
        }

        writer.WriteU32(version);
        return Result<void>::Success();
    }

    Result<void> WriteComponentKey(NuggetKeyWriter& writer,
                                   const LevelComponentCookInput& input) const noexcept override {
        writer.WriteU32(static_cast<uint32>(input.row->bytes.Size()));
        return Result<void>::Success();
    }

    Result<void> CookComponent(CookContext& context, const LevelComponentCookInput& input,
                               Array<uint8>& out) const noexcept override {
        ++calls;
        const LevelComponentCookRow* row = input.row;
        bool good = row != nullptr && input.registry != nullptr && !input.node.IsNull() &&
                    out.IsEmpty() && input.rowIndex < input.rows.Size() &&
                    &input.rows[input.rowIndex] == row &&
                    input.Find(row->entity, row->subPath) == row &&
                    input.Find(MissingEntity, row->subPath) == nullptr;
        // 처리기는 부르기 전에 진단을 비운다.
        good = good && context.failure != nullptr && context.failure->error == ErrorCode::None &&
               context.failure->code == AssetDiagnosticCode::None;
        if (good) {
            auto lease = input.registry->AcquireType(input.access, input.node);
            good = lease && lease.Value().Schema().id == row->type;
        }

        inputOk = inputOk && good;
        if (row == nullptr || context.failure == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (row->type == GeneratedType<CookedPayloadChildComponent>::Id()) {
            childCookerType = input.cookerType;
            switch (childMode) {
            case ChildMode::DiagnosedFailure:
                context.failure->error = CookerError;
                context.failure->related = FixedId(CookerRelatedId);
                return Result<void>::Failure(CookerError);
            case ChildMode::SilentFailure:
                return Result<void>::Failure(CookerError);
            case ChildMode::CodeOnlyFailure:
                context.failure->code = AssetDiagnosticCode::MissingDependency;
                return Result<void>::Failure(CookerError);
            case ChildMode::DiagnosedSuccess:
                context.failure->error = CookerError;
                context.failure->related = FixedId(CookerRelatedId);
                break;
            case ChildMode::Cook:
                break;
            }
        }

        const Span<const uint8> bytes = row->bytes;
        if (bytes.Size() <= 1) {
            return Result<void>::Success();
        }

        if (auto pushed = out.TryPushBack(CookedTag); !pushed) {
            return pushed;
        }

        return out.TryAppend(bytes);
    }

    uint32 version = 1;
    ErrorCode keyError = ErrorCode::None;
    ChildMode childMode = ChildMode::Cook;
    mutable uint32 calls = 0;
    mutable bool inputOk = true;
    mutable TypeId childCookerType{};
};

// 편집 행 없이도 쿠킹하는 쿠커다. 쿠킹 byte = {CookedTag, 경로...}이다. 행이 없는 노드의 입력(빈
// 행, NoRow 색인, 키, 노드)을 확인해 inputOk에 모은다.
class SourcelessCooker final : public LevelComponentDataCooker {
public:
    bool CooksWithoutEditData() const noexcept override {
        return true;
    }

    Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry&,
                               const AssetIndex&) const noexcept override {
        writer.WriteU32(1);
        return writer.Error();
    }

    Result<void> WriteComponentKey(NuggetKeyWriter& writer,
                                   const LevelComponentCookInput& input) const noexcept override {
        writer.WriteString(input.row->subPath);
        return writer.Error();
    }

    Result<void> CookComponent(CookContext& context, const LevelComponentCookInput& input,
                               Array<uint8>& out) const noexcept override {
        const LevelComponentCookRow& row = *input.row;
        auto lease = input.registry->AcquireType(input.access, input.node);
        inputOk = inputOk && lease && lease.Value().Schema().id == row.type &&
                  input.Find(row.entity, row.subPath) == &row &&
                  input.cookerType == GeneratedType<CookedPayloadComponent>::Id() &&
                  NamesNode(*context.allocator, input);
        if (input.rowIndex == LevelComponentDataNoRow) {
            ++withoutRow;
            inputOk = inputOk && row.bytes.IsEmpty() && row.hash == ContentHash{};
        } else {
            ++withRow;
            inputOk = inputOk && !row.bytes.IsEmpty();
        }

        if (auto pushed = out.TryPushBack(CookedTag); !pushed) {
            return pushed;
        }

        return out.TryAppend(Span<const uint8>(reinterpret_cast<const uint8*>(row.subPath.Data()),
                                               row.subPath.ByteCount()));
    }

    mutable uint32 withRow = 0;
    mutable uint32 withoutRow = 0;
    mutable bool inputOk = true;

private:
    // 노드에서 만든 키가 행의 키와 같고, 그 키가 다시 노드를 찾는지다.
    static bool NamesNode(Allocator& allocator, const LevelComponentCookInput& input) noexcept {
        auto made = MakeLevelEntityRef(allocator, *input.registry, input.access, input.node);
        if (!made || made.Value().entity != input.row->entity ||
            !(made.Value().subPath.View() == input.row->subPath)) {
            return false;
        }

        ObjectHandle actor = input.node;
        Guid entity{};
        while (!actor.IsNull() && entity == Guid{}) {
            auto outer = input.registry->GetOuter(input.access, actor);
            actor = outer ? outer.Value() : ObjectHandle{};
            auto borrowed = input.registry->Resolve<Actor>(input.access, actor);
            auto value =
                borrowed ? borrowed.Value().Get() : Result<Actor*>::Failure(borrowed.Error());
            if (value) {
                entity = value.Value()->GetEntityGuid();
            }
        }

        const LevelEntityActor table[] = {{entity, actor}};
        return FindLevelEntityNode(*input.registry, input.access,
                                   Span<const LevelEntityActor>(table, 1),
                                   made.Value()) == input.node;
    }
};

// 메시지에 needle이 든 로그 수를 센다(needle이 null이면 Error 수준 로그를 센다).
class ComponentCookLogCounter final : public RuntimeLogSink {
public:
    explicit ComponentCookLogCounter(const char* text) noexcept : needle(text) {
    }

    Result<void> Write(const LogEvent& event) noexcept override {
        if (needle == nullptr) {
            count += event.level == LogLevel::Error ? 1 : 0;
            return Result<void>::Success();
        }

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

// 시험 구간 동안 쿠커 없는 형 Info·버린 행 Info·Error 로그를 센다.
struct ComponentCookLogs {
    ComponentCookLogs() noexcept
        : uncooked("has no cooker"), dropped("not in the cooked body"), errors(nullptr),
          logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(uncooked).IsOk() &&
                  logs.AddSink(dropped).IsOk() && logs.AddSink(errors).IsOk();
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

    void Reset() noexcept {
        Pump();
        uncooked.count = 0;
        dropped.count = 0;
        errors.count = 0;
    }

    ComponentCookLogCounter uncooked;
    ComponentCookLogCounter dropped;
    ComponentCookLogCounter errors;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

template <class T>
bool SetPayload(World& world, ObjectHandle node, Span<const uint8> bytes) noexcept {
    auto set = world.With<T>(node, [&](T& value) noexcept {
        value.payload.Clear();
        return value.payload.TryAppend(bytes);
    });
    return set.IsOk();
}

// 쿠킹 한 번의 출력이다.
struct ComponentCookOut {
    explicit ComponentCookOut(Allocator& allocator) noexcept
        : sink(allocator), sidecar(allocator), warnings(allocator) {
    }

    MemoryPackageSink sink;
    MemoryPackageSink sidecar;
    AssetDiagnostic failure;
    Array<CookDiagnostic> warnings;
};

// 읽을 때마다 같은 버퍼를 다시 쓰는 bulk 원본이다(PackageBulkSource 계약 — 반환 span은 다음 읽기
// 까지만 유효하다. 처리기가 앞 span을 계속 쓰면 다른 byte를 본다).
class ReusedBufferBulkSource final : public PackageBulkSource {
public:
    ReusedBufferBulkSource(Allocator& allocator, PackageBulkSource& source) noexcept
        : source_(&source), buffer_(allocator) {
    }

    Result<Span<const uint8>> ReadBulk(const BulkDataRef& ref) noexcept override {
        auto read = source_->ReadBulk(ref);
        if (!read) {
            return read;
        }

        buffer_.Clear();
        if (auto copied = buffer_.TryAppend(read.Value()); !copied) {
            return Result<Span<const uint8>>::Failure(copied.Error());
        }

        return Result<Span<const uint8>>::Success(buffer_.View());
    }

    PackageBulkPlacement Placement(const BulkDataRef& ref) const noexcept override {
        return source_->Placement(ref);
    }

private:
    PackageBulkSource* source_;
    Array<uint8> buffer_;
};

// 레벨 패키지 하나를 가진 에디터 집합과 쿠킹 문맥이다.
struct ComponentCookScene {
    explicit ComponentCookScene(const char* tag) noexcept
        : root(tag), project(env.allocator, root.Root()), hooks(env.allocator, env.types),
          profile(env.allocator) {
    }

    // carriedInner면 NativePayloadObject Inner를 강한 참조(inner)로도 둔다(본문에 실림).
    bool Start(bool carriedInner) noexcept {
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
        auto path = ParseLogicalPath(env.allocator, "/Game/Maps/ComponentCook");
        if (!path ||
            !NewLevelAsset(env.allocator, *set, env.types, path.Value(),
                           FixedId(ComponentLevelId)) ||
            !SaveShape(carriedInner)) {
            return false;
        }

        const EditorPackageInfo* info = set->Find(FixedId(ComponentLevelId));
        auto entry = project.index.FindById(FixedId(ComponentLevelId));
        if (info == nullptr || !entry) {
            return false;
        }

        package = info->package;
        store = info->store;
        indexEntry = entry.Value();
        auto representative = set->Registry().FindChild(set->Access(), package, StringView());
        if (!representative) {
            return false;
        }

        asset = representative.Value();
        return true;
    }

    bool SaveShape(bool carriedInner) noexcept {
        WorldDesc desc;
        desc.name = "LevelComponentCook";
        desc.kind = WorldKind::Editor;
        desc.context = {0x4c434b43ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        World& world = *made.Value();
        auto opened = OpenLevel(env.allocator, *set, world, FixedId(ComponentLevelId));
        if (!opened) {
            return false;
        }

        SpawnParams params;
        params.level = opened.Value().level;
        auto holder = world.SpawnActorDeferred<SaveActor>(params);
        auto editorActor = world.SpawnActorDeferred<EditorMarkerActor>(params);
        if (!holder || !editorActor) {
            return false;
        }

        const ObjectHandle actor = holder.Value();
        auto a = world.AddComponent<CookedPayloadComponent>(actor);
        auto b = world.AddComponent<CookedPayloadChildComponent>(actor);
        auto c = world.AddComponent<CookedEditorPayloadComponent>(actor);
        auto d = world.AddComponent<NativePayloadComponent>(actor);
        auto d2 = world.AddComponent<NativePayloadComponent>(actor);
        auto e = world.AddComponent<CookedPayloadComponent>(actor);
        auto f = world.AddComponent<NativeInnerComponent>(actor);
        auto g = world.AddComponent<CookedPayloadComponent>(editorActor.Value());
        if (!a || !b || !c || !d || !d2 || !e || !f || !g) {
            return false;
        }

        if (!SetPayload<CookedPayloadComponent>(world, a.Value(),
                                                Span<const uint8>(PayloadA, sizeof(PayloadA))) ||
            !SetPayload<CookedPayloadChildComponent>(
                world, b.Value(), Span<const uint8>(PayloadB, sizeof(PayloadB))) ||
            !SetPayload<CookedEditorPayloadComponent>(
                world, c.Value(), Span<const uint8>(PayloadC, sizeof(PayloadC))) ||
            !SetPayload<NativePayloadComponent>(world, d.Value(),
                                                Span<const uint8>(PayloadD, sizeof(PayloadD))) ||
            !SetPayload<NativePayloadComponent>(world, d2.Value(),
                                                Span<const uint8>(PayloadD, sizeof(PayloadD))) ||
            !SetPayload<CookedPayloadComponent>(world, g.Value(),
                                                Span<const uint8>(PayloadG, sizeof(PayloadG))) ||
            !world.FinishSpawning(actor) || !world.FinishSpawning(editorActor.Value())) {
            return false;
        }

        // F: EditorOnly 필드로만 닿는 Inner(와 carriedInner면 실리는 Inner).
        const StringView names[] = {"EditorInner", "Inner"};
        const Span<const uint8> payloads[] = {
            Span<const uint8>(PayloadF, sizeof(PayloadF)),
            Span<const uint8>(PayloadInner, sizeof(PayloadInner))};
        RootRef<NativePayloadObject> inners[2];
        const usize innerCount = carriedInner ? 2 : 1;
        for (usize index = 0; index < innerCount; ++index) {
            auto object = world.Objects().NewObject<NativePayloadObject>(
                world.Access(), ObjectTypeIdOf<NativePayloadObject>(), f.Value(), names[index]);
            if (!object) {
                return false;
            }

            inners[index] = Move(object.Value());
            if (!SetPayload<NativePayloadObject>(world, inners[index].Handle(), payloads[index])) {
                return false;
            }
        }

        auto linked =
            world.With<NativeInnerComponent>(f.Value(), [&](NativeInnerComponent& value) noexcept {
                auto set = world.Objects().SetReference(world.Access(), f.Value(),
                                                        value.editorInner, inners[0].Handle());
                if (set && carriedInner) {
                    set = world.Objects().SetReference(world.Access(), f.Value(), value.inner,
                                                       inners[1].Handle());
                }

                return set;
            });
        if (!linked) {
            return false;
        }

        return SaveLevel(env.allocator, *set, lock, world, opened.Value().level,
                         FixedId(ComponentLevelId))
            .IsOk();
    }

    // 에디터 LevelAsset 값이다(쓰기 — 시험이 행을 잠깐 고친다).
    LevelAsset* Editor() noexcept {
        auto borrowed = set->Registry().ResolveForWrite<LevelAsset>(set->Access(), asset);
        if (!borrowed) {
            return nullptr;
        }

        auto pointer = borrowed.Value().Get();
        return pointer ? pointer.Value() : nullptr;
    }

    // 에디터 행 가운데 type 형이고 경로가 tail로 끝나는 첫 행 색인이다(없으면 행 수).
    usize RowOf(TypeId type, StringView tail) noexcept {
        const LevelAsset* level = Editor();
        if (level == nullptr) {
            return 0;
        }

        for (usize index = 0; index < level->componentData.Size(); ++index) {
            const LevelComponentData& row = level->componentData[index];
            const StringView path = row.subPath.View();
            const bool tailed = path.ByteCount() >= tail.ByteCount() &&
                                memcmp(path.Data() + path.ByteCount() - tail.ByteCount(),
                                       tail.Data(), tail.ByteCount()) == 0;
            if (row.type == type && tailed) {
                return index;
            }
        }

        return level->componentData.Size();
    }

    // sidecar면 Sidecar 배치 bulk를 out.sidecar에 쓴다(아니면 패키지 안 — 서버 프로필). source가
    // 있으면 그것을 에디터 bulk 원본으로 쓴다.
    Result<void> Cook(const LevelCookProcessor& processor, ComponentCookOut& out, bool sidecar,
                      CookBulkCodec codec, PackageBulkSource* source) noexcept {
        profile.bulkCodec = codec;
        uint64 opens = 0;
        EditorDependencyOpener opener(*set, opens);
        CookContext context;
        context.allocator = &env.allocator;
        context.registry = &set->Registry();
        context.access = set->Registry().OwnerAccess();
        context.package = package;
        context.entry = indexEntry;
        context.index = &project.index;
        context.hooks = &hooks;
        context.profile = &profile;
        context.cookerVersion = 1;
        context.bulkSource = source != nullptr ? source : store;
        context.sink = &out.sink;
        context.sidecar = sidecar ? &out.sidecar : nullptr;
        context.failure = &out.failure;
        context.dependencies = &opener;
        context.warnings = &out.warnings;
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
    ObjectHandle asset{};
    PackageBulkSource* store = nullptr;
    const AssetIndexEntry* indexEntry = nullptr;
};

// 에디터 payload에서 기대하는 쿠킹 byte다({CookedTag, 판, payload...}).
bool ExpectedCooked(Span<const uint8> payload, Array<uint8>& out) noexcept {
    out.Clear();
    const uint8 head[] = {CookedTag, world_fixture::NativePayloadVersion};
    return out.TryAppend(Span<const uint8>(head, sizeof(head))).IsOk() &&
           out.TryAppend(payload).IsOk();
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

// 쿠킹 행 배치다.
enum class RowPlacement : uint8 {
    // sidecar·Zstd frame.
    SidecarZstd,
    // sidecar·codec None.
    SidecarRaw,
    // 패키지 안(서버 프로필)·codec None.
    InPackage,
};

// 쿠킹 레벨을 새 Registry로 읽어 행 2개(A·B — 키 순, 형·hash·codec·배치·byte)를 본다.
void CheckCookedRows(ComponentCookScene& scene, uint64 serial, const ComponentCookOut& out,
                     RowPlacement placement) noexcept {
    UniquePtr<ObjectRegistry> registry = MakeLoadRegistry(scene.env, serial);
    REQUIRE(registry.Get() != nullptr);
    LoadedCookedLevel loaded;
    REQUIRE(LoadCooked(scene.env, *registry, out.sink.Bytes(), loaded));
    const LevelAsset* cooked = Pointer<LevelAsset>(*registry, loaded.asset);
    REQUIRE(cooked != nullptr);
    REQUIRE(cooked->componentData.Size() == CookedRows);
    CHECK(LevelComponentDataLess(cooked->componentData[0], cooked->componentData[1]));

    const LevelAsset* editor = scene.Editor();
    REQUIRE(editor != nullptr);
    const bool packed = placement == RowPlacement::SidecarZstd;
    Array<uint8> bytes(scene.env.allocator);
    Array<uint8> expected(scene.env.allocator);
    uint32 seenBase = 0;
    uint32 seenChild = 0;
    for (const LevelComponentData& row : cooked->componentData) {
        // 에디터 행과 같은 키가 있다.
        CHECK(FindLevelComponentData(editor->componentData.View(), row.entity,
                                     row.subPath.View()) != nullptr);
        bool inPackage = false;
        REQUIRE(CookedBulkBytes(scene.env, *registry, loaded, out.sink.Bytes(), out.sidecar.Bytes(),
                                row.data, row.codec, row.rawBytes, bytes, inPackage));
        CHECK(inPackage == (placement == RowPlacement::InPackage));
        CHECK(row.hash == ContentHasher::Hash(bytes.View()));
        CHECK(row.codec == (packed ? WorldBodyCodec::Zstd : WorldBodyCodec::None));
        CHECK(row.rawBytes == (packed ? bytes.Size() : 0));
        if (row.type == GeneratedType<CookedPayloadComponent>::Id()) {
            ++seenBase;
            REQUIRE(ExpectedCooked(Span<const uint8>(PayloadA, sizeof(PayloadA)), expected));
        } else {
            CHECK(row.type == GeneratedType<CookedPayloadChildComponent>::Id());
            ++seenChild;
            REQUIRE(ExpectedCooked(Span<const uint8>(PayloadB, sizeof(PayloadB)), expected));
        }

        CHECK(SameBytes(bytes.View(), expected.View()));
    }

    CHECK(seenBase == 1 && seenChild == 1);
}

// 실패 진단을 본다.
void CheckFailure(const AssetDiagnostic& failure, ErrorCode error, AssetDiagnosticCode code,
                  uint64 detail, AssetId related) noexcept {
    CHECK(failure.error == error);
    CHECK(failure.code == code);
    CHECK(failure.asset == FixedId(ComponentLevelId));
    CHECK(failure.detail == detail);
    CHECK(failure.related == related);
}

} // namespace

// 쿠커 형의 행이 쿠킹되어 sidecar(Zstd·None)·패키지 안(서버 프로필)에 실린다: 파생은 base 쿠커로,
// EditorOnly 클래스·EditorOnly Actor 아래·EditorOnly 필드로만 닿는 객체의 행은 버림(Info 한 줄),
// 쿠커 없는 형 Info 형마다 하나, 빈 쿠킹 byte는 행 없음. 다시 쿠킹하면 같은 byte이고, 읽을 때마다
// 버퍼를 다시 쓰는 bulk 원본으로도 같은 byte이며, 에디터 행은 그대로다.
TEST(LevelCook_ComponentDataCooked) {
    ComponentCookScene scene("level-component-cook");
    REQUIRE(scene.Start(false));
    REQUIRE(scene.Editor() != nullptr && scene.Editor()->componentData.Size() == EditorRows);
    RecordingCooker cooker;
    LevelCookProcessor processor(scene.env.allocator);
    // 레벨은 언어별 에셋 판을 가질 수 없다(Docs/Design/Localization 6.5절 LZ5d2c).
    CHECK(!processor.AcceptsLocalizedVariants());
    REQUIRE(processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker));
    // EditorOnly 필드로만 닿는 Inner의 형에도 건다(hook이 없지만 실리지 않으므로 거부가 없다).
    REQUIRE(processor.AddComponentDataCooker(GeneratedType<NativePayloadObject>::Id(), cooker));

    ComponentCookLogs logs;
    REQUIRE(logs.started);
    logs.Reset();
    ComponentCookOut first(scene.env.allocator);
    REQUIRE(scene.Cook(processor, first, true, CookBulkCodec::Zstd, nullptr));
    logs.Pump();
    // A·B·E가 쿠커에 간다(E는 빈 byte — 행 없음). B는 base 쿠커다.
    CHECK(cooker.calls == 3);
    CHECK(cooker.inputOk);
    CHECK(cooker.childCookerType == GeneratedType<CookedPayloadComponent>::Id());
    CHECK(logs.uncooked.count == 1);
    CHECK(logs.dropped.count == 1);
    CHECK(logs.errors.count == 0);
    CHECK(first.failure.error == ErrorCode::None);
    CheckCookedRows(scene, 1, first, RowPlacement::SidecarZstd);

    // 결정성: 다시 쿠킹하면 같은 byte다.
    ComponentCookOut second(scene.env.allocator);
    REQUIRE(scene.Cook(processor, second, true, CookBulkCodec::Zstd, nullptr));
    CHECK(SameBytes(second.sink.Bytes(), first.sink.Bytes()));
    CHECK(SameBytes(second.sidecar.Bytes(), first.sidecar.Bytes()));

    // 읽을 때마다 같은 버퍼를 다시 쓰는 원본(에디터 본문 codec None)으로도 같은 byte다.
    {
        ReusedBufferBulkSource reused(scene.env.allocator, *scene.store);
        ComponentCookOut shared(scene.env.allocator);
        REQUIRE(scene.Cook(processor, shared, true, CookBulkCodec::Zstd, &reused));
        CHECK(SameBytes(shared.sink.Bytes(), first.sink.Bytes()));
        CHECK(SameBytes(shared.sidecar.Bytes(), first.sidecar.Bytes()));
    }

    // sidecar·codec None: 행은 sidecar에 있고 codec None·rawBytes 0이다.
    ComponentCookOut raw(scene.env.allocator);
    REQUIRE(scene.Cook(processor, raw, true, CookBulkCodec::None, nullptr));
    CheckCookedRows(scene, 2, raw, RowPlacement::SidecarRaw);

    // 서버 프로필(sidecar 없음): 행이 패키지 안이고 codec None이다.
    ComponentCookOut server(scene.env.allocator);
    REQUIRE(scene.Cook(processor, server, false, CookBulkCodec::Zstd, nullptr));
    CHECK(server.sidecar.Bytes().IsEmpty());
    CheckCookedRows(scene, 3, server, RowPlacement::InPackage);

    // 에디터 행은 그대로다.
    const LevelAsset* editor = scene.Editor();
    REQUIRE(editor != nullptr);
    CHECK(editor->componentData.Size() == EditorRows);
}

// CooksWithoutEditData를 준 쿠커의 형은 편집 행이 없는 노드도 한 번씩 쿠킹한다(7.4절). 행이 있는
// 노드는 그 행으로 한 번만 쿠킹하고, 본문에 실리지 않는 노드(EditorOnly 클래스 C, EditorOnly Actor
// 아래 G)와 쿠커가 없는 형은 만들지 않는다. 행이 모두 있을 때와 하나도 없을 때의 쿠킹 byte가 같다.
TEST(LevelCook_ComponentDataWithoutEditRows) {
    ComponentCookScene scene("level-component-cook-sourceless");
    REQUIRE(scene.Start(false));
    ComponentCookOut full(scene.env.allocator);
    {
        SourcelessCooker cooker;
        LevelCookProcessor processor(scene.env.allocator);
        REQUIRE(
            processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker));
        REQUIRE(scene.Cook(processor, full, true, CookBulkCodec::Zstd, nullptr));
        CHECK(cooker.withRow == 3u && cooker.withoutRow == 0u && cooker.inputOk);
    }

    // 파생 컴포넌트(B)의 행만 없다.
    LevelAsset* editor = scene.Editor();
    REQUIRE(editor != nullptr);
    const usize childRow =
        scene.RowOf(GeneratedType<CookedPayloadChildComponent>::Id(), StringView());
    REQUIRE(childRow < editor->componentData.Size());
    REQUIRE(editor->componentData.TryRemoveAt(childRow, 1));
    {
        SourcelessCooker cooker;
        LevelCookProcessor processor(scene.env.allocator);
        REQUIRE(
            processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker));
        ComponentCookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(processor, out, true, CookBulkCodec::Zstd, nullptr));
        CHECK(cooker.withRow == 2u && cooker.withoutRow == 1u && cooker.inputOk);
        CHECK(SameBytes(out.sidecar.Bytes(), full.sidecar.Bytes()));
    }

    // 행이 하나도 없다.
    editor = scene.Editor();
    REQUIRE(editor != nullptr);
    editor->componentData.Clear();
    SourcelessCooker cooker;
    LevelCookProcessor processor(scene.env.allocator);
    REQUIRE(processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker));
    ComponentCookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(processor, out, true, CookBulkCodec::Zstd, nullptr));
    CHECK(cooker.withRow == 0u && cooker.withoutRow == 3u && cooker.inputOk);
    CHECK(SameBytes(out.sidecar.Bytes(), full.sidecar.Bytes()));

    UniquePtr<ObjectRegistry> registry = MakeLoadRegistry(scene.env, 1);
    REQUIRE(registry.Get() != nullptr);
    LoadedCookedLevel loaded;
    REQUIRE(LoadCooked(scene.env, *registry, out.sink.Bytes(), loaded));
    const LevelAsset* cooked = Pointer<LevelAsset>(*registry, loaded.asset);
    REQUIRE(cooked != nullptr && cooked->componentData.Size() == 3u);
    Array<uint8> bytes(scene.env.allocator);
    for (usize index = 0; index < cooked->componentData.Size(); ++index) {
        const LevelComponentData& row = cooked->componentData[index];
        CHECK(index == 0 || LevelComponentDataLess(cooked->componentData[index - 1], row));
        bool inPackage = false;
        REQUIRE(CookedBulkBytes(scene.env, *registry, loaded, out.sink.Bytes(), out.sidecar.Bytes(),
                                row.data, row.codec, row.rawBytes, bytes, inPackage));
        const StringView path = row.subPath.View();
        REQUIRE(bytes.Size() == path.ByteCount() + 1);
        CHECK(bytes[0] == CookedTag);
        CHECK(memcmp(bytes.Data() + 1, path.Data(), path.ByteCount()) == 0);
    }

    // 행 없이 쿠킹하지 않는 쿠커는 불리지 않는다.
    RecordingCooker recording;
    LevelCookProcessor plain(scene.env.allocator);
    REQUIRE(plain.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), recording));
    ComponentCookOut none(scene.env.allocator);
    REQUIRE(scene.Cook(plain, none, true, CookBulkCodec::Zstd, nullptr));
    CHECK(recording.calls == 0u);
}

// 쿠커 진단 규칙: 쿠커가 둔 진단(error·related)은 남고, 진단 없는 실패는 처리기 진단(code None·
// related 없음), code만 둔 실패는 그 code에 error를 맞추며, 진단을 두고 성공하면 진단이 비워진다.
// 모두 asset = 레벨, detail = 행 색인, 처리기 Error 로그 하나다.
TEST(LevelCook_ComponentDataCookerDiagnostics) {
    ComponentCookScene scene("level-component-cook-diagnostics");
    REQUIRE(scene.Start(false));
    RecordingCooker cooker;
    LevelCookProcessor processor(scene.env.allocator);
    REQUIRE(processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker));
    const usize childRow =
        scene.RowOf(GeneratedType<CookedPayloadChildComponent>::Id(), StringView());
    REQUIRE(childRow < EditorRows);
    ComponentCookLogs logs;
    REQUIRE(logs.started);

    const struct {
        ChildMode mode;
        AssetDiagnosticCode code;
        AssetId related;
    } failures[] = {
        {ChildMode::DiagnosedFailure, AssetDiagnosticCode::None, FixedId(CookerRelatedId)},
        {ChildMode::SilentFailure, AssetDiagnosticCode::None, AssetId{}},
        {ChildMode::CodeOnlyFailure, AssetDiagnosticCode::MissingDependency, AssetId{}},
    };
    for (const auto& failure : failures) {
        cooker.childMode = failure.mode;
        logs.Reset();
        ComponentCookOut out(scene.env.allocator);
        CHECK(scene.Cook(processor, out, true, CookBulkCodec::Zstd, nullptr).Error() ==
              CookerError);
        logs.Pump();
        CheckFailure(out.failure, CookerError, failure.code, childRow, failure.related);
        CHECK(logs.errors.count == 1);
        CHECK(scene.Editor()->componentData.Size() == EditorRows);
    }

    cooker.childMode = ChildMode::DiagnosedSuccess;
    cooker.inputOk = true;
    logs.Reset();
    ComponentCookOut out(scene.env.allocator);
    REQUIRE(scene.Cook(processor, out, true, CookBulkCodec::Zstd, nullptr));
    logs.Pump();
    CHECK(out.failure.error == ErrorCode::None);
    CHECK(out.failure.related == AssetId{});
    CHECK(logs.errors.count == 0);
    // 다음 행 쿠커는 비워진 진단을 받았다.
    CHECK(cooker.inputOk);
}

// 거부: 쿠커 형에 런타임 hook 없음 Unsupported(다단 base 사슬로 찾은 쿠커도), 노드 형 다름·고아
// 행(entity 없음·경로 없음)·행 읽기 실패 진단 CorruptPackage(detail 행 색인), 표 위반 진단
// CorruptPackage(detail NoRow). 모두 Error 로그이고 고친 값을 되돌리면 다시 쿠킹된다. Strip된
// 노드의 행은 형이 달라도 버린다. 쿠커가 하나도 없으면 행을 읽지도 검사하지도 않는다. base와 파생
// 모두 쿠커가 있으면 파생 쿠커다.
TEST(LevelCook_ComponentDataRefusals) {
    ComponentCookLogs logs;
    REQUIRE(logs.started);
    ComponentCookScene scene("level-component-cook-refusals");
    REQUIRE(scene.Start(true));
    REQUIRE(scene.Editor()->componentData.Size() == EditorRows + 1);
    const usize rows = EditorRows + 1;
    RecordingCooker cooker;
    {
        // 실린 Inner(NativePayloadObject)의 형에는 ReadCookedLevelData가 없다.
        LevelCookProcessor processor(scene.env.allocator);
        REQUIRE(processor.AddComponentDataCooker(GeneratedType<NativePayloadObject>::Id(), cooker));
        const usize innerRow = scene.RowOf(GeneratedType<NativePayloadObject>::Id(), ".Inner");
        REQUIRE(innerRow < rows);
        logs.Reset();
        ComponentCookOut out(scene.env.allocator);
        CHECK(scene.Cook(processor, out, true, CookBulkCodec::Zstd, nullptr).Error() ==
              ErrorCode::Unsupported);
        logs.Pump();
        CheckFailure(out.failure, ErrorCode::Unsupported, AssetDiagnosticCode::None, innerRow,
                     AssetId{});
        CHECK(logs.errors.count == 1);
    }

    {
        // Component에 건 쿠커는 NativePayloadComponent에 두 단을 올라가 걸린다 — hook이 없다.
        LevelCookProcessor processor(scene.env.allocator);
        REQUIRE(processor.AddComponentDataCooker(GeneratedType<Component>::Id(), cooker));
        const usize payloadRow =
            scene.RowOf(GeneratedType<NativePayloadComponent>::Id(), StringView());
        REQUIRE(payloadRow < rows);
        ComponentCookOut out(scene.env.allocator);
        CHECK(scene.Cook(processor, out, true, CookBulkCodec::Zstd, nullptr).Error() ==
              ErrorCode::Unsupported);
        CHECK(out.failure.detail == payloadRow);
    }

    {
        // base와 파생 모두 쿠커가 있으면 파생 쿠커가 파생 행을 쿠킹한다.
        RecordingCooker childCooker;
        LevelCookProcessor processor(scene.env.allocator);
        REQUIRE(
            processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker));
        REQUIRE(processor.AddComponentDataCooker(GeneratedType<CookedPayloadChildComponent>::Id(),
                                                 childCooker));
        cooker.calls = 0;
        ComponentCookOut out(scene.env.allocator);
        REQUIRE(scene.Cook(processor, out, true, CookBulkCodec::Zstd, nullptr));
        CHECK(childCooker.calls == 1);
        CHECK(childCooker.childCookerType == GeneratedType<CookedPayloadChildComponent>::Id());
        CHECK(cooker.calls == 2);
    }

    LevelCookProcessor processor(scene.env.allocator);
    REQUIRE(processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker));
    LevelCookProcessor uncooked(scene.env.allocator);
    const usize childRow =
        scene.RowOf(GeneratedType<CookedPayloadChildComponent>::Id(), StringView());
    const usize editorRow =
        scene.RowOf(GeneratedType<CookedEditorPayloadComponent>::Id(), StringView());
    REQUIRE(childRow < rows && editorRow < rows);
    // 노드 형 다름: 실린 행은 CorruptPackage, Strip된 노드의 행은 버린다.
    {
        LevelAsset* editor = scene.Editor();
        REQUIRE(editor != nullptr);
        editor->componentData[childRow].type = GeneratedType<CookedPayloadComponent>::Id();
        logs.Reset();
        ComponentCookOut out(scene.env.allocator);
        CHECK(scene.Cook(processor, out, true, CookBulkCodec::Zstd, nullptr).Error() ==
              ErrorCode::CorruptData);
        logs.Pump();
        CheckFailure(out.failure, ErrorCode::CorruptData, AssetDiagnosticCode::CorruptPackage,
                     childRow, AssetId{});
        CHECK(logs.errors.count == 1);
        // 쿠커가 없으면 행을 보지 않는다.
        ComponentCookOut skipped(scene.env.allocator);
        CHECK(scene.Cook(uncooked, skipped, true, CookBulkCodec::Zstd, nullptr));
        editor = scene.Editor();
        REQUIRE(editor != nullptr);
        editor->componentData[childRow].type = GeneratedType<CookedPayloadChildComponent>::Id();

        editor->componentData[editorRow].type = GeneratedType<CookedPayloadComponent>::Id();
        ComponentCookOut stripped(scene.env.allocator);
        CHECK(scene.Cook(processor, stripped, true, CookBulkCodec::Zstd, nullptr));
        editor = scene.Editor();
        REQUIRE(editor != nullptr);
        editor->componentData[editorRow].type = GeneratedType<CookedEditorPayloadComponent>::Id();
    }

    // 고아 행: 맨 뒤 행의 entity를 레벨에 없는 값으로, 또는 경로를 풀리지 않는 값으로 바꾼다(키
    // 순을 지킨다).
    {
        LevelAsset* editor = scene.Editor();
        REQUIRE(editor != nullptr);
        const usize last = editor->componentData.Size() - 1;
        const Guid savedEntity = editor->componentData[last].entity;
        String savedPath(scene.env.allocator);
        REQUIRE(savedPath.TryAssign(editor->componentData[last].subPath.View()));
        for (uint32 variant = 0; variant < 2; ++variant) {
            editor = scene.Editor();
            REQUIRE(editor != nullptr);
            if (variant == 0) {
                editor->componentData[last].entity = LastEntity;
            } else {
                REQUIRE(editor->componentData[last].subPath.TryAppend("Missing"));
            }

            logs.Reset();
            ComponentCookOut out(scene.env.allocator);
            CHECK(scene.Cook(processor, out, true, CookBulkCodec::Zstd, nullptr).Error() ==
                  ErrorCode::CorruptData);
            logs.Pump();
            CheckFailure(out.failure, ErrorCode::CorruptData, AssetDiagnosticCode::CorruptPackage,
                         last, AssetId{});
            CHECK(logs.errors.count == 1);
            editor = scene.Editor();
            REQUIRE(editor != nullptr);
            editor->componentData[last].entity = savedEntity;
            REQUIRE(editor->componentData[last].subPath.TryAssign(savedPath.View()));
        }
    }

    // 행 읽기 실패: 없는 bulk를 가리킨다(쿠커가 없으면 읽지 않아 쿠킹된다).
    {
        LevelAsset* editor = scene.Editor();
        REQUIRE(editor != nullptr);
        const usize row = scene.RowOf(GeneratedType<NativePayloadComponent>::Id(), StringView());
        REQUIRE(row < rows);
        editor = scene.Editor();
        REQUIRE(editor != nullptr);
        const BulkDataRef saved = editor->componentData[row].data;
        REQUIRE(!saved.IsEmpty());
        editor->componentData[row].data.bulkId = 0x7fff;
        logs.Reset();
        ComponentCookOut out(scene.env.allocator);
        CHECK(!scene.Cook(processor, out, true, CookBulkCodec::Zstd, nullptr));
        logs.Pump();
        CHECK(out.failure.code == AssetDiagnosticCode::CorruptPackage);
        CHECK(out.failure.detail == row);
        CHECK(logs.errors.count == 1);
        ComponentCookOut skipped(scene.env.allocator);
        CHECK(scene.Cook(uncooked, skipped, true, CookBulkCodec::Zstd, nullptr));
        editor = scene.Editor();
        REQUIRE(editor != nullptr);
        editor->componentData[row].data = saved;
    }

    // 표 위반: 두 행이 같은 키다(detail NoRow, Error 로그 하나). entity Guid는 실행마다 달라 Actor
    // 둘의 행 순서가 바뀌므로 같은 entity의 이웃 행 둘을 찾는다.
    {
        LevelAsset* editor = scene.Editor();
        REQUIRE(editor != nullptr && editor->componentData.Size() > 1);
        usize pair = editor->componentData.Size();
        for (usize index = 0; index + 1 < editor->componentData.Size(); ++index) {
            if (pair == editor->componentData.Size() &&
                editor->componentData[index].entity == editor->componentData[index + 1].entity) {
                pair = index;
            }
        }

        REQUIRE(pair + 1 < editor->componentData.Size());
        String saved(scene.env.allocator);
        REQUIRE(saved.TryAssign(editor->componentData[pair + 1].subPath.View()));
        REQUIRE(editor->componentData[pair + 1].subPath.TryAssign(
            editor->componentData[pair].subPath.View()));
        logs.Reset();
        ComponentCookOut out(scene.env.allocator);
        CHECK(!scene.Cook(processor, out, true, CookBulkCodec::Zstd, nullptr));
        logs.Pump();
        CheckFailure(out.failure, ErrorCode::CorruptData, AssetDiagnosticCode::CorruptPackage,
                     LevelComponentDataNoRow, AssetId{});
        CHECK(logs.errors.count == 1);
        editor = scene.Editor();
        REQUIRE(editor != nullptr);
        REQUIRE(editor->componentData[pair + 1].subPath.TryAssign(saved.View()));
    }

    // 고친 값을 되돌리면 다시 쿠킹된다.
    ComponentCookOut out(scene.env.allocator);
    CHECK(scene.Cook(processor, out, true, CookBulkCodec::Zstd, nullptr));
}

// 등록(0 형 InvalidArgument·같은 형 AlreadyExists)과 cookKey 입력: 쿠커가 있으면 키가 바뀌고,
// 쿠커 판(WriteLevelKey)이 바뀌면 바뀌며, 등록 순서와 무관하고, WriteLevelKey 오류는 키 유도
// 오류다.
TEST(LevelCook_ComponentDataCookerKey) {
    AssetEnv env;
    REQUIRE(env.Ready());
    REQUIRE(RegisterWorldTypes(env.modules));
    REQUIRE(RegisterLevelAssetsTypes(env.modules));
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
    TempProject root("level-component-cook-key");
    REQUIRE(root.made);
    Project project(env.allocator, root.Root());
    REQUIRE(project.ready && project.Rebuild());
    AssetIndexEntry entry(env.allocator);
    DefaultCookProcessor fallback;
    CookProcessorTable table(env.allocator, env.types, fallback);
    LevelCookProcessor processor(env.allocator);
    REQUIRE(RegisterLevelCookProcessor(&processor, table));
    auto derive = [&](const LevelCookProcessor& from, ContentHash& out) noexcept {
        NuggetKeyWriter writer;
        auto wrote = from.WriteDerivedKey(writer, entry, project.index);
        auto key = writer.Finish();
        if (!wrote || !wrote.Value() || !key) {
            return false;
        }

        out = key.Value();
        return true;
    };

    ContentHash bare{};
    REQUIRE(derive(processor, bare));
    RecordingCooker cooker;
    RecordingCooker childCooker;
    childCooker.version = 7;
    CHECK(processor.AddComponentDataCooker(TypeId{}, cooker).Error() == ErrorCode::InvalidArgument);
    REQUIRE(processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker));
    CHECK(processor.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker)
              .Error() == ErrorCode::AlreadyExists);
    ContentHash withCooker{};
    REQUIRE(derive(processor, withCooker));
    CHECK(withCooker != bare);
    cooker.version = 2;
    ContentHash bumped{};
    REQUIRE(derive(processor, bumped));
    CHECK(bumped != withCooker);
    cooker.version = 1;
    ContentHash again{};
    REQUIRE(derive(processor, again));
    CHECK(again == withCooker);

    // 등록 순서와 무관하다(TypeId 순).
    REQUIRE(processor.AddComponentDataCooker(GeneratedType<CookedPayloadChildComponent>::Id(),
                                             childCooker));
    LevelCookProcessor reversed(env.allocator);
    CookProcessorTable reversedTable(env.allocator, env.types, fallback);
    REQUIRE(RegisterLevelCookProcessor(&reversed, reversedTable));
    REQUIRE(reversed.AddComponentDataCooker(GeneratedType<CookedPayloadChildComponent>::Id(),
                                            childCooker));
    REQUIRE(reversed.AddComponentDataCooker(GeneratedType<CookedPayloadComponent>::Id(), cooker));
    ContentHash forward{};
    ContentHash backward{};
    REQUIRE(derive(processor, forward));
    REQUIRE(derive(reversed, backward));
    CHECK(forward == backward);
    CHECK(forward != withCooker);

    cooker.keyError = ErrorCode::IoError;
    NuggetKeyWriter writer;
    CHECK(processor.WriteDerivedKey(writer, entry, project.index).Error() == ErrorCode::IoError);
}

} // namespace level_component_cook_tests_file
