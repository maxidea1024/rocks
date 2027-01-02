#pragma once

#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/LevelLoader.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Level.generated.h>
#include <World/Streaming/IStreamingSourceProvider.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>
#include <WorldTestFixtures/PrefabFixture.generated.h>

// 셀을 스트리밍하는 게임 World다. 셀 준비가 끝나는 때를 시험이
// 정한다(WorldStreamingSubsystemTests).
namespace rocks::streaming_world_test {

inline constexpr AssetId MapAsset{Guid{0x57534d4150ull, 1}};
inline constexpr AssetId LayerAsset{Guid{0x57534c41ull, 1}};
inline constexpr int32 CellSize = 1000;
inline constexpr int32 LoadingRange = 2000;
// 셀 사이가 로드 범위보다 넓어 소스 하나가 한 셀만 고른다.
inline constexpr double CellSpacing = 10000.0;
inline constexpr double CellExtent = 100.0;
inline constexpr double TallCellHeight = 1.0e6;
inline constexpr double FrameSeconds = 1.0 / 60.0;
inline constexpr uint32 MaxCells = 8;
inline constexpr uint32 MaxSubsystems = 4;

// 시험 Actor(PrefabHookActor 등)의 타입을 등록한다.
[[nodiscard]] bool RegisterFixtureTypes(ModuleRegistration& modules) noexcept;

inline uint64 StoppedClock(void*) noexcept {
    return 0;
}

// 주는 소스를 그대로 내는 제공자다.
class TestSources final : public IStreamingSourceProvider {
public:
    explicit TestSources(Allocator& sourceAllocator) noexcept : allocator(sourceAllocator) {
    }

    Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept override {
        if (error != ErrorCode::None) {
            return Result<void>::Failure(error);
        }

        for (uint32 index = 0; index < count; ++index) {
            StreamingSource source(allocator);
            source.location = places[index];
            source.targetState =
                index == 0 && firstLoads ? StreamingSourceTargetState::Loaded : targetState;
            source.priority = priority;
            source.blockOnSlowLoading = blockOnSlowLoading;
            if (auto added = out.TryPushBack(Move(source)); !added) {
                return added;
            }
        }

        return Result<void>::Success();
    }

    ObjectHandle StreamingSourceOwner() const noexcept override {
        return {};
    }

    static constexpr uint32 Capacity = 2;

    Allocator& allocator;
    Vec3d places[Capacity]{};
    uint32 count = 1;
    StreamingSourceTargetState targetState = StreamingSourceTargetState::Activated;
    // 참이면 첫 소스는 targetState와 무관하게 Loaded를 바란다.
    bool firstLoads = false;
    uint8 priority = StreamingSourcePriority::Normal;
    bool blockOnSlowLoading = false;
    ErrorCode error = ErrorCode::None;
};

struct StreamingScene;

// 시험이 조작하는 공급자의 상태다. 공급자보다 오래 산다.
struct CellControl {
    struct Cell {
        bool pending = false;
        bool ready = false;
        // None이 아니면 준비가 이 오류로 끝난다.
        ErrorCode error = ErrorCode::None;
        LoadPriority priority = LoadPriority::Low;
        uint32 starts = 0;
        uint32 cancels = 0;
    };

    Cell cells[MaxCells];
    // 참이면 건 준비가 그 프레임에 끝난다.
    bool instant = true;
    ErrorCode startError = ErrorCode::None;
    // 준비한 레벨에 적는 셀 번호를 이만큼 어긋나게 한다.
    int32 numberOffset = 0;
    // 참이면 모든 셀이 첫 셀의 본문을 읽는다. Actor의 Entity ID가 겹쳐 둘째 셀부터 편입에 실패한다.
    bool sharedBody = false;
    // 막고 기다리기가 끝낸 준비의 수와, None이 아니면 기다리기가 내는 오류다.
    uint32 finishes = 0;
    ErrorCode finishError = ErrorCode::None;
    // 층의 디버그 색이다.
    Optional<Color> layerColor;
    // 참이면 막고 기다리기가 결과 없이 끝났다고 한다.
    bool finishesWithoutResult = false;
    uint64 budget = 0;
    uint64 lastPrepare = 0;
    uint32 sources = 0;
    // StartPrepare가 받은 셀 번호다(받은 순서).
    uint32 started[MaxCells * 4]{};
    uint32 startCount = 0;

    uint32 PendingCount() const noexcept {
        uint32 count = 0;
        for (const Cell& cell : cells) {
            count += cell.pending ? 1u : 0u;
        }

        return count;
    }
};

class TestCellSource final : public StreamingCellSource {
public:
    explicit TestCellSource(StreamingScene& scene) noexcept;
    ~TestCellSource() override;
    Result<Array<StreamingCellInfo>> MakeCells(Allocator& allocator) noexcept override;
    Result<Array<WorldLayerType>> MakeLayerTypes(Allocator& allocator) noexcept override;
    Result<Array<StreamingGrid>> MakeHlodGrids(Allocator& allocator) noexcept override;
    Optional<Color> DebugLayerColor(uint16 layer) const noexcept override;
    Result<void> StartPrepare(uint32 cell, LoadPriority priority) noexcept override;
    void SetPreparePriority(uint32 cell, LoadPriority priority) noexcept override;
    void CancelPrepare(uint32 cell) noexcept override;
    bool TakePrepared(uint32 cell, Result<PreparedLevel>& out) noexcept override;
    Result<void> FinishPrepare(uint32 cell) noexcept override;
    void SetPrepareBudget(uint64 nanoseconds) noexcept override;
    uint64 LastPrepareNanoseconds() const noexcept override;

private:
    StreamingScene& scene_;
};

struct StreamingScene;

struct SceneOptions {
    // 셀 수다. cell번째 셀은 x가 cell × CellSpacing인 상자다.
    uint32 cells = 1;
    bool streaming = true;
    // 참이면 셀이 모두 x = 0에 모인다.
    bool stacked = false;
    // 0이 아니면 앞의 이 수만큼은 x = 0에, 나머지는 x = CellSpacing에 모인다.
    uint32 split = 0;
    // 참이면 셀의 Actor가 PrefabHookActor다(깨울 때 시험 함수를 부른다).
    bool hooked = false;
    // 셀이 쓰는 격자 번호다(없는 번호면 셀 표가 잘못된 것이다).
    uint16 grid = 0;
    // null이 아니면 WorldStreamingSubsystem을 이 함수로 만든다(할당 실패 시험).
    Result<UniquePtr<WorldSubsystem>> (*createStreaming)(Allocator& allocator) noexcept = nullptr;
    // 참이면 마지막 셀이 층 하나에 든다.
    bool layered = false;
    WorldLayerState layerState = WorldLayerState::Unloaded;
    WorldLayerType layerType = WorldLayerType::Runtime;
    // 참이면 공급자가 층 종류를 주지 않는다(맵의 층 수와 다르다).
    bool missingLayerType = false;
    // 참이면 마지막 셀이 clientOnlyVisible 격자의 셀이다.
    bool clientOnly = false;
    // 참이면 마지막 셀이 blockOnSlowStreaming 격자의 셀이다.
    bool blocking = false;
    // 참이면 마지막 셀이 첫 셀을 대신 그리는 HLOD 셀이다.
    bool hlod = false;
    WorldStreamingMode mode = WorldStreamingMode::BySources;
    // 참이면 칸 상자의 높이가 2D 격자의 쿠킹 셀처럼 내용보다 훨씬 크다.
    bool tallCells = false;
    // 참이면 World에 디버그 선을 받을 LineBatchSubsystem도 둔다.
    bool debugLines = false;
    // 있으면 World가 쓰는 설정 문맥이다.
    config::ConfigContext* settings = nullptr;
    // 있으면 World에 더하는 subsystem이다.
    const WorldSubsystemType* extraSubsystem = nullptr;
    // 참이면 extraSubsystem이 스트리밍보다 먼저 시작한다.
    bool extraFirst = false;
    // 있으면 게임 World를 만들기 바로 앞에 부른다(타입 등록은 끝났다 — desc를 고칠 수 있다).
    // 거짓이면 장면이 준비되지 않는다.
    bool (*prepareWorld)(StreamingScene& scene, WorldDesc& desc, void* user) noexcept = nullptr;
    void* prepareUser = nullptr;
    // 있으면 World와 시험 Actor 말고 더 등록할 타입이다.
    bool (*registerTypes)(ModuleRegistration& modules) noexcept = nullptr;
    // 있으면 셀의 내용을 이 함수가 쓴다(hooked보다 앞선다).
    bool (*writeCell)(StreamingScene& scene, World& source, ObjectHandle level,
                      uint32 cell) noexcept = nullptr;
};

struct StreamingScene {
    explicit StreamingScene(const SceneOptions& sceneOptions = {}) noexcept
        : options(sceneOptions), types(allocator), modules(types, allocator), names(allocator),
          mapBody(allocator), cellBodies(allocator), provider(allocator) {
        ready = RegisterWorldTypes(modules).IsOk() && RegisterFixtureTypes(modules) &&
                (options.registerTypes == nullptr || options.registerTypes(modules)) &&
                names.Initialize().IsOk() && Encode() && Start();
    }

    ~StreamingScene() {
        if (world) {
            CHECK(world->Shutdown());
        }

        world.Reset();
        CHECK(control.sources == 0);
        CHECK(modules.Unregister().IsOk());
        CHECK(names.Shutdown().IsOk());
    }

    static WorldDesc Desc(NamePool& names, WorldKind kind) noexcept {
        WorldDesc desc;
        desc.name = "StreamingWorld";
        desc.context = {0x5753575354ull, static_cast<uint64>(kind) + 1};
        desc.timeStep = {FrameSeconds, 0.25, 8};
        desc.kind = kind;
        desc.objects.names = &names;
        return desc;
    }

    // write가 채운 Level을 인코딩한다.
    template <class Write>
    bool EncodeLevel(WorldKind kind, LevelBodyEncodeResult& body, Write&& write) noexcept {
        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, Desc(names, kind));
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        World& source = *made.Value();
        auto level = source.CreateLevel("Source");
        return level && write(source, level.Value()) &&
               EncodeLevelBody(allocator, source.Objects(), types, source.Access(), level.Value(),
                               LevelSaveConfig::Editor, body)
                   .IsOk() &&
               source.Shutdown().IsOk();
    }

    bool Encode() noexcept {
        const auto writeMap = [&](World& source, ObjectHandle level) noexcept {
            return source
                .With<WorldSettings>(
                    source.LevelWorldSettings(level),
                    [&](WorldSettings& settings) noexcept {
                        settings.streaming.enabled = options.streaming;
                        settings.streaming.mainGrid.cellSize = CellSize;
                        settings.streaming.mainGrid.loadingRange = LoadingRange;
                        WorldLayerEntry layer(allocator);
                        layer.initialState = options.layerState;
                        if (auto named = layer.layer.TryAssign(LayerAsset, ""); !named) {
                            return named;
                        }

                        return options.layered ? settings.streaming.layers.TryPushBack(Move(layer))
                                               : Result<void>::Success();
                    })
                .IsOk();
        };
        if (!EncodeLevel(WorldKind::Editor, mapBody, writeMap)) {
            return false;
        }

        for (uint32 cell = 0; cell < options.cells; ++cell) {
            LevelBodyEncodeResult body(allocator);
            const auto writeCell = [&](World& source, ObjectHandle level) noexcept {
                SpawnParams params;
                params.level = level;
                if (options.writeCell != nullptr) {
                    return options.writeCell(*this, source, level, cell);
                }

                return options.hooked
                           ? source.SpawnActor<world_fixture::PrefabHookActor>(params).IsOk()
                           : source.SpawnActor<Actor>(params).IsOk();
            };
            if (!EncodeLevel(WorldKind::Game, body, writeCell) ||
                !cellBodies.TryPushBack(Move(body))) {
                return false;
            }
        }

        return true;
    }

    bool Start() noexcept {
        subsystems[0] = LevelLoader::Type();
        subsystems[1] = WorldStreamingSubsystem::Type();
        if (options.createStreaming != nullptr) {
            subsystems[1].create = options.createStreaming;
        }

        WorldDesc desc = Desc(names, WorldKind::Game);
        usize count = 2;
        if (options.debugLines) {
            subsystems[count++] = LineBatchSubsystem::Type();
        }

        if (options.extraSubsystem != nullptr) {
            usize at = count++;
            for (; options.extraFirst && at > 0; --at) {
                subsystems[at] = subsystems[at - 1];
            }

            subsystems[at] = *options.extraSubsystem;
        }

        desc.subsystems = Span<const WorldSubsystemType>(subsystems, count);
        desc.settings = options.settings;
        if (options.prepareWorld != nullptr &&
            !options.prepareWorld(*this, desc, options.prepareUser)) {
            return false;
        }

        auto made = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (!made || !made.Value()->Initialize()) {
            return false;
        }

        world = Move(made.Value());
        world->SetStreamingMode(options.mode);
        streaming = world->GetSubsystem<WorldStreamingSubsystem>();
        if (streaming == nullptr) {
            return false;
        }

        // 편입 시간 한도가 시험 결과를 바꾸지 않게 한다. 한도 시험은 자기 시계를 준다.
        streaming->SetClock(&StoppedClock, nullptr);
        return world->AddStreamingSourceProvider(provider).IsOk() && OpenMap();
    }

    // 맵을 주 Level로 편입한다. 셀은 새 TestCellSource가 준다.
    bool OpenMap() noexcept {
        auto source = UniquePtr<TestCellSource>::TryMake(allocator, *this);
        if (!source ||
            !streaming->UseCellSource(UniquePtr<StreamingCellSource>(Move(source.Value())))) {
            return false;
        }

        LevelAdoptOptions adopt;
        adopt.levelAsset = MapAsset;
        adopt.main = true;
        auto prepared = Prepare(mapBody, Move(adopt));
        if (!prepared) {
            return false;
        }

        auto adopted = AdoptPreparedLevel(*world, Move(prepared.Value()));
        return adopted.IsOk();
    }

    Result<PreparedLevel> Prepare(const LevelBodyEncodeResult& body,
                                  LevelAdoptOptions&& adopt) noexcept {
        WorldBodyLoadOptions load;
        load.configuration = ClassDefaultsConfiguration::Editor;
        auto stage = BeginLevelBody(
            allocator, world->Objects(), types, world->Access(), body.bytes.View(),
            WorldBodyTables{body.description.types.View(), body.description.subobjects.View()},
            load);
        if (!stage) {
            return Result<PreparedLevel>::Failure(stage.Error());
        }

        if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
            return Result<PreparedLevel>::Failure(valid.Error());
        }

        return PrepareLevelBody(allocator, *world, *stage.Value(), Move(adopt));
    }

    bool Frame() noexcept {
        return world->Tick(FrameSeconds).IsOk();
    }

    bool Frames(uint32 count) noexcept {
        for (uint32 frame = 0; frame < count; ++frame) {
            if (!Frame()) {
                return false;
            }
        }

        return true;
    }

    // 첫 소스를 cell번째 셀 자리로 옮긴다.
    void MoveTo(uint32 cell) noexcept {
        provider.places[0] = Vec3d(static_cast<double>(cell) * CellSpacing, 0.0, 0.0);
    }

    StreamingCellState StateOf(uint32 cell) const noexcept {
        return streaming->CellState(cell);
    }

    // World에 있는 셀 Level 수다(파괴 대기 제외).
    uint32 CellLevels() noexcept {
        uint32 count = 0;
        world->ForEachLevel([&](ObjectHandle level) noexcept {
            const auto cell = world->GetLevelStreamingCell(level);
            const auto pending = world->IsLevelPendingDestroy(level);
            count +=
                cell && cell.Value() != NoStreamingCell && pending && !pending.Value() ? 1u : 0u;
        });
        return count;
    }

    SceneOptions options;
    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    NamePool names;
    LevelBodyEncodeResult mapBody;
    Array<LevelBodyEncodeResult> cellBodies;
    TestSources provider;
    CellControl control;
    // HLOD 셀(SceneOptions::hlod)에 들었다고 셀 표에 적는 Actor다.
    Guid hlodActor{1, 1};
    WorldSubsystemType subsystems[MaxSubsystems];
    UniquePtr<World> world;
    WorldStreamingSubsystem* streaming = nullptr;
    bool ready = false;
};

// 셀의 Actor가 깰 때 주 Level을 내린다.
struct MapRemover {
    explicit MapRemover(World& owner) noexcept : world(owner) {
        world_fixture::PrefabHookActor::SetAwakeHook(&OnActorAwake, this);
    }

    ~MapRemover() {
        world_fixture::PrefabHookActor::SetAwakeHook(nullptr, nullptr);
    }

    static void OnActorAwake(world_fixture::PrefabHookActor&, void* user) noexcept {
        MapRemover& self = *static_cast<MapRemover*>(user);
        ++self.awakes;
        self.removed = self.world.DestroyLevel(self.world.MainLevel()).IsOk();
    }

    World& world;
    uint32 awakes = 0;
    bool removed = false;
};

inline TestCellSource::TestCellSource(StreamingScene& scene) noexcept : scene_(scene) {
    ++scene_.control.sources;
}

inline TestCellSource::~TestCellSource() {
    --scene_.control.sources;
}

inline Result<Array<StreamingCellInfo>> TestCellSource::MakeCells(Allocator& allocator) noexcept {
    using Out = Result<Array<StreamingCellInfo>>;
    const SceneOptions& options = scene_.options;
    Array<StreamingCellInfo> cells(allocator);
    for (uint32 index = 0; index < options.cells; ++index) {
        StreamingCellInfo cell(allocator);
        // 이름은 서로 다르기만 하면 된다(c, cc, ccc ...).
        for (uint32 count = 0; count <= index; ++count) {
            if (!cell.name.TryAppend("c")) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }
        }

        const uint32 place = options.stacked      ? 0
                             : options.split != 0 ? (index < options.split ? 0u : 1u)
                                                  : index;
        const double x = static_cast<double>(place) * CellSpacing;
        cell.grid = options.grid;
        cell.cellBounds =
            Box<double>(Vec3d(x, 0.0, 0.0), Vec3d(x + CellExtent, CellExtent, CellExtent));
        cell.contentBounds = cell.cellBounds;
        if (options.tallCells) {
            cell.cellBounds.min.z = -TallCellHeight;
            cell.cellBounds.max.z = TallCellHeight;
        }

        cell.clientOnlyVisible = options.clientOnly && index + 1 == options.cells;
        cell.blockOnSlowStreaming = options.blocking && index + 1 == options.cells;
        if (options.hlod && index + 1 == options.cells) {
            // 설정의 격자는 주 격자 하나다.
            cell.grid = 1;
            cell.hlod = true;
            if (!cell.hlodSources.TryPushBack(HlodCellSource{scene_.hlodActor, 0})) {
                return Out::Failure(ErrorCode::OutOfMemory);
            }
        }

        if (options.layered && index + 1 == options.cells && !cell.layers.TryPushBack(uint16{0})) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        if (!cells.TryPushBack(Move(cell))) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Out::Success(Move(cells));
}

inline Result<Array<WorldLayerType>> TestCellSource::MakeLayerTypes(Allocator& allocator) noexcept {
    using Out = Result<Array<WorldLayerType>>;
    Array<WorldLayerType> types(allocator);
    if (scene_.options.layered && !scene_.options.missingLayerType) {
        if (auto added = types.TryPushBack(scene_.options.layerType); !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(Move(types));
}

inline Result<Array<StreamingGrid>> TestCellSource::MakeHlodGrids(Allocator& allocator) noexcept {
    using Out = Result<Array<StreamingGrid>>;
    Array<StreamingGrid> grids(allocator);
    if (scene_.options.hlod) {
        auto name = scene_.names.TryIntern("Main:Hlod0");
        if (!name) {
            return Out::Failure(name.Error());
        }

        StreamingGrid grid;
        grid.name = name.Value();
        grid.cellSize = CellSize;
        grid.loadingRange = LoadingRange;
        if (auto added = grids.TryPushBack(grid); !added) {
            return Out::Failure(added.Error());
        }
    }

    return Out::Success(Move(grids));
}

inline Optional<Color> TestCellSource::DebugLayerColor(uint16 layer) const noexcept {
    return layer == 0 ? scene_.control.layerColor : Optional<Color>();
}

inline Result<void> TestCellSource::StartPrepare(uint32 cell, LoadPriority priority) noexcept {
    CellControl& control = scene_.control;
    if (control.startError != ErrorCode::None) {
        return Result<void>::Failure(control.startError);
    }

    CellControl::Cell& entry = control.cells[cell];
    CHECK(!entry.pending);
    entry.pending = true;
    entry.ready = control.instant;
    entry.priority = priority;
    ++entry.starts;
    if (control.startCount < MaxCells * 4) {
        control.started[control.startCount] = cell;
    }

    ++control.startCount;
    return Result<void>::Success();
}

inline void TestCellSource::SetPreparePriority(uint32 cell, LoadPriority priority) noexcept {
    scene_.control.cells[cell].priority = priority;
}

inline void TestCellSource::CancelPrepare(uint32 cell) noexcept {
    CellControl::Cell& entry = scene_.control.cells[cell];
    CHECK(entry.pending);
    entry.pending = false;
    entry.ready = false;
    ++entry.cancels;
}

inline bool TestCellSource::TakePrepared(uint32 cell, Result<PreparedLevel>& out) noexcept {
    CellControl::Cell& entry = scene_.control.cells[cell];
    if (!entry.pending || !entry.ready) {
        return false;
    }

    entry.pending = false;
    entry.ready = false;
    if (entry.error != ErrorCode::None) {
        out = Result<PreparedLevel>::Failure(entry.error);
        return true;
    }

    LevelAdoptOptions adopt;
    adopt.levelAsset = MapAsset;
    adopt.streamingCell = static_cast<int32>(cell) + scene_.control.numberOffset;
    out = scene_.Prepare(scene_.cellBodies[scene_.control.sharedBody ? 0 : cell], Move(adopt));
    return true;
}

inline Result<void> TestCellSource::FinishPrepare(uint32 cell) noexcept {
    CellControl& control = scene_.control;
    if (control.finishError != ErrorCode::None) {
        return Result<void>::Failure(control.finishError);
    }

    CHECK(control.cells[cell].pending);
    control.cells[cell].ready = !control.finishesWithoutResult;
    ++control.finishes;
    return Result<void>::Success();
}

inline void TestCellSource::SetPrepareBudget(uint64 nanoseconds) noexcept {
    scene_.control.budget = nanoseconds;
}

inline uint64 TestCellSource::LastPrepareNanoseconds() const noexcept {
    return scene_.control.lastPrepare;
}

} // namespace rocks::streaming_world_test
