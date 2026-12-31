#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "RecordingNavigation.h"

#include <Base/InitializerList.h>
#include <AssetCooker/EditorDependencyOpener.h>
#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Tests/GateStreamedIoTestSupport.h>
#include <AssetRuntime/Tests/ManagerTestSupport.h>
#include <Base/Compiler.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssets/LevelComponentTable.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelLoader.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelCook.h>
#include <Navigation/NavigationModule.h>
#include <Navigation/NavigationSettings.generated.h>
#include <Navigation/NavigationSettings.h>
#include <Object/NativeEditData.h>
#include <Platform/Atomics.h>
#include <Task/WorkerScheduler.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldTestFixtures/CookedComponentFixture.generated.h>
#include <WorldTestFixtures/EditorOnlyFixture.generated.h>
#include <WorldTestFixtures/SaveFixture.generated.h>
#include <WorldTestFixtures/WorldSettingsFixture.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include <string.h>

// 레벨 런타임 로더 시험이다(Docs/Design/LevelPackage/03-SaveLoad.ko.md 3.3절 LP5b): 편집 World
// 레벨을 에디터 패키지로 저장하고 레벨 쿠킹 처리기로 쿠킹한 byte를 AssetManager(gate IO)에 올린 뒤
// LevelLoader(World Subsystem)로 읽는다 — sidecar Zstd 본문(검증 inline)·패키지 안 본문(서버
// 프로필)·worker 검증, 인스턴스 Guid 편입과 같은 Entity ID 거부, 손상 sidecar CorruptData(World
// 불변), 본문 읽기 중 취소(callback 없음), World 종료 ShuttingDown, 인자 오류, UnloadLevel.
using namespace rocks;
using namespace rocks::editor_set_test;
using world_fixture::SaveActor;
using world_fixture::SaveComponent;
namespace level_loader_tests_file {

namespace {

constexpr uint64 LevelId = 5301;
constexpr uint32 LevelActors = 3;
// 편입한 Level의 Actor 수다(원본이 편집 World Level이라 0번 WorldSettings가 더 있다 — Docs/Design/
// WorldSettings 2.3절).
constexpr uint32 LoadedActors = LevelActors + 1;
// 쿠킹 색인에 없는 에셋이다(저장 때 없던 대상 — 의존 목록 밖 Soft 값).
constexpr uint64 MissingAssetId = 5399;
constexpr Guid InstanceGuid{0x1e5e1000aa000000ull, 0x77};
// 쿠킹 색인에 없는 레벨 조명 자료다(Docs/Design/Ignis 14.6.7절 — 읽지 못한다).
constexpr uint64 MissingLightingId = 5398;
// 레벨 요청 하나가 끝날 때까지 돌리는 진행 횟수의 상한이다(단계마다 한 번 — 시간에 기대지
// 않는다).
constexpr uint32 LoadRounds = 8;

struct LevelFields {
    BulkDataRef body{};
    const LevelBodyEncodeResult* encoded = nullptr;
    // assetReferences에 둘 Hard 대상이다(null이면 비운다).
    ObjectHandle reference{};
    // navigationData bulk다(비면 데이터 없음).
    BulkDataRef navigation{};
    // componentData 행이다(키 순 — 07-ComponentData.ko.md 7.2절).
    Span<const LevelComponentData> componentData{};
    // lightingData 대상이다(비면 없음 — Docs/Design/Ignis 14.6.7절).
    AssetId lighting{};
    // LevelAsset::streaming과 기술자 행이다(Docs/Design/WorldStreaming 2.5절).
    bool streaming = false;
    Span<const StreamingActorDescriptor> descriptors{};
};

Result<void> WriteFields(ObjectRegistry& registry, const ObjectAccessContext& access,
                         ObjectHandle asset, void* user) noexcept {
    const LevelFields& fields = *static_cast<const LevelFields*>(user);
    auto borrowed = registry.ResolveForWrite<LevelAsset>(access, asset);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    LevelAsset& level = *borrowed.Value().Get().Value();
    level.body = fields.body;
    level.bodyTypes.Clear();
    level.bodySubobjects.Clear();
    if (auto copied = level.bodyTypes.TryAppend(fields.encoded->description.types.View());
        !copied) {
        return copied;
    }

    if (auto copied = level.bodySubobjects.TryAppend(fields.encoded->description.subobjects.View());
        !copied) {
        return copied;
    }

    level.objectCount = fields.encoded->description.objectCount;
    level.actorCount = fields.encoded->actorCount;
    level.navigationData = fields.navigation;
    level.navigationCodec = WorldBodyCodec::None;
    level.navigationRawBytes = 0;
    level.componentData.Clear();
    for (const LevelComponentData& row : fields.componentData) {
        LevelComponentData copy(level.componentData.GetAllocator());
        copy.entity = row.entity;
        copy.type = row.type;
        copy.data = row.data;
        copy.hash = row.hash;
        if (auto assigned = copy.subPath.TryAssign(row.subPath.View()); !assigned) {
            return assigned;
        }

        if (auto pushed = level.componentData.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    level.streaming = fields.streaming;
#if ROCKS_WITH_EDITOR_DATA
    level.streamingDescriptors.Clear();
    if (auto copied = CopyStreamingDescriptors(fields.descriptors, level.streamingDescriptors);
        !copied) {
        return copied;
    }
#endif

    if (!fields.lighting.IsNull()) {
        if (auto assigned = level.lightingData.TryAssign(fields.lighting, ""); !assigned) {
            return assigned;
        }
    }

    if (auto cleared = registry.ClearReferences(access, asset, level.assetReferences); !cleared) {
        return cleared;
    }

    return fields.reference.IsNull()
               ? Result<void>::Success()
               : registry.AddReference(access, asset, level.assetReferences, fields.reference);
}

// componentData 행 쿠커다(07-ComponentData.ko.md 7.4절): 쿠킹 byte = 에디터 byte에서 판 byte를 뺀
// payload다(로드 hook이 그대로 받는다).
class PayloadCooker final : public LevelComponentDataCooker {
public:
    Result<void> WriteLevelKey(NuggetKeyWriter& writer, const AssetIndexEntry&,
                               const AssetIndex&) const noexcept override {
        writer.WriteU32(1);
        return Result<void>::Success();
    }

    Result<void> WriteComponentKey(NuggetKeyWriter& writer,
                                   const LevelComponentCookInput& input) const noexcept override {
        writer.WriteU32(static_cast<uint32>(input.row->bytes.Size()));
        return Result<void>::Success();
    }

    Result<void> CookComponent(CookContext&, const LevelComponentCookInput& input,
                               Array<uint8>& out) const noexcept override {
        const Span<const uint8> bytes = input.row->bytes;
        return bytes.Size() <= 1 ? Result<void>::Success()
                                 : out.TryAppend(bytes.Slice(1, bytes.Size() - 1));
    }
};

// componentData 시험 payload다(첫 Actor의 CookedPayloadComponent, 둘째 Actor의 파생 Component).
constexpr uint8 BasePayload[] = {0x5a, 0x5b};
constexpr uint8 ChildPayload[] = {0x6c};
constexpr uint8 PoisonPayload[] = {world_fixture::CookedPayloadPoison};

// 쿠킹 설정이다.
struct CookSetup {
    CookBulkCodec codec = CookBulkCodec::None;
    // 거짓이면 sidecar 출력이 없다(서버 프로필 — 본문이 패키지 안).
    bool sidecar = true;
    // 참이면 Actor 하나가 에셋 Base(Hard)를 가리키고 Base도 쿠킹한다(basePackage).
    bool withHard = false;
    // withHard와 함께 참이면 Actor는 Base를 가리키지 않고, 레벨이 Base를 파생 에셋으로 선언한
    // 것처럼 쿠킹한다(Docs/Design/AssetSystem 24.5절).
    bool declaresHard = false;
    // 참이면 Actor 하나(두 번째)가 색인에 없는 에셋을 가리킨다(쿠킹 경고, 의존 목록 밖).
    bool withMissing = false;
    // 참이면 편집 World에서 EditorOnly Actor 하나와 첫 Actor의 EditorOnly Component를 더한다(쿠킹
    // Strip이 뺀다).
    bool withEditorOnly = false;
    // withEditorOnly와 함께 참이면 첫 Actor의 참조 Component가 EditorOnly Component를 강한 참조로
    // 가리킨다(쿠킹 검증 EditorOnlyStrongReference — 저장 검증을 거치지 않은 본문).
    bool withEditorOnlyReference = false;
    // 참이면 Level 배치 기록에 SavePlacement 하나(value = PlacementValue)를 둔다(Prefab 14.7절 —
    // 쿠킹·Strip 뒤에도 남고 편입 뒤 펼친다).
    bool withPlacement = false;
    // 쿠킹이 실패하면 그 진단을 담는다(null이면 담지 않는다).
    AssetDiagnostic* cookFailure = nullptr;
    // 비지 않으면 에디터 패키지 navigationData byte다(Navigation 5.6절 — 쿠킹이 옮긴다).
    Span<const uint8> navigation{};
    // 참이면 쿠킹 처리기에 빈 프로젝트 agent 지문 표를 두어 navigation 데이터를 검사한다(NV5b2).
    bool checkNavigation = false;
    // 쿠킹 경고를 받는 곳이다(null이면 받지 않는다).
    Array<CookDiagnostic>* cookWarnings = nullptr;
    // 쿠킹 뒤 에디터 LevelAsset navigation 필드가 쿠킹 전 값으로 돌아왔는지 담는다(null이면 보지
    // 않는다).
    bool* navigationRestored = nullptr;
    // 있으면 첫 Actor에 CookedPayloadComponent(BasePayload)·둘째 Actor에
    // CookedPayloadChildComponent (ChildPayload)를 더해 그 native 편집 데이터를 componentData
    // 행으로 두고, 이 쿠커를 CookedPayloadComponent에 걸어
    // 쿠킹한다(07-ComponentData.ko.md 7.4절·7.6절).
    const LevelComponentDataCooker* componentCooker = nullptr;
    // 참이면 기반 Component payload가 PoisonPayload다(로드 hook이 거부한다).
    bool poisonComponentData = false;
    // 있으면 두 Component의 같은 레벨 EntityRef를 (기반, 파생) 순으로 담는다.
    Array<EntityRef>* componentRefs = nullptr;
    // 참이면 편집 World 설정 클래스가 EditorNoteWorldSettings이고 Level의 것에 editorNote =
    // EditorNoteValue·gameValue = GameNoteValue를 둔다(쿠킹이 EditorOnly 필드를 빼는지 — WT2).
    bool editorNoteSettings = false;
    // 레벨에 Actor 폴더 하나를 두고 첫 SaveActor를 넣는다(Docs/Design/RocksStrata 46.3절).
    bool withFolder = false;
    // 비지 않으면 LevelAsset.lightingData 대상이다(Docs/Design/Ignis 14.6.7절).
    AssetId lightingData{};
    // 참이면 스트리밍 레벨이다(맵 설정·LevelAsset::streaming·Actor마다 늘 읽는 기술자 행 — 셀이
    // 없다).
    bool streaming = false;
    // streaming과 함께 참이면 SaveActor 행을 원점에 두어 셀 하나로 나눈다.
    bool streamingCell = false;
};

constexpr int32 EditorNoteValue = 7;
constexpr int32 GameNoteValue = 9;
// 편집 레벨의 Actor 폴더다(쿠킹이 뺀다).
constexpr Guid FolderGuid{0x0f01de0000000001ull, 0x11};
constexpr StringView FolderName = "Lights";

// 편집 World의 node(CookedPayloadComponent 계열)에 payload를 두고 그 행(키·형·native 편집 byte)을
// rows·bytes 끝에 둔다. refs가 있으면 키를 더한다.
bool AddComponentRow(Allocator& allocator, World& world, ObjectHandle level, ObjectHandle node,
                     TypeId type, Span<const uint8> payload, Array<LevelComponentData>& rows,
                     Array<Array<uint8>>& bytes, Array<EntityRef>* refs) noexcept {
    auto set = world.With<world_fixture::CookedPayloadComponent>(
        node, [&](world_fixture::CookedPayloadComponent& value) noexcept {
            return value.payload.TryAppend(payload);
        });
    auto ref = world.MakeEntityRef(allocator, node, level);
    if (!set || !ref) {
        return false;
    }

    Array<uint8> written(allocator);
    LevelComponentData row(allocator);
    row.entity = ref.Value().entity;
    row.type = type;
    if (!WriteNodeNativeEditData(world.Objects(), world.Access(), node,
                                 NativeEditDataPurpose::LevelSave, written) ||
        !row.subPath.TryAssign(ref.Value().subPath.View())) {
        return false;
    }

    row.hash = ContentHasher::Hash(written.View());
    if (refs != nullptr && !refs->TryPushBack(Move(ref.Value()))) {
        return false;
    }

    return rows.TryPushBack(Move(row)).IsOk() && bytes.TryPushBack(Move(written)).IsOk();
}

constexpr int32 PlacementValue = 17;

// level의 스트리밍을 켜고 Actor마다 행을 rows에 둔다(저장이 만드는 표 자리). cell이면 SaveActor를
// 원점에 둔다.
bool DescribeStreaming(World& world, ObjectHandle level, bool cell,
                       Array<StreamingActorDescriptor>& rows) noexcept {
    if (!world.With<WorldSettings>(
            world.LevelWorldSettings(level),
            [](WorldSettings& settings) noexcept { settings.streaming.enabled = true; })) {
        return false;
    }

    auto described = world.With<Level>(level, [&](Level& value) noexcept {
        for (const ObjectHandle actor : value.Actors()) {
            StreamingActorDescriptor row(rows.GetAllocator());
            auto type = world.Objects().AcquireType(world.Access(), actor);
            auto entity =
                world.With<Actor>(actor, [](Actor& each) noexcept { return each.GetEntityGuid(); });
            if (!type || !entity) {
                return false;
            }

            row.type = type.Value().Id();
            row.entity = entity.Value();
            row.spatiallyLoaded = cell && row.type == ObjectTypeIdOf<SaveActor>();
            if (!rows.TryPushBack(Move(row))) {
                return false;
            }
        }

        return true;
    });
    return described && described.Value();
}

// 편집 World 레벨(SaveActor LevelActors개 — 값·Component)을 에디터 패키지로 저장하고 쿠킹한다.
// 쿠킹 패키지·sidecar byte를 package·sidecar에, withHard면 Base 쿠킹 패키지를 basePackage에 둔다.
bool CookLevel(AssetEnv& env, const CookSetup& setup, Array<uint8>& package, Array<uint8>& sidecar,
               Array<uint8>& basePackage) noexcept {
    Sources sources(env.allocator);
    if (setup.withHard && !MakeSources(env, sources)) {
        return false;
    }

    LevelBodyEncodeResult editor(env.allocator);
    Array<LevelComponentData> componentRows(env.allocator);
    Array<Array<uint8>> componentBytes(env.allocator);
    Array<StreamingActorDescriptor> streamingRows(env.allocator);
    {
        WorldDesc desc;
        desc.name = "LevelLoaderSource";
        // 편집 World Level이라 0번 WorldSettings가 있다(저장·쿠킹 검증 — WorldSettings 4.2절).
        desc.kind = WorldKind::Editor;
        desc.context = {0x4c4c53ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        if (setup.editorNoteSettings) {
            desc.worldSettingsType = ObjectTypeIdOf<world_fixture::EditorNoteWorldSettings>();
        }

        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        World& world = *made.Value();
        auto level = world.CreateLevel("Loaded");
        if (!level) {
            return false;
        }

        if (setup.editorNoteSettings &&
            !world.With<world_fixture::EditorNoteWorldSettings>(
                world.LevelWorldSettings(level.Value()),
                [](world_fixture::EditorNoteWorldSettings& value) noexcept {
#if ROCKS_WITH_EDITOR_DATA
                    value.editorNote = EditorNoteValue;
                    // 굽기 설정은 EditorOnly라 쿠킹이 뺀다(Ignis 14.8.1절).
                    value.lightBakeSettings.maxBounces = 5;
                    value.lightBakeSettings.quality = LightBakeQuality::Production;
#endif
                    value.gameValue = GameNoteValue;
                    value.forceNoPrecomputedLighting = true;
                    value.forceVolumeLightmapsOnly = true;
                })) {
            return false;
        }

        if (setup.withPlacement) {
            Array<InstancedStruct<>> placements(env.allocator);
            InstancedStruct<> element;
            if (!element.Emplace<world_fixture::SavePlacement>(env.types, env.allocator)) {
                return false;
            }

            element.Get<world_fixture::SavePlacement>()->value = PlacementValue;
            if (!placements.TryPushBack(Move(element)) ||
                !world.SetLevelPlacements(level.Value(), Move(placements))) {
                return false;
            }
        }

        // World의 Actor 고르기에서 WorldSettings(persistent Level 것, 편집 World면 이 Level
        // 것)를 뺀다.
        const auto isSettings = [&](ObjectHandle actor) noexcept {
            return actor == world.LevelWorldSettings(world.PersistentLevel()) ||
                   actor == world.LevelWorldSettings(level.Value());
        };
        SpawnParams params;
        params.level = level.Value();
        for (uint32 index = 0; index < LevelActors; ++index) {
            auto actor = world.SpawnActorDeferred<SaveActor>(params);
            if (!actor || !world.AddComponent<SaveComponent>(actor.Value()) ||
                !world.With<SaveActor>(actor.Value(), [&](SaveActor& value) noexcept {
                    value.score = static_cast<int32>(index + 1);
                    if (setup.withMissing && index == 1) {
                        return value.asset.TryAssign(FixedId(MissingAssetId), "").IsOk();
                    }

                    return !setup.withHard || setup.declaresHard || index != 0 ||
                           value.asset.TryAssign(FixedId(BaseId), "").IsOk();
                })) {
                return false;
            }
        }

#if ROCKS_WITH_EDITOR_DATA
        if (setup.withFolder) {
            auto added = world.With<Level>(level.Value(), [](Level& value) noexcept {
                return value.AddFolder(FolderGuid, FolderName, Guid{});
            });
            if (!added) {
                return false;
            }

            world.ForEachActor([&](ObjectHandle actor) noexcept {
                if (!isSettings(actor)) {
                    (void)world.With<Actor>(
                        actor, [](Actor& value) noexcept { value.SetFolderId(FolderGuid); });
                }
            });
        }
#endif

        if (setup.withEditorOnly) {
            auto marker = world.SpawnActorDeferred<world_fixture::EditorMarkerActor>(params);
            ObjectHandle first{};
            world.ForEachActor([&](ObjectHandle actor) noexcept {
                if (first.IsNull() && !isSettings(actor)) {
                    first = actor;
                }
            });
            auto editorOnly = first.IsNull()
                                  ? Result<ObjectHandle>::Failure(ErrorCode::NotFound)
                                  : world.AddComponent<world_fixture::EditorMarkerComponent>(first);
            if (!marker || !editorOnly) {
                return false;
            }

            if (setup.withEditorOnlyReference) {
                auto probe = world.AddComponent<world_fixture::ReferenceProbeComponent>(first);
                if (!probe ||
                    !world.With<world_fixture::ReferenceProbeComponent>(
                        probe.Value(), [&](world_fixture::ReferenceProbeComponent& value) noexcept {
                            return world.Objects()
                                .SetReference(world.Access(), probe.Value(), value.strong,
                                              editorOnly.Value())
                                .IsOk();
                        })) {
                    return false;
                }
            }
        }

        if (setup.componentCooker != nullptr) {
            ObjectHandle actors[2] = {};
            usize found = 0;
            world.ForEachActor([&](ObjectHandle actor) noexcept {
                if (found < 2 && !isSettings(actor)) {
                    actors[found++] = actor;
                }
            });
            if (found != 2) {
                return false;
            }

            auto base = world.AddComponent<world_fixture::CookedPayloadComponent>(actors[0]);
            auto child = world.AddComponent<world_fixture::CookedPayloadChildComponent>(actors[1]);
            const Span<const uint8> basePayload = setup.poisonComponentData
                                                      ? Span<const uint8>(PoisonPayload)
                                                      : Span<const uint8>(BasePayload);
            if (!base || !child ||
                !AddComponentRow(env.allocator, world, level.Value(), base.Value(),
                                 GeneratedType<world_fixture::CookedPayloadComponent>::Id(),
                                 basePayload, componentRows, componentBytes, setup.componentRefs) ||
                !AddComponentRow(env.allocator, world, level.Value(), child.Value(),
                                 GeneratedType<world_fixture::CookedPayloadChildComponent>::Id(),
                                 Span<const uint8>(ChildPayload), componentRows, componentBytes,
                                 setup.componentRefs)) {
                return false;
            }

            // 행은 키 순이다(07-ComponentData.ko.md 7.2절).
            if (LevelComponentDataLess(componentRows[1], componentRows[0])) {
                LevelComponentData held = Move(componentRows[0]);
                componentRows[0] = Move(componentRows[1]);
                componentRows[1] = Move(held);
                Array<uint8> heldBytes = Move(componentBytes[0]);
                componentBytes[0] = Move(componentBytes[1]);
                componentBytes[1] = Move(heldBytes);
            }
        }

        if (setup.streaming &&
            !DescribeStreaming(world, level.Value(), setup.streamingCell, streamingRows)) {
            return false;
        }

        if (!EncodeLevelBody(env.allocator, world.Objects(), env.types, world.Access(),
                             level.Value(), LevelSaveConfig::Editor, editor) ||
            !world.Shutdown()) {
            return false;
        }
    }

    TempProject root("level-loader");
    Project project(env.allocator, root.Root());
    if (!root.made || !project.ready ||
        (setup.withHard && !project.files.AddFile("Base.rasset", sources.base.View())) ||
        !project.Rebuild()) {
        return false;
    }

    AssetTypeHookTable hooks(env.allocator, env.types);
    auto registration = RegisterLevelAssetHooks(hooks);
    if (!registration) {
        return false;
    }

    EditorPackageSetConfig config = Config(env, project);
    config.hooks = &hooks;
    EditorPackageSet set(env.allocator, config);
    AssetDatabaseLock lock;
    auto path = ParseLogicalPath(env.allocator, "/Game/Maps/Loaded");
    if (!set.Initialize() || !lock.Acquire(project.layout, 0) || !path) {
        return false;
    }

    auto made = NewLevelAsset(env.allocator, set, env.types, path.Value(), FixedId(LevelId));
    if (!made) {
        return false;
    }

    // 저장 단계처럼 Hard 대상의 handle을 assetReferences에 둔다(쿠킹 의존 부분집합 — LP4d).
    ObjectHandle base{};
    ObjectHandle basePackageHandle{};
    if (setup.withHard) {
        auto opened = set.Open(FixedId(BaseId));
        if (!opened) {
            return false;
        }

        basePackageHandle = opened.Value();
        auto representative = set.Registry().FindChild(set.Access(), opened.Value(), StringView());
        if (!representative) {
            return false;
        }

        if (!setup.declaresHard) {
            base = representative.Value();
        }
    }

    auto staged = set.StageBulk(FixedId(LevelId), Move(editor.bytes));
    LevelFields fields{staged ? staged.Value() : BulkDataRef{}, &editor, base};
    fields.lighting = setup.lightingData;
    fields.streaming = setup.streaming;
    fields.descriptors = streamingRows.View();
    if (!setup.navigation.IsEmpty()) {
        Array<uint8> navigation(env.allocator);
        if (!navigation.TryAppend(setup.navigation)) {
            return false;
        }

        auto navigationRef = set.StageBulk(FixedId(LevelId), Move(navigation));
        if (!navigationRef) {
            return false;
        }

        fields.navigation = navigationRef.Value();
    }

    for (usize index = 0; index < componentRows.Size(); ++index) {
        auto rowRef = set.StageBulk(FixedId(LevelId), Move(componentBytes[index]));
        if (!rowRef) {
            return false;
        }

        componentRows[index].data = rowRef.Value();
    }

    fields.componentData = componentRows.View();
    if (!staged || !set.WriteSaveFields(FixedId(LevelId), &WriteFields, &fields) ||
        !set.Save(FixedId(LevelId), lock, EditorSaveOptions{})) {
        return false;
    }

    auto entry = project.index.FindById(FixedId(LevelId));
    const EditorPackageInfo* info = set.Find(FixedId(LevelId));
    if (!entry || info == nullptr) {
        return false;
    }

    // 로더 장면의 쿠킹 설정(프로필·쿠커 버전)과 맞춘다.
    const PackageWriteOptions expected = CookedOptions();
    TargetProfile profile(env.allocator);
    if (!profile.id.TryAssign(expected.profileId)) {
        return false;
    }

    profile.bulkCodec = setup.codec;
    LevelCookProcessor processor(env.allocator);
    DefaultCookProcessor fallback;
    CookProcessorTable table(env.allocator, env.types, fallback);
    uint64 opens = 0;
    EditorDependencyOpener opener(set, opens);
    MemoryPackageSink sink(env.allocator);
    MemoryPackageSink side(env.allocator);
    AssetDiagnostic failure;
    CookContext context;
    context.allocator = &env.allocator;
    context.registry = &set.Registry();
    context.access = set.Access();
    context.package = made.Value();
    context.entry = entry.Value();
    context.index = &project.index;
    context.hooks = &hooks;
    context.profile = &profile;
    context.profileSettings = expected.profileSettings;
    context.cookerVersion = expected.cookerVersion;
    context.bulkSource = info->store;
    context.sink = &sink;
    context.sidecar = setup.sidecar ? &side : nullptr;
    context.failure = &failure;
    context.dependencies = &opener;
    context.warnings = setup.cookWarnings;
    const AssetId declared[] = {FixedId(BaseId)};
    if (setup.declaresHard) {
        context.derivedAssets = declared;
    }

    if (setup.checkNavigation) {
        processor.SetNavigationFingerprints(Array<NavAgentFingerprint>(env.allocator));
    }

    if (!RegisterLevelCookProcessor(&processor, table)) {
        return false;
    }

    if (setup.componentCooker != nullptr &&
        !processor.AddComponentDataCooker(
            GeneratedType<world_fixture::CookedPayloadComponent>::Id(), *setup.componentCooker)) {
        return false;
    }

    if (!processor.Cook(context)) {
        if (setup.cookFailure != nullptr) {
            *setup.cookFailure = failure;
        }

        return false;
    }

    if (setup.navigationRestored != nullptr) {
        *setup.navigationRestored = false;
        (void)WithBorrow<LevelAsset>(
            set.Registry(), RepresentativeOf(set, LevelId), [&](LevelAsset& asset) noexcept {
                *setup.navigationRestored = asset.navigationData == fields.navigation &&
                                            asset.navigationCodec == WorldBodyCodec::None &&
                                            asset.navigationRawBytes == 0;
                return true;
            });
    }

    package.Clear();
    sidecar.Clear();
    basePackage.Clear();
    if (!package.TryAppend(sink.Bytes()) || !sidecar.TryAppend(side.Bytes())) {
        return false;
    }

    if (!setup.withHard) {
        return true;
    }

    // Base는 기본 처리기로 쿠킹한다(패키지 안 bulk).
    auto baseEntry = project.index.FindById(FixedId(BaseId));
    const EditorPackageInfo* baseInfo = set.Find(FixedId(BaseId));
    if (!baseEntry || baseInfo == nullptr) {
        return false;
    }

    MemoryPackageSink baseSink(env.allocator);
    CookContext baseContext = context;
    baseContext.package = basePackageHandle;
    baseContext.entry = baseEntry.Value();
    baseContext.bulkSource = baseInfo->store;
    baseContext.sink = &baseSink;
    baseContext.sidecar = nullptr;
    return fallback.Cook(baseContext).IsOk() && basePackage.TryAppend(baseSink.Bytes());
}

// 결과 기록이다.
struct LoadRecord {
    uint32 calls = 0;
    ErrorCode error = ErrorCode::None;
    LoadedLevel level;
};

LevelLoadCallback Record(Allocator& allocator, LoadRecord& record) noexcept {
    auto made =
        LevelLoadCallback::TryCreate(allocator, [&record](Result<LoadedLevel> loaded) noexcept {
            ++record.calls;
            record.error = loaded ? ErrorCode::None : loaded.Error();
            if (loaded) {
                record.level = Move(loaded.Value());
            }
        });
    return made ? Move(made.Value()) : LevelLoadCallback();
}

// 쿠킹 레벨을 올린 AssetManager와 LevelLoader를 가진 World다.
struct LevelLoadScene {
    explicit LevelLoadScene(AssetEnv& sceneEnv) noexcept
        : env(sceneEnv), package(sceneEnv.allocator), sidecar(sceneEnv.allocator),
          basePackage(sceneEnv.allocator), rig(sceneEnv), io(sceneEnv.allocator),
          scheduler(sceneEnv.allocator) {
    }

    ~LevelLoadScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        if (schedulerStarted) {
            CHECK(scheduler.Shutdown());
        }
    }

    // corrupt면 sidecar 가운데 byte를 뒤집는다(블록 해시 불일치). workerValidation이면 World에 GC
    // worker scheduler를 준다.
    bool Start(const CookSetup& setup, bool corrupt = false,
               bool workerValidation = false) noexcept {
        if (!CookLevel(env, setup, package, sidecar, basePackage)) {
            return false;
        }

        if (corrupt && !sidecar.IsEmpty()) {
            sidecar[sidecar.Size() - 1] = static_cast<uint8>(sidecar[sidecar.Size() - 1] ^ 0xff);
        }

        LoaderNode& node = rig.scene.Add(LevelId);
        node.cookedPackage = package.View();
        node.cookedSidecar = sidecar.View();
        if (!basePackage.IsEmpty()) {
            rig.scene.Add(BaseId).cookedPackage = basePackage.View();
        }

        if (!rig.Cook()) {
            return false;
        }

        for (usize index = 0; index < rig.scene.FileCount(); ++index) {
            if (!rig.scene.SidecarAt(index).IsEmpty() &&
                !io.Add(rig.scene.SidecarPathAt(index), rig.scene.SidecarAt(index).View())) {
                return false;
            }
        }

        rig.config.streamedIo = &io;
        if (!rig.Start()) {
            return false;
        }

        if (workerValidation) {
            WorkerSchedulerConfig config;
            config.workerCount = 1;
            if (!scheduler.Start(config)) {
                return false;
            }

            schedulerStarted = true;
        }

        subsystems[0] = LevelLoader::Type();
        WorldDesc desc;
        desc.name = "LevelLoaderTarget";
        desc.context = {0x4c4c54ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
        desc.gcScheduler = workerValidation ? &scheduler : nullptr;
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        loader = world->GetSubsystem<LevelLoader>();
        return loader != nullptr && world->SetNavigationSystem(&navigation).IsOk() &&
               loader->BindManager(*rig.manager);
    }

    Result<LevelLoadTicket> Request(LoadRecord& record, Guid instance = {}) noexcept {
        SoftObjectRef<LevelAsset> level(env.allocator);
        (void)level.TryAssign(FixedId(LevelId), "");
        LevelLoadOptions options;
        options.levelInstanceGuid = instance;
        return loader->RequestLevel(level, options, Record(env.allocator, record));
    }

    // 에셋을 상주시키고(Pump) 로더 단계를 넘긴다.
    bool Run() noexcept {
        if (!rig.Settle()) {
            return false;
        }

        loader->Advance();
        return true;
    }

    AssetEnv& env;
    Array<uint8> package;
    Array<uint8> sidecar;
    Array<uint8> basePackage;
    asset_test::ManagerRig rig;
    asset_test::GateStreamedIo io;
    WorkerScheduler scheduler;
    bool schedulerStarted = false;
    WorldSubsystemType subsystems[1];
    // 편입이 넘긴 navigation byte를 기록한다(World보다 오래 산다).
    level_navigation_test::RecordingNavigation navigation;
    UniquePtr<World> world;
    LevelLoader* loader = nullptr;
};

bool SameBytes(Span<const uint8> a, Span<const uint8> b) noexcept {
    return a.Size() == b.Size() && (a.IsEmpty() || memcmp(a.Data(), b.Data(), a.Size()) == 0);
}

bool RegisterTypes(AssetEnv& env) noexcept {
    return env.Ready() && RegisterWorldTypes(env.modules).IsOk() &&
           RegisterLevelAssetsTypes(env.modules).IsOk() &&
           generated::WorldTestFixtures::RegisterModuleTypes(env.modules).IsOk();
}

// 배치 spawn hook 기록이다.
struct PlacementSpawns {
    uint32 calls = 0;
    uint32 elements = 0;
};

Result<uint32> CountPlacements(World&, ObjectHandle, Span<const uint32> elements,
                               void* user) noexcept {
    PlacementSpawns& spawns = *static_cast<PlacementSpawns*>(user);
    ++spawns.calls;
    spawns.elements += static_cast<uint32>(elements.Size());
    return Result<uint32>::Success(0);
}

// level의 첫 배치 원소 value다(없으면 -1).
int32 FirstPlacementValue(World& world, ObjectHandle level) noexcept {
    auto read = world.With<Level>(level, [](Level& value) noexcept {
        if (value.Placements().IsEmpty()) {
            return -1;
        }

        const auto* placement = value.Placements()[0].Get<world_fixture::SavePlacement>();
        return placement != nullptr ? placement->value : -1;
    });
    return read ? read.Value() : -1;
}

} // namespace

// sidecar Zstd 본문(검증 inline): 편입한 Level에 Actor 셋, 다시 읽으면 같은 Entity ID라
// AlreadyExists, 인스턴스 Guid를 주면 된다. UnloadLevel이 내린다.
TEST(LevelLoader_LoadsCookedSidecarLevel) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord first;
    LoadRecord again;
    LoadRecord instance;
    {
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(CookSetup{CookBulkCodec::Zstd, true}));
        auto ticket = scene.Request(first);
        REQUIRE(ticket);
        REQUIRE(scene.Run());
        REQUIRE(first.calls == 1);
        REQUIRE(first.error == ErrorCode::None);
        CHECK(first.level.Actors() == LoadedActors && first.level.FailedActors() == 0 &&
              first.level.SkippedObjects() == 0 && first.level.Asset() == FixedId(LevelId) &&
              scene.world->HasLevel(first.level.Level()));

        auto duplicate = scene.Request(again);
        auto separate = scene.Request(instance, InstanceGuid);
        REQUIRE(duplicate && separate);
        REQUIRE(scene.Run());
        CHECK(again.calls == 1 && again.error == ErrorCode::AlreadyExists);
        CHECK(instance.calls == 1 && instance.error == ErrorCode::None &&
              instance.level.Actors() == LoadedActors);
        const LevelLoaderStats stats = scene.loader->Stats();
        CHECK(stats.requests == 3 && stats.loaded == 2 && stats.failed == 1 && stats.live == 0 &&
              stats.outsideSoftReferences == 0);

        CHECK(scene.loader->UnloadLevel(Move(first.level)));
        CHECK(scene.loader->UnloadLevel(Move(instance.level)));
        CHECK(scene.loader->UnloadLevel(LoadedLevel()).Error() == ErrorCode::InvalidArgument);
    }
}

// Docs/Design/Prefab/34-Pf9LevelInstance.ko.md 16.42.2절 T1·T3: 요청 옵션의 levelTransform이
// 편입까지 가서 GetLevelTransform에 보인다. 받을 수 없는 값(0 scale)과 main + 항등 아닌 값은
// RequestLevel·PrepareLevelNow가 바로 InvalidArgument다(callback을 부르지 않는다).
TEST(LevelLoader_PassesLevelTransform) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord record;
    LoadRecord rejected;
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}));
    SoftObjectRef<LevelAsset> level(env.allocator);
    REQUIRE(level.TryAssign(FixedId(LevelId), ""));
    LevelLoadOptions options;
    options.levelInstanceGuid = InstanceGuid;
    options.levelTransform.translation = Vec3d(500.0, 0.0, 0.0);
    auto ticket = scene.loader->RequestLevel(level, options, Record(env.allocator, record));
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    REQUIRE(record.calls == 1 && record.error == ErrorCode::None);
    auto stored = scene.world->GetLevelTransform(record.level.Level());
    REQUIRE(stored);
    CHECK(stored.Value().translation.x == 500.0 && stored.Value().translation.y == 0.0 &&
          stored.Value().translation.z == 0.0);
    CHECK(scene.loader->UnloadLevel(Move(record.level)));

    LevelLoadOptions mainMoved;
    mainMoved.main = true;
    mainMoved.levelTransform.translation = Vec3d(1.0, 0.0, 0.0);
    LevelLoadOptions zeroScale;
    zeroScale.levelInstanceGuid = InstanceGuid;
    zeroScale.levelTransform.scale = Vec3d(0.0, 1.0, 1.0);
    for (const LevelLoadOptions* each : {&mainMoved, &zeroScale}) {
        CHECK(scene.loader->RequestLevel(level, *each, Record(env.allocator, rejected)).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(scene.loader->PrepareLevelNow(level, *each).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(rejected.calls == 0);
}

// 패키지 안 본문(서버 프로필 — sidecar 없음)과 worker 검증(World GC scheduler — 검증이 끝나야
// 편입한다).
TEST(LevelLoader_PackageBodyAndWorkerValidation) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    {
        LoadRecord record;
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(CookSetup{CookBulkCodec::Zstd, false}));
        CHECK(scene.sidecar.IsEmpty());
        auto ticket = scene.Request(record);
        REQUIRE(ticket);
        REQUIRE(scene.Run());
        CHECK(record.calls == 1 && record.error == ErrorCode::None &&
              record.level.Actors() == LoadedActors);
        CHECK(scene.loader->UnloadLevel(Move(record.level)));
    }

    {
        LoadRecord record;
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}, false, true));
        auto ticket = scene.Request(record);
        REQUIRE(ticket);
        REQUIRE(scene.Run());
        // 검증은 worker에 걸려 있다 — scheduler를 비워(Drain) 끝낸 뒤 다음 단계가 편입한다.
        REQUIRE(scene.scheduler.Shutdown());
        scene.schedulerStarted = false;
        scene.loader->Advance();
        CHECK(record.calls == 1 && record.error == ErrorCode::None &&
              record.level.Actors() == LoadedActors);
        CHECK(scene.loader->UnloadLevel(Move(record.level)));
    }
}

// Hard 대상: assetReferences import로 Base에 Hard 의존하는 레벨은 편입 callback이 올 때 Base가 이미
// 상주한다(3.3절 1단계). 내리고 놓으면 Base도 내려갈 수 있다. declares면 Base는 본문에 없고 파생
// 에셋으로 선언한 것이다.
void CheckHardTargetResident(bool declares) noexcept {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord record;
    LevelLoadScene scene(env);
    CookSetup setup{CookBulkCodec::Zstd, true};
    setup.withHard = true;
    setup.declaresHard = declares;
    REQUIRE(scene.Start(setup));
    REQUIRE(!scene.basePackage.IsEmpty());
    CHECK(!scene.rig.IsLoaded(BaseId));
    bool baseResidentAtCallback = false;
    auto callback =
        LevelLoadCallback::TryCreate(env.allocator, [&](Result<LoadedLevel> loaded) noexcept {
            ++record.calls;
            record.error = loaded ? ErrorCode::None : loaded.Error();
            baseResidentAtCallback = scene.rig.IsLoaded(BaseId);
            if (loaded) {
                record.level = Move(loaded.Value());
            }
        });
    REQUIRE(callback);
    SoftObjectRef<LevelAsset> level(env.allocator);
    REQUIRE(level.TryAssign(FixedId(LevelId), ""));
    auto ticket = scene.loader->RequestLevel(level, {}, Move(callback.Value()));
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    CHECK(record.calls == 1 && record.error == ErrorCode::None &&
          record.level.Actors() == LoadedActors);
    CHECK(baseResidentAtCallback);
    // lease는 World Level 레코드가 쥔다(6.8절): 레벨이 있는 동안 상주하고, 내리고 정리된 뒤 놓인다.
    auto levelAsset = scene.world->GetLevelAsset(record.level.Level());
    CHECK(levelAsset && levelAsset.Value() == FixedId(LevelId));
    REQUIRE(scene.rig.Settle());
    CHECK(scene.rig.IsLoaded(LevelId) && scene.rig.IsLoaded(BaseId));
    const ObjectHandle unloaded = record.level.Level();
    CHECK(scene.loader->UnloadLevel(Move(record.level)));
    REQUIRE(scene.world->Tick(1.0 / 60.0));
    CHECK(!scene.world->HasLevel(unloaded));
    // 레벨 패키지가 내려가고, 그 객체를 에셋 Registry GC가 회수하면 Base로 가는 Hard 간선이 사라져
    // 다음 Pump가 Base도 내린다(엔진은 프레임 끝 GC 조각 — EngineAssets).
    REQUIRE(scene.rig.Settle());
    CHECK(!scene.rig.IsLoaded(LevelId));
    REQUIRE(scene.rig.manager->Registry().Collect(scene.rig.manager->Registry().OwnerAccess()));
    REQUIRE(scene.rig.Settle());
    CHECK(!scene.rig.IsLoaded(LevelId) && !scene.rig.IsLoaded(BaseId));
}

// Actor 하나가 Base를 가리키는 레벨이다.
TEST(LevelLoader_HardTargetsResidentBeforeAdopt) {
    CheckHardTargetResident(false);
}

// Base를 파생 에셋으로 선언한 레벨도 레벨이 있는 동안 Base가 상주한다.
TEST(LevelLoader_DeclaredDerivedAssetsStayResident) {
    CheckHardTargetResident(true);
}

// 쿠킹 Strip(LP-W6): 편집 World의 EditorOnly Actor·Component는 쿠킹이 빼므로 게임 World에는 보통
// Actor만 편입되고 EditorOnly 객체가 없다.
TEST(LevelLoader_CookStripsEditorOnlyObjects) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord record;
    LevelLoadScene scene(env);
    CookSetup setup{CookBulkCodec::None, true};
    setup.withEditorOnly = true;
    REQUIRE(scene.Start(setup));
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    REQUIRE(record.calls == 1 && record.error == ErrorCode::None);
    // EditorOnly Actor는 빠지고 0번 WorldSettings는 남는다.
    CHECK(record.level.Actors() == LoadedActors && record.level.SkippedObjects() == 0);
    usize editorOnly = 0;
    scene.world->ForEachActor([&](ObjectHandle actor) noexcept {
        editorOnly += scene.world->With<world_fixture::EditorMarkerActor>(
                          actor, [](world_fixture::EditorMarkerActor&) noexcept { return true; })
                          ? 1
                          : 0;
    });
    CHECK(editorOnly == 0);
    CHECK(scene.loader->UnloadLevel(Move(record.level)));
}

// 쿠킹 검증(06-World 6.4절): 저장 검증을 거치지 않은 본문의 EditorOnly 강한 참조는 쿠킹이 Strip
// 전에 거부하고 같은 이름의 에셋 진단(EditorOnlyStrongReference, detail = 위반 수)을 낸다.
TEST(LevelCook_RejectsCookCheckViolations) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    AssetDiagnostic failure;
    CookSetup setup{CookBulkCodec::None, true};
    setup.withEditorOnly = true;
    setup.withEditorOnlyReference = true;
    setup.cookFailure = &failure;
    Array<uint8> package(env.allocator);
    Array<uint8> sidecar(env.allocator);
    Array<uint8> basePackage(env.allocator);
    CHECK(!CookLevel(env, setup, package, sidecar, basePackage));
    CHECK(failure.code == AssetDiagnosticCode::EditorOnlyStrongReference);
    CHECK(failure.error == ErrorCode::InvalidArgument);
    CHECK(failure.asset == FixedId(LevelId) && failure.detail == 1);
}

// 클러스터 가입(06-World 6.9절): 로더가 본문을 만드는 트랜잭션에서 Level을 GC 클러스터 루트로
// 하고(World::JoinLevelCluster) 완전한 필드 배치 Actor가 소속이 된다. 쿠킹 본문 검사(CookedLoad)는
// 위반 없는 본문을 통과시킨다.
TEST(LevelLoader_JoinsLevelCluster) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord record;
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}));
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    REQUIRE(record.calls == 1 && record.error == ErrorCode::None);
    usize members = 0;
    usize actors = 0;
    scene.world->ForEachActor([&](ObjectHandle actor) noexcept {
        auto level = scene.world->GetActorLevel(actor);
        if (!level || level.Value() != record.level.Level()) {
            return;
        }

        ++actors;
        auto member = scene.world->Objects().InspectClusterMembership(scene.world->Access(), actor);
        members += member && member.Value() ? 1 : 0;
    });
    CHECK(actors == LoadedActors && members == LoadedActors);
    CHECK(scene.loader->UnloadLevel(Move(record.level)));
}

// 의존 목록 밖 Soft 값(02 2.4절): 쿠킹 때 없던 대상을 가리키는 값은 목록에 들지 않고, 로더가 그
// 수를 레벨마다 Warning으로 남긴다(Stats outsideSoftReferences). 보통 레벨은 0이다.
TEST(LevelLoader_CountsOutsideSoftReferences) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord record;
    LevelLoadScene scene(env);
    CookSetup setup{CookBulkCodec::None, true};
    setup.withMissing = true;
    REQUIRE(scene.Start(setup));
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    CHECK(record.calls == 1 && record.error == ErrorCode::None);
    CHECK(scene.loader->Stats().outsideSoftReferences == 1);
    CHECK(scene.loader->UnloadLevel(Move(record.level)));
}

namespace {

constexpr double TickSeconds = 1.0 / 60.0;
constexpr uint32 MaxTickFrames = 32;
constexpr Guid NestedRequestInstance{0x4c4c5354ull, 2};

// 에셋을 상주시키고 World Tick 한 번을 돈다(OnTick·LevelStreaming 엔진 단계 경로).
bool TickFrame(LevelLoadScene& scene) noexcept {
    return scene.rig.Settle() && scene.world->Tick(TickSeconds).IsOk();
}

template <typename Done>
bool TickUntil(LevelLoadScene& scene, Done done) noexcept {
    for (uint32 frame = 0; frame < MaxTickFrames; ++frame) {
        if (!TickFrame(scene)) {
            return false;
        }

        if (done()) {
            return true;
        }
    }

    return false;
}

// 편입 대기 탐침이다(TickableSubsystems 엔진 단계 — loader OnTick 뒤, LevelStreaming 앞). 요청이
// 처음 편입을 미룬 프레임에 한 번 동작한다: 티켓을 놓거나 LevelStreaming 자리를 비운다.
struct DeferProbe {
    static Result<void> Run(World& world, const TickContext& context, void* user) noexcept {
        (void)context;
        auto* probe = static_cast<DeferProbe*>(user);
        if (probe->acted || probe->loader->Stats().deferredAdoptions == 0) {
            return Result<void>::Success();
        }

        probe->acted = true;
        probe->callsAtDeferral = probe->record->calls;
        if (probe->ticket != nullptr) {
            probe->ticket->Release();
        }

        if (probe->clearStreaming) {
            world.ClearEngineStage(EngineStage::LevelStreaming);
        }

        return Result<void>::Success();
    }

    LevelLoader* loader = nullptr;
    LoadRecord* record = nullptr;
    LevelLoadTicket* ticket = nullptr;
    bool clearStreaming = false;
    bool acted = false;
    uint32 callsAtDeferral = 0;
};

} // namespace

// LevelPackage 3.3절(엔진 런타임 15.4절 ERD169): World Tick으로만 진행하면 OnTick이 검증까지 하고
// 편입을 LevelStreaming 자리로 미룬다 — 미룬 프레임의 탐침 때는 callback이 아직 없고, 같은 프레임
// LevelStreaming 자리에서 편입해 callback이 한 번 온다. 편입한 Actor는 다음 프레임에 시작한다.
TEST(LevelLoader_TickAdoptsAtLevelStreamingStage) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord record;
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}));
    DeferProbe probe;
    probe.loader = scene.loader;
    probe.record = &record;
    REQUIRE(scene.world->SetEngineStage(EngineStage::TickableSubsystems, &DeferProbe::Run, &probe));
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(TickUntil(scene, [&]() noexcept { return record.calls != 0; }));
    CHECK(probe.acted && probe.callsAtDeferral == 0);
    CHECK(record.calls == 1 && record.error == ErrorCode::None);
    CHECK(record.level.Actors() == LoadedActors);
    CHECK(scene.loader->Stats().deferredAdoptions == 1 && scene.loader->Stats().loaded == 1);
    REQUIRE(TickFrame(scene));
    CHECK(record.calls == 1 && scene.loader->Stats().live == 0);
    scene.world->ClearEngineStage(EngineStage::TickableSubsystems);
    CHECK(scene.loader->UnloadLevel(Move(record.level)));
}

// 편입을 미룬 사이(탐침)에 티켓을 놓으면 취소다: LevelStreaming 자리가 callback 없이 끝내고
// live가 0이 된다.
TEST(LevelLoader_ReleaseWhileAdoptionDeferred) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord record;
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}));
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    DeferProbe probe;
    probe.loader = scene.loader;
    probe.record = &record;
    probe.ticket = &ticket.Value();
    REQUIRE(scene.world->SetEngineStage(EngineStage::TickableSubsystems, &DeferProbe::Run, &probe));
    REQUIRE(TickUntil(scene, [&]() noexcept { return probe.acted; }));
    REQUIRE(TickFrame(scene));
    CHECK(record.calls == 0);
    CHECK(scene.loader->Stats().cancelled == 1 && scene.loader->Stats().loaded == 0);
    CHECK(scene.loader->Stats().live == 0);
    scene.world->ClearEngineStage(EngineStage::TickableSubsystems);
}

// LevelStreaming 자리가 비어 편입하지 못한 채 World가 끝나면 그 요청은 ShuttingDown callback을
// 정확히 한 번 받는다(Deinitialize).
TEST(LevelLoader_ShutdownWhileAdoptionDeferred) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord record;
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}));
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    DeferProbe probe;
    probe.loader = scene.loader;
    probe.record = &record;
    probe.clearStreaming = true;
    REQUIRE(scene.world->SetEngineStage(EngineStage::TickableSubsystems, &DeferProbe::Run, &probe));
    REQUIRE(TickUntil(scene, [&]() noexcept { return probe.acted; }));
    for (uint32 frame = 0; frame < 3; ++frame) {
        REQUIRE(TickFrame(scene));
    }

    CHECK(record.calls == 0 && scene.loader->Stats().live == 1);
    CHECK(scene.loader->Stats().deferredAdoptions == 1);
    REQUIRE(scene.world->Shutdown());
    CHECK(record.calls == 1 && record.error == ErrorCode::ShuttingDown);
    scene.world.Reset();
}

// LevelStreaming 자리의 callback이 새 요청을 넣으면 그 요청도 Tick으로 진행해 자기 편입 자리에서
// callback을 한 번 받는다(첫 callback은 한 번 — 재진입 없음).
TEST(LevelLoader_RequestFromAdoptionCallback) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}));
    LoadRecord first;
    LoadRecord second;
    LevelLoadTicket secondTicket;
    bool requestedInside = false;
    auto callback =
        LevelLoadCallback::TryCreate(env.allocator, [&](Result<LoadedLevel> loaded) noexcept {
            ++first.calls;
            first.error = loaded ? ErrorCode::None : loaded.Error();
            if (loaded) {
                first.level = Move(loaded.Value());
            }

            auto made = scene.Request(second, NestedRequestInstance);
            requestedInside = made.IsOk();
            if (made) {
                secondTicket = Move(made.Value());
            }
        });
    REQUIRE(callback);
    SoftObjectRef<LevelAsset> level(env.allocator);
    REQUIRE(level.TryAssign(FixedId(LevelId), ""));
    auto ticket = scene.loader->RequestLevel(level, {}, Move(callback.Value()));
    REQUIRE(ticket);
    REQUIRE(TickUntil(scene, [&]() noexcept { return second.calls != 0; }));
    CHECK(first.calls == 1 && first.error == ErrorCode::None && requestedInside);
    CHECK(second.calls == 1 && second.error == ErrorCode::None);
    CHECK(second.level.Actors() == LoadedActors);
    CHECK(scene.loader->Stats().deferredAdoptions == 2 && scene.loader->Stats().loaded == 2);
    REQUIRE(TickFrame(scene));
    CHECK(first.calls == 1 && second.calls == 1);
    CHECK(scene.loader->UnloadLevel(Move(second.level)));
    CHECK(scene.loader->UnloadLevel(Move(first.level)));
}

// 검증 task가 body 없이 끝나면(scheduler 취소) callback은 Cancelled다. worker 하나를 취소 요청까지
// 붙잡는 앞선 task가 검증 task를 대기열에 남긴다(순서로 정해진다 — 시간에 기대지 않는다).
TEST(LevelLoader_CancelledValidationFails) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord record;
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}, false, true));
    auto blocker = Function<void(WorkerTaskContext&)>::TryCreate(
        env.allocator, [](WorkerTaskContext& context) noexcept {
            while (!context.IsCancellationRequested()) {
            }
        });
    REQUIRE(blocker);
    auto held = scene.scheduler.Submit(Move(blocker.Value()));
    REQUIRE(held);
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    CHECK(record.calls == 0);
    REQUIRE(scene.scheduler.Shutdown(WorkerShutdownMode::Cancel));
    scene.schedulerStarted = false;
    scene.loader->Advance();
    CHECK(record.calls == 1 && record.error == ErrorCode::Cancelled);
    CHECK(scene.loader->Stats().live == 0);
}

// 취소 창 두 곳: 에셋 대기 중(티켓을 놓으면 에셋 요청을 거두고 준비 통지가 와도 버린다)과 검증
// 중(worker task가 끝난 뒤에야 요청이 사라진다). 둘 다 callback이 없다.
TEST(LevelLoader_CancelWhileWaitingAndValidating) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    {
        LoadRecord record;
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}));
        auto ticket = scene.Request(record);
        REQUIRE(ticket);
        ticket.Value().Release();
        CHECK(scene.loader->Stats().cancelled == 1);
        REQUIRE(scene.Run());
        CHECK(record.calls == 0 && scene.loader->Stats().live == 0);
    }

    {
        LoadRecord record;
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}, false, true));
        auto blocker = Function<void(WorkerTaskContext&)>::TryCreate(
            env.allocator, [](WorkerTaskContext& context) noexcept {
                while (!context.IsCancellationRequested()) {
                }
            });
        REQUIRE(blocker);
        auto held = scene.scheduler.Submit(Move(blocker.Value()));
        REQUIRE(held);
        auto ticket = scene.Request(record);
        REQUIRE(ticket);
        REQUIRE(scene.Run());
        ticket.Value().Release();
        scene.loader->Advance();
        // 검증 task가 끝나지 않아 요청이 남는다.
        CHECK(scene.loader->Stats().live == 1 && record.calls == 0);
        REQUIRE(scene.scheduler.Shutdown(WorkerShutdownMode::Cancel));
        scene.schedulerStarted = false;
        scene.loader->Advance();
        CHECK(scene.loader->Stats().live == 0 && record.calls == 0);
    }
}

// 손상 sidecar: 본문 읽기가 CorruptData이고 World에 Level이 생기지 않는다.
TEST(LevelLoader_CorruptSidecarFails) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord record;
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}, true));
    usize levels = 0;
    scene.world->ForEachLevel([&](ObjectHandle) noexcept { ++levels; });
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    CHECK(record.calls == 1 && record.error == ErrorCode::CorruptData);
    usize after = 0;
    scene.world->ForEachLevel([&](ObjectHandle) noexcept { ++after; });
    CHECK(after == levels);
}

// 취소: 본문 읽기 중 티켓을 놓으면 callback이 오지 않고, 읽기가 끝난 뒤 요청이 사라진다. 종료:
// 에셋 대기 중 World를 끝내면 ShuttingDown callback이고, 그 뒤 온 준비 통지는 lease만 놓는다.
// 인자 오류: 객체 경로 InvalidArgument, 빈 callback InvalidArgument.
TEST(LevelLoader_CancelShutdownAndArguments) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    {
        LoadRecord record;
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}));
        scene.io.hold = true;
        auto ticket = scene.Request(record);
        REQUIRE(ticket);
        REQUIRE(scene.Run());
        CHECK(record.calls == 0 && scene.loader->Stats().live == 1);
        ticket.Value().Release();
        scene.loader->Advance();
        CHECK(scene.loader->Stats().live == 1 && scene.loader->Stats().cancelled == 1);
        scene.io.Complete();
        scene.rig.worker.RunAll();
        scene.loader->Advance();
        CHECK(record.calls == 0 && scene.loader->Stats().live == 0);

        SoftObjectRef<LevelAsset> path(env.allocator);
        REQUIRE(path.TryAssign(FixedId(LevelId), "Inner"));
        CHECK(scene.loader->RequestLevel(path, {}, Record(env.allocator, record)).Error() ==
              ErrorCode::InvalidArgument);
        SoftObjectRef<LevelAsset> level(env.allocator);
        REQUIRE(level.TryAssign(FixedId(LevelId), ""));
        CHECK(scene.loader->RequestLevel(level, {}, LevelLoadCallback()).Error() ==
              ErrorCode::InvalidArgument);
    }

    {
        LoadRecord record;
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}));
        auto ticket = scene.Request(record);
        REQUIRE(ticket);
        REQUIRE(scene.world->Shutdown());
        CHECK(record.calls == 1 && record.error == ErrorCode::ShuttingDown);
        scene.world.Reset();
        // 늦은 준비 통지는 lease를 놓기만 한다.
        REQUIRE(scene.rig.Settle());
        CHECK(record.calls == 1);
    }
}

// 지문 다름(2.5절 — Cooked는 정확히 같아야 한다): 상주한 쿠킹 LevelAsset의 본문 타입 지문을 바꾸면
// (다른 기본값으로 쿠킹한 데이터) 로드가 UnsupportedVersion이다(다시 쿠킹해야 한다). World에
// Level이 생기지 않는다.
TEST(LevelLoader_FingerprintMismatchIsUnsupported) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord record;
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}));
    AssetRequest request;
    request.id = FixedId(LevelId);
    auto lease = scene.rig.manager->LoadBlocking(request, "LevelLoaderTests");
    REQUIRE(lease);
    bool changed = false;
    REQUIRE(scene.rig.manager->With(lease.Value(), [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = scene.rig.manager->Registry();
        auto asset = registry.ResolveForWrite<LevelAsset>(registry.OwnerAccess(), object);
        if (!asset) {
            return;
        }

        auto value = asset.Value().Get();
        if (value && !value.Value()->bodyTypes.IsEmpty()) {
            value.Value()->bodyTypes[0].classDefaults.bytes[0] ^= 0xff;
            changed = true;
        }
    }));
    REQUIRE(changed);
    usize levels = 0;
    scene.world->ForEachLevel([&](ObjectHandle) noexcept { ++levels; });
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    CHECK(record.calls == 1 && record.error == ErrorCode::Unsupported);
    usize after = 0;
    scene.world->ForEachLevel([&](ObjectHandle) noexcept { ++after; });
    CHECK(after == levels);
    lease.Value() = AssetLease();
}

// 배치 기록(Prefab 14.7절): 쿠킹 레벨의 placements가 쿠킹·로드로 남고, 편입 뒤 spawn hook에
// 넘어간다. hook이 없으면 배치는 펼치지 않고 LoadedLevel·통계의 실패 수다(로드 실패가 아니다).
TEST(LevelLoader_PlacementsSurviveCookAndCountFailures) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord unbound;
    LoadRecord bound;
    {
        LevelLoadScene scene(env);
        CookSetup setup;
        setup.withPlacement = true;
        REQUIRE(scene.Start(setup));
        auto first = scene.Request(unbound);
        REQUIRE(first);
        REQUIRE(scene.Run());
        REQUIRE(unbound.calls == 1);
        REQUIRE(unbound.error == ErrorCode::None);
        CHECK(unbound.level.FailedPlacements() == 1);
        CHECK(FirstPlacementValue(*scene.world, unbound.level.Level()) == PlacementValue);
        CHECK(scene.loader->Stats().failedPlacements == 1);

        PlacementSpawns spawns;
        LevelPlacementHooks hooks;
        hooks.spawn = &CountPlacements;
        hooks.user = &spawns;
        REQUIRE(scene.world->BindLevelPlacementHooks(
            GeneratedType<world_fixture::SavePlacement>::Id(), hooks));
        auto second = scene.Request(bound, InstanceGuid);
        REQUIRE(second);
        REQUIRE(scene.Run());
        REQUIRE(bound.calls == 1);
        REQUIRE(bound.error == ErrorCode::None);
        CHECK(bound.level.FailedPlacements() == 0);
        CHECK(spawns.calls == 1 && spawns.elements == 1);
        CHECK(scene.loader->Stats().failedPlacements == 1);
        CHECK(scene.loader->UnloadLevel(Move(unbound.level)));
        CHECK(scene.loader->UnloadLevel(Move(bound.level)));
        REQUIRE(scene.world->UnbindLevelPlacementHooks(
            GeneratedType<world_fixture::SavePlacement>::Id()));
    }
}

namespace {

// 레벨 알림마다 그때까지 불린 배치 spawn hook 수를 적는다.
struct AdoptionOrder {
    static void Record(void* owner, World& world, ObjectHandle level, LevelChange change) noexcept {
        AdoptionOrder& order = *static_cast<AdoptionOrder*>(owner);
        if (change == LevelChange::Adopted) {
            ++order.adopted;
            order.spawnedAtAdopted = order.spawns->calls;
        } else if (change == LevelChange::AdoptionFinished) {
            ++order.finished;
            order.spawnedAtFinished = order.spawns->calls;
            order.level = level;
            order.listed = world.HasLevel(level);
        }
    }

    const PlacementSpawns* spawns = nullptr;
    uint32 adopted = 0;
    uint32 finished = 0;
    uint32 spawnedAtAdopted = 0;
    uint32 spawnedAtFinished = 0;
    ObjectHandle level;
    bool listed = false;
};

} // namespace

// 레벨 listener의 AdoptionFinished는 배치를 펼친 뒤에 한 번 온다(Docs/Design/WorldStreaming
// 4.10절). Adopted는 펼치기 전이다. 펼치지 못한 배치가 있어도 알린다.
TEST(LevelLoader_AdoptionFinishedFollowsPlacements) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord unbound;
    LoadRecord bound;
    {
        LevelLoadScene scene(env);
        CookSetup setup;
        setup.withPlacement = true;
        REQUIRE(scene.Start(setup));
        PlacementSpawns spawns;
        AdoptionOrder order;
        order.spawns = &spawns;
        REQUIRE(scene.world->AddLevelListener(&AdoptionOrder::Record, &order));
        auto first = scene.Request(unbound);
        REQUIRE(first);
        REQUIRE(scene.Run());
        REQUIRE((unbound.calls == 1 && unbound.error == ErrorCode::None));
        CHECK(unbound.level.FailedPlacements() == 1);
        CHECK((order.adopted == 1 && order.finished == 1 && order.spawnedAtFinished == 0));
        CHECK((order.level == unbound.level.Level() && order.listed));

        LevelPlacementHooks hooks;
        hooks.spawn = &CountPlacements;
        hooks.user = &spawns;
        REQUIRE(scene.world->BindLevelPlacementHooks(
            GeneratedType<world_fixture::SavePlacement>::Id(), hooks));
        auto second = scene.Request(bound, InstanceGuid);
        REQUIRE(second);
        REQUIRE(scene.Run());
        REQUIRE((bound.calls == 1 && bound.error == ErrorCode::None));
        CHECK((order.adopted == 2 && order.finished == 2));
        CHECK((order.spawnedAtAdopted == 0 && order.spawnedAtFinished == 1));
        CHECK(order.level == bound.level.Level());
        CHECK(scene.loader->UnloadLevel(Move(unbound.level)));
        CHECK(scene.loader->UnloadLevel(Move(bound.level)));
        REQUIRE(scene.world->RemoveLevelListener(&AdoptionOrder::Record, &order));
        REQUIRE(scene.world->UnbindLevelPlacementHooks(
            GeneratedType<world_fixture::SavePlacement>::Id()));
    }
}

namespace {

// 배치를 펼치다가 그 Level의 파괴를 요청하는 spawn hook이다.
Result<uint32> DestroyLevelWhileSpawning(World& world, ObjectHandle level, Span<const uint32>,
                                         void* user) noexcept {
    ErrorCode& error = *static_cast<ErrorCode*>(user);
    auto destroyed = world.DestroyLevel(level);
    error = destroyed ? ErrorCode::None : destroyed.Error();
    return Result<uint32>::Success(0);
}

} // namespace

// 편입 도중 hook이 Level의 파괴를 요청하면 AdoptionFinished는 오지
// 않는다(Docs/Design/WorldStreaming 4.10절).
TEST(LevelLoader_AdoptionFinishedSkipsDestroyedLevel) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord record;
    {
        LevelLoadScene scene(env);
        CookSetup setup;
        setup.withPlacement = true;
        REQUIRE(scene.Start(setup));
        PlacementSpawns spawns;
        AdoptionOrder order;
        order.spawns = &spawns;
        REQUIRE(scene.world->AddLevelListener(&AdoptionOrder::Record, &order));
        ErrorCode destroyed = ErrorCode::NotFound;
        LevelPlacementHooks hooks;
        hooks.spawn = &DestroyLevelWhileSpawning;
        hooks.user = &destroyed;
        REQUIRE(scene.world->BindLevelPlacementHooks(
            GeneratedType<world_fixture::SavePlacement>::Id(), hooks));
        auto ticket = scene.Request(record);
        REQUIRE(ticket);
        REQUIRE(scene.Run());
        CHECK((destroyed == ErrorCode::None && record.calls == 1));
        CHECK((order.adopted == 1 && order.finished == 0));
        record.level = LoadedLevel();
        REQUIRE(scene.world->Settle());
        REQUIRE(scene.world->RemoveLevelListener(&AdoptionOrder::Record, &order));
        REQUIRE(scene.world->UnbindLevelPlacementHooks(
            GeneratedType<world_fixture::SavePlacement>::Id()));
    }
}

namespace {

// 상주한 쿠킹 LevelAsset의 navigation codec·푼 byte 수다.
struct CookedNavigation {
    bool read = false;
    WorldBodyCodec codec = WorldBodyCodec::None;
    uint64 rawBytes = 0;
};

CookedNavigation ReadCookedNavigation(LevelLoadScene& scene) noexcept {
    CookedNavigation out;
    AssetRequest request;
    request.id = FixedId(LevelId);
    auto lease = scene.rig.manager->LoadBlocking(request, "LevelLoaderTests");
    if (!lease) {
        return out;
    }

    (void)scene.rig.manager->With(lease.Value(), [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = scene.rig.manager->Registry();
        auto asset = registry.Resolve<LevelAsset>(registry.OwnerAccess(), object);
        if (!asset) {
            return;
        }

        auto value = asset.Value().Get();
        if (value) {
            out.read = true;
            out.codec = value.Value()->navigationCodec;
            out.rawBytes = value.Value()->navigationRawBytes;
        }
    });
    return out;
}

// 압축이 줄일 수 있게 되풀이 byte다(Navigation 형식이 아니다 — 옮기기·읽기만 본다).
constexpr usize NavigationBytes = 512;

void FillNavigation(uint8 (&bytes)[NavigationBytes]) noexcept {
    for (usize index = 0; index < NavigationBytes; ++index) {
        bytes[index] = static_cast<uint8>(index % 7u);
    }
}

} // namespace

// 레벨 navigation 데이터(Docs/Design/Navigation 5.6절): 쿠킹이 byte를 본문 규칙대로 옮기고(sidecar
// Zstd면 Zstd codec·푼 수, 그 밖은 None), 쿠킹 뒤 에디터 필드를 되돌리며, 로더가 본문과 함께 읽어
// 편입에 넘긴다. 데이터가 없는 레벨은 빈 byte로 편입한다.
TEST(LevelLoader_PassesNavigationData) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    uint8 bytes[NavigationBytes];
    FillNavigation(bytes);
    struct Profile {
        CookBulkCodec codec;
        bool sidecar;
        WorldBodyCodec cooked;
    };
    const Profile profiles[] = {{CookBulkCodec::Zstd, true, WorldBodyCodec::Zstd},
                                {CookBulkCodec::None, true, WorldBodyCodec::None},
                                {CookBulkCodec::Zstd, false, WorldBodyCodec::None}};
    for (const Profile& profile : profiles) {
        LoadRecord record;
        LevelLoadScene scene(env);
        bool restored = false;
        CookSetup setup{profile.codec, profile.sidecar};
        setup.navigation = Span<const uint8>(bytes);
        setup.navigationRestored = &restored;
        REQUIRE(scene.Start(setup));
        CHECK(restored);
        const CookedNavigation cooked = ReadCookedNavigation(scene);
        REQUIRE(cooked.read);
        CHECK(cooked.codec == profile.cooked);
        CHECK(cooked.rawBytes == (profile.cooked == WorldBodyCodec::Zstd ? NavigationBytes : 0u));
        auto ticket = scene.Request(record);
        REQUIRE(ticket);
        REQUIRE(scene.Run());
        REQUIRE(record.calls == 1);
        REQUIRE(record.error == ErrorCode::None);
        CHECK(scene.navigation.adoptions == 1u);
        CHECK(SameBytes(scene.navigation.adopted.View(), Span<const uint8>(bytes)));
    }

    LoadRecord record;
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(CookSetup{CookBulkCodec::Zstd, true}));
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    REQUIRE(record.error == ErrorCode::None);
    CHECK(scene.navigation.adoptions == 1u);
    CHECK(scene.navigation.adopted.IsEmpty());
}

// 로더는 본문과 navigation sidecar 읽기를 함께 기다리고(하나만 끝나면 편입하지 않는다), 둘 다 걸린
// 동안 취소하면 편입도 callback도 없다.
TEST(LevelLoader_WaitsBothReadsAndCancels) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    uint8 bytes[NavigationBytes];
    FillNavigation(bytes);
    CookSetup setup{CookBulkCodec::None, true};
    setup.navigation = Span<const uint8>(bytes);
    // 먼저 건 navigation 읽기만, 또는 뒤에 건 본문 읽기만 끝난다.
    const bool orders[] = {true, false};
    for (const bool navigationFirst : orders) {
        LoadRecord record;
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(setup));
        scene.io.hold = true;
        auto ticket = scene.Request(record);
        REQUIRE(ticket);
        REQUIRE(scene.Run());
        REQUIRE(scene.io.held.Size() == 2u);
        if (navigationFirst) {
            scene.io.CompleteFirst();
        } else {
            scene.io.CompleteLast();
        }

        REQUIRE(scene.Run());
        CHECK(record.calls == 0u);
        CHECK(scene.navigation.adoptions == 0u);
        scene.io.Complete();
        REQUIRE(scene.Run());
        CHECK(record.calls == 1u);
        CHECK(record.error == ErrorCode::None);
        CHECK(SameBytes(scene.navigation.adopted.View(), Span<const uint8>(bytes)));
    }

    LoadRecord record;
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(setup));
    scene.io.hold = true;
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    REQUIRE(scene.io.held.Size() == 2u);
    ticket.Value().Release();
    // 취소가 두 읽기를 모두 거둔다.
    CHECK(scene.io.held[0].cancelled);
    CHECK(scene.io.held[1].cancelled);
    scene.io.Complete();
    REQUIRE(scene.Run());
    CHECK(record.calls == 0u);
    CHECK(scene.navigation.adoptions == 0u);
    CHECK(scene.loader->Stats().live == 0u);
}

// navigation sidecar 읽기가 실패하면 navigation 데이터만 버리고(Warning) 레벨은 편입한다(블록
// 해시는 본문과 블록을 나눠 써 sidecar byte 손상으로는 navigation만 깨지지 않는다 — 읽기 오류로
// 본다). 쿠킹 지문 검사는 Navigation 형식이 아닌 byte를 경고 하나로 알리고 byte는 그대로 옮긴다
// (NV5b2).
TEST(LevelLoader_DropsUnusableNavigationData) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    uint8 bytes[NavigationBytes];
    FillNavigation(bytes);
    {
        LoadRecord record;
        LevelLoadScene scene(env);
        CookSetup setup{CookBulkCodec::None, true};
        setup.navigation = Span<const uint8>(bytes);
        REQUIRE(scene.Start(setup));
        scene.io.hold = true;
        auto ticket = scene.Request(record);
        REQUIRE(ticket);
        REQUIRE(scene.Run());
        REQUIRE(scene.io.held.Size() == 2u);
        // 먼저 건 것이 navigation 읽기다.
        scene.io.FailFirst(ErrorCode::IoError);
        scene.io.Complete();
        REQUIRE(scene.Run());
        REQUIRE(record.calls == 1u);
        CHECK(record.error == ErrorCode::None);
        CHECK(scene.navigation.adoptions == 1u);
        CHECK(scene.navigation.adopted.IsEmpty());
    }

    Array<CookDiagnostic> warnings(env.allocator);
    LoadRecord record;
    LevelLoadScene scene(env);
    CookSetup setup{CookBulkCodec::Zstd, true};
    setup.navigation = Span<const uint8>(bytes);
    setup.checkNavigation = true;
    setup.cookWarnings = &warnings;
    REQUIRE(scene.Start(setup));
    REQUIRE(warnings.Size() == 1u);
    CHECK(warnings[0].warning);
    CHECK(warnings[0].asset == FixedId(LevelId));
    CHECK(warnings[0].error != ErrorCode::None);
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    CHECK(SameBytes(scene.navigation.adopted.View(), Span<const uint8>(bytes)));
}

namespace {

// "Lighting data" Warning 수를 센다(Docs/Design/Ignis 14.6.7절).
class LightingWarningCounter final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        constexpr char needle[] = "Lighting data";
        const usize bytes = sizeof(needle) - 1;
        const StringView text = event.message;
        if (event.level != LogLevel::Warning) {
            return Result<void>::Success();
        }

        for (usize start = 0; start + bytes <= text.ByteCount(); ++start) {
            if (memcmp(text.Data() + start, needle, bytes) == 0) {
                ++count;
                break;
            }
        }

        return Result<void>::Success();
    }

    uint32 count = 0;
};

// 시험 구간 동안 조명 자료 Warning을 센다(Manual 모드 — Pump로 받는다).
struct LightingLogs {
    LightingLogs() noexcept : logs(logAllocator, Config()), installed(logs) {
        started = logs.Start().IsOk() && logs.AddSink(counter).IsOk();
    }

    static LogSystemConfig Config() noexcept {
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        config.globalMinimum = LogLevel::Debug;
        return config;
    }

    uint32 Count() noexcept {
        (void)logs.Pump();
        return counter.count;
    }

    LightingWarningCounter counter;
    SystemAllocator logAllocator;
    LogSystem logs;
    LogInstallScope installed;
    bool started = false;
};

// record가 끝날 때까지(상한 LoadRounds) 장면을 진행한다.
bool RunUntilLoaded(LevelLoadScene& scene, const LoadRecord& record) noexcept {
    for (uint32 round = 0; round < LoadRounds && record.calls == 0; ++round) {
        if (!scene.Run()) {
            return false;
        }
    }

    return record.calls != 0;
}

} // namespace

// Docs/Design/Ignis 14.6.7절: 레벨 조명 자료를 읽지 못하면(쿠킹 색인에 없음 — 요청 때 바로) Warning
// 하나 뒤 자료 없이 편입한다(레벨 적재는 실패하지 않는다 — 미구움으로 그린다). Level 인스턴스
// 편입은 조명 자료를 요청하지 않는다(Warning 없음, id 빈 값). 색인에 있지만 형이 다른 에셋(레벨
// 자신)은 준비 callback(TypeMismatch)으로 같은 결과다. 자료가 있는 성공 경로(lease를 keepAlive에)는
// 쿠킹 처리기가 생기는 IG1c가 쿠킹 패키지로 시험한다. 기다리는 동안의 취소는 시험 rig의 패키지
// 로드가 한 Settle 안에서 끝나 기다림을 붙잡을 수 없어 IG1c 쿠킹 자료(bulk 읽기 gate)로 시험한다.
TEST(LevelLoader_UnloadableLightingDataLoadsUnbuilt) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LightingLogs logs;
    REQUIRE(logs.started);
    LoadRecord record;
    LevelLoadScene scene(env);
    CookSetup setup{CookBulkCodec::None, true};
    setup.lightingData = FixedId(MissingLightingId);
    REQUIRE(scene.Start(setup));
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(RunUntilLoaded(scene, record));
    CHECK(record.error == ErrorCode::None);
    auto lighting = scene.world->GetLevelLightingData(record.level.Level());
    CHECK(lighting && lighting.Value().IsNull());
    CHECK(logs.Count() == 1u);
    CHECK(scene.loader->UnloadLevel(Move(record.level)));

    LoadRecord instanced;
    auto second = scene.Request(instanced, InstanceGuid);
    REQUIRE(second);
    REQUIRE(RunUntilLoaded(scene, instanced));
    CHECK(instanced.error == ErrorCode::None);
    auto none = scene.world->GetLevelLightingData(instanced.level.Level());
    CHECK(none && none.Value().IsNull());
    CHECK(logs.Count() == 1u);
    CHECK(scene.loader->UnloadLevel(Move(instanced.level)));

    // 형이 다른 에셋: 요청은 걸리고 준비 callback이 TypeMismatch를 준다.
    LoadRecord mismatched;
    LevelLoadScene other(env);
    CookSetup wrong{CookBulkCodec::None, true};
    wrong.lightingData = FixedId(LevelId);
    REQUIRE(other.Start(wrong));
    auto third = other.Request(mismatched);
    REQUIRE(third);
    REQUIRE(RunUntilLoaded(other, mismatched));
    CHECK(mismatched.error == ErrorCode::None);
    auto dropped = other.world->GetLevelLightingData(mismatched.level.Level());
    CHECK(dropped && dropped.Value().IsNull());
    CHECK(logs.Count() == 2u);
    CHECK(other.loader->Stats().failed == 0u);
    CHECK(other.loader->UnloadLevel(Move(mismatched.level)));
}

// 동기 준비(PrepareLevelNow)도 조명 자료를 LoadBlocking으로 읽고, 없거나 형이 다르면 Warning 하나
// 뒤 자료 없이 준비한다(Docs/Design/Ignis 14.6.7절). 편입한 Level의 조명 자료 id는 빈 값이다.
TEST(LevelLoader_PrepareLevelNowDropsUnloadableLightingData) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LightingLogs logs;
    REQUIRE(logs.started);
    const uint64 targets[] = {MissingLightingId, LevelId};
    uint32 expected = 0;
    for (const uint64 target : targets) {
        LevelLoadScene scene(env);
        CookSetup setup{CookBulkCodec::None, true};
        setup.lightingData = FixedId(target);
        REQUIRE(scene.Start(setup));
        SoftObjectRef<LevelAsset> map(env.allocator);
        REQUIRE(map.TryAssign(FixedId(LevelId), ""));
        auto prepared = scene.loader->PrepareLevelNow(map, {});
        REQUIRE(prepared);
        ++expected;
        CHECK(logs.Count() == expected);
        const ObjectHandle level = prepared.Value().Level();
        auto adopted = AdoptPreparedLevel(*scene.world, Move(prepared.Value()));
        REQUIRE(adopted);
        auto lighting = scene.world->GetLevelLightingData(level);
        CHECK(lighting && lighting.Value().IsNull());
        CHECK(scene.world->DestroyLevel(level));
    }
}

// 쿠킹 navigation 설정(NV5b2): 설정 문맥 없음 InvalidArgument, NavigationSettings 미등록 NotFound,
// 등록되어 있으면 된다.
TEST(LevelCook_ConfiguresNavigationFingerprints) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LevelCookProcessor processor(env.allocator);
    CHECK(ConfigureLevelCookNavigation(processor, nullptr).Error() == ErrorCode::InvalidArgument);
    {
        rocks::test::config::ConfigFixture settings;
        CHECK(ConfigureLevelCookNavigation(processor, &settings.Context()).Error() ==
              ErrorCode::NotFound);
    }

    rocks::test::config::ConfigFixture settings;
    REQUIRE(RegisterNavigationTypes(settings.registration));
    REQUIRE(settings.Context().RegisterSettings<NavigationSettings>());
    REQUIRE(settings.Context().Sync());
    CHECK(ConfigureLevelCookNavigation(processor, &settings.Context()));
}

namespace {

// level 안 ref 노드(CookedPayloadComponent 계열)의 쿠킹 hook 기록이 payload·한 번·등록 전인지다.
bool CookedOnce(World& world, const EntityRef& ref, ObjectHandle level,
                Span<const uint8> payload) noexcept {
    const ObjectHandle node = world.Resolve(ref, level);
    auto read = world.With<world_fixture::CookedPayloadComponent>(
        node, [&](world_fixture::CookedPayloadComponent& value) noexcept {
            return SameBytes(value.cooked.View(), payload) && value.cookedReads == 1 &&
                   !value.cookedWhileRegistered;
        });
    return read && read.Value();
}

} // namespace

// 쿠킹 componentData 행 로드 왕복(07-ComponentData.ko.md 7.6절 — TNR13b3): sidecar Zstd(검증
// inline)· 서버 프로필(패키지 안 — worker 검증)·sidecar None(worker 검증)에서 두 Component가 편입
// 전(등록 전)에 쿠킹 byte를 한 번 받고(파생은 기반 hook), 레벨 인스턴스로 다시 읽으면 그 인스턴스의
// Component도 받는다. 버린 행은 없다.
TEST(LevelLoader_AppliesCookedComponentData) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    PayloadCooker cooker;
    const struct {
        CookBulkCodec codec;
        bool sidecar;
        bool worker;
    } cases[] = {{CookBulkCodec::Zstd, true, false},
                 {CookBulkCodec::Zstd, false, true},
                 {CookBulkCodec::None, true, true}};
    for (const auto& shape : cases) {
        Array<EntityRef> refs(env.allocator);
        CookSetup setup{shape.codec, shape.sidecar};
        setup.componentCooker = &cooker;
        setup.componentRefs = &refs;
        LoadRecord record;
        LoadRecord instance;
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(setup, false, shape.worker));
        REQUIRE(refs.Size() == 2);
        auto ticket = scene.Request(record);
        auto second = scene.Request(instance, InstanceGuid);
        REQUIRE(ticket && second);
        REQUIRE(scene.Run());
        if (shape.worker) {
            // 검증·풀기는 worker에 걸려 있다 — scheduler를 비운 뒤 다음 단계가 편입한다.
            REQUIRE(scene.scheduler.Shutdown());
            scene.schedulerStarted = false;
            scene.loader->Advance();
        }

        REQUIRE(record.calls == 1 && record.error == ErrorCode::None);
        REQUIRE(instance.calls == 1 && instance.error == ErrorCode::None);
        CHECK(record.level.SkippedComponentData() == 0);
        const LoadedLevel* loadedLevels[] = {&record.level, &instance.level};
        for (const LoadedLevel* loaded : loadedLevels) {
            CHECK(
                CookedOnce(*scene.world, refs[0], loaded->Level(), Span<const uint8>(BasePayload)));
            CHECK(CookedOnce(*scene.world, refs[1], loaded->Level(),
                             Span<const uint8>(ChildPayload)));
        }

        CHECK(scene.loader->Stats().skippedComponentData == 0);
        CHECK(scene.loader->UnloadLevel(Move(record.level)));
        CHECK(scene.loader->UnloadLevel(Move(instance.level)));
    }
}

// hook 오류(쿠킹 byte를 거부)는 로드 실패 그 오류이고 Level은 편입되지 않는다(navigation 편입·장부
// 없음 — 만든 객체는 GC가 회수한다).
TEST(LevelLoader_CookedComponentDataHookFailure) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    PayloadCooker cooker;
    Array<EntityRef> refs(env.allocator);
    CookSetup setup{CookBulkCodec::Zstd, true};
    setup.componentCooker = &cooker;
    setup.poisonComponentData = true;
    setup.componentRefs = &refs;
    LoadRecord record;
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(setup));
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    CHECK(record.calls == 1 && record.error == ErrorCode::CorruptData);
    CHECK(!record.level.IsValid());
    CHECK(scene.navigation.adoptions == 0u);
    CHECK(scene.loader->Stats().failed == 1 && scene.loader->Stats().live == 0);
}

// 본문·행 sidecar 읽기를 함께 기다리고(행 읽기 하나라도 걸려 있으면 편입하지 않는다), 걸린 동안
// 취소하면 모든 읽기를 취소하고 callback이 없으며, 걸린 동안 World를 끝내면 걸린 읽기를 모두
// 취소하고 완료를 기다린 뒤 ShuttingDown callback이 한 번이다.
TEST(LevelLoader_CookedComponentDataReadsCancelAndShutdown) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    PayloadCooker cooker;
    CookSetup setup{CookBulkCodec::None, true};
    setup.componentCooker = &cooker;
    {
        LoadRecord record;
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(setup));
        scene.io.hold = true;
        auto ticket = scene.Request(record);
        REQUIRE(ticket);
        REQUIRE(scene.Run());
        // 본문 하나와 행 둘이다.
        REQUIRE(scene.io.held.Size() == 3u);
        scene.io.CompleteFirst();
        REQUIRE(scene.Run());
        CHECK(record.calls == 0u);
        scene.io.Complete();
        REQUIRE(scene.Run());
        CHECK(record.calls == 1u && record.error == ErrorCode::None);
        CHECK(scene.loader->UnloadLevel(Move(record.level)));
    }

    {
        LoadRecord record;
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(setup));
        scene.io.hold = true;
        auto ticket = scene.Request(record);
        REQUIRE(ticket);
        REQUIRE(scene.Run());
        REQUIRE(scene.io.held.Size() == 3u);
        ticket.Value().Release();
        for (usize index = 0; index < scene.io.held.Size(); ++index) {
            CHECK(scene.io.held[index].cancelled);
        }

        scene.io.Complete();
        REQUIRE(scene.Run());
        CHECK(record.calls == 0u && scene.loader->Stats().live == 0u);
    }

    {
        LoadRecord record;
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(setup));
        scene.io.hold = true;
        scene.io.completeOnCancel = true;
        auto ticket = scene.Request(record);
        REQUIRE(ticket);
        REQUIRE(scene.Run());
        REQUIRE(scene.io.held.Size() == 3u);
        // 종료는 걸린 세 읽기를 취소하고 완료 callback(gate의 별도 스레드)까지 기다린다.
        REQUIRE(scene.world->Shutdown());
        scene.io.JoinCancelled();
        CHECK(scene.io.held.IsEmpty());
        CHECK(record.calls == 1u && record.error == ErrorCode::ShuttingDown);
        scene.world.Reset();
    }
}

// 행 sidecar 읽기 오류는 로드 실패 그 오류이고 편입하지 않는다. 다른 읽기가 끝날 때까지 기다린다.
TEST(LevelLoader_CookedComponentDataReadError) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    PayloadCooker cooker;
    CookSetup setup{CookBulkCodec::Zstd, true};
    setup.componentCooker = &cooker;
    LoadRecord record;
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(setup));
    scene.io.hold = true;
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    REQUIRE(scene.io.held.Size() == 3u);
    // 행 읽기가 먼저 걸린다(첫 행).
    scene.io.FailFirst(ErrorCode::IoError);
    REQUIRE(scene.Run());
    CHECK(record.calls == 0u);
    scene.io.Complete();
    REQUIRE(scene.Run());
    CHECK(record.calls == 1u && record.error == ErrorCode::IoError);
    CHECK(scene.navigation.adoptions == 0u);
    CHECK(scene.loader->Stats().live == 0u);
}

// worker 검증·행 풀기가 걸린 동안 취소하면 callback이 없고, 검증이 끝난 뒤 요청이 거둬진다.
TEST(LevelLoader_CookedComponentDataCancelWhileValidating) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    PayloadCooker cooker;
    CookSetup setup{CookBulkCodec::Zstd, true};
    setup.componentCooker = &cooker;
    LoadRecord record;
    // 취소한 뒤에 연다. 그때까지 하나뿐인 worker를 붙들어 검증이 시작되지 않는다.
    platform::Atomic<bool> open{false};
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(setup, false, true));
    auto blocker = Function<void(WorkerTaskContext&)>::TryCreate(
        env.allocator, [&open](WorkerTaskContext& context) noexcept {
            while (!open.Load<platform::MemoryOrder::Acquire>() &&
                   !context.IsCancellationRequested()) {
            }
        });
    REQUIRE(blocker);
    auto held = scene.scheduler.Submit(Move(blocker.Value()));
    REQUIRE(held);
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    CHECK(record.calls == 0u && scene.loader->Stats().live == 1u);
    ticket.Value().Release();
    open.Store<platform::MemoryOrder::Release>(true);
    REQUIRE(scene.scheduler.Shutdown());
    scene.schedulerStarted = false;
    scene.loader->Advance();
    CHECK(record.calls == 0u);
    CHECK(scene.loader->Stats().cancelled == 1u && scene.loader->Stats().live == 0u);
    CHECK(scene.navigation.adoptions == 0u);
}

namespace {

// level actors의 index번째다(없으면 null).
ObjectHandle LoadedActorAt(World& world, ObjectHandle level, usize index) noexcept {
    auto found = world.With<Level>(level, [index](Level& value) noexcept {
        return index < value.Actors().Size() ? value.Actors()[index] : ObjectHandle{};
    });
    return found ? found.Value() : ObjectHandle{};
}

usize LevelCountOf(World& world) noexcept {
    usize count = 0;
    world.ForEachLevel([&](ObjectHandle) noexcept { ++count; });
    return count;
}

uint32 LiveLeases(LevelLoadScene& scene) noexcept {
    AssetManagerSnapshot snapshot(scene.env.allocator);
    return scene.rig.manager->Describe(snapshot) ? snapshot.liveLeases : ~uint32{0};
}

SoftObjectRef<LevelAsset> MapRef(AssetEnv& env, uint64 id, StringView path = {}) noexcept {
    SoftObjectRef<LevelAsset> map(env.allocator);
    (void)map.TryAssign(FixedId(id), path);
    return map;
}

} // namespace

// 쿠킹 본문의 WorldSettings(Docs/Design/WorldSettings 4.2절 — WT2): 편집 레벨 0번의 설정 클래스
// WorldSettings는 쿠킹 본문에 남아 로드 뒤에도 0번이고 그 Level의 것으로 기록된다. EditorOnly
// 필드는 쿠킹이 빼 기본값으로 읽히고 게임 필드는 그대로다.
TEST(LevelPackage_WorldSettingsCookDropsEditorOnlyFields) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord record;
    LevelLoadScene scene(env);
    CookSetup setup{CookBulkCodec::Zstd, true};
    setup.editorNoteSettings = true;
    REQUIRE(scene.Start(setup));
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    REQUIRE(record.calls == 1 && record.error == ErrorCode::None);
    CHECK(record.level.Actors() == LoadedActors);
    const ObjectHandle level = record.level.Level();
    const ObjectHandle settings = scene.world->LevelWorldSettings(level);
    REQUIRE(!settings.IsNull());
    CHECK(LoadedActorAt(*scene.world, level, 0) == settings);
    auto values = scene.world->With<world_fixture::EditorNoteWorldSettings>(
        settings, [](world_fixture::EditorNoteWorldSettings& value) noexcept {
            // 굽기 bool 둘은 게임 필드라 남는다(렌더러·굽기가 읽는다 — Ignis 14.8.1절).
            const bool bakeFlags =
                value.forceNoPrecomputedLighting && value.forceVolumeLightmapsOnly;
#if ROCKS_WITH_EDITOR_DATA
            return bakeFlags && value.gameValue == GameNoteValue && value.editorNote == 0 &&
                   value.lightBakeSettings == LightBakeWorldSettings{};
#else
            return bakeFlags && value.gameValue == GameNoteValue;
#endif
        });
    CHECK(values && values.Value());
    CHECK(scene.loader->UnloadLevel(Move(record.level)));
}

#if ROCKS_WITH_EDITOR_DATA
// Actor 폴더(Docs/Design/RocksStrata 46.3절)는 편집기 정리용이라 쿠킹 본문에 없다: 폴더가 있는
// 레벨을 쿠킹해 읽으면 Level의 목록이 비고 Actor의 폴더 id도 영이다.
TEST(LevelLoader_CookDropsActorFolders) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LoadRecord record;
    LevelLoadScene scene(env);
    CookSetup setup{CookBulkCodec::Zstd, true};
    setup.withFolder = true;
    REQUIRE(scene.Start(setup));
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    REQUIRE(record.calls == 1 && record.error == ErrorCode::None);
    CHECK(record.level.Actors() == LoadedActors);
    auto folders = scene.world->With<Level>(
        record.level.Level(), [](Level& value) noexcept { return value.Folders().Size(); });
    CHECK(folders && folders.Value() == 0u);
    usize foldered = 0;
    scene.world->ForEachActor([&](ObjectHandle actor) noexcept {
        auto folder =
            scene.world->With<Actor>(actor, [](Actor& value) noexcept { return value.FolderId(); });
        foldered += folder && folder.Value() == Guid{} ? 0u : 1u;
    });
    CHECK(foldered == 0u);
    CHECK(scene.loader->UnloadLevel(Move(record.level)));
}
#endif

// 스트리밍 레벨(Docs/Design/WorldStreaming 2.1절 규칙 1): 쿠킹 LevelAsset은 표시만 남고 기술자가
// 없다. 주 Level이 아닌 요청은 두 길 모두 Unsupported이고 아무것도 편입하지 않으며, 주 Level이면
// 읽는다.
TEST(LevelLoader_StreamingLevelLoadsOnlyAsMain) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LevelLoadScene scene(env);
    CookSetup setup{CookBulkCodec::Zstd, true};
    setup.streaming = true;
    REQUIRE(scene.Start(setup));
    const usize levels = LevelCountOf(*scene.world);
    LoadRecord record;
    auto ticket = scene.Request(record);
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    CHECK(record.calls == 1 && record.error == ErrorCode::Unsupported);
    CHECK(scene.loader->PrepareLevelNow(MapRef(env, LevelId), {}).Error() ==
          ErrorCode::Unsupported);
    CHECK(LevelCountOf(*scene.world) == levels);
    CHECK(scene.world->ExternalCreationPermits() == 0);

    AssetRequest request;
    request.id = FixedId(LevelId);
    auto lease = scene.rig.manager->LoadBlocking(request, "LevelLoaderTests");
    REQUIRE(lease);
    bool cookedFields = false;
    const auto readLevel = [&](ObjectHandle object) noexcept {
        (void)WithBorrow<LevelAsset>(
            scene.rig.manager->Registry(), object, [&](LevelAsset& asset) noexcept {
                cookedFields = asset.streaming;
#if ROCKS_WITH_EDITOR_DATA
                cookedFields = cookedFields && asset.streamingDescriptors.IsEmpty();
#endif
                return true;
            });
    };
    REQUIRE(scene.rig.manager->With(lease.Value(), readLevel));
    CHECK(cookedFields);

    LevelLoadOptions options;
    options.main = true;
    auto prepared = scene.loader->PrepareLevelNow(MapRef(env, LevelId), options);
    REQUIRE(prepared);
    CHECK(prepared.Value().IsMain());
}

// 셀을 읽는 기능이 없는 동안(Docs/Design/WorldStreaming 5.3절 WS5 전) 셀이 있는 레벨은 주
// Level로도 거절한다: 셀 Actor가 조용히 빠진 맵을 열지 않는다.
TEST(LevelLoader_RefusesLevelWithStreamingCells) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    LevelLoadScene scene(env);
    CookSetup setup{CookBulkCodec::Zstd, true};
    setup.streaming = true;
    setup.streamingCell = true;
    REQUIRE(scene.Start(setup));
    const usize levels = LevelCountOf(*scene.world);
    LevelLoadOptions options;
    options.main = true;
    LoadRecord record;
    auto ticket =
        scene.loader->RequestLevel(MapRef(env, LevelId), options, Record(env.allocator, record));
    REQUIRE(ticket);
    REQUIRE(scene.Run());
    CHECK(record.calls == 1 && record.error == ErrorCode::Unsupported);
    CHECK(scene.loader->PrepareLevelNow(MapRef(env, LevelId), options).Error() ==
          ErrorCode::Unsupported);
    CHECK(LevelCountOf(*scene.world) == levels);
    CHECK(scene.world->ExternalCreationPermits() == 0);
}

// 준비 시간 한도(Docs/Design/WorldStreaming 4.3.1절)는 주 Level에 적용하지 않는다: 한도가 하나만
// 허락하는 진행에서도 나중에 건 주 Level이 함께 끝나고, 남은 요청은 다음 진행이 한다.
TEST(LevelLoader_PrepareBudgetExemptsMain) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    uint64 now = 0;
    LoadRecord first;
    LoadRecord second;
    LoadRecord main;
    LevelLoadScene scene(env);
    REQUIRE(scene.Start(CookSetup{CookBulkCodec::Zstd, true}));
    LevelPrepareBudget budget;
    budget.nanoseconds = 1;
    // 부를 때마다 한도보다 많이 가는 시계다.
    budget.clock = [](void* context) noexcept { return *static_cast<uint64*>(context) += 10; };
    budget.clockContext = &now;
    scene.loader->SetPrepareBudget(budget);
    auto firstTicket = scene.Request(first, InstanceGuid);
    auto secondTicket = scene.Request(second, NestedRequestInstance);
    LevelLoadOptions options;
    options.main = true;
    auto mainTicket =
        scene.loader->RequestLevel(MapRef(env, LevelId), options, Record(env.allocator, main));
    REQUIRE(firstTicket && secondTicket && mainTicket);
    REQUIRE(scene.Run());
    CHECK(main.calls == 1 && main.error == ErrorCode::None);
    CHECK(first.calls == 1 && first.error == ErrorCode::None);
    CHECK(second.calls == 0 && scene.loader->Stats().budgetStops == 1);
    REQUIRE(scene.Run());
    CHECK(second.calls == 1 && second.error == ErrorCode::None);
    CHECK(scene.loader->Stats().budgetStops == 1 && scene.loader->Stats().live == 0);
}

// 동기 준비(LevelLoader::PrepareLevelNow — Docs/Design/WorldSettings 4.4절 1, WT2): Advance 없이 한
// 호출로 쿠킹 맵을 준비한다(sidecar·패키지 안 본문, World에 worker가 있어도 inline 검증, navigation
// 읽기·componentData 적용 포함). 준비한 Level은 장부 밖이고 허가는 놓였다. 예약하면 그
// WorldSettings가 유효 것이고, AdoptPreparedLevel이 주 Level로 편입한다(navigation byte는 편입까지
// PreparedLevel이 쥔다). 통계는 요청·준비 성공을 센다.
TEST(LevelPackage_WorldSettingsPrepareLevelNow) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    uint8 bytes[NavigationBytes];
    FillNavigation(bytes);
    PayloadCooker cooker;
    const struct {
        CookBulkCodec codec;
        bool sidecar;
        bool worker;
    } cases[] = {{CookBulkCodec::Zstd, true, false},
                 {CookBulkCodec::Zstd, false, true},
                 {CookBulkCodec::None, true, true}};
    for (const auto& shape : cases) {
        Array<EntityRef> refs(env.allocator);
        CookSetup setup{shape.codec, shape.sidecar};
        setup.navigation = Span<const uint8>(bytes);
        setup.componentCooker = &cooker;
        setup.componentRefs = &refs;
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(setup, false, shape.worker));
        REQUIRE(refs.Size() == 2);
        const usize levels = LevelCountOf(*scene.world);
        const ObjectHandle persistentSettings = scene.world->WorldSettingsActor();
        LevelLoadOptions options;
        options.main = true;
        auto prepared = scene.loader->PrepareLevelNow(MapRef(env, LevelId), options);
        REQUIRE(prepared);
        PreparedLevel& value = prepared.Value();
        CHECK(value.IsValid() && value.IsMain() && value.Asset() == FixedId(LevelId));
        const ObjectHandle level = value.Level();
        CHECK(!scene.world->HasLevel(level) && LevelCountOf(*scene.world) == levels);
        CHECK(scene.world->ExternalCreationPermits() == 0);
        CHECK(scene.navigation.adoptions == 0u);
        LevelLoaderStats stats = scene.loader->Stats();
        CHECK(stats.requests == 1 && stats.loaded == 1 && stats.failed == 0 && stats.live == 0);
        const ObjectHandle settings = LoadedActorAt(*scene.world, level, 0);
        REQUIRE(!settings.IsNull());
        CHECK(scene.world->WorldSettingsActor() == persistentSettings);
        REQUIRE(scene.world->ReserveMainLevel(level));
        CHECK(scene.world->WorldSettingsActor() == settings);

        auto adopted = AdoptPreparedLevel(*scene.world, Move(value));
        REQUIRE(adopted);
        CHECK(adopted.Value().actors == LoadedActors && adopted.Value().failedActors == 0);
        CHECK(scene.world->MainLevel() == level && scene.world->WorldSettingsActor() == settings);
        CHECK(scene.navigation.adoptions == 1u);
        CHECK(SameBytes(scene.navigation.adopted.View(), Span<const uint8>(bytes)));
        CHECK(CookedOnce(*scene.world, refs[0], level, Span<const uint8>(BasePayload)));
        CHECK(CookedOnce(*scene.world, refs[1], level, Span<const uint8>(ChildPayload)));
        CHECK(scene.world->DestroyLevel(level));
    }
}

// PrepareLevelNow 결과를 편입하지 않고 놓으면 lease가 놓이고 World는 그대로다. 실패: null·객체 경로
// InvalidArgument, 매니페스트에 없는 id NotFound, 손상 sidecar CorruptData(장부·허가 불변, 실패를
// 센다), 묶인 manager 없음 Unsupported.
TEST(LevelPackage_WorldSettingsPrepareLevelNowFailures) {
    AssetEnv env;
    REQUIRE(RegisterTypes(env));
    {
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(CookSetup{CookBulkCodec::Zstd, true}));
        const uint32 before = LiveLeases(scene);
        const usize levels = LevelCountOf(*scene.world);
        {
            auto prepared = scene.loader->PrepareLevelNow(MapRef(env, LevelId), {});
            REQUIRE(prepared);
            CHECK(!prepared.Value().IsMain());
            CHECK(LiveLeases(scene) == before + 1);
        }

        // lease 소멸은 해제 큐에 넣고 다음 Pump가 반영한다.
        REQUIRE(scene.rig.manager->Pump());
        CHECK(LiveLeases(scene) == before);
        CHECK(LevelCountOf(*scene.world) == levels);
        CHECK(scene.loader->PrepareLevelNow(MapRef(env, LevelId, "Inner"), {}).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(scene.loader->PrepareLevelNow(SoftObjectRef<LevelAsset>(env.allocator), {}).Error() ==
              ErrorCode::InvalidArgument);
        CHECK(scene.loader->PrepareLevelNow(MapRef(env, MissingAssetId), {}).Error() ==
              ErrorCode::NotFound);
    }

    {
        LevelLoadScene scene(env);
        REQUIRE(scene.Start(CookSetup{CookBulkCodec::None, true}, true));
        const usize levels = LevelCountOf(*scene.world);
        CHECK(scene.loader->PrepareLevelNow(MapRef(env, LevelId), {}).Error() ==
              ErrorCode::CorruptData);
        CHECK(LevelCountOf(*scene.world) == levels);
        CHECK(scene.world->ExternalCreationPermits() == 0);
        const LevelLoaderStats stats = scene.loader->Stats();
        CHECK(stats.requests == 1 && stats.failed == 1 && stats.loaded == 0 && stats.live == 0);
    }

    {
        WorldSubsystemType subsystems[1] = {LevelLoader::Type()};
        WorldDesc desc;
        desc.name = "LevelLoaderUnbound";
        desc.context = {0x4c4c55ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
        auto made = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        REQUIRE(made && made.Value()->Initialize());
        LevelLoader* loader = made.Value()->GetSubsystem<LevelLoader>();
        REQUIRE(loader != nullptr && loader->Manager() == nullptr);
        CHECK(loader->PrepareLevelNow(MapRef(env, LevelId), {}).Error() == ErrorCode::Unsupported);
        REQUIRE(made.Value()->Shutdown());
    }
}

} // namespace level_loader_tests_file
