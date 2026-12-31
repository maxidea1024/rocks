#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/AssetDuplicateGroup.h>
#include <ContentHashing/ContentHasher.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/LevelComponentTable.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <Object/NativeEditData.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <WorldTestFixtures/NativeEditDataFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <string.h>

// 레벨 componentData 행 시험이다(Docs/Design/LevelPackage/07-ComponentData.ko.md 7.8절 TNR13a):
// 리플렉션 밖 native 편집 데이터(NativeEditDataPurpose::LevelSave)를 가진 Actor 자신·Component·
// Component 아래 Inner·0 byte Component를 저장하면 키 순 행이 되고, 새 집합으로 다시 열면 편입
// 전(등록 전)에 같은 byte가 읽힌다. 다시 저장은 바뀌지 않은 행의 bulk를 이어 쓰고 지운 Component
// 행을 뺀다. hook 쓰기 실패·Actor 밖 hook 객체는 저장을 거부하고, 배치가 펼친 Actor는 Warning만
// 남긴다. 레벨 사본은 행을 사본에만 쓰고 실패해도 저장소에 bulk를 남기지 않는다. 저장(Save)이
// 실패하면 다음 저장이 둔 행을 이어 쓴다. 선언 subobject Component 행도 같다. 열기 대조 실패(노드
// 없음·타입 다름·read hook 없음·bulk 읽기 실패·hook 거부·건너뛴 노드 없이 등록되지 않은 형)는
// Warning과 읽기 전용이고, 건너뛴 노드가 있을 때 등록되지 않은 형의 행·행 없는 노드는 Info다. 행
// 표 형식 오류는 CorruptPackage다. 타입 다른 행은 찾아 버린 뒤 저장할 수 있다(읽기 전용으로 연
// 집합은 닫은 뒤, 저장 실패는 메모리 행·dirty를 되돌린다). 복제·묶음 복제는 행 entity를 사본 Actor
// 값으로 바꾼다.
using namespace rocks;
using namespace rocks::editor_set_test;
using world_fixture::NativeInnerComponent;
using world_fixture::NativePayloadActor;
using world_fixture::NativePayloadComponent;
using world_fixture::NativePayloadObject;
using world_fixture::NativeSubobjectActor;
using world_fixture::SaveActor;
namespace level_component_data_tests_file {

namespace {

constexpr uint64 DataLevelId = 5430;
constexpr uint64 DataCopyId = 5431;
constexpr uint64 DataGroupCopyId = 5432;
// 저장 fixture의 Actor 수다(payload Component 둘을 가진 Actor, hook Actor, Inner를 가진 Actor).
constexpr uint32 DataActors = 3;
// 저장 fixture의 행 수다(payload·빈 Component, hook Actor, Inner).
constexpr usize DataRows = 4;
// 노드마다 다른 payload다.
constexpr uint8 ComponentBytes[] = {0x51, 0x52, 0x53};
constexpr uint8 ActorBytes[] = {0x61};
constexpr uint8 ChangedActorBytes[] = {0x62, 0x63};
constexpr uint8 InnerBytes[] = {0x71, 0x72};
// read hook이 거부하는 payload다(첫 byte가 poison).
constexpr uint8 PoisonBytes[] = {world_fixture::NativePayloadPoison, 0x01};
// 이 레벨에 없는 Actor entity다.
constexpr Guid StrangerEntity{0x5354524e47520000ull, 0x77};
// 등록되지 않은 형이다.
constexpr Guid UnknownRowType{0x554e4b4e4f574e00ull, 0x01};
// 저장소에 없는 bulk id다.
constexpr uint32 MissingBulkId = 0x7777;
// 고칠 때 바꾸는 subPath다(그 Actor 아래 이 이름의 객체는 없다).
constexpr StringView MissingSubPath = "Missing";
// 읽지 못한 Component의 read hook 수 자리다(어떤 실제 수와도 다르다).
constexpr uint32 UnreadComponent = 0xffffffffu;

bool RegisterComponentDataTypes(AssetEnv& env) noexcept {
    return env.Ready() && static_cast<bool>(RegisterWorldTypes(env.modules)) &&
           static_cast<bool>(RegisterLevelAssetsTypes(env.modules)) &&
           static_cast<bool>(generated::WorldTestFixtures::RegisterModuleTypes(env.modules));
}

// 시험 프로젝트(디스크 임시 루트 — 잠금 파일, Content는 메모리)와 레벨 hook 표·쓰기 잠금이다.
struct ComponentDataScene {
    explicit ComponentDataScene(const char* tag) noexcept
        : typed(RegisterComponentDataTypes(env)), root(tag), project(env.allocator, root.Root()),
          hooks(env.allocator, env.types), registration(RegisterLevelAssetHooks(hooks)) {
        config = Config(env, project);
        config.hooks = &hooks;
        ready = typed && root.made && project.ready && project.Rebuild() && registration.IsOk() &&
                static_cast<bool>(lock.Acquire(project.layout, 0));
    }

    AssetEnv env;
    bool typed = false;
    TempProject root;
    Project project;
    AssetTypeHookTable hooks;
    Result<AssetTypeHookRegistration> registration;
    EditorPackageSetConfig config;
    AssetDatabaseLock lock;
    bool ready = false;
};

UniquePtr<World> MakeDataWorld(AssetEnv& env, uint64 salt) noexcept {
    WorldDesc desc;
    desc.name = "LevelComponentData";
    desc.kind = WorldKind::Editor;
    desc.context = {0x4c434474ull, salt};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
    if (!made || !made.Value()->Initialize()) {
        return UniquePtr<World>();
    }

    return Move(made.Value());
}

// 메시지에 needle이 든 로그 수를 센다.
class ComponentDataLogCounter final : public RuntimeLogSink {
public:
    explicit ComponentDataLogCounter(const char* text) noexcept : needle(text) {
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

// 시험 구간 동안 componentData 로그를 종류별로 센다.
struct ComponentDataLogs {
    ComponentDataLogs() noexcept
        : notApplied("was not applied"), unregistered("belongs to unregistered type"),
          missing("but no saved row"), placed("placed objects come from their prefab"),
          notUnderActor("neither an actor nor under one"), dropped("is dropped"),
          corrupt("is corrupt:"), skippedActor("may be one of the skipped objects"),
          logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk();
        ComponentDataLogCounter* const all[] = {&notApplied, &unregistered,  &missing,
                                                &placed,     &notUnderActor, &dropped,
                                                &corrupt,    &skippedActor};
        for (ComponentDataLogCounter* counter : all) {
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

    // 쌓인 로그를 흘려보내고 수를 0으로 둔다.
    void Reset() noexcept {
        Pump();
        ComponentDataLogCounter* const all[] = {&notApplied, &unregistered,  &missing,
                                                &placed,     &notUnderActor, &dropped,
                                                &corrupt,    &skippedActor};
        for (ComponentDataLogCounter* counter : all) {
            counter->count = 0;
        }
    }

    ComponentDataLogCounter notApplied;
    ComponentDataLogCounter unregistered;
    ComponentDataLogCounter missing;
    ComponentDataLogCounter placed;
    ComponentDataLogCounter notUnderActor;
    ComponentDataLogCounter dropped;
    ComponentDataLogCounter corrupt;
    ComponentDataLogCounter skippedActor;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// 저장 fixture 레벨이다: holder(SaveActor — payload Component, 0 byte를 쓰는 empty Component),
// hookActor(NativePayloadActor — Actor 자신이 노드), innerHolder(SaveActor — NativeInnerComponent의
// inner가 가리키는 Inner "Inner"). *Ref는 저장 World에서 만든 노드 EntityRef다(행 키).
struct DataLevel {
    explicit DataLevel(Allocator& allocator) noexcept
        : holderRef(allocator), payloadRef(allocator), emptyRef(allocator), hookRef(allocator),
          innerRef(allocator) {
    }

    ObjectHandle level{};
    ObjectHandle holder{};
    ObjectHandle payload{};
    ObjectHandle empty{};
    ObjectHandle hookActor{};
    ObjectHandle innerHolder{};
    ObjectHandle innerComponent{};
    ObjectHandle inner{};
    EntityRef holderRef;
    EntityRef payloadRef;
    EntityRef emptyRef;
    EntityRef hookRef;
    EntityRef innerRef;
};

bool SetComponentPayload(World& world, ObjectHandle component, Span<const uint8> bytes,
                         ErrorCode failWrite, bool writeEmpty) noexcept {
    auto set =
        world.With<NativePayloadComponent>(component, [&](NativePayloadComponent& value) noexcept {
            value.failWrite = failWrite;
            value.writeEmpty = writeEmpty;
            value.payload.Clear();
            return value.payload.TryAppend(bytes);
        });
    return set.IsOk();
}

bool SetActorPayload(World& world, ObjectHandle actor, Span<const uint8> bytes) noexcept {
    auto set = world.With<NativePayloadActor>(actor, [&](NativePayloadActor& value) noexcept {
        value.payload.Clear();
        return value.payload.TryAppend(bytes);
    });
    return set.IsOk();
}

bool SetInnerPayload(World& world, ObjectHandle object, Span<const uint8> bytes) noexcept {
    auto set = world.With<NativePayloadObject>(object, [&](NativePayloadObject& value) noexcept {
        value.payload.Clear();
        return value.payload.TryAppend(bytes);
    });
    return set.IsOk();
}

// component의 inner 참조를 target으로 둔다.
bool LinkInner(World& world, ObjectHandle component, ObjectHandle target) noexcept {
    auto linked =
        world.With<NativeInnerComponent>(component, [&](NativeInnerComponent& value) noexcept {
            return world.Objects().SetReference(world.Access(), component, value.inner, target);
        });
    return linked.IsOk();
}

bool StoreEntityRef(Allocator& allocator, World& world, ObjectHandle node, ObjectHandle level,
                    EntityRef& out) noexcept {
    auto made = world.MakeEntityRef(allocator, node, level);
    if (!made) {
        return false;
    }

    out.entity = made.Value().entity;
    return out.subPath.TryAssign(made.Value().subPath.View()).IsOk();
}

bool BuildDataLevel(Allocator& allocator, World& world, ObjectHandle level,
                    DataLevel& out) noexcept {
    out.level = level;
    SpawnParams params;
    params.level = level;
    auto holder = world.SpawnActorDeferred<SaveActor>(params);
    if (!holder) {
        return false;
    }

    out.holder = holder.Value();
    auto payload = world.AddComponent<NativePayloadComponent>(out.holder);
    if (!payload) {
        return false;
    }

    out.payload = payload.Value();
    auto empty = world.AddComponent<NativePayloadComponent>(out.holder);
    if (!empty) {
        return false;
    }

    out.empty = empty.Value();
    if (!SetComponentPayload(world, out.payload,
                             Span<const uint8>(ComponentBytes, sizeof(ComponentBytes)),
                             ErrorCode::None, false) ||
        !SetComponentPayload(world, out.empty, Span<const uint8>(), ErrorCode::None, true) ||
        !world.FinishSpawning(out.holder)) {
        return false;
    }

    auto hook = world.SpawnActorDeferred<NativePayloadActor>(params);
    if (!hook) {
        return false;
    }

    out.hookActor = hook.Value();
    if (!SetActorPayload(world, out.hookActor, Span<const uint8>(ActorBytes, sizeof(ActorBytes))) ||
        !world.FinishSpawning(out.hookActor)) {
        return false;
    }

    auto innerHolder = world.SpawnActorDeferred<SaveActor>(params);
    if (!innerHolder) {
        return false;
    }

    out.innerHolder = innerHolder.Value();
    auto component = world.AddComponent<NativeInnerComponent>(out.innerHolder);
    if (!component || !world.FinishSpawning(out.innerHolder)) {
        return false;
    }

    out.innerComponent = component.Value();
    auto inner = world.Objects().NewObject<NativePayloadObject>(
        world.Access(), ObjectTypeIdOf<NativePayloadObject>(), out.innerComponent, "Inner");
    if (!inner) {
        return false;
    }

    // root는 inner 참조를 잇는 동안만 쥔다(그 뒤에는 Component의 강한 참조가 붙잡는다 — World보다
    // 오래 사는 root는 World 소멸 계약 위반이다).
    out.inner = inner.Value().Handle();
    return SetInnerPayload(world, out.inner, Span<const uint8>(InnerBytes, sizeof(InnerBytes))) &&
           LinkInner(world, out.innerComponent, out.inner) &&
           StoreEntityRef(allocator, world, out.holder, level, out.holderRef) &&
           StoreEntityRef(allocator, world, out.payload, level, out.payloadRef) &&
           StoreEntityRef(allocator, world, out.empty, level, out.emptyRef) &&
           StoreEntityRef(allocator, world, out.hookActor, level, out.hookRef) &&
           StoreEntityRef(allocator, world, out.inner, level, out.innerRef);
}

// set에 DataLevelId 레벨을 새로 만들어 world에 열고 fixture를 지어 저장한다.
bool SaveNewDataLevel(ComponentDataScene& scene, EditorPackageSet& set, World& world,
                      DataLevel& out) noexcept {
    auto path = ParseLogicalPath(scene.env.allocator, "/Game/Maps/Data");
    if (!path || !NewLevelAsset(scene.env.allocator, set, scene.env.types, path.Value(),
                                FixedId(DataLevelId))) {
        return false;
    }

    auto opened = OpenLevel(scene.env.allocator, set, world, FixedId(DataLevelId));
    if (!opened || !BuildDataLevel(scene.env.allocator, world, opened.Value().level, out)) {
        return false;
    }

    auto saved = SaveLevel(scene.env.allocator, set, scene.lock, world, opened.Value().level,
                           FixedId(DataLevelId));
    return saved && saved.Value().actors == DataActors + 1;
}

const LevelAsset* DataAsset(EditorPackageSet& set, uint64 id) noexcept {
    return Pointer<LevelAsset>(set.Registry(), RepresentativeOf(set, id));
}

const LevelComponentData* RowOf(const LevelAsset& asset, const EntityRef& key) noexcept {
    return FindLevelComponentData(asset.componentData.View(), key.entity, key.subPath.View());
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    return left.Size() == right.Size() &&
           (left.Size() == 0 || memcmp(left.Data(), right.Data(), left.Size()) == 0);
}

// row의 head가 압축하지 않은 data 전체와 같은지다.
bool HeadIsWhole(EditorPackageSet& set, const LevelComponentData& row) noexcept {
    const EditorPackageInfo* info = set.Find(FixedId(DataLevelId));
    if (info == nullptr || info->store == nullptr || row.codec != WorldBodyCodec::None) {
        return false;
    }

    auto stored = info->store->ReadBulk(row.data);
    return stored && !row.head.IsEmpty() && SameBytes(row.head.View(), stored.Value());
}

// node(T — payload·reads를 가진 fixture)의 payload가 expected이고 read hook이 reads번 불렸는지다.
template <class T>
bool PayloadIs(World& world, ObjectHandle node, Span<const uint8> expected, uint32 reads) noexcept {
    bool same = false;
    (void)world.With<T>(node, [&](T& value) noexcept {
        same = value.reads == reads && SameBytes(value.payload.View(), expected);
        return true;
    });
    return same;
}

// payload Component의 마지막 읽기가 레벨 저장 용도이고 등록 전이었는지다.
bool ReadForLevelBeforeRegistration(World& world, ObjectHandle component) noexcept {
    bool before = false;
    (void)world.With<NativePayloadComponent>(
        component, [&](NativePayloadComponent& value) noexcept {
            before =
                value.readPurpose == NativeEditDataPurpose::LevelSave && !value.readWhileRegistered;
            return true;
        });
    return before;
}

uint32 ComponentReads(World& world, ObjectHandle component) noexcept {
    uint32 reads = UnreadComponent;
    (void)world.With<NativePayloadComponent>(component,
                                             [&](NativePayloadComponent& value) noexcept {
                                                 reads = value.reads;
                                                 return true;
                                             });
    return reads;
}

// 행을 고치는 방법이다(열기 대조·형식 시험).
enum class RowDamage : uint8 {
    // payload 행의 subPath를 없는 이름으로(Actor는 있다).
    MissingPath,
    // payload 행의 entity를 없는 Actor로.
    MissingActor,
    // payload 행의 형을 등록된 다른 형으로.
    OtherType,
    // hook 없는 holder Actor 자신의 행을 더한다.
    NoHook,
    // payload 행의 bulk id를 저장소에 없는 값으로.
    BadBulk,
    // payload 행의 형을 등록되지 않은 형으로.
    UnknownType,
    // payload 행을 뺀다.
    MissingRow,
    // payload 행을 하나 더 둔다(같은 키 둘 — 형식 오류).
    Duplicate,
    // 앞 두 행을 바꾼다(정렬 위반 — 형식 오류).
    Unordered
};

usize RowIndex(Span<const LevelComponentData> rows, const EntityRef& key) noexcept {
    for (usize index = 0; index < rows.Size(); ++index) {
        if (rows[index].entity == key.entity && rows[index].subPath.View() == key.subPath.View()) {
            return index;
        }
    }

    return rows.Size();
}

bool CopyRow(const LevelComponentData& row, LevelComponentData& out) noexcept {
    out.entity = row.entity;
    out.type = row.type;
    out.data = row.data;
    out.codec = row.codec;
    out.rawBytes = row.rawBytes;
    out.hash = row.hash;
    return out.subPath.TryAssign(row.subPath.View()).IsOk();
}

bool DamageRows(const DataLevel& data, RowDamage damage, Array<LevelComponentData>& rows) noexcept {
    const usize at = RowIndex(rows.View(), data.payloadRef);
    if (at >= rows.Size() || rows.Size() < 2) {
        return false;
    }

    switch (damage) {
    case RowDamage::MissingPath:
        if (!rows[at].subPath.TryAssign(MissingSubPath)) {
            return false;
        }

        break;
    case RowDamage::MissingActor:
        rows[at].entity = StrangerEntity;
        break;
    case RowDamage::OtherType:
        rows[at].type = ObjectTypeIdOf<NativePayloadObject>();
        break;
    case RowDamage::NoHook: {
        LevelComponentData row(rows.GetAllocator());
        row.entity = data.holderRef.entity;
        row.type = ObjectTypeIdOf<SaveActor>();
        row.hash = ContentHasher::Hash(Span<const uint8>());
        if (!rows.TryPushBack(Move(row))) {
            return false;
        }

        break;
    }
    case RowDamage::BadBulk:
        rows[at].data.bulkId = MissingBulkId;
        break;
    case RowDamage::UnknownType:
        rows[at].type = UnknownRowType;
        break;
    case RowDamage::MissingRow:
        return rows.TryRemoveAt(at, 1).IsOk();
    case RowDamage::Duplicate: {
        // 같은 키 둘은 정렬 뒤에도 이웃한다.
        LevelComponentData row(rows.GetAllocator());
        if (!CopyRow(rows[at], row) || !rows.TryPushBack(Move(row))) {
            return false;
        }

        break;
    }
    case RowDamage::Unordered: {
        LevelComponentData held = Move(rows[0]);
        rows[0] = Move(rows[1]);
        rows[1] = Move(held);
        return true;
    }
    }

    algo::Sort(rows.View(), &LevelComponentDataLess);
    return true;
}

// 열린 id 패키지의 메모리 행을 damage로 고친다(저장 산출물 칸 — 편집 기록 없음).
bool DamageOpenRows(EditorPackageSet& set, uint64 id, const DataLevel& data,
                    RowDamage damage) noexcept {
    auto borrowed =
        set.Registry().ResolveForWrite<LevelAsset>(set.Access(), RepresentativeOf(set, id));
    if (!borrowed) {
        return false;
    }

    auto pointer = borrowed.Value().Get();
    return pointer && DamageRows(data, damage, pointer.Value()->componentData);
}

// 타입이 바뀐 행 둘(payload 행 OtherType·holder Actor 자신 NoHook)을 가진 레벨을 저장한다(행 수
// DataRows + 1, 대조 실패 2).
bool SaveMismatchedDataLevel(ComponentDataScene& scene, DataLevel& data, uint64 salt) noexcept {
    EditorPackageSet set(scene.env.allocator, scene.config);
    UniquePtr<World> world = MakeDataWorld(scene.env, salt);
    return set.Initialize() && world.Get() != nullptr &&
           SaveNewDataLevel(scene, set, *world, data) &&
           DamageOpenRows(set, DataLevelId, data, RowDamage::OtherType) &&
           DamageOpenRows(set, DataLevelId, data, RowDamage::NoHook) &&
           set.MarkDirty(FixedId(DataLevelId)) &&
           set.Save(FixedId(DataLevelId), scene.lock, EditorSaveOptions{});
}

} // namespace

// 저장하면 노드마다 키 순 행이 되고(0 byte 행은 빈 ref), 새 집합으로 다시 열면 편입 전에 같은
// byte를 읽는다. 다시 저장은 바뀌지 않은 행의 bulk를 이어 쓰고(같은 ref) 바뀐 행만 새로 두며 지운
// Component의 행과 bulk를 뺀다.
TEST(LevelEditing_ComponentDataSaveOpen) {
    ComponentDataScene scene("level-component-data");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    DataLevel data(allocator);
    {
        EditorPackageSet set(allocator, scene.config);
        REQUIRE(set.Initialize());
        UniquePtr<World> world = MakeDataWorld(scene.env, 1);
        REQUIRE(world.Get() != nullptr);
        REQUIRE(SaveNewDataLevel(scene, set, *world, data));
        const LevelAsset* asset = DataAsset(set, DataLevelId);
        REQUIRE(asset != nullptr);
        REQUIRE(asset->componentData.Size() == DataRows);
        CHECK(CheckLevelComponentDataTable(asset->componentData.View(), FixedId(DataLevelId)));
        const LevelComponentData* payload = RowOf(*asset, data.payloadRef);
        const LevelComponentData* empty = RowOf(*asset, data.emptyRef);
        const LevelComponentData* hook = RowOf(*asset, data.hookRef);
        const LevelComponentData* inner = RowOf(*asset, data.innerRef);
        REQUIRE(payload != nullptr && empty != nullptr && hook != nullptr && inner != nullptr);
        CHECK(payload->type == ObjectTypeIdOf<NativePayloadComponent>() &&
              empty->type == ObjectTypeIdOf<NativePayloadComponent>() &&
              hook->type == ObjectTypeIdOf<NativePayloadActor>() &&
              inner->type == ObjectTypeIdOf<NativePayloadObject>());
        // 판 byte 하나 + payload다(압축 없음).
        CHECK(payload->codec == WorldBodyCodec::None && payload->rawBytes == 0 &&
              payload->data.rawBytes == 1 + sizeof(ComponentBytes));
        CHECK(hook->data.rawBytes == 1 + sizeof(ActorBytes) && hook->subPath.IsEmpty());
        CHECK(inner->data.rawBytes == 1 + sizeof(InnerBytes) && !inner->subPath.IsEmpty());
        CHECK(empty->data.IsEmpty() && empty->codec == WorldBodyCodec::None &&
              empty->rawBytes == 0 && empty->hash == ContentHasher::Hash(Span<const uint8>()));
        // 짧은 행은 앞 byte의 사본이 전체다.
        CHECK(HeadIsWhole(set, *payload) && HeadIsWhole(set, *hook) && HeadIsWhole(set, *inner));
        CHECK(empty->head.IsEmpty());
        // 저장한 World는 바뀌지 않는다(쓰기 hook만 불린다).
        CHECK(PayloadIs<NativePayloadComponent>(
            *world, data.payload, Span<const uint8>(ComponentBytes, sizeof(ComponentBytes)), 0));
    }

    BulkDataRef payloadData{};
    BulkDataRef innerData{};
    BulkDataRef hookData{};
    ContentHash hookHash{};
    {
        EditorPackageSet set(allocator, scene.config);
        REQUIRE(set.Initialize());
        UniquePtr<World> world = MakeDataWorld(scene.env, 2);
        REQUIRE(world.Get() != nullptr);
        auto opened = OpenLevel(allocator, set, *world, FixedId(DataLevelId));
        REQUIRE(opened);
        CHECK(opened.Value().failedComponentData == 0 && !opened.Value().readOnly &&
              opened.Value().actors == DataActors + 1);
        const ObjectHandle level = opened.Value().level;
        const ObjectHandle payload = world->Resolve(data.payloadRef, level);
        const ObjectHandle empty = world->Resolve(data.emptyRef, level);
        const ObjectHandle hook = world->Resolve(data.hookRef, level);
        const ObjectHandle inner = world->Resolve(data.innerRef, level);
        REQUIRE(!payload.IsNull() && !empty.IsNull() && !hook.IsNull() && !inner.IsNull());
        CHECK(PayloadIs<NativePayloadComponent>(
            *world, payload, Span<const uint8>(ComponentBytes, sizeof(ComponentBytes)), 1));
        CHECK(ReadForLevelBeforeRegistration(*world, payload));
        CHECK(PayloadIs<NativePayloadComponent>(*world, empty, Span<const uint8>(), 1));
        CHECK(ReadForLevelBeforeRegistration(*world, empty));
        CHECK(PayloadIs<NativePayloadActor>(*world, hook,
                                            Span<const uint8>(ActorBytes, sizeof(ActorBytes)), 1));
        CHECK(PayloadIs<NativePayloadObject>(*world, inner,
                                             Span<const uint8>(InnerBytes, sizeof(InnerBytes)), 1));

        const LevelAsset* asset = DataAsset(set, DataLevelId);
        REQUIRE(asset != nullptr && RowOf(*asset, data.hookRef) != nullptr);
        payloadData = RowOf(*asset, data.payloadRef)->data;
        innerData = RowOf(*asset, data.innerRef)->data;
        hookData = RowOf(*asset, data.hookRef)->data;
        hookHash = RowOf(*asset, data.hookRef)->hash;

        // hook Actor만 바꾸고 0 byte Component를 지운다.
        REQUIRE(SetActorPayload(*world, hook,
                                Span<const uint8>(ChangedActorBytes, sizeof(ChangedActorBytes))));
        REQUIRE(world->DestroyComponent(empty));
        REQUIRE(world->Settle());
        REQUIRE(SaveLevel(allocator, set, scene.lock, *world, level, FixedId(DataLevelId)));
        asset = DataAsset(set, DataLevelId);
        REQUIRE(asset != nullptr);
        REQUIRE(asset->componentData.Size() == DataRows - 1);
        CHECK(RowOf(*asset, data.emptyRef) == nullptr);
        CHECK(RowOf(*asset, data.payloadRef)->data == payloadData);
        CHECK(RowOf(*asset, data.innerRef)->data == innerData);
        CHECK(RowOf(*asset, data.hookRef)->data != hookData &&
              RowOf(*asset, data.hookRef)->hash != hookHash &&
              RowOf(*asset, data.hookRef)->data.rawBytes == 1 + sizeof(ChangedActorBytes));
        // 저장소에는 본문과 남은 행 셋의 bulk만 남는다(지운 행·옛 hook 행 bulk는 빠진다).
        const EditorPackageInfo* info = set.Find(FixedId(DataLevelId));
        REQUIRE(info != nullptr && info->store != nullptr);
        CHECK(info->store->Count() == 1 + (DataRows - 1));
    }

    EditorPackageSet set(allocator, scene.config);
    REQUIRE(set.Initialize());
    UniquePtr<World> world = MakeDataWorld(scene.env, 3);
    REQUIRE(world.Get() != nullptr);
    auto opened = OpenLevel(allocator, set, *world, FixedId(DataLevelId));
    REQUIRE(opened);
    CHECK(opened.Value().failedComponentData == 0 && !opened.Value().readOnly);
    const ObjectHandle level = opened.Value().level;
    CHECK(world->Resolve(data.emptyRef, level).IsNull());
    CHECK(PayloadIs<NativePayloadActor>(
        *world, world->Resolve(data.hookRef, level),
        Span<const uint8>(ChangedActorBytes, sizeof(ChangedActorBytes)), 1));
    CHECK(PayloadIs<NativePayloadComponent>(
        *world, world->Resolve(data.payloadRef, level),
        Span<const uint8>(ComponentBytes, sizeof(ComponentBytes)), 1));
}

// hook 쓰기 실패와 Actor 밖 hook 객체(Level 아래 Inner)는 저장을 거부하고 패키지를 바꾸지 않는다.
// 배치가 펼친 목록(spawnedActors)의 hook 객체는 Warning만 남기고 행이 없다.
TEST(LevelEditing_ComponentDataSaveRefusals) {
    ComponentDataScene scene("level-component-refusals");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    ComponentDataLogs logs;
    REQUIRE(logs.started);
    DataLevel data(allocator);
    EditorPackageSet set(allocator, scene.config);
    REQUIRE(set.Initialize());
    UniquePtr<World> world = MakeDataWorld(scene.env, 4);
    REQUIRE(world.Get() != nullptr);
    REQUIRE(SaveNewDataLevel(scene, set, *world, data));
    const EditorPackageInfo* info = set.Find(FixedId(DataLevelId));
    REQUIRE(info != nullptr);
    const uint64 saves = info->saves;
    const uint64 generation = info->generation;
    const bool dirty = info->dirty;
    auto unchanged = [&]() noexcept {
        const EditorPackageInfo* now = set.Find(FixedId(DataLevelId));
        const LevelAsset* asset = DataAsset(set, DataLevelId);
        return now != nullptr && now->saves == saves && now->generation == generation &&
               now->dirty == dirty && asset != nullptr && asset->componentData.Size() == DataRows;
    };

    // hook 쓰기 오류는 그 오류다.
    REQUIRE(SetComponentPayload(*world, data.payload,
                                Span<const uint8>(ComponentBytes, sizeof(ComponentBytes)),
                                ErrorCode::Unsupported, false));
    CHECK(SaveLevel(allocator, set, scene.lock, *world, data.level, FixedId(DataLevelId)).Error() ==
          ErrorCode::Unsupported);
    CHECK(unchanged());
    REQUIRE(SetComponentPayload(*world, data.payload,
                                Span<const uint8>(ComponentBytes, sizeof(ComponentBytes)),
                                ErrorCode::None, false));

    // inner가 Level 아래 객체를 가리키면 그 객체가 본문 노드가 되지만 Actor 아래가 아니다.
    {
        auto loose = world->Objects().NewObject<NativePayloadObject>(
            world->Access(), ObjectTypeIdOf<NativePayloadObject>(), data.level, "LevelInner");
        REQUIRE(loose);
        REQUIRE(LinkInner(*world, data.innerComponent, loose.Value().Handle()));
        logs.Reset();
        CHECK(SaveLevel(allocator, set, scene.lock, *world, data.level, FixedId(DataLevelId))
                  .Error() == ErrorCode::InvalidArgument);
        logs.Pump();
        CHECK(logs.notUnderActor.count == 1);
        CHECK(unchanged());
        REQUIRE(LinkInner(*world, data.innerComponent, data.inner));
    }

    // 배치가 펼친 목록의 hook Actor는 저장되지 않는다(Warning).
    SpawnParams params;
    params.level = data.level;
    auto placed = world->SpawnActor<NativePayloadActor>(params);
    REQUIRE(placed);
    const ObjectHandle moved[] = {placed.Value()};
    REQUIRE(world->MoveActorsToList(Span<const ObjectHandle>(moved), ActorAdoptList::Spawned));
    logs.Reset();
    REQUIRE(SaveLevel(allocator, set, scene.lock, *world, data.level, FixedId(DataLevelId)));
    logs.Pump();
    CHECK(logs.placed.count == 1);
    const LevelAsset* asset = DataAsset(set, DataLevelId);
    REQUIRE(asset != nullptr);
    CHECK(asset->componentData.Size() == DataRows);
}

// 레벨 사본은 저장하지 않은 편집의 행을 사본에만 쓴다: 레벨 에셋 행·저장소·집합 정보는 그대로이고
// 사본을 연 집합은 바뀐 byte를 읽는다.
TEST(LevelEditing_ComponentDataLevelCopy) {
    ComponentDataScene scene("level-component-copy");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    DataLevel data(allocator);
    EditorPackageSet set(allocator, scene.config);
    REQUIRE(set.Initialize());
    String copyPath(allocator);
    REQUIRE(copyPath.TryAssign(scene.project.layout.SavedDirectory()) &&
            copyPath.TryAppend("/Autosaves/Game/Maps/Data.rasset"));
    {
        UniquePtr<World> world = MakeDataWorld(scene.env, 5);
        REQUIRE(world.Get() != nullptr);
        REQUIRE(SaveNewDataLevel(scene, set, *world, data));
        REQUIRE(SetActorPayload(*world, data.hookActor,
                                Span<const uint8>(ChangedActorBytes, sizeof(ChangedActorBytes))));
        const EditorPackageInfo* info = set.Find(FixedId(DataLevelId));
        REQUIRE(info != nullptr && info->store != nullptr);
        const usize bulkCount = info->store->Count();
        const uint64 saves = info->saves;
        const uint64 generation = info->generation;
        const LevelAsset* asset = DataAsset(set, DataLevelId);
        REQUIRE(asset != nullptr && RowOf(*asset, data.hookRef) != nullptr);
        const BulkDataRef hookData = RowOf(*asset, data.hookRef)->data;
        // 사본 쓰기가 실패해도(디렉터리 없는 경로) 이번에 둔 본문·행 bulk를 모두 뗀다.
        CHECK(SaveLevelCopy(allocator, set, *world, data.level, FixedId(DataLevelId), "Data.rasset")
                  .Error() == ErrorCode::InvalidArgument);
        info = set.Find(FixedId(DataLevelId));
        REQUIRE(info != nullptr);
        CHECK(info->store->Count() == bulkCount && info->saves == saves &&
              info->generation == generation);
        auto copied = SaveLevelCopy(allocator, set, *world, data.level, FixedId(DataLevelId),
                                    copyPath.View());
        REQUIRE(copied);
        info = set.Find(FixedId(DataLevelId));
        REQUIRE(info != nullptr);
        CHECK(info->store->Count() == bulkCount && info->saves == saves &&
              info->generation == generation);
        asset = DataAsset(set, DataLevelId);
        REQUIRE(asset != nullptr && asset->componentData.Size() == DataRows);
        CHECK(RowOf(*asset, data.hookRef)->data == hookData);
    }

    auto mainPath = ParseLogicalPath(allocator, "/Game/Maps/Data");
    REQUIRE(mainPath);
    EditorPackageSet other(allocator, scene.config);
    REQUIRE(other.Initialize());
    const PackageFingerprint original = set.Find(FixedId(DataLevelId))->fingerprint;
    REQUIRE(other.OpenFromCopy(FixedId(DataLevelId), copyPath.View(), mainPath.Value(), &original));
    UniquePtr<World> world = MakeDataWorld(scene.env, 6);
    REQUIRE(world.Get() != nullptr);
    auto opened = OpenLevel(allocator, other, *world, FixedId(DataLevelId));
    REQUIRE(opened);
    CHECK(opened.Value().failedComponentData == 0 && !opened.Value().readOnly);
    CHECK(PayloadIs<NativePayloadActor>(
        *world, world->Resolve(data.hookRef, opened.Value().level),
        Span<const uint8>(ChangedActorBytes, sizeof(ChangedActorBytes)), 1));
}

// 열기 대조: 행마다 고친 패키지를 새 집합으로 연다. 대조 실패는 행마다 Warning이고 읽기 전용이다.
// 건너뛴 노드가 없는데 등록되지 않은 형의 행도 대조 실패이고(저장이 조용히 지우지 않게) 행 없는
// hook 노드는 생성 상태다(Info). hook이 거부한 byte도 대조 실패다.
TEST(LevelEditing_ComponentDataOpenMismatch) {
    ComponentDataScene scene("level-component-mismatch");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    DataLevel data(allocator);
    {
        EditorPackageSet set(allocator, scene.config);
        REQUIRE(set.Initialize());
        UniquePtr<World> world = MakeDataWorld(scene.env, 7);
        REQUIRE(world.Get() != nullptr);
        REQUIRE(SaveNewDataLevel(scene, set, *world, data));
    }

    struct Expect {
        RowDamage damage;
        uint32 failed;
        uint32 unregistered;
        // 행 없는 hook 노드 Info가 있는지다.
        bool missing;
        // payload Component read hook 수다.
        uint32 payloadReads;
    };

    const Expect cases[] = {
        {RowDamage::MissingPath, 1, 0, true, 0}, {RowDamage::MissingActor, 1, 0, true, 0},
        {RowDamage::OtherType, 1, 0, false, 0},  {RowDamage::NoHook, 1, 0, false, 1},
        {RowDamage::BadBulk, 1, 0, false, 0},    {RowDamage::UnknownType, 1, 0, true, 0},
        {RowDamage::MissingRow, 0, 0, true, 0}};
    ComponentDataLogs logs;
    REQUIRE(logs.started);
    uint64 salt = 10;
    for (const Expect& expect : cases) {
        EditorPackageSet set(allocator, scene.config);
        REQUIRE(set.Initialize());
        REQUIRE(set.Open(FixedId(DataLevelId)));
        REQUIRE(DamageOpenRows(set, DataLevelId, data, expect.damage));
        UniquePtr<World> world = MakeDataWorld(scene.env, ++salt);
        REQUIRE(world.Get() != nullptr);
        logs.Reset();
        auto opened = OpenLevel(allocator, set, *world, FixedId(DataLevelId));
        REQUIRE(opened);
        logs.Pump();
        const bool failed = expect.failed != 0;
        CHECK(opened.Value().failedComponentData == expect.failed);
        CHECK(opened.Value().readOnly == failed);
        CHECK(set.Find(FixedId(DataLevelId))->readOnly == failed);
        CHECK(logs.notApplied.count == expect.failed);
        CHECK(logs.unregistered.count == expect.unregistered);
        CHECK((logs.missing.count == 1) == expect.missing);
        CHECK(ComponentReads(*world, world->Resolve(data.payloadRef, opened.Value().level)) ==
              expect.payloadReads);
        // 다른 행은 그대로 읽힌다.
        CHECK(PayloadIs<NativePayloadActor>(*world,
                                            world->Resolve(data.hookRef, opened.Value().level),
                                            Span<const uint8>(ActorBytes, sizeof(ActorBytes)), 1));
    }

    // hook이 거부하는 byte로 저장한 행이다.
    {
        EditorPackageSet set(allocator, scene.config);
        REQUIRE(set.Initialize());
        UniquePtr<World> world = MakeDataWorld(scene.env, 30);
        REQUIRE(world.Get() != nullptr);
        auto opened = OpenLevel(allocator, set, *world, FixedId(DataLevelId));
        REQUIRE(opened);
        const ObjectHandle payload = world->Resolve(data.payloadRef, opened.Value().level);
        REQUIRE(SetComponentPayload(*world, payload,
                                    Span<const uint8>(PoisonBytes, sizeof(PoisonBytes)),
                                    ErrorCode::None, false));
        REQUIRE(SaveLevel(allocator, set, scene.lock, *world, opened.Value().level,
                          FixedId(DataLevelId)));
    }

    EditorPackageSet set(allocator, scene.config);
    REQUIRE(set.Initialize());
    UniquePtr<World> world = MakeDataWorld(scene.env, 31);
    REQUIRE(world.Get() != nullptr);
    logs.Reset();
    auto opened = OpenLevel(allocator, set, *world, FixedId(DataLevelId));
    REQUIRE(opened);
    logs.Pump();
    CHECK(opened.Value().failedComponentData == 1 && opened.Value().readOnly);
    CHECK(logs.notApplied.count == 1);
    CHECK(PayloadIs<NativePayloadComponent>(
        *world, world->Resolve(data.payloadRef, opened.Value().level), Span<const uint8>(), 1));

    // 인스턴스로 읽기만 하면 결과로 알리고 패키지는 그대로 둔다(Docs/Design/Prefab/
    // 35-Pf9cMeshBatch.ko.md 16.43.2절 MB5).
    EditorPackageSet reading(allocator, scene.config);
    REQUIRE(reading.Initialize());
    UniquePtr<World> other = MakeDataWorld(scene.env, 32);
    REQUIRE(other.Get() != nullptr);
    LevelInstanceOpen instance;
    instance.instance = Guid{0x4c56494eull, 1};
    auto read =
        OpenLevelInstance(allocator, reading, *other, FixedId(DataLevelId), instance, nullptr);
    REQUIRE(read);
    CHECK(read.Value().failedComponentData == 1 && read.Value().readOnly);
    const EditorPackageInfo* info = reading.Find(FixedId(DataLevelId));
    REQUIRE(info != nullptr);
    CHECK(!info->readOnly && !info->dirty);
}

namespace {

// 저장 fixture 형이 없는 타입 Registry다(같은 모듈 집합에서 WorldTestFixtures만 뺀다 — LP9로
// 모든 fixture Actor를 건너뛴다).
struct BareComponentTypes {
    BareComponentTypes() noexcept : types(allocator), modules(types, allocator) {
        registered = asset_test::RegisterAssetTestTypes(modules).IsOk() &&
                     RegisterWorldTypes(modules).IsOk() && RegisterLevelAssetsTypes(modules).IsOk();
    }

    ~BareComponentTypes() {
        CHECK(modules.Unregister().IsOk());
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    bool registered = false;
};

UniquePtr<World> MakeBareWorld(BareComponentTypes& bare, uint64 salt) noexcept {
    WorldDesc desc;
    desc.name = "LevelComponentDataBare";
    desc.kind = WorldKind::Editor;
    desc.context = {0x4c434462ull, salt};
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    auto made = UniquePtr<World>::TryMake(bare.allocator, bare.allocator, bare.types, desc);
    if (!made || !made.Value()->Initialize()) {
        return UniquePtr<World>();
    }

    return Move(made.Value());
}

} // namespace

// 건너뛴 노드(LP9): fixture 형이 없는 World로 열면 Actor가 모두 건너뛰어지고 읽기 전용이다. 행은
// 대조하지 않는다 — 등록되지 않은 형의 행은 그 Info, 등록된 형인데 소유 Actor가 건너뛰어졌을 수
// 있는 행은 그 Info이고 failedComponentData는 0이다.
TEST(LevelEditing_ComponentDataSkippedNodes) {
    ComponentDataScene scene("level-component-skipped");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    DataLevel data(allocator);
    {
        EditorPackageSet set(allocator, scene.config);
        REQUIRE(set.Initialize());
        UniquePtr<World> world = MakeDataWorld(scene.env, 70);
        REQUIRE(world.Get() != nullptr);
        REQUIRE(SaveNewDataLevel(scene, set, *world, data));
    }

    BareComponentTypes bare;
    REQUIRE(bare.registered);
    ComponentDataLogs logs;
    REQUIRE(logs.started);
    {
        EditorPackageSet set(allocator, scene.config);
        REQUIRE(set.Initialize());
        UniquePtr<World> world = MakeBareWorld(bare, 71);
        REQUIRE(world.Get() != nullptr);
        logs.Reset();
        Array<TypeId> skippedTypes(allocator);
        auto opened =
            OpenLevel(allocator, set, *world, FixedId(DataLevelId), nullptr, true, &skippedTypes);
        REQUIRE(opened);
        logs.Pump();
        CHECK(opened.Value().skippedObjects != 0 && opened.Value().actors == 1);
        // 건너뛴 타입의 번호를 모두 돌려준다(어느 것도 등록돼 있지 않다).
        CHECK(!skippedTypes.IsEmpty());
        for (const TypeId& type : skippedTypes) {
            auto lease = bare.types.Acquire(type);
            CHECK(!lease && lease.Error() == ErrorCode::NotFound);
        }

        CHECK(opened.Value().failedComponentData == 0 && opened.Value().readOnly);
        CHECK(logs.unregistered.count == DataRows && logs.notApplied.count == 0 &&
              logs.skippedActor.count == 0);
    }

    // fixture 형이 없는 집합의 대조는 행을 모두 대조하지 못한 수로 돌려주고 버릴 행이 없다.
    {
        EditorPackageSetConfig bareConfig = scene.config;
        bareConfig.types = &bare.types;
        EditorPackageSet set(allocator, bareConfig);
        REQUIRE(set.Initialize());
        Array<EntityRef> found(allocator);
        uint32 unchecked = 0;
        logs.Reset();
        REQUIRE(FindMismatchedLevelComponentData(allocator, set, FixedId(DataLevelId), found,
                                                 unchecked, nullptr));
        logs.Pump();
        CHECK(found.IsEmpty() && unchecked == DataRows);
        CHECK(logs.unregistered.count == DataRows && logs.notApplied.count == 0);
    }

    // hook Actor 행의 형을 등록된 형으로 바꾸면 노드를 찾지 못하지만 건너뛴 노드가 있어 대조하지
    // 않는다.
    EditorPackageSet set(allocator, scene.config);
    REQUIRE(set.Initialize());
    REQUIRE(set.Open(FixedId(DataLevelId)));
    {
        auto borrowed = set.Registry().ResolveForWrite<LevelAsset>(
            set.Access(), RepresentativeOf(set, DataLevelId));
        REQUIRE(borrowed);
        auto pointer = borrowed.Value().Get();
        REQUIRE(pointer);
        const usize at = RowIndex(pointer.Value()->componentData.View(), data.hookRef);
        REQUIRE(at < pointer.Value()->componentData.Size());
        pointer.Value()->componentData[at].type = ObjectTypeIdOf<Actor>();
    }

    UniquePtr<World> world = MakeBareWorld(bare, 72);
    REQUIRE(world.Get() != nullptr);
    logs.Reset();
    auto opened = OpenLevel(allocator, set, *world, FixedId(DataLevelId));
    REQUIRE(opened);
    logs.Pump();
    CHECK(opened.Value().failedComponentData == 0 && opened.Value().readOnly);
    CHECK(logs.unregistered.count == DataRows - 1 && logs.skippedActor.count == 1 &&
          logs.notApplied.count == 0);
}

// 행 표 형식: 직접 검사(순서·같은 키·codec·크기 기록·상한)와 깨진 표를 가진 패키지 열기·대조
// (CorruptPackage / CorruptData).
TEST(LevelEditing_ComponentDataFormat) {
    SystemAllocator allocator;
    const AssetId level = FixedId(DataLevelId);
    auto row = [&](Guid entity, StringView path) noexcept {
        LevelComponentData made(allocator);
        made.entity = entity;
        CHECK(made.subPath.TryAssign(path));
        return made;
    };

    Array<LevelComponentData> rows(allocator);
    CHECK(CheckLevelComponentDataTable(rows.View(), level));
    REQUIRE(rows.TryPushBack(row(Guid{1, 1}, "")));
    REQUIRE(rows.TryPushBack(row(Guid{1, 1}, "A")));
    REQUIRE(rows.TryPushBack(row(Guid{1, 2}, "")));
    REQUIRE(rows.TryPushBack(row(Guid{2, 0}, "")));
    CHECK(CheckLevelComponentDataTable(rows.View(), level));
    CHECK(FindLevelComponentData(rows.View(), Guid{1, 1}, "A") == &rows[1]);
    CHECK(FindLevelComponentData(rows.View(), Guid{2, 0}, "") == &rows[3]);
    CHECK(FindLevelComponentData(rows.View(), Guid{1, 1}, "B") == nullptr);
    CHECK(FindLevelComponentData(rows.View(), Guid{0, 9}, "") == nullptr);
    // 키 순은 (entity high, low) 다음 subPath byte다.
    CHECK(CompareLevelComponentKey(Guid{1, 9}, "", Guid{2, 0}, "") < 0);
    CHECK(CompareLevelComponentKey(Guid{1, 1}, "B", Guid{1, 1}, "A") > 0);
    CHECK(CompareLevelComponentKey(Guid{1, 1}, "A", Guid{1, 1}, "A") == 0);

    auto corrupt = [&](Span<const LevelComponentData> table) noexcept {
        return CheckLevelComponentDataTable(table, level).Error() == ErrorCode::CorruptData;
    };

    // 같은 키 둘·정렬 위반.
    rows[1].subPath.Clear();
    CHECK(corrupt(rows.View()));
    REQUIRE(rows[1].subPath.TryAssign("A"));
    rows[2].entity = Guid{0, 5};
    CHECK(corrupt(rows.View()));
    rows[2].entity = Guid{1, 2};

    // 모르는 codec·None인데 rawBytes·빈 data인데 크기 기록.
    rows[0].codec = static_cast<WorldBodyCodec>(0x7f);
    CHECK(corrupt(rows.View()));
    rows[0].codec = WorldBodyCodec::None;
    rows[0].rawBytes = 5;
    CHECK(corrupt(rows.View()));
    rows[0].codec = WorldBodyCodec::Zstd;
    CHECK(corrupt(rows.View()));
    rows[0].codec = WorldBodyCodec::None;
    rows[0].rawBytes = 0;
    rows[0].data.rawBytes = 5;
    CHECK(corrupt(rows.View()));

    // 앞 byte의 사본은 푼 byte 수와 상한을 넘지 않는다.
    rows[0].data = {};
    REQUIRE(rows[0].head.TryResize(1));
    CHECK(corrupt(rows.View()));
    rows[0].data.bulkId = 1;
    rows[0].data.rawBytes = 1;
    CHECK(CheckLevelComponentDataTable(rows.View(), level));
    rows[0].data.rawBytes = MaxLevelBodyBytes;
    REQUIRE(rows[0].head.TryResize(LevelComponentData::MaxHeadBytes));
    CHECK(CheckLevelComponentDataTable(rows.View(), level));
    REQUIRE(rows[0].head.TryResize(LevelComponentData::MaxHeadBytes + 1));
    CHECK(corrupt(rows.View()));
    rows[0].head.Clear();

    // 행 byte 상한(MaxLevelBodyBytes — 같으면 된다).
    rows[0].data.rawBytes = MaxLevelBodyBytes;
    CHECK(CheckLevelComponentDataTable(rows.View(), level));
    rows[0].data.rawBytes = MaxLevelBodyBytes + 1;
    CHECK(corrupt(rows.View()));
    rows[0].data.rawBytes = 3;
    rows[0].codec = WorldBodyCodec::Zstd;
    rows[0].rawBytes = MaxLevelBodyBytes;
    CHECK(CheckLevelComponentDataTable(rows.View(), level));
    rows[0].rawBytes = MaxLevelBodyBytes + 1;
    CHECK(corrupt(rows.View()));
    rows[0].codec = WorldBodyCodec::None;
    rows[0].rawBytes = 0;

    // 행 수 상한: 수 검사는 원소를 읽기 전이다(원소 하나 위에 수만 큰 span).
    CHECK(corrupt(Span<const LevelComponentData>(rows.Data(), usize{MaxLevelObjects} + 1)));

    // 깨진 표를 가진 패키지는 열기·대조가 CorruptPackage다(World·행은 그대로).
    ComponentDataScene scene("level-component-format");
    REQUIRE(scene.ready);
    DataLevel data(scene.env.allocator);
    {
        EditorPackageSet set(scene.env.allocator, scene.config);
        REQUIRE(set.Initialize());
        UniquePtr<World> world = MakeDataWorld(scene.env, 40);
        REQUIRE(world.Get() != nullptr);
        REQUIRE(SaveNewDataLevel(scene, set, *world, data));
    }

    ComponentDataLogs logs;
    REQUIRE(logs.started);
    const RowDamage damages[] = {RowDamage::Duplicate, RowDamage::Unordered};
    uint64 salt = 41;
    for (const RowDamage damage : damages) {
        EditorPackageSet set(scene.env.allocator, scene.config);
        REQUIRE(set.Initialize());
        REQUIRE(set.Open(FixedId(DataLevelId)));
        REQUIRE(DamageOpenRows(set, DataLevelId, data, damage));
        UniquePtr<World> world = MakeDataWorld(scene.env, ++salt);
        REQUIRE(world.Get() != nullptr);
        uint32 before = 0;
        world->ForEachLevel([&](ObjectHandle) noexcept { ++before; });
        logs.Reset();
        AssetDiagnostic failure;
        auto opened = OpenLevel(scene.env.allocator, set, *world, FixedId(DataLevelId), &failure);
        CHECK(opened.Error() == ErrorCode::CorruptData);
        CHECK(failure.code == AssetDiagnosticCode::CorruptPackage &&
              failure.asset == FixedId(DataLevelId));
        // 편입하지 않는다(World의 Level 수가 그대로다).
        uint32 after = 0;
        world->ForEachLevel([&](ObjectHandle) noexcept { ++after; });
        CHECK(after == before);
        Array<EntityRef> keys(scene.env.allocator);
        AssetDiagnostic findFailure;
        uint32 unchecked = UnreadComponent;
        CHECK(FindMismatchedLevelComponentData(scene.env.allocator, set, FixedId(DataLevelId), keys,
                                               unchecked, &findFailure)
                  .Error() == ErrorCode::CorruptData);
        CHECK(findFailure.code == AssetDiagnosticCode::CorruptPackage && keys.IsEmpty() &&
              unchecked == 0);
        logs.Pump();
        CHECK(logs.corrupt.count == 2);
    }
}

// 타입이 바뀐 행(타입 다름·read hook 없음)을 찾아 버리면 다시 열 때 읽기 전용이 아니고 저장할 수
// 있다. 읽기 전용으로 연 집합·빈 키·같은 키 둘·없는 키는 거부하고 아무것도 바꾸지 않는다.
TEST(LevelEditing_ComponentDataDropMismatched) {
    ComponentDataScene scene("level-component-drop");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    DataLevel data(allocator);
    REQUIRE(SaveMismatchedDataLevel(scene, data, 50));
    ComponentDataLogs logs;
    REQUIRE(logs.started);
    // 읽기 전용으로 연 집합은 버리기를 거부한다.
    {
        EditorPackageSet set(allocator, scene.config);
        REQUIRE(set.Initialize());
        UniquePtr<World> world = MakeDataWorld(scene.env, 51);
        REQUIRE(world.Get() != nullptr);
        auto opened = OpenLevel(allocator, set, *world, FixedId(DataLevelId));
        REQUIRE(opened);
        CHECK(opened.Value().failedComponentData == 2 && opened.Value().readOnly);
        Array<EntityRef> found(allocator);
        uint32 unchecked = UnreadComponent;
        REQUIRE(FindMismatchedLevelComponentData(allocator, set, FixedId(DataLevelId), found,
                                                 unchecked, nullptr));
        REQUIRE(found.Size() == 2);
        CHECK(unchecked == 0);
        AssetDiagnostic failure;
        CHECK(DropLevelComponentData(allocator, set, scene.lock, FixedId(DataLevelId), found.View(),
                                     &failure)
                  .Error() == ErrorCode::Unsupported);
        CHECK(failure.code == AssetDiagnosticCode::NewerVersion);
    }

    {
        EditorPackageSet set(allocator, scene.config);
        REQUIRE(set.Initialize());
        Array<EntityRef> found(allocator);
        logs.Reset();
        uint32 unchecked = UnreadComponent;
        REQUIRE(FindMismatchedLevelComponentData(allocator, set, FixedId(DataLevelId), found,
                                                 unchecked, nullptr));
        CHECK(unchecked == 0);
        logs.Pump();
        CHECK(logs.notApplied.count == 2);
        // 키 순이다(holder Actor 자신이 그 Component보다 앞).
        REQUIRE(found.Size() == 2);
        CHECK(found[0].entity == data.holderRef.entity && found[0].subPath.IsEmpty());
        CHECK(found[1].entity == data.payloadRef.entity &&
              found[1].subPath.View() == data.payloadRef.subPath.View());
        const EditorPackageInfo* info = set.Find(FixedId(DataLevelId));
        REQUIRE(info != nullptr);
        const uint64 saves = info->saves;
        auto rowCount = [&]() noexcept {
            const LevelAsset* asset = DataAsset(set, DataLevelId);
            return asset != nullptr ? asset->componentData.Size() : usize{0};
        };

        CHECK(DropLevelComponentData(allocator, set, scene.lock, FixedId(DataLevelId),
                                     Span<const EntityRef>(), nullptr)
                  .Error() == ErrorCode::InvalidArgument);
        Array<EntityRef> twice(allocator);
        EntityRef first(allocator);
        first.entity = found[0].entity;
        EntityRef again(allocator);
        again.entity = found[0].entity;
        REQUIRE(twice.TryPushBack(Move(first)) && twice.TryPushBack(Move(again)));
        CHECK(DropLevelComponentData(allocator, set, scene.lock, FixedId(DataLevelId), twice.View(),
                                     nullptr)
                  .Error() == ErrorCode::InvalidArgument);
        // 없는 키가 섞이면 있는 키도 버리지 않는다.
        twice[1].entity = StrangerEntity;
        CHECK(DropLevelComponentData(allocator, set, scene.lock, FixedId(DataLevelId), twice.View(),
                                     nullptr)
                  .Error() == ErrorCode::NotFound);
        CHECK(rowCount() == DataRows + 1 && set.Find(FixedId(DataLevelId))->saves == saves);

        logs.Reset();
        auto dropped = DropLevelComponentData(allocator, set, scene.lock, FixedId(DataLevelId),
                                              found.View(), nullptr);
        REQUIRE(dropped);
        logs.Pump();
        CHECK(dropped.Value() == 2 && logs.dropped.count == 2);
        CHECK(rowCount() == DataRows - 1 && set.Find(FixedId(DataLevelId))->saves == saves + 1);
    }

    EditorPackageSet set(allocator, scene.config);
    REQUIRE(set.Initialize());
    UniquePtr<World> world = MakeDataWorld(scene.env, 52);
    REQUIRE(world.Get() != nullptr);
    logs.Reset();
    auto opened = OpenLevel(allocator, set, *world, FixedId(DataLevelId));
    REQUIRE(opened);
    logs.Pump();
    CHECK(opened.Value().failedComponentData == 0 && !opened.Value().readOnly);
    CHECK(logs.missing.count == 1);
    const ObjectHandle payload = world->Resolve(data.payloadRef, opened.Value().level);
    CHECK(ComponentReads(*world, payload) == 0);
    Array<EntityRef> none(allocator);
    uint32 unchecked = UnreadComponent;
    REQUIRE(FindMismatchedLevelComponentData(allocator, set, FixedId(DataLevelId), none, unchecked,
                                             nullptr));
    CHECK(none.IsEmpty() && unchecked == 0);
    // 생성 상태로 둔 Component에 값을 주고 저장하면 그 행이 다시 생긴다.
    REQUIRE(SetComponentPayload(*world, payload,
                                Span<const uint8>(ComponentBytes, sizeof(ComponentBytes)),
                                ErrorCode::None, false));
    REQUIRE(
        SaveLevel(allocator, set, scene.lock, *world, opened.Value().level, FixedId(DataLevelId)));
    const LevelAsset* asset = DataAsset(set, DataLevelId);
    REQUIRE(asset != nullptr && asset->componentData.Size() == DataRows);
    CHECK(RowOf(*asset, data.payloadRef)->type == ObjectTypeIdOf<NativePayloadComponent>());
}

// OpenLevel이 읽기 전용으로 둔 패키지는 같은 집합에서 레벨을 닫고(World) 패키지를 Close한 뒤 찾아
// 버릴 수 있다. 다시 열면 읽기 전용이 아니다.
TEST(LevelEditing_ComponentDataDropAfterClose) {
    ComponentDataScene scene("level-component-drop-close");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    DataLevel data(allocator);
    REQUIRE(SaveMismatchedDataLevel(scene, data, 80));
    EditorPackageSet set(allocator, scene.config);
    REQUIRE(set.Initialize());
    Array<EntityRef> found(allocator);
    uint32 unchecked = UnreadComponent;
    {
        UniquePtr<World> world = MakeDataWorld(scene.env, 81);
        REQUIRE(world.Get() != nullptr);
        auto opened = OpenLevel(allocator, set, *world, FixedId(DataLevelId));
        REQUIRE(opened);
        CHECK(opened.Value().failedComponentData == 2 && opened.Value().readOnly);
        REQUIRE(FindMismatchedLevelComponentData(allocator, set, FixedId(DataLevelId), found,
                                                 unchecked, nullptr));
        REQUIRE(found.Size() == 2);
        CHECK(DropLevelComponentData(allocator, set, scene.lock, FixedId(DataLevelId), found.View(),
                                     nullptr)
                  .Error() == ErrorCode::Unsupported);
    }

    REQUIRE(set.Close(FixedId(DataLevelId)));
    CHECK(set.Find(FixedId(DataLevelId)) == nullptr);
    REQUIRE(FindMismatchedLevelComponentData(allocator, set, FixedId(DataLevelId), found, unchecked,
                                             nullptr));
    REQUIRE(found.Size() == 2);
    CHECK(unchecked == 0 && !set.Find(FixedId(DataLevelId))->readOnly);
    auto dropped = DropLevelComponentData(allocator, set, scene.lock, FixedId(DataLevelId),
                                          found.View(), nullptr);
    REQUIRE(dropped);
    CHECK(dropped.Value() == 2);
    UniquePtr<World> world = MakeDataWorld(scene.env, 82);
    REQUIRE(world.Get() != nullptr);
    auto opened = OpenLevel(allocator, set, *world, FixedId(DataLevelId));
    REQUIRE(opened);
    CHECK(opened.Value().failedComponentData == 0 && !opened.Value().readOnly);
}

// 버린 뒤 저장이 실패하면(다른 집합이 먼저 저장 — 외부 변경) 메모리 행과 dirty를 되돌린다: 같은
// 집합의 대조가 같은 행을 다시 찾는다.
TEST(LevelEditing_ComponentDataDropSaveFailure) {
    ComponentDataScene scene("level-component-drop-failure");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    DataLevel data(allocator);
    REQUIRE(SaveMismatchedDataLevel(scene, data, 83));
    EditorPackageSet set(allocator, scene.config);
    REQUIRE(set.Initialize());
    Array<EntityRef> found(allocator);
    uint32 unchecked = UnreadComponent;
    REQUIRE(FindMismatchedLevelComponentData(allocator, set, FixedId(DataLevelId), found, unchecked,
                                             nullptr));
    REQUIRE(found.Size() == 2);
    const EditorPackageInfo* info = set.Find(FixedId(DataLevelId));
    REQUIRE(info != nullptr && !info->dirty);
    const uint64 saves = info->saves;

    // 다른 집합이 payload 행을 빼고 먼저 저장한다.
    {
        EditorPackageSet other(allocator, scene.config);
        REQUIRE(other.Initialize());
        REQUIRE(other.Open(FixedId(DataLevelId)));
        REQUIRE(DamageOpenRows(other, DataLevelId, data, RowDamage::MissingRow));
        REQUIRE(other.MarkDirty(FixedId(DataLevelId)));
        REQUIRE(other.Save(FixedId(DataLevelId), scene.lock, EditorSaveOptions{}));
    }

    AssetDiagnostic failure;
    CHECK(DropLevelComponentData(allocator, set, scene.lock, FixedId(DataLevelId), found.View(),
                                 &failure)
              .Error() == ErrorCode::StaleHandle);
    CHECK(failure.code == AssetDiagnosticCode::ExternalModification);
    info = set.Find(FixedId(DataLevelId));
    REQUIRE(info != nullptr);
    CHECK(!info->dirty && info->saves == saves);
    const LevelAsset* asset = DataAsset(set, DataLevelId);
    REQUIRE(asset != nullptr);
    CHECK(asset->componentData.Size() == DataRows + 1);
    Array<EntityRef> again(allocator);
    REQUIRE(FindMismatchedLevelComponentData(allocator, set, FixedId(DataLevelId), again, unchecked,
                                             nullptr));
    CHECK(again.Size() == 2);
}

// 저장(Save)이 실패하면(잡지 않은 잠금) 필드는 이번에 둔 행 bulk를 가리키고, 다음 저장이 그 행을
// 이어 쓴다(같은 ref, 저장소에 쌓이지 않는다).
TEST(LevelEditing_ComponentDataSaveFailureReuse) {
    ComponentDataScene scene("level-component-save-failure");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    DataLevel data(allocator);
    EditorPackageSet set(allocator, scene.config);
    REQUIRE(set.Initialize());
    UniquePtr<World> world = MakeDataWorld(scene.env, 84);
    REQUIRE(world.Get() != nullptr);
    REQUIRE(SaveNewDataLevel(scene, set, *world, data));
    const uint64 saves = set.Find(FixedId(DataLevelId))->saves;
    REQUIRE(SetActorPayload(*world, data.hookActor,
                            Span<const uint8>(ChangedActorBytes, sizeof(ChangedActorBytes))));
    AssetDatabaseLock unheld;
    CHECK(SaveLevel(allocator, set, unheld, *world, data.level, FixedId(DataLevelId)).Error() ==
          ErrorCode::InvalidArgument);
    const LevelAsset* asset = DataAsset(set, DataLevelId);
    REQUIRE(asset != nullptr && RowOf(*asset, data.hookRef) != nullptr);
    const BulkDataRef staged = RowOf(*asset, data.hookRef)->data;
    CHECK(staged.rawBytes == 1 + sizeof(ChangedActorBytes));
    CHECK(set.Find(FixedId(DataLevelId))->saves == saves);

    REQUIRE(SaveLevel(allocator, set, scene.lock, *world, data.level, FixedId(DataLevelId)));
    asset = DataAsset(set, DataLevelId);
    REQUIRE(asset != nullptr && asset->componentData.Size() == DataRows);
    CHECK(RowOf(*asset, data.hookRef)->data == staged);
    const EditorPackageInfo* info = set.Find(FixedId(DataLevelId));
    REQUIRE(info != nullptr && info->store != nullptr);
    // 본문과 0 byte가 아닌 행 셋의 bulk다(실패한 저장의 본문은 빠진다).
    CHECK(info->saves == saves + 1 && info->store->Count() == 1 + (DataRows - 1));
}

// 선언 subobject Component(이름 경로 "part")의 행도 저장하고 새 집합으로 다시 열면 편입 전에 같은
// byte를 읽는다.
TEST(LevelEditing_ComponentDataDeclaredSubobject) {
    ComponentDataScene scene("level-component-subobject");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    EntityRef partRef(allocator);
    {
        EditorPackageSet set(allocator, scene.config);
        REQUIRE(set.Initialize());
        UniquePtr<World> world = MakeDataWorld(scene.env, 85);
        REQUIRE(world.Get() != nullptr);
        auto path = ParseLogicalPath(allocator, "/Game/Maps/Data");
        REQUIRE(path);
        REQUIRE(NewLevelAsset(allocator, set, scene.env.types, path.Value(), FixedId(DataLevelId)));
        auto opened = OpenLevel(allocator, set, *world, FixedId(DataLevelId));
        REQUIRE(opened);
        SpawnParams params;
        params.level = opened.Value().level;
        auto actor = world->SpawnActor<NativeSubobjectActor>(params);
        REQUIRE(actor);
        ObjectHandle part{};
        (void)world->With<NativeSubobjectActor>(actor.Value(),
                                                [&](NativeSubobjectActor& value) noexcept {
                                                    part = value.part.Handle();
                                                    return true;
                                                });
        REQUIRE(!part.IsNull());
        REQUIRE(SetComponentPayload(*world, part,
                                    Span<const uint8>(ComponentBytes, sizeof(ComponentBytes)),
                                    ErrorCode::None, false));
        REQUIRE(StoreEntityRef(allocator, *world, part, opened.Value().level, partRef));
        CHECK(partRef.subPath.View() == "part");
        REQUIRE(SaveLevel(allocator, set, scene.lock, *world, opened.Value().level,
                          FixedId(DataLevelId)));
        const LevelAsset* asset = DataAsset(set, DataLevelId);
        REQUIRE(asset != nullptr && asset->componentData.Size() == 1);
        CHECK(asset->componentData[0].entity == partRef.entity &&
              asset->componentData[0].subPath.View() == "part" &&
              asset->componentData[0].type == ObjectTypeIdOf<NativePayloadComponent>());
    }

    EditorPackageSet set(allocator, scene.config);
    REQUIRE(set.Initialize());
    UniquePtr<World> world = MakeDataWorld(scene.env, 86);
    REQUIRE(world.Get() != nullptr);
    auto opened = OpenLevel(allocator, set, *world, FixedId(DataLevelId));
    REQUIRE(opened);
    CHECK(opened.Value().failedComponentData == 0 && !opened.Value().readOnly);
    const ObjectHandle part = world->Resolve(partRef, opened.Value().level);
    REQUIRE(!part.IsNull());
    CHECK(PayloadIs<NativePayloadComponent>(
        *world, part, Span<const uint8>(ComponentBytes, sizeof(ComponentBytes)), 1));
    CHECK(ReadForLevelBeforeRegistration(*world, part));
}

namespace {

// 묶음 원본 찾기다(열린 패키지의 대표 객체).
Result<ObjectHandle> FindComponentDataSource(void* user, AssetId original) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return packages.Registry().FindChild(packages.Access(), info->package, StringView());
}

// 묶음 원본 bulk 읽기다(열린 패키지의 저장소).
Result<Span<const uint8>> ReadComponentDataBulk(void* user, AssetId original,
                                                const BulkDataRef& ref) noexcept {
    auto& packages = *static_cast<EditorPackageSet*>(user);
    const EditorPackageInfo* info = packages.Find(original);
    if (info == nullptr || info->store == nullptr) {
        return Result<Span<const uint8>>::Failure(ErrorCode::NotFound);
    }

    return info->store->ReadBulk(ref);
}

// copy 사본의 행이 원본 행과 entity만 사본 값으로 다르고(키 순) 열면 노드마다 같은 byte인지 본다.
void CheckDuplicatedRows(ComponentDataScene& scene, EditorPackageSet& set, const DataLevel& data,
                         uint64 copy, uint64 salt) noexcept {
    REQUIRE(set.Open(FixedId(copy)));
    const LevelAsset* original = DataAsset(set, DataLevelId);
    const LevelAsset* duplicated = DataAsset(set, copy);
    REQUIRE(original != nullptr && duplicated != nullptr);
    REQUIRE(duplicated->componentData.Size() == original->componentData.Size());
    CHECK(CheckLevelComponentDataTable(duplicated->componentData.View(), FixedId(copy)));
    for (const LevelComponentData& row : original->componentData) {
        const Guid entity =
            DeriveGuid(World::DuplicatedEntityDomain, FixedId(copy).value, row.entity);
        const LevelComponentData* mapped =
            FindLevelComponentData(duplicated->componentData.View(), entity, row.subPath.View());
        REQUIRE(mapped != nullptr);
        CHECK(mapped->type == row.type && mapped->hash == row.hash &&
              mapped->data.SameContent(row.data) && mapped->codec == row.codec &&
              SameBytes(mapped->head.View(), row.head.View()));
    }

    UniquePtr<World> world = MakeDataWorld(scene.env, salt);
    REQUIRE(world.Get() != nullptr);
    auto opened = OpenLevel(scene.env.allocator, set, *world, FixedId(copy));
    REQUIRE(opened);
    CHECK(opened.Value().failedComponentData == 0 && !opened.Value().readOnly);
    EntityRef key(scene.env.allocator);
    key.entity =
        DeriveGuid(World::DuplicatedEntityDomain, FixedId(copy).value, data.payloadRef.entity);
    REQUIRE(key.subPath.TryAssign(data.payloadRef.subPath.View()));
    CHECK(PayloadIs<NativePayloadComponent>(
        *world, world->Resolve(key, opened.Value().level),
        Span<const uint8>(ComponentBytes, sizeof(ComponentBytes)), 1));
    key.entity =
        DeriveGuid(World::DuplicatedEntityDomain, FixedId(copy).value, data.innerRef.entity);
    REQUIRE(key.subPath.TryAssign(data.innerRef.subPath.View()));
    CHECK(PayloadIs<NativePayloadObject>(*world, world->Resolve(key, opened.Value().level),
                                         Span<const uint8>(InnerBytes, sizeof(InnerBytes)), 1));
}

} // namespace

// 복제·묶음 복제는 행 entity를 본문 Actor와 같은 변환(DeriveGuid(DuplicatedEntityDomain, 사본 id,
// 옛 값))으로 바꾸고 다시 정렬한다. 원본 행은 그대로다.
TEST(LevelEditing_ComponentDataDuplicate) {
    ComponentDataScene scene("level-component-duplicate");
    REQUIRE(scene.ready);
    Allocator& allocator = scene.env.allocator;
    DataLevel data(allocator);
    EditorPackageSet set(allocator, scene.config);
    REQUIRE(set.Initialize());
    {
        UniquePtr<World> world = MakeDataWorld(scene.env, 60);
        REQUIRE(world.Get() != nullptr);
        REQUIRE(SaveNewDataLevel(scene, set, *world, data));
    }

    auto copyPath = ParseLogicalPath(allocator, "/Game/Maps/DataCopy");
    auto groupPath = ParseLogicalPath(allocator, "/Game/Kit/DataCopy");
    REQUIRE(copyPath && groupPath);
    REQUIRE(set.Duplicate(FixedId(DataLevelId), copyPath.Value(), FixedId(DataCopyId), scene.lock));
    const LevelAsset* original = DataAsset(set, DataLevelId);
    REQUIRE(original != nullptr && original->componentData.Size() == DataRows);
    CHECK(RowOf(*original, data.payloadRef) != nullptr);
    CheckDuplicatedRows(scene, set, data, DataCopyId, 61);

    PackageAssetRemap table[] = {{FixedId(DataLevelId), FixedId(DataGroupCopyId)}};
    const ObjectAccessContext setAccess = set.Access();
    AssetDuplicateGroup group(allocator, set.Registry(), setAccess, scene.hooks, table,
                              &FindComponentDataSource, &set, &ReadComponentDataBulk);
    REQUIRE(set.Duplicate(FixedId(DataLevelId), groupPath.Value(), FixedId(DataGroupCopyId),
                          Span<const PackageAssetRemap>(table), scene.lock, nullptr, nullptr,
                          &group));
    CheckDuplicatedRows(scene, set, data, DataGroupCopyId, 62);
}

} // namespace level_component_data_tests_file
