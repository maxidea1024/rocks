#pragma once

#include <AssetRuntime/AssetManager.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/HashMap.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <ScriptAssets/ScriptAssetLookup.h>
#include <ScriptWorld/ScriptSession.h>
#include <SparksVm/VmHost.h>

namespace rocks {

class ScriptRuntime;
class TypeRegistry;

// 에셋 표·요청 표 번호의 칸 bit 수다(25장 29.5절 a1-D3 — host 값 번호 = 세대 << 칸 bit | 칸).
inline constexpr uint32 ScriptAssetSlotBits = 24;
// 에셋 표·요청 표 칸 수 상한이다(넘는 새 칸은 할당 실패와 같다).
inline constexpr uint32 ScriptAssetSlotLimit = uint32(1) << ScriptAssetSlotBits;
// 칸 세대의 폭이다(24비트 — 0을 건너뛴다).
inline constexpr uint32 ScriptAssetGenerationMask = (uint32(1) << 24) - 1;
// 프레임 끝 통지 몇 번마다 표시 회수(Collect)를 도는지다(a1-D7).
inline constexpr uint32 ScriptAssetCollectInterval = 60;
// 스크립트 instance 하나가 동시에 엔진에 낸 로드 요청 수 상한이다(SL 9장 표 — 넘는 요청은
// 대기열에서 기다린다, 25장 29.11절 a3b-D1). `LoadAll`은 요청 하나로 센다.
inline constexpr uint32 ScriptAssetMaxLoadsPerInstance = 32;

// Sparks 에셋 bridge다(Docs/Design/ScriptRuntime/25-EI4-Plan.ko.md 29.5절 a1-D7·29.11절):
// ScriptSession 하나의 확장으로 runtime에 host 값 종류 `Asset`(로드한 에셋 값)·`LoadRequest`(로드
// 요청 handle), host 언어 함수 `Soft.Load`(`Icon.Load()` — 수신자 `Soft<T>`의 T가 기대
// 타입)·`Assets.LoadAll`· `LoadRequest.Progress`, runtime 수명 통지를 넣는다.
// - 로드: `Soft.Load`가 AssetManager에 요청(expectedType = T)을 내고 요청 handle을 돌려준다. 끝나면
//   AssetManager Pump 안 callback이 결과를 VM에 알린다(`try await request` — 성공이면 에셋 값,
//   없는 에셋은 `Error.NotFound`, 그 밖 실패(타입이 다름 포함)는 `Error.LoadFailed`이고 Warning을
//   남긴다).
// - 여러 에셋 로드: `Assets.LoadAll<T>(list)`는 원소마다 요청을 내는 요청 handle 하나다. 모두
//   성공하면 결과는 목록 순서의 `Array<T>`이고, 처음 실패한 원소에서 그 오류로 끝난다(Warning —
//   남은 원소의 요청은 놓는다, a3a-D2). 빈 목록은 바로 끝난 빈 배열이다.
// - 진행: `request.Progress`는 끝난 원소 수 / 원소 수다(끝났거나 빈 요청은 1.0 — a3a-D3).
// - 경로 조회: `Assets.Find<T>(path)`는 매니페스트 경로 힌트로 찾은 에셋이 T 파생이면 그 `Soft<T>`,
//   없거나 타입이 다르면 null이다(로드는 시작하지 않는다 — 29.14절 a3c1-D2).
// - Soft 리터럴: `Asset("/Game/X")`(기대 타입 `Soft<T>`)은 링크 때 같은 조회로 묶는다(없는
// 경로·타입
//   다름·규칙 위반은 링크 거부와 사유 — 29.16절 a3c2-D3).
// - 같은 에셋의 값은 같은 bit다(에셋 표 칸 하나 — `==`가 맞다).
// - 상주: 에셋 값을 session이 쥔 동안(필드·지역·정지 실행·대기) 에셋 표 칸이 lease를 쥔다. 표시
//   회수(Collect — 프레임 끝 ScriptAssetCollectInterval번마다)가 더 쥐지 않은 칸의 lease를 놓는다.
// - 요청 handle을 놓으면(블록 끝·취소) 진행 중 요청의 관심도 놓는다.
// - admission: 호출 instance의 진행 중 요청이 ScriptAssetMaxLoadsPerInstance면 새 요청은 handle만
//   받고 대기열에서 기다린다(`IsDone` 거짓·`Progress` 0 — 요청 생성은 실패하지 않는다). 진행 중
//   요청이 끝나면(Pump 안 완료 callback) 그 instance의, 프레임 끝 통지 때는 모든 instance의 가장
//   오래된 대기 요청부터 낸다(a3b-D1 — handle을 놓은 자리는 다음 프레임 끝에 찬다).
// - 에셋 타입 Sparks 필드·원소·멤버(`T?`·`Array<T>` 등)의 엔진 칸은 대상 T의 소프트 참조다(25장
//   29.7절 a2-D2). 엔진 읽기는 그 에셋 id이고, 엔진 쓰기는 이미 상주한 에셋만 받는다(로드를
//   시작하지 않는다 — 없는·상주가 아닌·타입이 다른 에셋은 Warning 뒤 거부, a2-D4).
// - 편집 모드(editing을 준 bridge — 51장 ea-D3): 레벨 편집 World·레벨 사본·쿠킹이 쓴다. 경로와
// 타입은
//   editing이 답하고, 엔진 쓰기는 상주하지 않은 에셋도 받는다(lease 없는 칸 — 로드하지 않는다).
//   저작 색인에 없는 에셋은 Warning 뒤 참조를 지킨다. AssetManager가 없어도 `Soft.Load`를 쓰는
//   모듈이 링크되고, 부르면 그 요청은 바로 LoadFailed로 끝난다.
//
// 사용 예:
//   ScriptAssetBridge assets(&assetManager);
//   (void)session.AddExtension(assets.Extension());   // session BindWorld 전에
//   ScriptAssetBridge edit(shellManager, &lookup);     // 편집 모드(manager는 null이어도 된다)
//
// 수명: AssetManager·editing은 bridge보다, bridge는 session보다 오래 산다. 한 bridge는 session 하나
// 전용이다(다른 session의 install은 InvalidArgument — 같은 session의 다시 묶기는 된다). bridge가
// 먼저 소멸해도 남은 로드 callback은 아무것도 하지 않는다. 스레드: session·AssetManager와 같은 게임
// 스레드 전용이다.
class ROCKS_SCRIPTASSETS_API ScriptAssetBridge final {
public:
    // session 확장 이름이다(ScriptSessionExtension::name).
    static constexpr StringView ExtensionName = "ScriptAssets";

    // assets가 null이면 AssetManager가 없다(`Soft.Load`를 쓰는 모듈의 링크가 WrongContext로
    // 실패한다 — 원인 사유). editing이 있으면 편집 모드다(클래스 주석).
    explicit ScriptAssetBridge(AssetManager* assets,
                               const ScriptAssetLookup* editing = nullptr) noexcept;
    ~ScriptAssetBridge();
    ScriptAssetBridge(const ScriptAssetBridge&) = delete;
    ScriptAssetBridge& operator=(const ScriptAssetBridge&) = delete;

    // ScriptSession::AddExtension에 넘길 확장이다(context = 이 bridge).
    ScriptSessionExtension Extension() noexcept;

    AssetManager* Assets() const noexcept {
        return assets_;
    }

    // install한 session이다(아직 없으면 null).
    ScriptSession* Session() const noexcept {
        return session_;
    }

    // lease를 쥔 에셋 표 칸 수다(시험·진단).
    usize AssetCount() const noexcept {
        return assetCount_;
    }

    // 살아 있는 요청 handle 수다(시험·진단 — 끝났지만 아직 놓이지 않은 요청 포함).
    usize RequestCount() const noexcept {
        return requestCount_;
    }

    // admission 대기열에서 기다리는 요청 수다(시험·진단 — a3b-D1).
    usize QueuedCount() const noexcept {
        return queue_.Size();
    }

    // 에셋 값(host 값 `Asset`)의 AssetId다. 언어별 판이 있는 에셋은 원본(논리) id다(25장 29.38절
    // c6-D1 — 칸 lease의 Asset()은 지금 언어의 판 id일 수 있어 LeaseOf(v)->Asset()과 다를 수 있다).
    // 에셋 값이 아니거나 놓인 칸이면 null id다.
    AssetId AssetOf(uint64 value) const noexcept;

    // 에셋 값(host 값 `Asset`)의 칸이 쥔 lease다(25장 29.21절 b3-D2 — 에셋을 엔진 API에 넘기는 host
    // 정의 함수가 쓴다, 예 `World.Spawn(prefab, at)`). 하드 리터럴의 미해석 칸이면 여기서 해석한다
    // (29.32절 c4-D4 — 상주 에셋의 lease를 얻는다). 에셋 값이 아니거나 놓인 칸이면 null, 해석에
    // 실패하면 원인 Error 로그 뒤 null이다(AssetOf는 그때도 id를 준다 — 부른 쪽이 둘을 가른다).
    // 포인터는 다음 표시 회수(Collect)·로드 완료(언어를 바꾼 뒤 새 판이 칸의 lease를 바꾼다 —
    // c6-D2)·runtime 닫힘 전까지 유효하다 — 부름 안에서만 쓴다(스크립트가 그 값을 쥔 동안은 회수가
    // 칸을 놓지 않는다).
    //
    // 사용 예(host 정의 함수 call 안):
    //   const AssetLease* lease = assets.LeaseOf(call.Refs()[1]);
    //   if (lease == nullptr) { return sparks::VmFaultKind::ContractViolation; }
    const AssetLease* LeaseOf(uint64 value) noexcept;

    // 표시 회수다: session이 쥔 값(VmSession::VisitRefValues)과 살아 있는 요청의 결과에 없는 에셋
    // 표 칸의 lease를 놓는다. 캡처한 클래스 초기값만 가리키는 칸(하드 리터럴 — 29.32절 c4-D6)은
    // 칸을 두고 lease만 놓는다. 프레임 끝 통지가 부르고, 시험·메모리 압박 때도 부를 수 있다.
    // 실패: install 전·runtime이 닫힘 WrongContext, VM 실행 중(native 호출 안) WrongContext.
    Result<void> Collect() noexcept;

    // 확장 install이다(ScriptSessionInstall): host 값 종류 둘·언어 함수 `Soft.Load`·수명 통지를
    // runtime에 등록한다. 다른 session이면 InvalidArgument, 등록 실패는 그 오류이고 reason에 영어
    // 한 줄 사유를 남긴다.
    static Result<void> Install(void* context, ScriptSession& session, ScriptRuntime& runtime,
                                StringBuilderBase& reason) noexcept;

private:
    // 로드 callback이 bridge에 닿는 길이다(bridge 소멸 때 끊긴다 — callback이 AssetManager Pump에서
    // bridge보다 늦게 올 수 있다).
    struct Link {
        ScriptAssetBridge* bridge = nullptr;
    };

    // 에셋 표 칸이다(같은 원본 id는 칸 하나 — a1-D3·c6-D1, id는 원본 id다).
    // lease가 없으면 미해석 칸이다(하드 리터럴 make — 29.32절 c4-D3). marked는 회수 때
    // session·요청이 쥔 칸, pinned는 캡처한 클래스 초기값이 가리키는 칸이다(c4-D6).
    struct AssetSlot {
        AssetLease lease;
        AssetId id;
        uint32 generation = 1;
        bool used = false;
        bool marked = false;
        bool pinned = false;
    };

    // 요청 원소다(에셋 하나 — `Soft.Load`는 하나, `Assets.LoadAll`은 목록 순서대로).
    struct RequestElement {
        LoadTicket ticket;
        AssetId id;
        uint64 value = 0; // 끝난 원소의 에셋 값(에셋 표 칸 — 회수가 표시한다)
        bool done = false;
    };

    // 요청 표 칸이다. value는 끝난 성공 단일 요청의 에셋 값, buffer는 끝난 성공 `LoadAll`의 결과
    // 배열(참조 하나를 쥔다 — 칸을 놓을 때 놓는다), error는 VM 결과 코드(0 = 성공)다. viewer는
    // 요청을 낸 instance(admission 묶음 — 없으면 0), expected는 기대 타입(대기열 요청을 낼 때
    // 쓴다)이다.
    struct RequestSlot {
        RequestSlot() noexcept;
        Array<RequestElement> elements;
        uint64 value = 0;
        sparks::VmBuffer* buffer = nullptr;
        uint64 error = 0;
        uint64 viewer = 0;
        TypeId expected;
        uint32 finished = 0; // 끝난 원소 수(Progress)
        uint32 generation = 1;
        bool all = false; // `Assets.LoadAll`(결과가 배열)
        bool used = false;
        bool done = false;
        bool taken = false;
        bool queued = false; // admission 대기열에 있다(엔진에 내지 않았다)
        bool flying = false; // 엔진에 냈고 아직 끝나지 않았다(viewer의 진행 수에 든다)
    };

    struct AssetIdHash {
        uint64 operator()(const AssetId& id) const noexcept;
    };

    // host 값 종류 연산(ScriptHostValueQuery·ScriptHostValueOps)이다.
    static bool IsLiveAsset(void* context, uint64 index) noexcept;
    // Asset 종류의 엔진 id 변환이다(a2-D3·D4 — fromId는 상주 에셋의 칸을 만들 수 있다).
    static bool AssetIdOf(void* context, uint64 index, Guid& out) noexcept;
    static bool AssetOfId(void* context, const Guid& id, TypeId target, uint64& index) noexcept;
    // 편집 모드의 fromId다: 상주를 요구하지 않고 lease 없는 칸을 준다(51장 ea-D3).
    bool EditAssetOfId(AssetId asset, TypeId target, uint64& index) noexcept;
    static bool IsLiveRequest(void* context, uint64 index) noexcept;
    static bool ClaimsAssetType(void* context, TypeId type) noexcept;
    static void ReleaseRequest(void* context, uint64 index) noexcept;
    static sparks::VmHost::LoadState WatchRequest(void* context, uint64 index, bool take,
                                                  sparks::VmLoadOutcome& out) noexcept;
    // `Soft.Load`·`Assets.LoadAll`·`LoadRequest.Progress`·`Assets.Find` 언어
    // 함수(ScriptLanguageFunction)다.
    static Result<uint64> BindLoad(void* context, StringView name, StringView descriptor,
                                   TypeId typeArgument, StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind CallLoad(void* context, uint64 value,
                                        sparks::VmHostCall& call) noexcept;
    static Result<uint64> BindLoadAll(void* context, StringView name, StringView descriptor,
                                      TypeId typeArgument, StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind CallLoadAll(void* context, uint64 value,
                                           sparks::VmHostCall& call) noexcept;
    static Result<uint64> BindProgress(void* context, StringView name, StringView descriptor,
                                       TypeId typeArgument, StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind CallProgress(void* context, uint64 value,
                                            sparks::VmHostCall& call) noexcept;
    // `Soft` 리터럴 공급자(ScriptLiteralProvider)다.
    static Result<ScriptLiteralValue> BindSoftLiteral(void* context,
                                                      const ScriptLiteralRequest& request,
                                                      StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind MakeSoftLiteral(void* context, uint64 value,
                                               sparks::VmHostCall& call) noexcept;
    // 하드 에셋 리터럴 공급자다(ScriptHardAssetLiteralKind — 29.32절 c4-D2·D3).
    static Result<ScriptLiteralValue> BindHardLiteral(void* context,
                                                      const ScriptLiteralRequest& request,
                                                      StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind MakeHardLiteral(void* context, uint64 value,
                                               sparks::VmHostCall& call) noexcept;
    static Result<uint64> BindFind(void* context, StringView name, StringView descriptor,
                                   TypeId typeArgument, StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind CallFind(void* context, uint64 value,
                                        sparks::VmHostCall& call) noexcept;
    // runtime 수명 통지(ScriptRuntimeListener)다.
    static void OnFrameEnd(void* context, ScriptRuntime& runtime) noexcept;
    static void OnClosed(void* context, ScriptRuntime& runtime) noexcept;
    // 로드 callback 본문이다(AssetManager Pump 안 — element는 요청 원소 번호).
    static void OnLoaded(const SharedPtr<Link>& link, uint32 slot, uint32 generation,
                         uint32 element, Result<AssetLease>&& lease,
                         const AssetDiagnostic& diagnostic) noexcept;

    // 번호의 칸이다(세대가 다르거나 쓰지 않는 칸이면 null).
    AssetSlot* FindAsset(uint64 index) noexcept;
    const AssetSlot* FindAsset(uint64 index) const noexcept;
    RequestSlot* FindRequest(uint64 index) noexcept;
    // 경로의 에셋과 에셋의 대표 타입이다: 편집 모드면 editing, 아니면 AssetManager가 답한다(원천
    // 모드의 AssetManager는 색인을 본다 — 51장 ea-D1). 둘 다 없으면 WrongContext다.
    Result<AssetId> FindAssetByPath(StringView path) const noexcept;
    Result<TypeId> TypeOfAsset(AssetId asset) const noexcept;
    // 리터럴 요청의 경로를 찾아 대상 타입을 대조하고 리터럴 에셋 표 번호를 준다(Soft·하드 공통 —
    // 거부는 사유를 남긴다).
    Result<uint64> BindLiteralAsset(const ScriptLiteralRequest& request,
                                    StringBuilderBase& reason) noexcept;
    // id의 에셋 표 칸 자리다(없으면 lease 없는 칸을 만든다 — 할당 실패는 OutOfMemory).
    Result<uint32> SlotFor(AssetId id) noexcept;
    // 미해석 칸을 해석한다(상주 에셋의 lease — 29.32절 c4-D4). 이미 lease가 있으면 참, 실패면 원인
    // Error 로그 뒤 거짓이다.
    bool ResolveAsset(AssetSlot& slot) noexcept;
    // type이 `rocks::Asset` 파생 등록 클래스인지다.
    bool IsAssetType(TypeId type) const noexcept;
    // lease의 대표 에셋이 target의 파생인지다(빈 target은 참).
    bool IsAssetOf(const AssetLease& lease, TypeId target) const noexcept;
    // 등록 타입 type이 target의 파생인지다(등록되지 않은 type은 거짓).
    bool IsTypeOf(TypeId type, TypeId target) const noexcept;
    // 기대 타입 typeArgument의 bind 값(loadTypes_ 번호)이다(에셋 클래스가 아니면 거부 — 사유).
    Result<uint64> BindLoadType(TypeId typeArgument, StringBuilderBase& reason) noexcept;
    // 요청을 만들고 요청 표 칸 번호를 준다(ids는 원소 — all이면 결과가 배열, viewer는 admission
    // 묶음). viewer의 진행 중 요청이 상한이면 대기열에 둔다. 할당 실패는 OutOfMemory다(엔진 요청
    // 실패는 끝난 요청이다).
    Result<uint64> StartRequest(Span<const AssetId> ids, TypeId expected, bool all,
                                uint64 viewer) noexcept;
    // 칸의 원소 요청을 엔진에 낸다(진행 수는 부른 쪽이 이미 셌다). 받지 않은 원소·callback 할당
    // 실패는 그 원소의 실패다(요청이 끝날 수 있다).
    void IssueRequest(uint32 slot) noexcept;
    // 진행 중 요청이 끝나거나 놓일 때 viewer의 진행 수를 내린다(진행 중이 아니면 아무것도 않는다).
    void EndFlight(uint32 slot) noexcept;
    // viewer의 진행 중 요청 수다.
    uint32 FlightsOf(uint64 viewer) const noexcept;
    // 대기열의 가장 오래된 요청부터 상한 안에서 낸다(everyViewer가 거짓이면 viewer의 것만).
    // 내자마자 끝난 요청은 VM에 알린다.
    void AdmitQueued(uint64 viewer, bool everyViewer) noexcept;
    // 끝난 요청의 결과를 VM 대기에 알린다(runtime이 없으면 아무것도 않는다).
    void NotifyDone(uint32 slot) noexcept;
    // 원소 하나의 결과를 둔다(a1-D7·a3a-D2). 요청이 이번에 끝났으면 참이다(VM에 알릴 일).
    bool FinishElement(uint32 slot, uint32 element, Result<AssetLease>&& lease,
                       const AssetDiagnostic& diagnostic) noexcept;
    // 모든 원소가 성공한 요청을 끝낸다(LoadAll은 결과 배열을 만든다 — 실패는 LoadFailed).
    void SucceedRequest(uint32 slot) noexcept;
    // 원소 element의 오류로 요청을 끝낸다(남은 원소의 요청을 놓는다 — Warning).
    void FailRequest(uint32 slot, uint32 element, ErrorCode error,
                     const AssetDiagnostic& diagnostic) noexcept;
    // lease를 에셋 표 칸에 넣고 값을 준다. 칸 키는 lease의 원본 id다(c6-D1 — 판 lease도 원본 칸).
    // 칸이 미해석이면 새 lease를 넣고, 칸이 옛 언어의 판을 쥐고 새 lease가 지금 언어의 판이면
    // 바꾸고 (c6-D2), 아니면 새 lease는 놓는다. 실패: 할당 OutOfMemory,
    // SourceAssetOf·ResolveLocalizedAsset의 오류(InvalidArgument·WrongThread).
    Result<uint64> AdoptAsset(AssetLease&& lease) noexcept;
    // 칸을 비우고 세대를 올린다.
    void FreeAsset(uint32 slot) noexcept;
    void FreeRequest(uint32 slot) noexcept;
    // 모든 칸과 요청을 놓는다(runtime이 닫힘·bridge 소멸).
    void ReleaseAll() noexcept;

    AssetManager* assets_ = nullptr;
    const ScriptAssetLookup* editing_ = nullptr;
    ScriptSession* session_ = nullptr;
    ScriptRuntime* runtime_ = nullptr;
    TypeRegistry* types_ = nullptr;
    SharedPtr<Link> link_;
    Array<AssetSlot> assetSlots_;
    Array<uint32> freeAssets_;
    HashMap<AssetId, uint32, AssetIdHash> assetIndex_;
    Array<RequestSlot> requestSlots_;
    Array<uint32> freeRequests_;
    // `Soft.Load` bind가 본 기대 타입이다(bind 값 = 이 표의 번호 — TypeId는 64비트에 들지 않는다).
    Array<TypeId> loadTypes_;
    // `LoadAll` 원소 목록·결과 배열을 만들 때 다시 쓰는 작업 표다.
    Array<AssetId> loadIds_;
    Array<uint64> elementValues_;
    // instance(viewer)별 진행 중 요청 수다(0이 되면 항목을 지운다 — a3b-D1).
    HashMap<uint64, uint32> flights_;
    // admission 대기열이다(요청 번호 — 세대·칸, 들어온 순서).
    Array<uint64> queue_;
    // Soft·하드 리터럴이 묶은 에셋이다(리터럴 값 = 이 표의 번호 — runtime이 닫히면 비운다).
    Array<AssetId> literalAssets_;
    usize assetCount_ = 0;
    usize requestCount_ = 0;
    uint32 framesSinceCollect_ = 0;
};

} // namespace rocks
