#include <AssetRuntime/OutermostPackage.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/ScopeExit.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/LevelComponentTable.h>
#include <LevelAssets/LevelLoader.h>
#include <LevelAssets/LevelStreamingDriver.h>
#include <Object/PropertyBagLayouts.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <Platform/Clock.h>
#include <World/LevelKeepAlive.h>
#include <World/LevelTransform.h>
#include <Task/WorkerScheduler.h>
#include <TraceCapture/TraceCpuScope.h>
#include <TraceCapture/TraceMark.h>

#include <string.h>

#include "LevelBlockingSection.h"
#include "LevelLoaderComponentData.h"
#include "LevelLoaderLighting.h"
#include "LevelLoaderRead.h"

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::LevelLoader)

// 쿠킹 레벨 런타임 로더다(Docs/Design/LevelPackage 3.3절 LP5b).
namespace rocks {

namespace {

constexpr LogCategory LogLevelLoader{"LevelAssets"};

using level_detail::CompleteReadMark;
using level_detail::ReadMark;
using level_detail::ReadPriorityOf;

// 옵션이 편입 규칙에 맞는지다: 레벨 Transform(Docs/Design/Prefab 16.42절 T3 — 유효하지 않은 값·0
// scale이나 주 Level에 항등 아닌 값이면 false)과 스트리밍 셀(Docs/Design/WorldStreaming 4.3.1절 —
// 주 Level·인스턴스·옮긴 레벨이 아니어야 한다)이다. 요청 단계에서 미리 거른다(편입이 같은 검사를
// 다시 한다).
bool AreAcceptableLoadOptions(const LevelLoadOptions& options) noexcept {
    if (!IsAcceptableLevelTransform(options.levelTransform)) {
        return false;
    }

    const bool moved = !IsIdentityLevelTransform(options.levelTransform);
    if (options.streamingCell != NoStreamingCell) {
        return options.streamingCell >= 0 && !options.main && !moved &&
               options.levelInstanceGuid == Guid{};
    }

    return !options.main || !moved;
}

// 레벨 에셋 요청이다.
AssetRequest LevelAssetRequest(AssetId level, LoadPriority priority) noexcept {
    AssetRequest request;
    request.id = level;
    request.expectedType = GeneratedType<LevelAsset>::Id();
    request.priority = priority;
    return request;
}

// 셀 본문과 함께 상주해야 하는 에셋 하나다.
struct CellAsset {
    AssetId asset{};
    LoadTicket ticket;
    AssetLease lease;
    // 결과를 기다리는지다.
    bool waiting = false;
};

// 두 시각 사이의 microsecond다(Trace 표지 값).
uint64 MicrosecondsSince(uint64 started) noexcept {
    return (platform::MonotonicNanoseconds() - started) / 1000;
}

// 본문 Soft 값 가운데 LevelAsset의 의존 목록(assetReferences·softReferences)에 없는 것을 센다
// (02 2.4절 — 저장 때 없던 대상은 편입 뒤 비동기로 읽힌다, 로더는 수를 Warning 한 줄로). 1단계
// hook이라 검증 스레드 하나가 쓴다.
class OutsideSoftCounter final : public FieldCodecHooks {
public:
    explicit OutsideSoftCounter(Allocator& allocator) noexcept : known(allocator) {
    }

    Result<void> CollectSoftReference(const SoftReferenceInfo& info) noexcept override {
        if (info.asset.IsNull()) {
            return Result<void>::Success();
        }

        usize low = 0;
        usize high = known.Size();
        while (low < high) {
            const usize middle = low + (high - low) / 2;
            if (AssetLess(known[middle], info.asset)) {
                low = middle + 1;
            } else {
                high = middle;
            }
        }

        if (low == known.Size() || known[low] != info.asset) {
            ++outside;
        }

        return Result<void>::Success();
    }

    static bool AssetLess(AssetId left, AssetId right) noexcept {
        return left.value.high != right.value.high ? left.value.high < right.value.high
                                                   : left.value.low < right.value.low;
    }

    // 의존 목록의 AssetId다(정렬).
    Array<AssetId> known;
    uint32 outside = 0;
};

// 레벨 패키지 lease를 World Level 레코드에 맡긴다(6.8절 LP-W13 — 소속 Actor가 모두 정리되고
// 레코드를 지운 뒤 소멸해 lease를 놓는다).
struct LevelLeaseKeepAlive final : LevelKeepAlive {
    explicit LevelLeaseKeepAlive(Allocator& allocator) noexcept
        : cellLeases(allocator), lightingTextureLeases(allocator) {
    }

    AssetLease lease;
    // 스트리밍 셀 본문이 쓰는 에셋의 lease다.
    Array<AssetLease> cellLeases;
    // 레벨 조명 자료 lease다(Docs/Design/Ignis 14.6.7절 — 등록부가 상주 lease로 바로 얻는다).
    AssetLease lightingLease;
    // 구운 조명 몫이 쓰는 텍스처의 lease다(Docs/Design/Ignis 14.17.6절).
    Array<AssetLease> lightingTextureLeases;
};

// 쿠킹 componentData 행 하나의 읽기 칸이다(07-ComponentData.ko.md 7.6절 — 본문 읽기와 같은 규칙:
// sidecar면 buffer에 읽고, 패키지 안이면 Package bulk span을 빌린다). bytes는 푼 byte다.
struct LevelLoaderRow {
    explicit LevelLoaderRow(Allocator& allocator) noexcept : buffer(allocator), decoded(allocator) {
    }

    StreamedBulk streamed;
    BulkReadHandle read;
    ReadMark mark;
    Array<uint8> buffer;
    Span<const uint8> stored{};
    Array<uint8> decoded;
    Span<const uint8> bytes{};
};

// 행 읽기가 하나라도 걸려 있는지다.
bool RowsReading(Span<const UniquePtr<LevelLoaderRow>> rows) noexcept {
    for (const UniquePtr<LevelLoaderRow>& row : rows) {
        if (row->read.IsValid() && !row->mark.IsDone()) {
            return true;
        }
    }

    return false;
}

// 걸린 행 읽기를 모두 취소한다(완료 callback은 여전히 온다).
void CancelRowReads(Span<UniquePtr<LevelLoaderRow>> rows) noexcept {
    for (UniquePtr<LevelLoaderRow>& row : rows) {
        if (row->read.IsValid() && !row->mark.IsDone()) {
            row->read.Cancel();
        }
    }
}

// 행 데이터를 out에 깊게 복사한다. 오류: 할당 실패.
Result<void> CopyLoadedRows(Span<const LevelComponentData> rows,
                            Array<LevelComponentData>& out) noexcept {
    Allocator& allocator = out.GetAllocator();
    if (auto reserved = out.TryReserve(rows.Size()); !reserved) {
        return reserved;
    }

    for (const LevelComponentData& row : rows) {
        LevelComponentData copy(allocator);
        copy.entity = row.entity;
        copy.type = row.type;
        copy.data = row.data;
        copy.codec = row.codec;
        copy.rawBytes = row.rawBytes;
        copy.hash = row.hash;
        if (auto assigned = copy.subPath.TryAssign(row.subPath.View()); !assigned) {
            return assigned;
        }

        (void)out.TryPushBack(Move(copy));
    }

    return Result<void>::Success();
}

// 읽은 행 byte를 푼다(검증 자리 — worker 또는 inline). Zstd 행은 푼 뒤 읽기 buffer를 놓는다.
// 실패하면 행 색인과 Error 로그 뒤 그 오류다.
ErrorCode DecodeLoadedRows(AssetId asset, Span<const LevelComponentData> rows,
                           Span<UniquePtr<LevelLoaderRow>> reads) noexcept {
    for (usize index = 0; index < rows.Size(); ++index) {
        const LevelComponentData& row = rows[index];
        LevelLoaderRow& read = *reads[index];
        auto bytes = DecodeWorldBodyBytes(row.codec, row.rawBytes, MaxLevelBodyBytes, read.stored,
                                          read.decoded);
        if (!bytes) {
            Log::Error(LogLevelLoader,
                       "Level {Level} cooked component data at entity {High}:{Low} path '{Path}' "
                       "(row {Row}) could not be decoded ({Error})",
                       asset.value, row.entity.high, row.entity.low, row.subPath.View(), index,
                       ErrorCodeName(bytes.Error()));
            return bytes.Error();
        }

        read.bytes = bytes.Value();
        if (row.codec != WorldBodyCodec::None) {
            // 압축 byte는 더 쓰지 않는다 — 용량째 놓는다(최고 메모리 7.6절).
            read.stored = {};
            read.buffer.Reset();
        }
    }

    return ErrorCode::None;
}

// 편입 전 콜백의 문맥이다(LevelBodyLoaded user).
struct LoadedRowsApply {
    LoadedRowsApply(Allocator& applyAllocator, World& applyWorld) noexcept
        : allocator(applyAllocator), world(applyWorld) {
    }

    Allocator& allocator;
    World& world;
    AssetId asset{};
    Span<const LevelComponentData> rows;
    Span<const Span<const uint8>> bytes;
    uint32 skippedNodes = 0;
    uint32 skippedRows = 0;
};

Result<void> ApplyLoadedRows(void* user, ObjectHandle level) noexcept {
    LoadedRowsApply& apply = *static_cast<LoadedRowsApply*>(user);
    return level_detail::ApplyLoadedLevelComponentData(apply.allocator, apply.world, level,
                                                       apply.asset, apply.rows, apply.bytes,
                                                       apply.skippedNodes, apply.skippedRows);
}

} // namespace

struct LevelLoader::Request {
    explicit Request(Allocator& allocator) noexcept
        : types(allocator), subobjects(allocator), softCounter(allocator), buffer(allocator),
          decoded(allocator), navigationBuffer(allocator), navigationDecoded(allocator),
          componentRows(allocator), rowReads(allocator), lightingPart(allocator),
          missingLayouts(allocator), layoutLeases(allocator), cellAssets(allocator) {
    }

    bool IsCell() const noexcept {
        return options.streamingCell != NoStreamingCell;
    }

    enum class State : uint8 {
        // 에셋 준비 callback을 기다린다.
        WaitingAsset,
        // 에셋 callback이 왔다(lease 또는 assetError).
        AssetReady,
        // 셀이 쓰는 에셋을 기다린다(셀 요청만 — cellAssets).
        WaitingCellAssets,
        // sidecar 본문·navigation 데이터 읽기가 걸려 있다(readMark·navigationMark).
        Reading,
        // 검증이 걸려 있다(worker task의 끝 상태 — inline 검증은 validated로 바로 끝난다).
        Validating,
        // 실패했고 결과를 알릴 수 있는 자리를 기다린다(failure).
        Failed,
        // 결과를 냈거나 취소했다(걸린 일이 끝나면 지운다).
        Finished
    };

    uint64 serial = 0;
    State state = State::WaitingAsset;
    // 단계 측정 시각이다(3.3절 측정 — 요청·읽기 시작).
    uint64 requestedAt = 0;
    uint64 readStartedAt = 0;
    bool cancelled = false;
    AssetId asset{};
    LevelLoadOptions options{};
    // 결과를 받는 쪽이다. 하나만 찬다(RequestLevel·RequestPreparedLevel). 동기 요청은 둘 다 빈다.
    LevelLoadCallback callback;
    PreparedLevelCallback prepared;
    LoadTicket ticket;
    AssetLease lease;
    ErrorCode assetError = ErrorCode::None;
    // LevelAsset의 패키지다(lease가 상주를 쥔다).
    ObjectHandle package{};
    // LevelAsset에서 읽은 본문 정보와 지문 표 사본이다(Stage가 Validate까지 표를 빌린다).
    BulkDataRef body{};
    WorldBodyCodec codec = WorldBodyCodec::None;
    uint64 rawBytes = 0;
    Array<WorldBodyType> types;
    Array<WorldBodySubobject> subobjects;
    // 의존 목록 밖 Soft 값 수다(02 2.4절).
    OutsideSoftCounter softCounter;
    // 본문 byte다: sidecar면 buffer, 패키지 안이면 Package bulk span(lease가 쥔다).
    StreamedBulk streamed;
    BulkReadHandle read;
    ReadMark readMark;
    Array<uint8> buffer;
    Span<const uint8> stored{};
    Array<uint8> decoded;
    // navigation 데이터(Navigation 5.6절 — 본문과 같은 배치·codec)다. 읽기·풀기에 실패하면
    // Warning을 내고 데이터 없이 편입한다(navigationBytes가 빈다).
    BulkDataRef navigation{};
    WorldBodyCodec navigationCodec = WorldBodyCodec::None;
    uint64 navigationRawBytes = 0;
    // 셀의 LevelAdoptOptions::baseNavigation이다.
    bool baseNavigation = true;
    // 셀의 LevelAdoptOptions::hasNetKey다.
    bool hasNetKey = true;
    StreamedBulk navigationStreamed;
    BulkReadHandle navigationRead;
    ReadMark navigationMark;
    Array<uint8> navigationBuffer;
    Span<const uint8> navigationStored{};
    Array<uint8> navigationDecoded;
    Span<const uint8> navigationBytes{};
    // 쿠킹 componentData 행(07-ComponentData.ko.md 7.6절)과 행마다 읽기 칸이다(같은 순서 — 편입 뒤
    // 놓는다). Validating 동안 worker가 칸의 buffer·stored·decoded·bytes를 쓰므로 Game 쪽은 검증이
    // 끝나기 전에 그 칸을 건드리지 않는다(Quiet·Cancel·Deinitialize는 read·mark만 본다 —
    // FinishAdopt· 거두기는 검증 끝 뒤).
    Array<LevelComponentData> componentRows;
    Array<UniquePtr<LevelLoaderRow>> rowReads;
    // 레벨 조명 자료(Docs/Design/Ignis 14.6.7절)다. 단독 편입만 요청하고 편입 전에 기다린다.
    // 실패하면 Warning 뒤 lighting을 비워 자료 없이 편입한다.
    AssetId lighting{};
    LoadTicket lightingTicket;
    AssetLease lightingLease;
    bool lightingWaiting = false;
    // 스트리밍 레벨의 쿠킹 패키지에 든 조명 몫이다(Docs/Design/Ignis 14.17.6절). 그때 lighting은
    // 비어 있다. Validating 동안 worker가 푼다.
    level_detail::LevelLoaderLighting lightingPart;
    UniquePtr<WorldBodyStage> stage;
    WorkerTaskHandle validation;
    // inline 검증 결과다(worker 검증은 task 끝 상태가 결과다).
    bool validated = false;
    ErrorCode validateError = ErrorCode::None;
    // 푼 본문 byte다(buffer·decoded나 패키지 bulk를 가리킨다 — 준비가 끝나면 비운다).
    Span<const uint8> graph{};
    // worker 검증이 등록되지 않은 PropertyBag 배치를 만났는지와 본문의 배치 서술이다. worker가 쓰고
    // Game은 검증이 끝난 뒤 본다.
    bool needsLayouts = false;
    Array<Array<PropertyBagPropertyDesc>> missingLayouts;
    // 다시 검증하는 동안 등록을 붙잡는 lease다. 요청과 함께 놓인다.
    Array<TypeLease> layoutLeases;
    // 지금까지 건 검증 수다(RetryValidation이 끝을 정한다).
    uint8 validations = 0;
    // PrepareLevelNow의 요청이다(검증은 inline, 결과는 반환값 — callback 없음, 목록 밖).
    bool synchronous = false;
    // 편입을 LevelStreaming 자리로 미룬 적이 있다(Stats::deferredAdoptions를 한 번 센다).
    bool adoptionDeferred = false;
    // 지난 Step에서 준비할 수 있었다(검증이 끝났고 편입할 수 있는 자리였다).
    bool ready = false;
    // 셀이 쓰는 에셋과 아직 기다리는 수, 첫 실패다. 준비가 lease를 PreparedLevel로 옮긴다.
    Array<CellAsset> cellAssets;
    usize cellAssetsWaiting = 0;
    ErrorCode cellError = ErrorCode::None;
    // Fail이 받은 오류다(동기 요청의 반환값).
    ErrorCode failure = ErrorCode::None;
};

LevelLoadTicket::LevelLoadTicket(LevelLoadTicket&& other) noexcept
    : link_(Move(other.link_)), serial_(other.serial_) {
    other.serial_ = 0;
}

LevelLoadTicket& LevelLoadTicket::operator=(LevelLoadTicket&& other) noexcept {
    if (this != &other) {
        Release();
        link_ = Move(other.link_);
        serial_ = other.serial_;
        other.serial_ = 0;
    }

    return *this;
}

LevelLoadTicket::~LevelLoadTicket() {
    Release();
}

void LevelLoadTicket::Release() noexcept {
    if (link_ && link_->owner != nullptr) {
        link_->owner->Cancel(serial_);
    }

    link_.Reset();
    serial_ = 0;
}

LevelLoader::LevelLoader(Allocator& allocator) noexcept
    : allocator_(allocator), requests_(allocator) {
}

LevelLoader::~LevelLoader() {
    if (link_) {
        link_->owner = nullptr;
    }
}

WorldSubsystemType LevelLoader::Type() noexcept {
    WorldSubsystemType type;
    type.key = SubsystemKeyOf<LevelLoader>();
    type.name = "LevelLoader";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<WorldSubsystem>> {
        auto created = UniquePtr<LevelLoader>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<WorldSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<WorldSubsystem>>::Success(
            UniquePtr<WorldSubsystem>(Move(created.Value())));
    };

    // 게임 World 전용이다 — 편집 World 레벨은 EditorLevelSession이 원천 패키지로 연다
    // (Docs/Design/RocksStrata 40.5절 2).
    type.shouldCreate = &WorldSubsystemGameOnly;
    return type;
}

Result<void> LevelLoader::Initialize(World& world) noexcept {
    auto link = SharedPtr<detail::LevelLoaderLink>::TryMake(allocator_);
    if (!link) {
        return Result<void>::Failure(link.Error());
    }

    link_ = Move(link.Value());
    link_->owner = this;
    world_ = &world;
    if (auto* assets = GetEngineSubsystem<EngineAssetsSubsystem>(world)) {
        manager_ = &assets->Manager();
    }

    // 편입 자리(엔진 런타임 15.4절 ERD169 — World Tick 안의 편입은 이 자리에서만 받는다).
    if (auto staged =
            world.SetEngineStage(EngineStage::LevelStreaming, &RunLevelStreamingStage, this);
        !staged) {
        Log::Error(LogLevelLoader, "Level loader needs the LevelStreaming engine stage: {Error}",
                   ErrorCodeName(staged.Error()));
        link_->owner = nullptr;
        link_.Reset();
        world_ = nullptr;
        manager_ = nullptr;
        return staged;
    }

    return Result<void>::Success();
}

Result<void> LevelLoader::RunLevelStreamingStage(World& world, const TickContext& context,
                                                 void* user) noexcept {
    LevelLoader& loader = *static_cast<LevelLoader*>(user);
    // 정책이 자기를 뗄 수 있어 부를 때마다 다시 본다.
    if (loader.driver_ != nullptr) {
        loader.driver_->BeforeAdvance(world, context);
    }

    loader.Advance();
    if (loader.driver_ != nullptr) {
        loader.driver_->AfterAdvance(world, context);
    }

    return Result<void>::Success();
}

void LevelLoader::Deinitialize(World& world) noexcept {
    world.ClearEngineStage(EngineStage::LevelStreaming);
    closed_ = true;
    driver_ = nullptr;
    if (link_) {
        link_->owner = nullptr;
    }

    // 걸린 비동기 일을 끝낸다(읽기는 취소 뒤 callback 완료, 검증은 worker 완료).
    for (UniquePtr<Request>& owned : requests_) {
        SettleRequest(*owned);
    }

    // 결과를 내지 않은 요청은 ShuttingDown이다(callback 안의 새 요청은 closed_로 거절된다).
    for (usize index = 0; index < requests_.Size(); ++index) {
        Request& request = *requests_[index];
        if (request.cancelled) {
            continue;
        }

        if (request.state == Request::State::Failed) {
            DeliverFailure(request);
        } else if (request.state != Request::State::Finished) {
            Fail(request, ErrorCode::ShuttingDown);
        }
    }

    requests_.Clear();
    stats_.live = 0;
}

void LevelLoader::OnTick(World& world, const TickContext& context) noexcept {
    (void)world;
    (void)context;
    Advance();
}

Result<void> LevelLoader::BindManager(AssetManager& manager) noexcept {
    if (manager_ != nullptr && manager_ != &manager) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    manager_ = &manager;
    return Result<void>::Success();
}

Result<LevelLoadTicket> LevelLoader::RequestLevel(const SoftObjectRef<LevelAsset>& level,
                                                  const LevelLoadOptions& options,
                                                  LevelLoadCallback&& callback) noexcept {
    using Out = Result<LevelLoadTicket>;
    if (!callback) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto started = StartRequest(level, options);
    if (!started) {
        return Out::Failure(started.Error());
    }

    // 요청이 실패하면 callback은 호출자에게 남는다.
    started.Value()->callback = Move(callback);
    return Out::Success(LevelLoadTicket(link_, started.Value()->serial));
}

Result<LevelLoadTicket>
LevelLoader::RequestPreparedLevel(const SoftObjectRef<LevelAsset>& level,
                                  const LevelLoadOptions& options,
                                  PreparedLevelCallback&& callback) noexcept {
    using Out = Result<LevelLoadTicket>;
    if (!callback) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto started = StartRequest(level, options);
    if (!started) {
        return Out::Failure(started.Error());
    }

    started.Value()->prepared = Move(callback);
    return Out::Success(LevelLoadTicket(link_, started.Value()->serial));
}

Result<void> LevelLoader::CheckRequest(const SoftObjectRef<LevelAsset>& level,
                                       const LevelLoadOptions& options) const noexcept {
    if (level.asset.IsNull() || level.objectPath.ByteCount() != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (closed_ || !link_ || world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::ShuttingDown);
    }

    if (manager_ == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return AreAcceptableLoadOptions(options) ? Result<void>::Success()
                                             : Result<void>::Failure(ErrorCode::InvalidArgument);
}

Result<LevelLoader::Request*> LevelLoader::StartRequest(const SoftObjectRef<LevelAsset>& level,
                                                        const LevelLoadOptions& options) noexcept {
    using Out = Result<Request*>;
    if (auto checked = CheckRequest(level, options); !checked) {
        return Out::Failure(checked.Error());
    }

    auto made = UniquePtr<Request>::TryMake(allocator_, allocator_);
    if (!made) {
        return Out::Failure(made.Error());
    }

    Request& request = *made.Value();
    request.serial = nextSerial_++;
    request.asset = level.asset;
    request.options = options;
    request.requestedAt = platform::MonotonicNanoseconds();
    auto ticket = manager_->RequestAsset(LevelAssetRequest(level.asset, options.priority));
    if (!ticket) {
        return Out::Failure(ticket.Error());
    }

    request.ticket = Move(ticket.Value());
    const uint64 serial = request.serial;
    auto ready = AssetReadyCallback::TryCreate(
        allocator_,
        [link = link_, serial](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            // loader가 사라진 뒤(World 종료)면 받은 lease를 놓기만 한다.
            if (link->owner != nullptr) {
                link->owner->OnAssetReady(serial, Move(lease));
            }
        });
    if (!ready) {
        return Out::Failure(ready.Error());
    }

    if (auto registered = manager_->OnReady(request.ticket, TaskLane::Game, Move(ready.Value()));
        !registered) {
        return Out::Failure(registered.Error());
    }

    if (auto pushed = requests_.TryPushBack(Move(made.Value())); !pushed) {
        // 등록한 callback은 티켓과 함께 회수된다(요청 객체가 사라져 늦은 통지는 serial로 버린다).
        return Out::Failure(pushed.Error());
    }

    ++stats_.requests;
    ++stats_.live;
    return Out::Success(requests_[requests_.Size() - 1].Get());
}

Result<LevelLoader::Request*> LevelLoader::FindTicket(const LevelLoadTicket& ticket) noexcept {
    using Out = Result<Request*>;
    if (closed_ || !link_ || world_ == nullptr) {
        return Out::Failure(ErrorCode::ShuttingDown);
    }

    if (!ticket.link_ || ticket.link_->owner != this) {
        return Out::Failure(ErrorCode::StaleHandle);
    }

    return Out::Success(Find(ticket.serial_));
}

Result<void> LevelLoader::FinishRequest(const LevelLoadTicket& ticket) noexcept {
    auto found = FindTicket(ticket);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    Request* request = found.Value();
    if (request == nullptr || request->state == Request::State::Finished) {
        return Result<void>::Success();
    }

    // 결과 callback이 편입할 수 있는 자리여야 하고, 단계마다 기다릴 수 있어야 한다. 시작한 뒤에
    // 거절되면 요청이 실패로 끝나므로 먼저 본다. 준비 중에 부른 hook 안이면 같은 요청을 두 번
    // 준비할 수 있어 받지 않는다.
    if (preparing_ || !world_->CanAdoptLevelNow()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // RequestLevel은 편입까지 한다. 동기 구간 안에서는 편입이 거절되어 요청이 실패로 끝난다.
    if (!request->prepared && IsInBlockingSection(*world_)) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    if (auto allowed = manager_->CheckBlocking(); !allowed) {
        return allowed;
    }

    ROCKS_TRACE_CPU_SCOPE("LevelLoad.FinishRequest");
    // 이 요청의 남은 읽기가 큐의 다른 읽기를 기다리지 않게 한다.
    (void)SetPriority(ticket, LoadPriority::Critical);
    // callback 안의 Advance가 이 요청을 지우지 않게 한다. 다른 요청의 callback 안에서 부를 수도
    // 있다(그때 정리는 바깥 Advance가 한다).
    const bool nested = advancing_;
    advancing_ = true;
    while (request->state != Request::State::Finished) {
        BlockStage(*request);
        (void)Step(*request);
        if (request->ready) {
            FinishPrepare(*request);
        }
    }

    if (!nested) {
        RemoveFinished();
    }

    advancing_ = nested;
    return Result<void>::Success();
}

void LevelLoader::BlockStage(Request& request) noexcept {
    constexpr const char* Site = "LevelLoader.FinishRequest";
    switch (request.state) {
    case Request::State::WaitingAsset:
        OnAssetReady(request.serial,
                     manager_->LoadBlocking(
                         LevelAssetRequest(request.asset, request.options.priority), Site));
        break;
    case Request::State::WaitingCellAssets:
        BlockCellAssets(request);
        break;
    case Request::State::Reading:
        WaitReads(request);
        break;
    case Request::State::Validating:
        if (request.validation.IsValid()) {
            (void)request.validation.Wait();
        }

        if (request.lightingWaiting) {
            AssetRequest lighting;
            lighting.id = request.lighting;
            lighting.expectedType = GeneratedType<LevelLightingData>::Id();
            lighting.priority = request.options.priority;
            OnLightingReady(request.serial, manager_->LoadBlocking(lighting, Site));
        }

        request.lightingPart.BlockTextures(*manager_, request.options.priority, Site);
        break;
    case Request::State::AssetReady:
    case Request::State::Failed:
    case Request::State::Finished:
        break;
    }
}

Result<void> LevelLoader::SetPriority(const LevelLoadTicket& ticket,
                                      LoadPriority priority) noexcept {
    if (static_cast<uint32>(priority) >= LoadPriorityCount) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto found = FindTicket(ticket);
    if (!found) {
        return Result<void>::Failure(found.Error());
    }

    Request* request = found.Value();
    if (request == nullptr || request->state == Request::State::Finished) {
        return Result<void>::Success();
    }

    request->options.priority = priority;
    if (request->state == Request::State::WaitingAsset) {
        return manager_->SetPriority(request->ticket, priority);
    }

    // 아직 제출하지 않은 읽기의 순서를 바꾼다(끝났거나 시작한 읽기에는 효과가 없다).
    const BulkReadPriority readPriority = ReadPriorityOf(priority);
    request->read.SetPriority(readPriority);
    request->navigationRead.SetPriority(readPriority);
    for (UniquePtr<LevelLoaderRow>& row : request->rowReads) {
        row->read.SetPriority(readPriority);
    }

    for (const CellAsset& cell : request->cellAssets) {
        if (!cell.waiting) {
            continue;
        }

        if (auto changed = manager_->SetPriority(cell.ticket, priority); !changed) {
            return changed;
        }
    }

    if (auto changed = request->lightingPart.SetPriority(*manager_, priority); !changed) {
        return changed;
    }

    return request->lightingWaiting ? manager_->SetPriority(request->lightingTicket, priority)
                                    : Result<void>::Success();
}

void LevelLoader::SetPrepareBudget(const LevelPrepareBudget& budget) noexcept {
    budget_ = budget;
}

uint64 LevelLoader::BudgetNow() const noexcept {
    return budget_.clock != nullptr ? budget_.clock(budget_.clockContext)
                                    : platform::MonotonicNanoseconds();
}

Result<void> LevelLoader::SetStreamingDriver(LevelStreamingDriver* driver) noexcept {
    if (driver != nullptr) {
        if (closed_ || world_ == nullptr) {
            return Result<void>::Failure(ErrorCode::ShuttingDown);
        }

        if (driver_ != nullptr && driver_ != driver) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    driver_ = driver;
    return Result<void>::Success();
}

Result<PreparedLevel> LevelLoader::PrepareLevelNow(const SoftObjectRef<LevelAsset>& level,
                                                   const LevelLoadOptions& options) noexcept {
    using Out = Result<PreparedLevel>;
    if (auto checked = CheckRequest(level, options); !checked) {
        return Out::Failure(checked.Error());
    }

    ROCKS_TRACE_CPU_SCOPE("LevelLoad.PrepareNow");
    // 요청은 목록 밖에서 이 호출 안에만 산다(Advance·Cancel·Deinitialize가 보지 않는다 — 걸린 일은
    // 여기서 모두 기다린다).
    auto made = UniquePtr<Request>::TryMake(allocator_, allocator_);
    if (!made) {
        return Out::Failure(made.Error());
    }

    Request& request = *made.Value();
    // 어느 길로 돌아가든 걸린 읽기를 거둔다: 요청은 이 호출과 함께 사라지므로, 읽기를 건 뒤의
    // 실패(Fail은 취소만 요청한다)도 끝나지 않은 읽기 손잡이·표지를 놓으면 안 된다.
    struct RequestSettle {
        LevelLoader& loader;
        Request& request;

        ~RequestSettle() {
            loader.SettleRequest(request);
        }
    } settle{*this, request};
    request.serial = nextSerial_++;
    request.asset = level.asset;
    request.options = options;
    request.synchronous = true;
    request.requestedAt = platform::MonotonicNanoseconds();
    ++stats_.requests;
    auto lease = manager_->LoadBlocking(LevelAssetRequest(level.asset, options.priority),
                                        "LevelLoader.PrepareLevelNow");
    if (!lease) {
        Fail(request, lease.Error());
        return Out::Failure(request.failure);
    }

    request.lease = Move(lease.Value());
    request.state = Request::State::AssetReady;
    OpenBody(request);
    if (request.state == Request::State::WaitingCellAssets) {
        BlockCellAssets(request);
        if (request.cellError != ErrorCode::None) {
            Fail(request, request.cellError);
        } else {
            StartReads(request);
        }
    }

    if (request.state == Request::State::Reading) {
        WaitReads(request);
        FinishReads(request);
    }

    if (request.state != Request::State::Validating) {
        return Out::Failure(request.failure);
    }

    // 동기 요청의 검증은 StartBody 안에서 끝났다(inline).
    const ValidationResult validation = ValidationEnded(request);
    if (validation.error != ErrorCode::None) {
        Fail(request, validation.error);
        return Out::Failure(request.failure);
    }

    request.lightingPart.BlockTextures(*manager_, options.priority, "LevelLoader.PrepareLevelNow");
    uint32 skipped = 0;
    uint32 skippedRows = 0;
    auto prepared = PrepareValidated(request, skipped, skippedRows);
    if (!prepared) {
        Fail(request, prepared.Error());
        return Out::Failure(request.failure);
    }

    ROCKS_TRACE_MARK("LevelLoad {} prepared total {} us", request.serial,
                     MicrosecondsSince(request.requestedAt));
    request.state = Request::State::Finished;
    ++stats_.loaded;
    return prepared;
}

Result<void> LevelLoader::UnloadLevel(LoadedLevel&& level) noexcept {
    if (!level.IsValid() || world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    LoadedLevel taken = Move(level);
    return world_->DestroyLevel(taken.level_);
}

void LevelLoader::Advance() noexcept {
    if (advancing_ || preparing_) {
        return;
    }

    advancing_ = true;
    // 단계 진행 중 callback이 새 요청을 더할 수 있다(색인으로 돈다 — 새 요청도 이번에 진행한다).
    for (usize index = 0; index < requests_.Size(); ++index) {
        Request& request = *requests_[index];
        (void)Step(request);
        // 주 Level은 준비 시간 한도 밖이다.
        if (request.ready && request.options.main) {
            FinishPrepare(request);
        }
    }

    const uint64 prepareStarted = BudgetNow();
    PrepareReadyRequests();
    stats_.lastPrepareNanoseconds = BudgetNow() - prepareStarted;
    RemoveFinished();
    advancing_ = false;
}

void LevelLoader::PrepareReadyRequests() noexcept {
    const uint64 started = budget_.nanoseconds != 0 ? BudgetNow() : 0;
    for (bool first = true;; first = false) {
        // callback이 다른 요청을 취소하거나 끝낼 수 있어 매번 다시 고른다.
        Request* next = nullptr;
        for (UniquePtr<Request>& owned : requests_) {
            if (owned->ready && !owned->cancelled &&
                (next == nullptr || owned->options.priority > next->options.priority)) {
                next = owned.Get();
            }
        }

        if (next == nullptr) {
            return;
        }

        if (!first && budget_.nanoseconds != 0 && BudgetNow() - started >= budget_.nanoseconds) {
            ++stats_.budgetStops;
            return;
        }

        FinishPrepare(*next);
    }
}

void LevelLoader::RemoveFinished() noexcept {
    for (usize index = 0; index < requests_.Size();) {
        const Request& request = *requests_[index];
        if (request.state != Request::State::Finished || !Quiet(request)) {
            ++index;
            continue;
        }

        // 요청의 callback이 다른 티켓을 쥐고 있으면 소멸하면서 Cancel을 부른다. 목록에서 뺀 뒤에
        // 지운다.
        const UniquePtr<Request> removed = Move(requests_[index]);
        (void)requests_.TryRemoveAt(index);
    }

    stats_.live = static_cast<uint32>(requests_.Size());
}

LevelLoaderStats LevelLoader::Stats() const noexcept {
    return stats_;
}

void LevelLoader::Cancel(uint64 serial) noexcept {
    Request* request = Find(serial);
    if (request == nullptr || request->cancelled || request->state == Request::State::Finished) {
        return;
    }

    request->cancelled = true;
    request->ready = false;
    ++stats_.cancelled;
    // 에셋 대기는 요청을 거둔다. 읽기는 취소를 요청한다(callback이 돌아와야 버퍼를 놓는다).
    request->ticket = LoadTicket();
    request->lightingTicket = LoadTicket();
    request->lightingWaiting = false;
    for (CellAsset& cell : request->cellAssets) {
        cell.ticket = LoadTicket();
        cell.waiting = false;
    }

    request->cellAssetsWaiting = 0;
    request->lightingPart.Release();
    if (request->state == Request::State::Reading) {
        if (request->read.IsValid()) {
            request->read.Cancel();
        }

        if (request->navigationRead.IsValid()) {
            request->navigationRead.Cancel();
        }

        CancelRowReads(request->rowReads.View());
    }
}

void LevelLoader::OnAssetReady(uint64 serial, Result<AssetLease> lease) noexcept {
    Request* request = Find(serial);
    if (request == nullptr || request->state != Request::State::WaitingAsset) {
        return;
    }

    request->ticket = LoadTicket();
    if (lease) {
        request->lease = Move(lease.Value());
    } else {
        request->assetError = lease.Error();
    }

    request->state = Request::State::AssetReady;
}

void LevelLoader::OnCellAssetReady(uint64 serial, usize index, Result<AssetLease> lease) noexcept {
    Request* request = Find(serial);
    if (request == nullptr || request->state != Request::State::WaitingCellAssets ||
        !request->cellAssets[index].waiting) {
        return;
    }

    FinishCellAsset(*request, index, Move(lease));
}

void LevelLoader::FinishCellAsset(Request& request, usize index,
                                  Result<AssetLease> lease) noexcept {
    CellAsset& cell = request.cellAssets[index];
    cell.ticket = LoadTicket();
    cell.waiting = false;
    --request.cellAssetsWaiting;
    if (lease) {
        cell.lease = Move(lease.Value());
        return;
    }

    Log::Error(LogLevelLoader,
               "Asset {Asset} used by streaming cell {Cell} of level {Level} could not be loaded "
               "({Error})",
               cell.asset.value, request.options.streamingCell, request.asset.value,
               ErrorCodeName(lease.Error()));
    if (request.cellError == ErrorCode::None) {
        request.cellError = lease.Error();
    }
}

void LevelLoader::StartCellAssets(Request& request) noexcept {
    request.state = Request::State::WaitingCellAssets;
    for (usize index = 0; index < request.cellAssets.Size(); ++index) {
        CellAsset& cell = request.cellAssets[index];
        cell.waiting = true;
        ++request.cellAssetsWaiting;
        AssetRequest asset;
        asset.id = cell.asset;
        asset.priority = request.options.priority;
        auto ticket = manager_->RequestAsset(asset);
        if (!ticket) {
            FinishCellAsset(request, index, Result<AssetLease>::Failure(ticket.Error()));
            return;
        }

        cell.ticket = Move(ticket.Value());
        if (request.synchronous) {
            // BlockCellAssets가 이 요청에 합류한다(callback 없음).
            continue;
        }

        const uint64 serial = request.serial;
        auto ready = AssetReadyCallback::TryCreate(
            allocator_, [link = link_, serial, index](Result<AssetLease> lease,
                                                      const AssetDiagnostic&) noexcept {
                if (link->owner != nullptr) {
                    link->owner->OnCellAssetReady(serial, index, Move(lease));
                }
            });
        if (!ready) {
            FinishCellAsset(request, index, Result<AssetLease>::Failure(ready.Error()));
            return;
        }

        if (auto registered = manager_->OnReady(cell.ticket, TaskLane::Game, Move(ready.Value()));
            !registered) {
            FinishCellAsset(request, index, Result<AssetLease>::Failure(registered.Error()));
            return;
        }
    }
}

void LevelLoader::BlockCellAssets(Request& request) noexcept {
    for (usize index = 0; index < request.cellAssets.Size(); ++index) {
        if (request.cellError != ErrorCode::None) {
            return;
        }

        CellAsset& cell = request.cellAssets[index];
        if (!cell.waiting) {
            continue;
        }

        AssetRequest asset;
        asset.id = cell.asset;
        asset.priority = request.options.priority;
        FinishCellAsset(request, index, manager_->LoadBlocking(asset, "LevelLoader.CellAsset"));
    }
}

void LevelLoader::WaitReads(Request& request) noexcept {
    // 읽기 완료 callback은 worker에서 표지만 세운다.
    if (request.read.IsValid()) {
        request.readMark.WaitDone();
    }

    if (request.navigationRead.IsValid()) {
        request.navigationMark.WaitDone();
    }

    for (UniquePtr<LevelLoaderRow>& row : request.rowReads) {
        if (row->read.IsValid()) {
            row->mark.WaitDone();
        }
    }

    request.lightingPart.WaitRead();
}

void LevelLoader::OnLightingReady(uint64 serial, Result<AssetLease> lease) noexcept {
    Request* request = Find(serial);
    if (request == nullptr || !request->lightingWaiting) {
        return;
    }

    request->lightingWaiting = false;
    request->lightingTicket = LoadTicket();
    if (lease) {
        request->lightingLease = Move(lease.Value());
    } else {
        DropLighting(*request, lease.Error());
    }
}

void LevelLoader::OnLightingTextureReady(uint64 serial, usize index,
                                         Result<AssetLease> lease) noexcept {
    // 끝난 요청과 버린 몫은 기다리는 텍스처가 없다. 받은 lease는 놓인다.
    if (Request* request = Find(serial); request != nullptr) {
        request->lightingPart.FinishTexture(index, Move(lease));
    }
}

void LevelLoader::StartLightingTextures(Request& request) noexcept {
    level_detail::LevelLoaderLighting& lighting = request.lightingPart;
    for (usize index = 0; index < lighting.TextureCount(); ++index) {
        AssetReadyCallback ready;
        // 동기 요청은 callback 없이 BlockTextures가 기다린다.
        if (!request.synchronous) {
            const uint64 serial = request.serial;
            auto made = AssetReadyCallback::TryCreate(
                allocator_, [link = link_, serial, index](Result<AssetLease> lease,
                                                          const AssetDiagnostic&) noexcept {
                    // loader가 사라진 뒤(World 종료)면 받은 lease를 놓기만 한다.
                    if (link->owner != nullptr) {
                        link->owner->OnLightingTextureReady(serial, index, Move(lease));
                    }
                });
            // 만들지 못한 callback은 텍스처를 기다릴 수 없다는 뜻이라 몫을 버린다.
            if (!made) {
                lighting.Drop("loaded", made.Error());
                return;
            }

            ready = Move(made.Value());
        }

        lighting.RequestTexture(*manager_, index, request.options.priority, Move(ready));
    }
}

void LevelLoader::DropLighting(Request& request, ErrorCode error) noexcept {
    Log::Warning(
        LogLevelLoader,
        "Lighting data {Asset} of level {Level} could not be loaded: {Error}; the level is "
        "drawn unbuilt",
        request.lighting.value, request.asset.value, ErrorCodeName(error));
    request.lighting = {};
    request.lightingLease = AssetLease();
}

void LevelLoader::StartLightingRequest(Request& request) noexcept {
    AssetRequest asset;
    asset.id = request.lighting;
    asset.expectedType = GeneratedType<LevelLightingData>::Id();
    asset.priority = request.options.priority;
    if (request.synchronous) {
        auto lease = manager_->LoadBlocking(asset, "LevelLoader.PrepareLevelNow");
        if (lease) {
            request.lightingLease = Move(lease.Value());
        } else {
            DropLighting(request, lease.Error());
        }

        return;
    }

    auto ticket = manager_->RequestAsset(asset);
    if (!ticket) {
        DropLighting(request, ticket.Error());
        return;
    }

    const uint64 serial = request.serial;
    auto ready = AssetReadyCallback::TryCreate(
        allocator_,
        [link = link_, serial](Result<AssetLease> lease, const AssetDiagnostic&) noexcept {
            // loader가 사라진 뒤(World 종료)면 받은 lease를 놓기만 한다.
            if (link->owner != nullptr) {
                link->owner->OnLightingReady(serial, Move(lease));
            }
        });
    if (!ready) {
        DropLighting(request, ready.Error());
        return;
    }

    request.lightingTicket = Move(ticket.Value());
    if (auto registered =
            manager_->OnReady(request.lightingTicket, TaskLane::Game, Move(ready.Value()));
        !registered) {
        request.lightingTicket = LoadTicket();
        DropLighting(request, registered.Error());
        return;
    }

    request.lightingWaiting = true;
}

LevelLoader::Request* LevelLoader::Find(uint64 serial) noexcept {
    for (UniquePtr<Request>& owned : requests_) {
        if (owned->serial == serial) {
            return owned.Get();
        }
    }

    return nullptr;
}

void LevelLoader::SettleRequest(Request& request) noexcept {
    if (request.read.IsValid() && !request.readMark.IsDone()) {
        request.read.Cancel();
        request.readMark.WaitDone();
    }

    if (request.navigationRead.IsValid() && !request.navigationMark.IsDone()) {
        request.navigationRead.Cancel();
        request.navigationMark.WaitDone();
    }

    for (UniquePtr<LevelLoaderRow>& row : request.rowReads) {
        if (row->read.IsValid() && !row->mark.IsDone()) {
            row->read.Cancel();
            row->mark.WaitDone();
        }
    }

    request.lightingPart.CancelRead();
    request.lightingPart.WaitRead();
    if (request.validation.IsValid()) {
        (void)request.validation.Wait();
    }
}

bool LevelLoader::Quiet(const Request& request) noexcept {
    const bool reading = (request.read.IsValid() && !request.readMark.IsDone()) ||
                         (request.navigationRead.IsValid() && !request.navigationMark.IsDone()) ||
                         RowsReading(request.rowReads.View()) || request.lightingPart.IsReading();
    const bool validating = request.validation.IsValid() && !ValidationEnded(request).ended;
    return !reading && !validating;
}

bool LevelLoader::Step(Request& request) noexcept {
    request.ready = false;
    for (;;) {
        const Request::State before = request.state;
        if (request.state == Request::State::Finished) {
            return Quiet(request);
        }

        if (request.cancelled) {
            if (!Quiet(request)) {
                return false;
            }

            request.stage.Reset();
            request.state = Request::State::Finished;
            return true;
        }

        switch (request.state) {
        case Request::State::WaitingAsset:
            return false;
        case Request::State::AssetReady:
            if (request.assetError != ErrorCode::None) {
                Fail(request, request.assetError);
            } else {
                OpenBody(request);
            }

            break;
        case Request::State::WaitingCellAssets:
            if (request.cellError != ErrorCode::None) {
                Fail(request, request.cellError);
            } else if (request.cellAssetsWaiting != 0) {
                return false;
            } else {
                StartReads(request);
            }

            break;
        case Request::State::Reading:
            // 본문(sidecar면)·navigation 데이터·componentData 행·조명 몫 읽기를 함께 기다린다.
            if ((request.read.IsValid() && !request.readMark.IsDone()) ||
                (request.navigationRead.IsValid() && !request.navigationMark.IsDone()) ||
                RowsReading(request.rowReads.View()) || request.lightingPart.IsReading()) {
                return false;
            }

            FinishReads(request);
            break;
        case Request::State::Validating: {
            ValidationResult result = ValidationEnded(request);
            if (!result.ended) {
                return false;
            }

            if (RetryValidation(request)) {
                // 배치를 등록하지 못했거나 다시 걸지 못했으면 실패로 간다.
                if (request.state != Request::State::Validating) {
                    break;
                }

                result = ValidationEnded(request);
                if (!result.ended) {
                    return false;
                }
            }

            if (result.error != ErrorCode::None) {
                Fail(request, result.error);
            } else if (request.lightingWaiting || request.lightingPart.IsWaitingTextures()) {
                // 레벨 조명 자료나 조명 몫의 텍스처를 기다린다(Docs/Design/Ignis 14.6.7·14.17.6절
                // — 편입 전).
                return false;
            } else if (!world_->CanAdoptLevelNow()) {
                // World Tick 안이면 편입은 LevelStreaming 자리에서 한다(3.3절 — 엔진 런타임
                // 15.4절 ERD169).
                if (!request.adoptionDeferred) {
                    request.adoptionDeferred = true;
                    ++stats_.deferredAdoptions;
                }

                return false;
            } else {
                // 준비는 부르는 쪽이 순서와 시간 한도를 정해 한다(FinishPrepare).
                request.ready = true;
                return false;
            }
        }

        break;
        case Request::State::Failed:
            // 결과 callback은 편입할 수 있는 자리에서만 부른다.
            if (!world_->CanAdoptLevelNow()) {
                return false;
            }

            DeliverFailure(request);
            break;
        case Request::State::Finished:
            break;
        }

        if (request.state == before) {
            return false;
        }
    }
}

void LevelLoader::WarnNavigationDropped(const Request& request, const char* step,
                                        ErrorCode error) noexcept {
    if (request.IsCell()) {
        Log::Warning(LogLevelLoader,
                     "Navigation data of streaming cell {Cell} of level {Level} could not be "
                     "{Step} ({Error}); the cell is adopted without navigation data",
                     request.options.streamingCell, request.asset.value,
                     StringView(step, strlen(step)), ErrorCodeName(error));
        return;
    }

    Log::Warning(LogLevelLoader,
                 "Level {Level} navigation data could not be {Step} ({Error}); the level is "
                 "adopted without navigation data",
                 request.asset.value, StringView(step, strlen(step)), ErrorCodeName(error));
}

void LevelLoader::FinishReads(Request& request) noexcept {
    if (ErrorCode rowError = FinishRowReads(request); rowError != ErrorCode::None) {
        Fail(request, rowError);
        return;
    }

    if (request.navigationRead.IsValid()) {
        if (request.navigationMark.error != ErrorCode::None) {
            WarnNavigationDropped(request, "read", request.navigationMark.error);
        } else {
            request.navigationStored = request.navigationBuffer.View();
        }
    }

    if (request.read.IsValid() && request.readMark.error != ErrorCode::None) {
        Fail(request, request.readMark.error);
    } else {
        if (request.read.IsValid()) {
            ROCKS_TRACE_MARK("LevelLoad {} body read {} bytes {} us", request.serial,
                             static_cast<uint64>(request.buffer.Size()),
                             MicrosecondsSince(request.readStartedAt));
            request.stored = request.buffer.View();
        }

        StartBody(request);
    }
}

ErrorCode LevelLoader::CopyMainBody(Request& request, const LevelAsset& level,
                                    ObjectRegistry& registry) const noexcept {
    // 스트리밍 레벨은 주 Level로만 읽는다(Docs/Design/WorldStreaming 2.1절 규칙 1).
    if (level.streaming && !request.options.main) {
        Log::Error(LogLevelLoader,
                   "Level {Level} uses world streaming and can only be loaded as the main level",
                   request.asset.value);
        return ErrorCode::Unsupported;
    }

    // 셀을 읽을 driver가 없는 World다. 셀 Actor가 조용히 빠진 맵을 열지 않는다(4.3.1절).
    if (!level.streamingCells.IsEmpty() && driver_ == nullptr) {
        Log::Error(LogLevelLoader,
                   "Level {Level} was cooked with {Cells} streaming cells, but its World has no "
                   "world streaming subsystem to load them",
                   request.asset.value, level.streamingCells.Size());
        return ErrorCode::Unsupported;
    }

    // 셀을 꺼내기 전에 셀 표의 짝과 번호를 한 번 본다(Docs/Design/WorldStreaming 3.12.3절).
    if (auto checked = CheckStreamingCellTable(level.streamingCells, request.asset); !checked) {
        return checked.Error();
    }

    request.body = level.body;
    request.codec = level.bodyCodec;
    request.rawBytes = level.bodyRawBytes;
    request.navigation = level.navigationData;
    request.navigationCodec = level.navigationCodec;
    request.navigationRawBytes = level.navigationRawBytes;
    // Level 인스턴스 편입은 조명 자료를 요청하지 않는다(그 결과는 주 Level 자료에 있다 —
    // Docs/Design/Ignis 14.6.7절). 스트리밍 레벨은 자료 대신 몫을 싣는다(14.17.6절).
    if (loadLighting_ && request.options.levelInstanceGuid == Guid{}) {
        request.lighting = level.lightingData.asset;
        if (auto opened = request.lightingPart.Open(request.asset, level, NoStreamingCell, nullptr);
            !opened) {
            return opened.Error();
        }
    }

    if (!request.types.TryAppend(level.bodyTypes.View()) ||
        !request.subobjects.TryAppend(level.bodySubobjects.View())) {
        return ErrorCode::OutOfMemory;
    }

    if (auto copied = CopyLoadedRows(level.componentData.View(), request.componentRows); !copied) {
        return copied.Error();
    }

    // 의존 목록(02 2.4절): Soft 값과 Hard 대상의 패키지 AssetId다.
    Array<AssetId>& known = request.softCounter.known;
    for (const SoftObjectRef<>& soft : level.softReferences) {
        if (!known.TryPushBack(soft.asset)) {
            return ErrorCode::OutOfMemory;
        }
    }

    for (usize index = 0; index < level.assetReferences.Size(); ++index) {
        auto id =
            OutermostPackageId(registry, registry.OwnerAccess(), level.assetReferences[index]);
        if (!id) {
            return id.Error();
        }

        if (!known.TryPushBack(id.Value())) {
            return ErrorCode::OutOfMemory;
        }
    }

    return ErrorCode::None;
}

ErrorCode LevelLoader::CopyCellBody(Request& request, const LevelAsset& level) const noexcept {
    const usize index = static_cast<usize>(request.options.streamingCell);
    if (index >= level.streamingCells.Size()) {
        Log::Error(LogLevelLoader,
                   "Level {Level} has no streaming cell {Cell} (it has {Cells} cells)",
                   request.asset.value, index, level.streamingCells.Size());
        return ErrorCode::InvalidArgument;
    }

    StreamingCellRecord cell(allocator_);
    if (auto read = ReadStreamingCell(level.streamingCells, index, cell); !read) {
        Log::Error(LogLevelLoader,
                   "Level {Level} streaming cell {Cell} could not be read ({Error})",
                   request.asset.value, index, ErrorCodeName(read.Error()));
        return read.Error();
    }

    // 셀의 구운 결과와 고운 벽돌은 셀 몫에, 광원과 거친 볼륨은 주 몫에 있다
    // (Docs/Design/WorldStreaming 3.6절 규칙 5).
    if (loadLighting_) {
        if (auto opened = request.lightingPart.Open(request.asset, level,
                                                    request.options.streamingCell, &cell);
            !opened) {
            return opened.Error();
        }
    }

    request.body = cell.body;
    request.codec = cell.bodyCodec;
    request.rawBytes = cell.bodyRawBytes;
    request.navigation = cell.navigationData;
    request.navigationCodec = cell.navigationCodec;
    request.navigationRawBytes = cell.navigationRawBytes;
    request.baseNavigation = cell.baseNavigation;
    // 전용 서버에는 HLOD 셀이 없다(Docs/Design/Hlod 7.5절).
    request.hasNetKey = !cell.hlod;
    if (!request.types.TryAppend(cell.bodyTypes.View()) ||
        !request.subobjects.TryAppend(cell.bodySubobjects.View()) ||
        !request.cellAssets.TryReserve(cell.assets.Size())) {
        return ErrorCode::OutOfMemory;
    }

    if (auto copied = CopyLoadedRows(cell.componentData.View(), request.componentRows); !copied) {
        return copied.Error();
    }

    Array<AssetId>& known = request.softCounter.known;
    for (const SoftObjectRef<>& soft : cell.softReferences) {
        if (!known.TryPushBack(soft.asset)) {
            return ErrorCode::OutOfMemory;
        }
    }

    for (const SoftObjectRef<>& hard : cell.assets) {
        CellAsset asset;
        asset.asset = hard.asset;
        if (!known.TryPushBack(hard.asset) || !request.cellAssets.TryPushBack(Move(asset))) {
            return ErrorCode::OutOfMemory;
        }
    }

    return ErrorCode::None;
}

void LevelLoader::OpenBody(Request& request) noexcept {
    // 에셋 상주 대기(Hard 의존 포함)가 끝났다.
    ROCKS_TRACE_MARK("LevelLoad {} asset resident {} us", request.serial,
                     MicrosecondsSince(request.requestedAt));
    // LevelAsset 필드를 읽는다(에셋 Registry — 소유 스레드).
    ErrorCode error = ErrorCode::None;
    auto opened = manager_->With(request.lease, [&](ObjectHandle object) noexcept {
        ObjectRegistry& registry = manager_->Registry();
        auto asset = registry.Resolve<LevelAsset>(registry.OwnerAccess(), object);
        if (!asset) {
            error = asset.Error();
            return;
        }

        auto value = asset.Value().Get();
        if (!value) {
            error = value.Error();
            return;
        }

        const LevelAsset& level = *value.Value();
        error = request.IsCell() ? CopyCellBody(request, level)
                                 : CopyMainBody(request, level, registry);
        if (error != ErrorCode::None) {
            return;
        }

        // 자기를 가리키는 값은 의존을 남기지 않는다(2.4절 자기 에셋).
        Array<AssetId>& known = request.softCounter.known;
        if (!known.TryPushBack(request.asset)) {
            error = ErrorCode::OutOfMemory;
            return;
        }

        algo::Sort(known.View(), &OutsideSoftCounter::AssetLess);

        auto outermost = registry.GetOutermost(registry.OwnerAccess(), object);
        if (!outermost) {
            error = outermost.Error();
            return;
        }

        request.package = outermost.Value();
    });
    if (!opened) {
        Fail(request, opened.Error());
        return;
    }

    if (error != ErrorCode::None) {
        Fail(request, error);
        return;
    }

    // 쿠킹 componentData 표 검사(07-ComponentData.ko.md 7.6절 — 키 순·중복·상한, 위반은 Error 로그
    // 뒤 CorruptData).
    if (auto checked = CheckLevelComponentDataTable(request.componentRows.View(), request.asset);
        !checked) {
        Fail(request, checked.Error());
        return;
    }

    // 텍스처는 편입 전에만 기다리므로 먼저 요청한다.
    StartLightingTextures(request);
    if (!request.cellAssets.IsEmpty()) {
        StartCellAssets(request);
        return;
    }

    StartReads(request);
}

void LevelLoader::StartReads(Request& request) noexcept {
    request.readStartedAt = platform::MonotonicNanoseconds();
    const ObjectHandle package = request.package;
    // 레벨 조명 자료를 함께 요청한다(Docs/Design/Ignis 14.6.7절 — 편입 전에 기다린다).
    if (!request.lighting.IsNull()) {
        StartLightingRequest(request);
    }

    StartNavigationRead(request, package);
    request.lightingPart.StartRead(*manager_, request.lease, package, request.options.priority);
    if (ErrorCode rowError = StartRowReads(request, package); rowError != ErrorCode::None) {
        Fail(request, rowError);
        return;
    }

    // sidecar 본문: 한 번 읽는다(worker callback은 표지만 세운다).
    auto streamed = manager_->OpenStreamedBulk(request.lease, request.body);
    if (streamed) {
        request.streamed = Move(streamed.Value());
        if (auto sized = request.buffer.TryResize(static_cast<usize>(request.streamed.Bytes()));
            !sized) {
            Fail(request, sized.Error());
            return;
        }

        auto read = request.streamed.Read(
            0, Span<uint8>(request.buffer.Data(), request.buffer.Size()),
            ReadPriorityOf(request.options.priority), &CompleteReadMark, &request.readMark);
        if (!read) {
            Fail(request, read.Error());
            return;
        }

        request.read = Move(read.Value());
        request.state = Request::State::Reading;
        return;
    }

    if (streamed.Error() != ErrorCode::Unsupported) {
        Fail(request, streamed.Error());
        return;
    }

    // 패키지 안 본문(sidecar 없는 프로필 — 3.4절): Package bulk span(lease가 상주를 쥐는 동안
    // 바뀌지 않는다 — worker 검증까지 빌린다). OpenStreamedBulk의 Unsupported는 범위 IO 없음일 수도
    // 있다 — 그때 sidecar 본문은 BulkBytes가 Unsupported로 실패한다(원인을 로그로 남긴다).
    ErrorCode error = ErrorCode::None;
    auto opened = manager_->With(request.lease, [&](ObjectHandle) noexcept {
        ObjectRegistry& registry = manager_->Registry();
        auto owner = registry.Resolve<Package>(registry.OwnerAccess(), package);
        if (!owner) {
            error = owner.Error();
            return;
        }

        auto value = owner.Value().Get();
        if (!value) {
            error = value.Error();
            return;
        }

        auto bytes = value.Value()->BulkBytes(request.body);
        if (!bytes) {
            if (bytes.Error() == ErrorCode::Unsupported) {
                Log::Error(LogLevelLoader,
                           "Level {Level} body is a streamed bulk but the asset manager has no "
                           "range IO to read it",
                           request.asset.value);
            }

            error = bytes.Error();
            return;
        }

        request.stored = bytes.Value();
    });
    if (!opened || error != ErrorCode::None) {
        Fail(request, opened ? error : opened.Error());
        return;
    }

    if (request.navigationRead.IsValid() || RowsReading(request.rowReads.View()) ||
        request.lightingPart.IsReading()) {
        request.state = Request::State::Reading;
        return;
    }

    StartBody(request);
}

ErrorCode LevelLoader::StartRowReads(Request& request, ObjectHandle package) noexcept {
    if (auto reserved = request.rowReads.TryReserve(request.componentRows.Size()); !reserved) {
        return reserved.Error();
    }

    for (usize index = 0; index < request.componentRows.Size(); ++index) {
        const LevelComponentData& row = request.componentRows[index];
        auto made = UniquePtr<LevelLoaderRow>::TryMake(allocator_, allocator_);
        if (!made) {
            return made.Error();
        }

        (void)request.rowReads.TryPushBack(Move(made.Value()));
        LevelLoaderRow& read = *request.rowReads[index];
        if (row.data.IsEmpty()) {
            continue;
        }

        auto streamed = manager_->OpenStreamedBulk(request.lease, row.data);
        if (streamed) {
            read.streamed = Move(streamed.Value());
            if (auto sized = read.buffer.TryResize(static_cast<usize>(read.streamed.Bytes()));
                !sized) {
                return sized.Error();
            }

            auto started = read.streamed.Read(
                0, Span<uint8>(read.buffer.Data(), read.buffer.Size()),
                ReadPriorityOf(request.options.priority), &CompleteReadMark, &read.mark);
            if (!started) {
                Log::Error(LogLevelLoader,
                           "Level {Level} cooked component data (row {Row}) could not start "
                           "reading ({Error})",
                           request.asset.value, index, ErrorCodeName(started.Error()));
                return started.Error();
            }

            read.read = Move(started.Value());
            continue;
        }

        if (streamed.Error() != ErrorCode::Unsupported) {
            Log::Error(LogLevelLoader,
                       "Level {Level} cooked component data (row {Row}) could not be opened "
                       "({Error})",
                       request.asset.value, index, ErrorCodeName(streamed.Error()));
            return streamed.Error();
        }

        // 패키지 안 행(서버 프로필 — 본문과 같다: lease가 쥐는 동안 span이 바뀌지 않는다).
        ErrorCode error = ErrorCode::None;
        auto opened = manager_->With(request.lease, [&](ObjectHandle) noexcept {
            ObjectRegistry& registry = manager_->Registry();
            auto owner = registry.Resolve<Package>(registry.OwnerAccess(), package);
            if (!owner) {
                error = owner.Error();
                return;
            }

            auto value = owner.Value().Get();
            if (!value) {
                error = value.Error();
                return;
            }

            auto bytes = value.Value()->BulkBytes(row.data);
            if (!bytes) {
                error = bytes.Error();
                return;
            }

            read.stored = bytes.Value();
        });
        if (!opened || error != ErrorCode::None) {
            const ErrorCode failed = opened ? error : opened.Error();
            if (failed == ErrorCode::Unsupported) {
                Log::Error(LogLevelLoader,
                           "Level {Level} cooked component data (row {Row}) is a streamed bulk but "
                           "the asset manager has no range IO to read it",
                           request.asset.value, index);
            } else {
                Log::Error(LogLevelLoader,
                           "Level {Level} cooked component data (row {Row}) could not be read "
                           "({Error})",
                           request.asset.value, index, ErrorCodeName(failed));
            }

            return failed;
        }
    }

    return ErrorCode::None;
}

ErrorCode LevelLoader::FinishRowReads(Request& request) noexcept {
    for (usize index = 0; index < request.rowReads.Size(); ++index) {
        LevelLoaderRow& read = *request.rowReads[index];
        if (!read.read.IsValid()) {
            continue;
        }

        if (read.mark.error != ErrorCode::None) {
            const LevelComponentData& row = request.componentRows[index];
            Log::Error(LogLevelLoader,
                       "Level {Level} cooked component data at entity {High}:{Low} path '{Path}' "
                       "(row {Row}) could not be read ({Error})",
                       request.asset.value, row.entity.high, row.entity.low, row.subPath.View(),
                       index, ErrorCodeName(read.mark.error));
            return read.mark.error;
        }

        read.stored = read.buffer.View();
    }

    return ErrorCode::None;
}

void LevelLoader::StartNavigationRead(Request& request, ObjectHandle package) noexcept {
    if (request.navigation.IsEmpty()) {
        return;
    }

    // 실패는 Warning을 내고 데이터 없이 간다(navmesh 때문에 레벨 편입을 막지 않는다).
    auto drop = [&](ErrorCode error) noexcept {
        WarnNavigationDropped(request, "read", error);
        request.navigation = BulkDataRef{};
        request.navigationBuffer.Clear();
    };
    auto streamed = manager_->OpenStreamedBulk(request.lease, request.navigation);
    if (streamed) {
        request.navigationStreamed = Move(streamed.Value());
        if (auto sized = request.navigationBuffer.TryResize(
                static_cast<usize>(request.navigationStreamed.Bytes()));
            !sized) {
            drop(sized.Error());
            return;
        }

        auto read = request.navigationStreamed.Read(
            0, Span<uint8>(request.navigationBuffer.Data(), request.navigationBuffer.Size()),
            ReadPriorityOf(request.options.priority), &CompleteReadMark, &request.navigationMark);
        if (!read) {
            drop(read.Error());
            return;
        }

        request.navigationRead = Move(read.Value());
        return;
    }

    if (streamed.Error() != ErrorCode::Unsupported) {
        drop(streamed.Error());
        return;
    }

    // 패키지 안 bulk(본문과 같다 — lease가 쥐는 동안 span이 바뀌지 않는다).
    ErrorCode error = ErrorCode::None;
    auto opened = manager_->With(request.lease, [&](ObjectHandle) noexcept {
        ObjectRegistry& registry = manager_->Registry();
        auto owner = registry.Resolve<Package>(registry.OwnerAccess(), package);
        if (!owner) {
            error = owner.Error();
            return;
        }

        auto value = owner.Value().Get();
        if (!value) {
            error = value.Error();
            return;
        }

        auto bytes = value.Value()->BulkBytes(request.navigation);
        if (!bytes) {
            error = bytes.Error();
            return;
        }

        request.navigationStored = bytes.Value();
    });
    if (!opened || error != ErrorCode::None) {
        drop(opened ? error : opened.Error());
    }
}

void LevelLoader::StartBody(Request& request) noexcept {
    ROCKS_TRACE_CPU_SCOPE("LevelLoad.Begin");
    auto bytes = DecodeWorldBodyBytes(request.codec, request.rawBytes, MaxLevelBodyBytes,
                                      request.stored, request.decoded);
    if (!bytes) {
        Log::Error(LogLevelLoader, "Level {Level} body could not be decoded ({Error})",
                   request.asset.value, ErrorCodeName(bytes.Error()));
        Fail(request, bytes.Error());
        return;
    }

    // navigation 데이터를 푼다(본문과 같은 codec 규칙 — 실패는 Warning 뒤 데이터 없음).
    if (!request.navigationStored.IsEmpty()) {
        auto navigation = DecodeWorldBodyBytes(request.navigationCodec, request.navigationRawBytes,
                                               MaxLevelBodyBytes, request.navigationStored,
                                               request.navigationDecoded);
        if (navigation) {
            request.navigationBytes = navigation.Value();
        } else {
            WarnNavigationDropped(request, "decoded", navigation.Error());
        }
    }

    request.lightingPart.BeginDecode();
    request.graph = bytes.Value();
    StartValidation(request, request.synchronous);
}

void LevelLoader::StartValidation(Request& request, bool inlined) noexcept {
    // 다시 걸면 앞 검증의 Stage를 버리고 처음부터 센다.
    const bool first = request.validations++ == 0;
    request.validation.Reset();
    request.stage.Reset();
    request.needsLayouts = false;
    request.softCounter.outside = 0;
    WorldBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Cooked;
    // 모르는 타입의 Actor는 경고와 함께 빼고 편입한다(2.5절 LP9 — UE와 같다).
    options.skipUnknownTypes = true;
    options.unknownStructType = UnknownStructTypePolicy::ReportAndClear;
    options.hooks = &request.softCounter;
    auto stage = BeginLevelBody(
        allocator_, world_->Objects(), world_->Objects().Types(), world_->Access(), request.graph,
        WorldBodyTables{request.types.View(), request.subobjects.View()}, options);
    if (!stage) {
        Fail(request, stage.Error());
        return;
    }

    request.stage = Move(stage.Value());
    request.state = Request::State::Validating;
    // 검증은 World의 worker scheduler에서 한다(없거나 동기 요청이면 여기서 — 호스트 구성·
    // PrepareLevelNow).
    if (WorkerScheduler* scheduler = inlined ? nullptr : world_->GcScheduler()) {
        Request* target = &request;
        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            allocator_, [this, target, first](WorkerTaskContext& context) noexcept {
                // 결과는 task 끝 상태다(실패면 Failed와 그 오류).
                ROCKS_TRACE_CPU_SCOPE("LevelLoad.Validate");
                if (first) {
                    target->lightingPart.Decode();
                }

                if (auto valid = ValidateWorldBody(*target->stage); !valid) {
                    context.Fail(NoteMissingLayouts(*target, valid.Error()));
                } else if (ErrorCode decoded =
                               DecodeLoadedRows(target->asset, target->componentRows.View(),
                                                target->rowReads.View());
                           decoded != ErrorCode::None) {
                    context.Fail(decoded);
                }
            });
        if (!body) {
            Fail(request, body.Error());
            return;
        }

        auto submitted = scheduler->Submit(Move(body.Value()));
        if (submitted) {
            request.validation = Move(submitted.Value());
            return;
        }

        Fail(request, submitted.Error());
        return;
    }

    ROCKS_TRACE_CPU_SCOPE("LevelLoad.Validate");
    if (first) {
        request.lightingPart.Decode();
    }

    auto valid = ValidateWorldBody(*request.stage);
    request.validated = true;
    request.validateError = !valid ? valid.Error()
                                   : DecodeLoadedRows(request.asset, request.componentRows.View(),
                                                      request.rowReads.View());
}

ErrorCode LevelLoader::NoteMissingLayouts(Request& request, ErrorCode error) const noexcept {
    if (error != ErrorCode::WrongThread) {
        return error;
    }

    if (request.validations == 1) {
        auto read = CollectGraphPropertyBags(allocator_, request.graph, MakeLevelGraphLimits(),
                                             request.missingLayouts);
        if (!read) {
            return read.Error();
        }
    }

    request.needsLayouts = true;
    return error;
}

bool LevelLoader::RetryValidation(Request& request) noexcept {
    // 첫 검증 뒤에는 배치를 등록해 worker에 다시 맡기고, 그래도 모자라면 여기서 검증한다. 여기서는
    // 등록할 수 없는 배치도 제 오류(또는 모르는 형식 규칙)로 판정한다.
    constexpr uint8 WorkerValidations = 2;
    if (!request.needsLayouts || request.validations > WorkerValidations) {
        return false;
    }

    if (request.validations == WorkerValidations) {
        StartValidation(request, true);
        return true;
    }

    for (const Array<PropertyBagPropertyDesc>& descs : request.missingLayouts) {
        auto lease = world_->Objects().Types().PropertyBags().Acquire(descs.View());
        if (lease) {
            if (auto kept = request.layoutLeases.TryPushBack(Move(lease.Value())); !kept) {
                Fail(request, kept.Error());
                return true;
            }
        } else if (lease.Error() == ErrorCode::OutOfMemory) {
            Fail(request, lease.Error());
            return true;
        }
    }

    request.missingLayouts.Clear();
    StartValidation(request, false);
    return true;
}

LevelLoader::ValidationResult LevelLoader::ValidationEnded(const Request& request) noexcept {
    if (!request.validation.IsValid()) {
        return ValidationResult{request.validated, request.validateError};
    }

    // terminal 관측은 body·capture 정리 뒤다(WorkerTaskHandle). body 없이 끝나면(scheduler 취소)
    // Cancelled다.
    auto status = request.validation.Status();
    if (!status) {
        return ValidationResult{true, status.Error()};
    }

    switch (status.Value().state) {
    case WorkerTaskState::Succeeded:
        return ValidationResult{true, ErrorCode::None};
    case WorkerTaskState::Failed:
        return ValidationResult{true, status.Value().error != ErrorCode::None
                                          ? status.Value().error
                                          : ErrorCode::DependencyFailed};
    case WorkerTaskState::Cancelled:
        return ValidationResult{true, ErrorCode::Cancelled};
    default:
        return ValidationResult{false, ErrorCode::None};
    }
}

Result<PreparedLevel> LevelLoader::PrepareValidated(Request& request, uint32& skippedObjects,
                                                    uint32& skippedRows) noexcept {
    using Out = Result<PreparedLevel>;
    const bool nested = preparing_;
    preparing_ = true;
    auto restore = MakeScopeExit([&]() noexcept { preparing_ = nested; });
    skippedObjects = request.stage->SkippedNodes();
    skippedRows = 0;
    auto keepAlive = UniquePtr<LevelLeaseKeepAlive>::TryMake(allocator_, allocator_);
    if (!keepAlive) {
        request.stage.Reset();
        return Out::Failure(keepAlive.Error());
    }

    if (auto reserved = keepAlive.Value()->cellLeases.TryReserve(request.cellAssets.Size());
        !reserved) {
        request.stage.Reset();
        return Out::Failure(reserved.Error());
    }

    for (CellAsset& cell : request.cellAssets) {
        (void)keepAlive.Value()->cellLeases.TryPushBack(Move(cell.lease));
    }

    LevelAdoptOptions adopt;
    adopt.lightingPayload = request.lightingPart.Take(*manager_, request.lease,
                                                      keepAlive.Value()->lightingTextureLeases);
    keepAlive.Value()->lease = Move(request.lease);
    keepAlive.Value()->lightingLease = Move(request.lightingLease);
    adopt.levelInstanceGuid = request.options.levelInstanceGuid;
    adopt.levelAsset = request.asset;
    adopt.keepAlive = UniquePtr<LevelKeepAlive>(Move(keepAlive.Value()));
    // 패키지 안 byte는 keepAlive의 lease가 쥐고, 읽거나 푼 byte는 편입이 가져간다.
    if (!request.navigationBytes.IsEmpty()) {
        if (request.navigationCodec != WorldBodyCodec::None) {
            adopt.navigationData = LevelNavigationData::Own(Move(request.navigationDecoded));
        } else if (request.navigationRead.IsValid()) {
            adopt.navigationData = LevelNavigationData::Own(Move(request.navigationBuffer));
        } else {
            adopt.navigationData = LevelNavigationData::Borrow(request.navigationBytes);
        }
    }

    adopt.lightingData = request.lighting;
    adopt.main = request.options.main;
    adopt.levelTransform = request.options.levelTransform;
    adopt.streamingCell = request.options.streamingCell;
    adopt.baseNavigation = request.baseNavigation;
    adopt.hasNetKey = request.hasNetKey;
    // 준비가 실패하면 keepAlive(lease)는 adopt에 남아 여기서 놓인다.
    LevelBodyAdoptChecks checks;
    checks.cookedLoad = true;
    checks.cell = request.IsCell();
    checks.level = request.asset;
    // 쿠킹 componentData 행은 편입 전(등록 전)에 노드 hook에 넘긴다(07-ComponentData.ko.md 7.6절).
    Array<Span<const uint8>> rowBytes(allocator_);
    if (auto reserved = rowBytes.TryReserve(request.rowReads.Size()); !reserved) {
        request.stage.Reset();
        return Out::Failure(reserved.Error());
    }

    for (const UniquePtr<LevelLoaderRow>& row : request.rowReads) {
        (void)rowBytes.TryPushBack(row->bytes);
    }

    LoadedRowsApply apply(allocator_, *world_);
    apply.asset = request.asset;
    apply.rows = request.componentRows.View();
    apply.bytes = rowBytes.View();
    apply.skippedNodes = skippedObjects;
    LevelBodyLoaded beforeAdopt;
    if (!request.componentRows.IsEmpty()) {
        beforeAdopt.function = &ApplyLoadedRows;
        beforeAdopt.user = &apply;
    }

    auto prepared =
        PrepareLevelBody(allocator_, *world_, *request.stage, Move(adopt), checks, beforeAdopt);
    skippedRows = apply.skippedRows;
    request.stage.Reset();
    request.rowReads.Clear();
    request.componentRows.Clear();
    request.buffer.Clear();
    request.decoded.Clear();
    request.stored = {};
    request.graph = {};
    request.layoutLeases.Clear();
    request.navigationBuffer.Clear();
    request.navigationDecoded.Clear();
    request.navigationStored = {};
    request.navigationBytes = {};
    if (!prepared) {
        return prepared;
    }

    stats_.skippedComponentData += skippedRows;
    stats_.skippedObjects += skippedObjects;
    stats_.outsideSoftReferences += request.softCounter.outside;
    if (request.softCounter.outside != 0) {
        Log::Warning(LogLevelLoader,
                     "Level {Level} body has {Count} soft references outside its dependency lists; "
                     "they load on demand after the level is adopted",
                     request.asset.value, request.softCounter.outside);
    }

    return prepared;
}

void LevelLoader::FinishPrepare(Request& request) noexcept {
    request.ready = false;
    uint32 skipped = 0;
    uint32 skippedRows = 0;
    auto prepared = [&]() noexcept {
        ROCKS_TRACE_CPU_SCOPE("LevelLoad.Prepare");
        return PrepareValidated(request, skipped, skippedRows);
    }();
    if (request.cancelled) {
        // 준비 중에 부른 hook이 티켓을 놓았다. 준비한 레벨은 여기서 버린다.
        request.state = Request::State::Finished;
        return;
    }

    if (!prepared) {
        Fail(request, prepared.Error());
        return;
    }

    if (!request.prepared) {
        AdoptPrepared(request, Move(prepared.Value()), skipped, skippedRows);
        return;
    }

    ROCKS_TRACE_MARK("LevelLoad {} prepared total {} us", request.serial,
                     MicrosecondsSince(request.requestedAt));
    request.state = Request::State::Finished;
    ++stats_.loaded;
    PreparedLevelCallback callback = Move(request.prepared);
    callback(Move(prepared));
}

void LevelLoader::AdoptPrepared(Request& request, PreparedLevel&& prepared, uint32 skippedObjects,
                                uint32 skippedRows) noexcept {
    ROCKS_TRACE_CPU_SCOPE("LevelLoad.Adopt");
    auto adopted = AdoptPreparedLevel(*world_, Move(prepared));
    if (!adopted) {
        Fail(request, adopted.Error());
        return;
    }

    if (request.cancelled) {
        // 편입 중에 부른 hook이 티켓을 놓았다. 받을 쪽이 없는 레벨을 World에 남기지 않는다.
        request.state = Request::State::Finished;
        if (auto destroyed = world_->DestroyLevel(adopted.Value().level); !destroyed) {
            Log::Error(LogLevelLoader,
                       "Level {Level} was cancelled while it was adopted and could not be removed "
                       "({Error})",
                       request.asset.value, ErrorCodeName(destroyed.Error()));
        }

        return;
    }

    LoadedLevel loaded;
    loaded.level_ = adopted.Value().level;
    loaded.asset_ = request.asset;
    loaded.actors_ = adopted.Value().actors;
    loaded.failedActors_ = adopted.Value().failedActors;
    loaded.failedPlacements_ = adopted.Value().failedPlacements;
    loaded.orphanedReferences_ = adopted.Value().orphanedReferences;
    loaded.skippedObjects_ = skippedObjects;
    loaded.skippedComponentData_ = skippedRows;
    stats_.failedPlacements += adopted.Value().failedPlacements;
    stats_.orphanedReferences += adopted.Value().orphanedReferences;
    ROCKS_TRACE_MARK("LevelLoad {} adopted {} actors total {} us", request.serial,
                     static_cast<uint64>(loaded.actors_), MicrosecondsSince(request.requestedAt));
    request.state = Request::State::Finished;
    ++stats_.loaded;
    LevelLoadCallback callback = Move(request.callback);
    callback(Result<LoadedLevel>::Success(Move(loaded)));
}

void LevelLoader::Fail(Request& request, ErrorCode error) noexcept {
    // 걸린 읽기는 더 필요 없다(취소해도 완료 callback은 온다 — Quiet가 그 뒤 거둔다).
    if (request.read.IsValid() && !request.readMark.IsDone()) {
        request.read.Cancel();
    }

    if (request.navigationRead.IsValid() && !request.navigationMark.IsDone()) {
        request.navigationRead.Cancel();
    }

    CancelRowReads(request.rowReads.View());
    request.lightingPart.Release();
    request.failure = error;
    request.stage.Reset();
    request.lease = AssetLease();
    request.ticket = LoadTicket();
    request.lightingLease = AssetLease();
    request.lightingTicket = LoadTicket();
    request.lightingWaiting = false;
    request.cellAssets.Clear();
    request.cellAssetsWaiting = 0;
    request.ready = false;
    if (request.cancelled) {
        request.state = Request::State::Finished;
        return;
    }

    // 실패는 callback으로만 가면 원인을 찾기 어렵다(graph 로드는 로그 없이 오류만 낸다 — 예: 이름
    // 풀 없는 World에서 Name 값을 담은 본문 Unsupported). 종료 중 실패는 알리지 않는다.
    if (error != ErrorCode::ShuttingDown) {
        if (request.IsCell()) {
            Log::Error(LogLevelLoader,
                       "Streaming cell {Cell} of level {Level} could not be loaded ({Error})",
                       request.options.streamingCell, request.asset.value, ErrorCodeName(error));
        } else {
            Log::Error(LogLevelLoader, "Level {Level} could not be loaded ({Error})",
                       request.asset.value, ErrorCodeName(error));
        }
    }

    // World Tick 안이면 결과를 LevelStreaming 자리로 미룬다(성공과 같은 자리 — callback 안에서
    // 편입·FinishRequest를 할 수 있다). World가 끝나는 중이면 그 자리가 다시 오지 않는다.
    if (!closed_ && !request.synchronous && !world_->CanAdoptLevelNow()) {
        request.state = Request::State::Failed;
        ++stats_.deferredFailures;
        return;
    }

    DeliverFailure(request);
}

void LevelLoader::DeliverFailure(Request& request) noexcept {
    request.state = Request::State::Finished;
    ++stats_.failed;
    if (request.synchronous) {
        return;
    }

    if (request.prepared) {
        PreparedLevelCallback callback = Move(request.prepared);
        callback(Result<PreparedLevel>::Failure(request.failure));
        return;
    }

    LevelLoadCallback callback = Move(request.callback);
    callback(Result<LoadedLevel>::Failure(request.failure));
}

} // namespace rocks
