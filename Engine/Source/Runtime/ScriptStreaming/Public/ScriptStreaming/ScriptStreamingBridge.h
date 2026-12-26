#pragma once

#include <Core/Containers/Array.h>
#include <Core/Guid.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>
#include <ScriptRuntime/ScriptHost.h>
#include <ScriptRuntime/ScriptRequestTable.h>
#include <ScriptWorld/ScriptSession.h>
#include <SparksVm/VmHost.h>
#include <World/Streaming/IStreamingSourceProvider.h>

namespace rocks {

class ScriptAssetBridge;
class ScriptRuntime;
class World;
struct StreamingReadiness;

// 언어 함수 ID다. ScriptStreaming.sparkbind.json5의 선언과 같아야 한다.
// `Actor.Teleport(location, rotation): LoadRequest<void>`
inline constexpr Guid ScriptTeleportFunctionId{0x53535452ull, 0x54454c4501ull};
// `World.SetLayer(layer, state): Result<void>`
inline constexpr Guid ScriptSetLayerFunctionId{0x53535452ull, 0x53544c5901ull};
// `World.LayerState(layer): WorldLayerState`
inline constexpr Guid ScriptLayerStateFunctionId{0x53535452ull, 0x4c53544101ull};
// `World.LayerReady(layer): LoadRequest<void>`
inline constexpr Guid ScriptLayerReadyFunctionId{0x53535452ull, 0x4c52445901ull};
// `World.Prefetch(location, radius): StreamingHold`
inline constexpr Guid ScriptPrefetchFunctionId{0x53535452ull, 0x5046434801ull};
// 유지 자원 `StreamingHold` 타입과 `StreamingHold.Ready(): LoadRequest<void>`
inline constexpr Guid ScriptStreamingHoldTypeId{0x53535452ull, 0x484f4c4401ull};
inline constexpr Guid ScriptHoldReadyFunctionId{0x53535452ull, 0x4852445901ull};

// 옮긴 뒤 목적지 소스를 더 두는 World 프레임 수다. 플레이어 카메라가 새 자리를 소스로 낸 판정이 한
// 번 지날 때까지 목적지 셀이 내려가지 않게 한다.
inline constexpr uint32 TeleportHandoverFrames = 2;

// 스크립트가 한 번에 쥘 수 있는 `StreamingHold` 수다. 놓지 않고 계속 만드는 실수를 드러낸다.
inline constexpr usize ScriptMaxStreamingHolds = 256;

// Sparks 월드 스트리밍 bridge다(Docs/Design/ScriptRuntime/52-EI4e.ko.md 52.3–52.5절): ScriptSession
// 하나의 확장으로 `Actor.Teleport`, 월드 층(`World.SetLayer`·`LayerState`·`LayerReady`)과
// `World.Prefetch`를 넣는다.
//
// `Teleport`:
// - 스트리밍하는 맵이면 목적지를 스트리밍 소스로 내고, 그 자리의 셀이 모두 World에 들어온 뒤
//   Actor를 옮긴다. 그 밖의 World에서는 바로 옮기고 이미 끝난 요청을 준다.
// - 옮기는 때는 스크립트 재개 바로 앞이다. 기다리던 스크립트는 같은 프레임에 새 자리에서 이어진다.
// - 요청 handle을 놓거나 기다리는 실행이 취소되면 옮기지 않는다.
// - 오류: 권한이 없는 World(클라이언트)는 `NotAuthority`, 수가 아닌 위치·회전과 옮길 수 없는
//   Actor(Static)는 `InvalidArgument`, 목적지 셀을 읽지 못하면 `LoadFailed`다. 기다리는 동안
//   Actor가 사라졌거나 같은 Actor를 다시 옮기면 앞 요청은 `Failed`다.
//
// 월드 층: 층은 맵 설정에 든 WorldLayerAsset이다. `SetLayer`는 서버·단독 실행 전용이고 셀은 다음
// 판정부터 따른다. `LayerReady`는 그 층의 셀이 모두 바라는 상태가 되면 끝난다.
//
// `Prefetch`: 자리 둘레의 셀을 읽어만 둔다(World에 들이지 않는다). handle을 놓으면 내려간다.
//
// 사용 예:
//   ScriptStreamingBridge streaming(assets);   // assets는 같은 session의 ScriptAssetBridge
//   (void)session.AddExtension(streaming.Extension());   // session BindWorld 전에
//
// 수명: assets는 bridge보다, bridge는 session보다 오래 산다. 한 bridge는 session 하나 전용이다.
// 스레드: 게임 스레드 전용이다.
class ROCKS_SCRIPTSTREAMING_API ScriptStreamingBridge final : public IStreamingSourceProvider {
public:
    // session 확장 이름이다(ScriptSessionExtension::name).
    static constexpr StringView ExtensionName = "ScriptStreaming";

    explicit ScriptStreamingBridge(ScriptAssetBridge& assets) noexcept;
    ~ScriptStreamingBridge();
    ScriptStreamingBridge(const ScriptStreamingBridge&) = delete;
    ScriptStreamingBridge& operator=(const ScriptStreamingBridge&) = delete;

    // ScriptSession::AddExtension에 넘길 확장이다(context = 이 bridge).
    ScriptSessionExtension Extension() noexcept;

    // 살아 있는 요청 handle 수다(시험·진단 — 끝났지만 아직 놓이지 않은 요청 포함).
    usize RequestCount() const noexcept {
        return requests_.UsedCount();
    }

    // 스트리밍 소스를 내고 있는 순간 이동 수다(시험·진단 — 옮긴 뒤 넘겨주는 동안 포함).
    usize SourceCount() const noexcept {
        return teleports_.Size();
    }

    // 살아 있는 `StreamingHold` 수다(시험·진단).
    usize HoldCount() const noexcept {
        return heldCount_;
    }

    // 확장 install이다(ScriptSessionInstall). 다른 session이면 InvalidArgument, 등록 실패는 그
    // 오류이고 reason에 영어 한 줄 사유를 남긴다. assets가 같은 session에 먼저 걸려 있어야 한다.
    static Result<void> Install(void* context, ScriptSession& session, ScriptRuntime& runtime,
                                StringBuilderBase& reason) noexcept;

    // 옮기는 중인 목적지와 미리 읽는 자리를 소스로 낸다(IStreamingSourceProvider).
    Result<void> AppendStreamingSources(Array<StreamingSource>& out) const noexcept override;
    ObjectHandle StreamingSourceOwner() const noexcept override {
        return {};
    }

private:
    // 끝난 요청을 가리키지 않는 값이다(ScriptRequestTable의 key는 0이 아니다).
    static constexpr uint64 NoRequest = 0;

    struct Teleport {
        // 기다리는 요청의 key다. 옮겼거나 거뒀으면 NoRequest다.
        uint64 request = NoRequest;
        ObjectHandle actor;
        Vec3d location{};
        Quatd rotation = Quatd::Identity();
        // 요청이 없을 때 소스를 더 두는 프레임 수다.
        uint32 framesLeft = 0;
    };

    // `StreamingHold` 하나다. 칸 번호와 세대가 host 값이다.
    struct Hold {
        Vec3d location{};
        float radius = 0.0f;
        uint32 generation = 1;
        bool used = false;
        // 자리나 반지름이 잘못돼 소스를 내지 않는다.
        bool invalid = false;
    };

    // `LayerReady`와 `StreamingHold.Ready`가 기다리는 것 하나다.
    struct Wait {
        uint64 request = NoRequest;
        // 0이 아니면 이 StreamingHold의 셀, 0이면 layer의 셀이다.
        uint64 hold = 0;
        AssetId layer;
    };

    // 기다리는 셀이 어떤지다.
    enum class Arrival : uint8 {
        Waiting,
        Ready,
        Failed
    };

    // 언어 함수다. bridge 표의 번호이고 bind 값이다.
    enum class Function : uint8 {
        Teleport,
        SetLayer,
        LayerState,
        LayerReady,
        Prefetch,
        HoldReady
    };

    struct FunctionInfo {
        // schema 타입 이름과 멤버다. 로그에도 쓴다.
        StringView name;
        StringView descriptor;
        StringView signature;
    };

    static const FunctionInfo& InfoOf(Function function) noexcept;
    static Result<uint64> Bind(void* context, StringView name, StringView descriptor,
                               TypeId typeArgument, StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind Call(void* context, uint64 value, sparks::VmHostCall& call) noexcept;
    sparks::VmFaultKind CallTeleport(World& world, sparks::VmHostCall& call) noexcept;
    sparks::VmFaultKind CallSetLayer(World& world, sparks::VmHostCall& call) noexcept;
    sparks::VmFaultKind CallLayerState(World& world, sparks::VmHostCall& call) noexcept;
    sparks::VmFaultKind CallLayerReady(World& world, sparks::VmHostCall& call) noexcept;
    sparks::VmFaultKind CallPrefetch(World& world, sparks::VmHostCall& call) noexcept;
    sparks::VmFaultKind CallHoldReady(World& world, sparks::VmHostCall& call) noexcept;
    static void OnRequestReleased(void* owner, uint32 index) noexcept;
    // runtime 수명 통지다(ScriptRuntimeListener).
    static void OnResuming(void* context, ScriptRuntime& runtime) noexcept;
    static void OnWorldEnding(void* context, ScriptRuntime& runtime) noexcept;
    static void OnClosed(void* context, ScriptRuntime& runtime) noexcept;

    // 새 요청 index의 일을 시작한다. 바로 끝낼 수 있으면 끝낸다.
    void Start(World& world, uint32 index, const Teleport& teleport) noexcept;
    // 기다리는 것을 모두 한 번 진행한다.
    void Step(World& world) noexcept;
    void StepTeleports(World& world) noexcept;
    void StepWaits(World& world) noexcept;
    // 준비 질의의 답으로 요청의 진행률이나 실패를 적는다. Ready면 요청은 그대로다.
    Arrival Settle(uint32 index, StringView name,
                   const Result<StreamingReadiness>& queried) noexcept;
    // 새 요청으로 wait를 기다린다. 결과 handle은 call의 첫 Ref다.
    sparks::VmFaultKind StartWait(World& world, Function function, Wait wait,
                                  sparks::VmHostCall& call) noexcept;
    // 기다리는 셀을 보고, 다 되었거나 실패했으면 요청을 끝낸다. 아직이면 거짓이다.
    bool Finish(World& world, uint32 index, const Wait& wait) noexcept;
    // 층 매개변수의 에셋이다. bridge가 모르는 값이면 거짓이다(계약 위반).
    bool LayerOf(uint64 value, StringView name, AssetId& out) const noexcept;
    Hold* FindHold(uint64 key) noexcept;
    static bool IsHoldAlive(void* context, uint64 key) noexcept;
    static void ReleaseHold(void* context, uint64 key) noexcept;
    void DropHold(Hold& hold) noexcept;
    // hold의 자리를 읽어 두게 하는 소스다.
    static Result<StreamingSource> SourceOf(const Hold& hold, Allocator& allocator) noexcept;
    // 목적지 셀을 본다. Waiting이면 요청의 진행률도 적는다.
    Arrival Look(World& world, uint32 index, const Teleport& teleport) noexcept;
    // Actor를 옮기고 요청을 끝낸다. 옮겼으면 참이다.
    bool Place(World& world, uint32 index, const Teleport& teleport) noexcept;
    // 같은 Actor를 기다리는 앞 요청을 끝낸다.
    void Supersede(ObjectHandle actor) noexcept;

    // 처음 필요할 때 World에 소스 제공자로 등록한다.
    Result<void> StartProviding(World& world) noexcept;
    void StopProviding() noexcept;

    ScriptAssetBridge* assets_ = nullptr;
    ScriptSession* session_ = nullptr;
    ScriptRequestTable requests_;
    // 부른 순서다.
    Array<Teleport> teleports_;
    Array<Wait> waits_;
    Array<Hold> holds_;
    usize heldCount_ = 0;
    // 소스 제공자로 등록한 World다(빌림). World가 끝나기 전에 비운다.
    World* providedWorld_ = nullptr;
};

} // namespace rocks
