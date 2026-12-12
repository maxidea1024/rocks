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
// - 같은 에셋의 값은 같은 bit다(에셋 표 칸 하나 — `==`가 맞다).
// - 상주: 에셋 값을 session이 쥔 동안(필드·지역·정지 실행·대기) 에셋 표 칸이 lease를 쥔다. 표시
//   회수(Collect — 프레임 끝 ScriptAssetCollectInterval번마다)가 더 쥐지 않은 칸의 lease를 놓는다.
// - 요청 handle을 놓으면(블록 끝·취소) 진행 중 요청의 관심도 놓는다.
// - 에셋 타입 Sparks 필드·원소·멤버(`T?`·`Array<T>` 등)의 엔진 칸은 대상 T의 소프트 참조다(25장
//   29.7절 a2-D2). 엔진 읽기는 그 에셋 id이고, 엔진 쓰기는 이미 상주한 에셋만 받는다(로드를
//   시작하지 않는다 — 없는·상주가 아닌·타입이 다른 에셋은 Warning 뒤 거부, a2-D4).
//
// 사용 예:
//   ScriptAssetBridge assets(&assetManager);
//   (void)session.AddExtension(assets.Extension());   // session BindWorld 전에
//
// 수명: AssetManager는 bridge보다, bridge는 session보다 오래 산다. 한 bridge는 session 하나
// 전용이다(다른 session의 install은 InvalidArgument — 같은 session의 다시 묶기는 된다). bridge가
// 먼저 소멸해도 남은 로드 callback은 아무것도 하지 않는다. 스레드: session·AssetManager와 같은 게임
// 스레드 전용이다.
class ROCKS_SCRIPTASSETS_API ScriptAssetBridge final {
public:
    // session 확장 이름이다(ScriptSessionExtension::name).
    static constexpr StringView ExtensionName = "ScriptAssets";

    // assets가 null이면 AssetManager가 없다(`Soft.Load`를 쓰는 모듈의 링크가 WrongContext로
    // 실패한다 — 원인 사유).
    explicit ScriptAssetBridge(AssetManager* assets) noexcept;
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

    // 에셋 값(host 값 `Asset`)의 AssetId다. 에셋 값이 아니거나 놓인 칸이면 null id다.
    AssetId AssetOf(uint64 value) const noexcept;

    // 표시 회수다: session이 쥔 값(VmSession::VisitRefValues)과 살아 있는 요청의 결과에 없는 에셋
    // 표 칸의 lease를 놓는다. 프레임 끝 통지가 부르고, 시험·메모리 압박 때도 부를 수 있다.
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

    // 에셋 표 칸이다(같은 AssetId는 칸 하나 — a1-D3).
    struct AssetSlot {
        AssetLease lease;
        AssetId id;
        uint32 generation = 1;
        bool used = false;
        bool marked = false;
    };

    // 요청 원소다(에셋 하나 — `Soft.Load`는 하나, `Assets.LoadAll`은 목록 순서대로).
    struct RequestElement {
        LoadTicket ticket;
        AssetId id;
        uint64 value = 0; // 끝난 원소의 에셋 값(에셋 표 칸 — 회수가 표시한다)
        bool done = false;
    };

    // 요청 표 칸이다. value는 끝난 성공 단일 요청의 에셋 값, buffer는 끝난 성공 `LoadAll`의 결과
    // 배열(참조 하나를 쥔다 — 칸을 놓을 때 놓는다), error는 VM 결과 코드(0 = 성공)다.
    struct RequestSlot {
        RequestSlot() noexcept;
        Array<RequestElement> elements;
        uint64 value = 0;
        sparks::VmBuffer* buffer = nullptr;
        uint64 error = 0;
        uint32 finished = 0; // 끝난 원소 수(Progress)
        uint32 generation = 1;
        bool all = false; // `Assets.LoadAll`(결과가 배열)
        bool used = false;
        bool done = false;
        bool taken = false;
    };

    struct AssetIdHash {
        uint64 operator()(const AssetId& id) const noexcept;
    };

    // host 값 종류 연산(ScriptHostValueQuery·ScriptHostValueOps)이다.
    static bool IsLiveAsset(void* context, uint64 index) noexcept;
    // Asset 종류의 엔진 id 변환이다(a2-D3·D4 — fromId는 상주 에셋의 칸을 만들 수 있다).
    static bool AssetIdOf(void* context, uint64 index, Guid& out) noexcept;
    static bool AssetOfId(void* context, const Guid& id, TypeId target, uint64& index) noexcept;
    static bool IsLiveRequest(void* context, uint64 index) noexcept;
    static bool ClaimsAssetType(void* context, TypeId type) noexcept;
    static void ReleaseRequest(void* context, uint64 index) noexcept;
    static sparks::VmHost::LoadState WatchRequest(void* context, uint64 index, bool take,
                                                  sparks::VmLoadOutcome& out) noexcept;
    // `Soft.Load`·`Assets.LoadAll`·`LoadRequest.Progress` 언어 함수(ScriptLanguageFunction)다.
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
    // type이 `rocks::Asset` 파생 등록 클래스인지다.
    bool IsAssetType(TypeId type) const noexcept;
    // lease의 대표 에셋이 target의 파생인지다(빈 target은 참).
    bool IsAssetOf(const AssetLease& lease, TypeId target) const noexcept;
    // 기대 타입 typeArgument의 bind 값(loadTypes_ 번호)이다(에셋 클래스가 아니면 거부 — 사유).
    Result<uint64> BindLoadType(TypeId typeArgument, StringBuilderBase& reason) noexcept;
    // 요청을 내고 요청 표 칸 번호를 준다(ids는 원소 — all이면 결과가 배열). 할당 실패는
    // OutOfMemory다(엔진 요청 실패는 끝난 요청이다).
    Result<uint64> StartRequest(Span<const AssetId> ids, TypeId expected, bool all) noexcept;
    // 원소 하나의 결과를 둔다(a1-D7·a3a-D2). 요청이 이번에 끝났으면 참이다(VM에 알릴 일).
    bool FinishElement(uint32 slot, uint32 element, Result<AssetLease>&& lease,
                       const AssetDiagnostic& diagnostic) noexcept;
    // 모든 원소가 성공한 요청을 끝낸다(LoadAll은 결과 배열을 만든다 — 실패는 LoadFailed).
    void SucceedRequest(uint32 slot) noexcept;
    // 원소 element의 오류로 요청을 끝낸다(남은 원소의 요청을 놓는다 — Warning).
    void FailRequest(uint32 slot, uint32 element, ErrorCode error,
                     const AssetDiagnostic& diagnostic) noexcept;
    // lease를 에셋 표 칸에 넣고(같은 AssetId면 그 칸 — 새 lease는 놓는다) 값을 준다. 할당 실패는
    // OutOfMemory다.
    Result<uint64> AdoptAsset(AssetLease&& lease) noexcept;
    // 칸을 비우고 세대를 올린다.
    void FreeAsset(uint32 slot) noexcept;
    void FreeRequest(uint32 slot) noexcept;
    // 모든 칸과 요청을 놓는다(runtime이 닫힘·bridge 소멸).
    void ReleaseAll() noexcept;

    AssetManager* assets_ = nullptr;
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
    usize assetCount_ = 0;
    usize requestCount_ = 0;
    uint32 framesSinceCollect_ = 0;
};

} // namespace rocks
