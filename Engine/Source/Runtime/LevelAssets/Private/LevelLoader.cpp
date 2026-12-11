#include <AssetRuntime/OutermostPackage.h>
#include <AssetRuntime/Package.generated.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelAsset.generated.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssets/LevelLoader.h>
#include <Platform/Atomics.h>
#include <Platform/Clock.h>
#include <Platform/Sync.h>
#include <World/LevelKeepAlive.h>
#include <Task/WorkerScheduler.h>
#include <TraceCapture/TraceCpuScope.h>
#include <TraceCapture/TraceMark.h>

// 쿠킹 레벨 런타임 로더다(Docs/Design/LevelPackage 3.3절 LP5b).
namespace rocks {

namespace {

constexpr LogCategory LogLevelLoader{"LevelAssets"};

// 본문 읽기 callback(worker)의 완료 표지다. callback은 결과를 쓰고 event를 알린 뒤 마지막으로
// done을 Release로 세운다 — done을 Acquire로 본 쪽은 callback이 표지를 더 건드리지 않음을 안다
// (그 뒤 표지를 지워도 된다). Game 진행은 done만 보고, 종료는 event로 잠들었다가 done까지 기다린다
// (Signal이 잠금을 푼 뒤 깨우기를 마치는 짧은 창).
struct ReadMark {
    uint32 done = 0;
    ErrorCode error = ErrorCode::None;
    platform::ManualResetEvent event;

    void Complete(ErrorCode result) noexcept {
        error = result;
        event.Signal();
        platform::AtomicStore<platform::MemoryOrder::Release>(&done, uint32{1});
    }

    bool IsDone() const noexcept {
        return platform::AtomicLoad<platform::MemoryOrder::Acquire>(&done) != 0;
    }

    // 종료 경로의 기다림이다(callback이 반드시 온다 — 취소해도 정확히 한 번).
    void WaitDone() noexcept {
        (void)event.Wait();
        while (!IsDone()) {
        }
    }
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
    AssetLease lease;
};

void OnBodyRead(void* context, const BulkReadResult& result) noexcept {
    static_cast<ReadMark*>(context)->Complete(result.error);
}

} // namespace

struct LevelLoader::Request {
    explicit Request(Allocator& allocator) noexcept
        : types(allocator), subobjects(allocator), softCounter(allocator), buffer(allocator),
          decoded(allocator) {
    }

    enum class State : uint8 {
        // 에셋 준비 callback을 기다린다.
        WaitingAsset,
        // 에셋 callback이 왔다(lease 또는 assetError).
        AssetReady,
        // sidecar 본문 읽기가 걸려 있다(readMark).
        Reading,
        // 검증이 걸려 있다(worker task의 끝 상태 — inline 검증은 validated로 바로 끝난다).
        Validating,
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
    LevelLoadCallback callback;
    LoadTicket ticket;
    AssetLease lease;
    ErrorCode assetError = ErrorCode::None;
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
    UniquePtr<WorldBodyStage> stage;
    WorkerTaskHandle validation;
    // inline 검증 결과다(worker 검증은 task 끝 상태가 결과다).
    bool validated = false;
    ErrorCode validateError = ErrorCode::None;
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

    return Result<void>::Success();
}

void LevelLoader::Deinitialize(World& world) noexcept {
    (void)world;
    closed_ = true;
    if (link_) {
        link_->owner = nullptr;
    }

    // 걸린 비동기 일을 끝낸다(읽기는 취소 뒤 callback 완료, 검증은 worker 완료).
    for (UniquePtr<Request>& owned : requests_) {
        Request& request = *owned;
        if (request.read.IsValid() && !request.readMark.IsDone()) {
            request.read.Cancel();
            request.readMark.WaitDone();
        }

        if (request.validation.IsValid()) {
            (void)request.validation.Wait();
        }
    }

    // 결과를 내지 않은 요청은 ShuttingDown이다(callback 안의 새 요청은 closed_로 거절된다).
    for (usize index = 0; index < requests_.Size(); ++index) {
        Request& request = *requests_[index];
        if (request.state != Request::State::Finished && !request.cancelled) {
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
    if (level.asset.IsNull() || level.objectPath.ByteCount() != 0 || !callback) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (closed_ || !link_ || world_ == nullptr) {
        return Out::Failure(ErrorCode::ShuttingDown);
    }

    if (manager_ == nullptr) {
        return Out::Failure(ErrorCode::Unsupported);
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
    AssetRequest asset;
    asset.id = level.asset;
    asset.expectedType = GeneratedType<LevelAsset>::Id();
    asset.priority = options.priority;
    auto ticket = manager_->RequestAsset(asset);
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

    // callback은 요청이 목록에 들어간 뒤 옮긴다(실패하면 호출자에게 남는다 — 위 실패 경로).
    requests_[requests_.Size() - 1]->callback = Move(callback);
    ++stats_.requests;
    ++stats_.live;
    return Out::Success(LevelLoadTicket(link_, serial));
}

Result<void> LevelLoader::UnloadLevel(LoadedLevel&& level) noexcept {
    if (!level.IsValid() || world_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    LoadedLevel taken = Move(level);
    return world_->DestroyLevel(taken.level_);
}

void LevelLoader::Advance() noexcept {
    if (advancing_) {
        return;
    }

    advancing_ = true;
    // 단계 진행 중 callback이 새 요청을 더할 수 있다(색인으로 돈다 — 새 요청도 이번에 진행한다).
    for (usize index = 0; index < requests_.Size(); ++index) {
        (void)Step(*requests_[index]);
    }

    // 끝나고 걸린 일이 없는 요청을 지운다(순서를 지킨다).
    usize kept = 0;
    for (usize index = 0; index < requests_.Size(); ++index) {
        Request& request = *requests_[index];
        if (request.state == Request::State::Finished && Quiet(request)) {
            continue;
        }

        if (kept != index) {
            requests_[kept] = Move(requests_[index]);
        }

        ++kept;
    }

    if (kept != requests_.Size()) {
        // 줄이기는 할당하지 않는다(뒤 원소 소멸).
        (void)requests_.TryRemoveAt(kept, requests_.Size() - kept);
    }

    stats_.live = static_cast<uint32>(requests_.Size());
    advancing_ = false;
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
    ++stats_.cancelled;
    // 에셋 대기는 요청을 거둔다. 읽기는 취소를 요청한다(callback이 돌아와야 버퍼를 놓는다).
    request->ticket = LoadTicket();
    if (request->state == Request::State::Reading) {
        request->read.Cancel();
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

LevelLoader::Request* LevelLoader::Find(uint64 serial) noexcept {
    for (UniquePtr<Request>& owned : requests_) {
        if (owned->serial == serial) {
            return owned.Get();
        }
    }

    return nullptr;
}

bool LevelLoader::Quiet(const Request& request) noexcept {
    const bool reading = request.read.IsValid() && !request.readMark.IsDone();
    const bool validating = request.validation.IsValid() && !ValidationEnded(request).ended;
    return !reading && !validating;
}

bool LevelLoader::Step(Request& request) noexcept {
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
                StartRead(request);
            }

            break;
        case Request::State::Reading:
            if (!request.readMark.IsDone()) {
                return false;
            }

            if (request.readMark.error != ErrorCode::None) {
                Fail(request, request.readMark.error);
            } else {
                ROCKS_TRACE_MARK("LevelLoad {} body read {} bytes {} us", request.serial,
                                 static_cast<uint64>(request.buffer.Size()),
                                 MicrosecondsSince(request.readStartedAt));
                request.stored = request.buffer.View();
                StartBody(request);
            }

            break;
        case Request::State::Validating: {
            const ValidationResult result = ValidationEnded(request);
            if (!result.ended) {
                return false;
            }

            if (result.error != ErrorCode::None) {
                Fail(request, result.error);
            } else {
                FinishAdopt(request);
            }
        }

        break;
        case Request::State::Finished:
            break;
        }

        if (request.state == before) {
            return false;
        }
    }
}

void LevelLoader::StartRead(Request& request) noexcept {
    // 에셋 상주 대기(Hard 의존 포함)가 끝났다.
    ROCKS_TRACE_MARK("LevelLoad {} asset resident {} us", request.serial,
                     MicrosecondsSince(request.requestedAt));
    request.readStartedAt = platform::MonotonicNanoseconds();
    // LevelAsset 필드를 읽는다(에셋 Registry — 소유 스레드).
    ErrorCode error = ErrorCode::None;
    ObjectHandle package{};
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
        request.body = level.body;
        request.codec = level.bodyCodec;
        request.rawBytes = level.bodyRawBytes;
        if (!request.types.TryAppend(level.bodyTypes.View()) ||
            !request.subobjects.TryAppend(level.bodySubobjects.View())) {
            error = ErrorCode::OutOfMemory;
            return;
        }

        // 의존 목록(02 2.4절): Soft 값과 Hard 대상의 패키지 AssetId다.
        Array<AssetId>& known = request.softCounter.known;
        for (const SoftObjectRef<>& soft : level.softReferences) {
            if (!known.TryPushBack(soft.asset)) {
                error = ErrorCode::OutOfMemory;
                return;
            }
        }

        for (usize index = 0; index < level.assetReferences.Size(); ++index) {
            auto id =
                OutermostPackageId(registry, registry.OwnerAccess(), level.assetReferences[index]);
            if (!id) {
                error = id.Error();
                return;
            }

            if (!known.TryPushBack(id.Value())) {
                error = ErrorCode::OutOfMemory;
                return;
            }
        }

        algo::Sort(known.View(), &OutsideSoftCounter::AssetLess);

        auto outermost = registry.GetOutermost(registry.OwnerAccess(), object);
        if (!outermost) {
            error = outermost.Error();
            return;
        }

        package = outermost.Value();
    });
    if (!opened) {
        Fail(request, opened.Error());
        return;
    }

    if (error != ErrorCode::None) {
        Fail(request, error);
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

        auto read =
            request.streamed.Read(0, Span<uint8>(request.buffer.Data(), request.buffer.Size()),
                                  BulkReadPriority::Normal, &OnBodyRead, &request.readMark);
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
    error = ErrorCode::None;
    opened = manager_->With(request.lease, [&](ObjectHandle) noexcept {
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

    StartBody(request);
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

    WorldBodyLoadOptions options;
    options.configuration = ClassDefaultsConfiguration::Cooked;
    // 모르는 타입의 Actor는 경고와 함께 빼고 편입한다(2.5절 LP9 — UE와 같다).
    options.skipUnknownTypes = true;
    options.hooks = &request.softCounter;
    auto stage = BeginLevelBody(
        allocator_, world_->Objects(), world_->Objects().Types(), world_->Access(), bytes.Value(),
        WorldBodyTables{request.types.View(), request.subobjects.View()}, options);
    if (!stage) {
        Fail(request, stage.Error());
        return;
    }

    request.stage = Move(stage.Value());
    request.state = Request::State::Validating;
    // 검증은 World의 worker scheduler에서 한다(없으면 여기서 — 호스트 구성).
    if (WorkerScheduler* scheduler = world_->GcScheduler()) {
        Request* target = &request;
        auto body = Function<void(WorkerTaskContext&)>::TryCreate(
            allocator_, [target](WorkerTaskContext& context) noexcept {
                // 결과는 task 끝 상태다(실패면 Failed와 그 오류 — Request를 건드리지 않는다).
                ROCKS_TRACE_CPU_SCOPE("LevelLoad.Validate");
                if (auto valid = ValidateWorldBody(*target->stage); !valid) {
                    context.Fail(valid.Error());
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
    auto valid = ValidateWorldBody(*request.stage);
    request.validated = true;
    request.validateError = valid ? ErrorCode::None : valid.Error();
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

void LevelLoader::FinishAdopt(Request& request) noexcept {
    ROCKS_TRACE_CPU_SCOPE("LevelLoad.Adopt");
    const uint32 skipped = request.stage->SkippedNodes();
    auto keepAlive = UniquePtr<LevelLeaseKeepAlive>::TryMake(allocator_);
    if (!keepAlive) {
        request.stage.Reset();
        Fail(request, keepAlive.Error());
        return;
    }

    keepAlive.Value()->lease = Move(request.lease);
    LevelAdoptOptions adopt;
    adopt.levelInstanceGuid = request.options.levelInstanceGuid;
    adopt.levelAsset = request.asset;
    adopt.keepAlive = UniquePtr<LevelKeepAlive>(Move(keepAlive.Value()));
    // 편입이 실패하면 keepAlive(lease)는 adopt에 남아 여기서 놓인다.
    LevelBodyAdoptChecks checks;
    checks.cookedLoad = true;
    checks.level = request.asset;
    auto adopted = AdoptLevelBody(allocator_, *world_, *request.stage, Move(adopt), checks);
    request.stage.Reset();
    request.buffer.Clear();
    request.decoded.Clear();
    request.stored = {};
    if (!adopted) {
        Fail(request, adopted.Error());
        return;
    }

    LoadedLevel loaded;
    loaded.level_ = adopted.Value().level;
    loaded.asset_ = request.asset;
    loaded.actors_ = adopted.Value().actors;
    loaded.failedActors_ = adopted.Value().failedActors;
    loaded.failedPlacements_ = adopted.Value().failedPlacements;
    loaded.orphanedReferences_ = adopted.Value().orphanedReferences;
    loaded.skippedObjects_ = skipped;
    stats_.failedPlacements += adopted.Value().failedPlacements;
    stats_.orphanedReferences += adopted.Value().orphanedReferences;
    stats_.skippedObjects += skipped;
    stats_.outsideSoftReferences += request.softCounter.outside;
    if (request.softCounter.outside != 0) {
        Log::Warning(LogLevelLoader,
                     "Level {Level} body has {Count} soft references outside its dependency lists; "
                     "they load on demand after the level is adopted",
                     request.asset.value, request.softCounter.outside);
    }

    ROCKS_TRACE_MARK("LevelLoad {} adopted {} actors total {} us", request.serial,
                     static_cast<uint64>(loaded.actors_), MicrosecondsSince(request.requestedAt));
    request.state = Request::State::Finished;
    ++stats_.loaded;
    LevelLoadCallback callback = Move(request.callback);
    callback(Result<LoadedLevel>::Success(Move(loaded)));
}

void LevelLoader::Fail(Request& request, ErrorCode error) noexcept {
    request.state = Request::State::Finished;
    request.stage.Reset();
    request.lease = AssetLease();
    request.ticket = LoadTicket();
    ++stats_.failed;
    if (request.cancelled || !request.callback) {
        return;
    }

    // 실패는 callback으로만 가면 원인을 찾기 어렵다(graph 로드는 로그 없이 오류만 낸다 — 예: 이름
    // 풀 없는 World에서 Name 값을 담은 본문 Unsupported). 종료 중 실패는 알리지 않는다.
    if (error != ErrorCode::ShuttingDown) {
        Log::Error(LogLevelLoader, "Level {Level} could not be loaded ({Error})",
                   request.asset.value, ErrorCodeName(error));
    }

    LevelLoadCallback callback = Move(request.callback);
    callback(Result<LoadedLevel>::Failure(error));
}

} // namespace rocks
