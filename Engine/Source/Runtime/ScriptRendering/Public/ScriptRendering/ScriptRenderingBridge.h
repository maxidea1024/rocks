#pragma once

#include <Base/Types.h>
#include <Core/Containers/SlotArray.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <ScriptWorld/ScriptSession.h>
#include <SparksVm/VmHost.h>
#include <World/Materials/SceneMaterialRef.h>
#include <World/Textures/RenderTargetRef.h>

namespace rocks {

class RenderMaterialScene;
class RenderSceneSubsystem;
class ScriptAssetBridge;
class ScriptRuntime;

// `World.Rendering`(schema 타입 `RenderingSystem`)이 돌려주는 유지 자원의 schema ID다(엔진 클래스가
// 없는 host 값 타입이다). 함수의 ID는 `ScriptRendering.sparkbind.json5`에 있다.
inline constexpr Guid ScriptRenderTargetTypeId{0x53524e44ull, 0x5254475401ull};
inline constexpr Guid ScriptDynamicMaterialTypeId{0x53524e44ull, 0x444d415401ull};
// 스크립트가 동시에 쥘 수 있는 render target 수와 머티리얼 수의 상한이다(따로 센다). 넘는 획득은
// null과 Warning이다.
inline constexpr uint32 ScriptRenderingMaxHolds = 1u << 16;

// Sparks 렌더링 bridge다(Docs/Design/RenderTargetTexture 13장): ScriptSession 하나의 확장으로
// runtime에 `World.Rendering`의 host 정의 함수와 유지 자원 `RenderTarget`, `DynamicMaterial`을
// 넣는다. render target은 묶인 World의 RenderTargetScene이, 머티리얼은 RenderMaterialScene이
// 갖는다. 스크립트 값은 그 사용자 하나이고, 값이 끝나면 사용자를 뺀다.
//
// - `CreateRenderTarget(width, height, format)`: 2D render target을 만든다(UE
//   CreateRenderTarget2D). 스크립트 값이 첫 사용자다.
// - `OpenRenderTarget(asset)`: render target 에셋을 같은 타입의 값으로 연다. 그 뒤의 함수는 둘을
//   가리지 않는다.
// - `CreateMaterial(parent)`: 실행 중에 값을 바꾸는 머티리얼을 만든다(UE
//   CreateDynamicMaterialInstance).
// - `RenderTarget`: `Width`, `Height`, `IsReady`, `Resize`, `Clear`, `Draw(material)`(UE
//   DrawMaterialToRenderTarget). 연 에셋을 아직 읽는 중이면 `Clear`와 `Draw`는 기다리고 `Resize`는
//   하지 못한다. `IsReady`가 읽었는지를 답한다.
// - `DynamicMaterial`: `SetScalar`, `SetVector`, `SetTexture`, `SetRenderTarget`.
// - `SetCollectionScalar`, `SetCollectionVector`, `GetCollectionScalar`, `GetCollectionVector`,
//   `ResetCollection`, `IsCollectionReady`: 이 World의 파라미터 컬렉션 값이다(UE
//   SetScalarParameterValue 등, Docs/Design/MaterialSystem 9.8절). 컬렉션을 읽는 중이면 `Set`은
//   적어 두고 `Get`은 Warning 없이 null이다.
//
// 하지 못한 부름은 원인 Warning 한 줄이다. 만드는 함수는 null을 주고 나머지는 아무 일도 하지
// 않는다. 렌더 연결이 없는 World(전용 서버)에서도 만들고 값을 바꿀 수 있다. 그때 `Clear`, `Draw`,
// 에셋의 `Resize`는 Warning 없이 아무 일도 하지 않는다.
//
// 사용 예:
//   ScriptAssetBridge assets(&assetManager);
//   ScriptRenderingBridge rendering(assets);
//   (void)session.AddExtension(assets.Extension());      // 에셋 bridge 먼저
//   (void)session.AddExtension(rendering.Extension());   // session BindWorld 전에
//
// 사용 예(Sparks):
//   class RippleSurface : Actor {
//       var Target: RenderTarget? = null;
//       var Ripple: DynamicMaterial? = null;
//       on Enable() {
//           Target = World.Rendering.CreateRenderTarget(
//               256, 256, RenderTargetTextureFormat.RGBA16Float);
//           Ripple = World.Rendering.CreateMaterial(Asset("/Game/Effects/M_Ripple"));
//       }
//       fn Splash(strength: float) {
//           Ripple?.SetScalar("Strength", strength);
//           Target?.Draw(Ripple);
//           let weather: ParameterCollection = Asset("/Game/Effects/Weather");
//           let wind = World.Rendering.GetCollectionScalar(weather, "Wind") ?? 0.0;
//           World.Rendering.SetCollectionScalar(weather, "Wind", wind + strength);
//       }
//   }
//
// 수명: 에셋 bridge와 이 bridge는 session보다 오래 산다. 한 bridge는 session 하나 전용이다(다른
// session의 install은 InvalidArgument — 같은 session의 다시 묶기는 된다). 스레드: session과 같은
// 게임 스레드 전용이다.
class ROCKS_SCRIPTRENDERING_API ScriptRenderingBridge final {
public:
    // session 확장 이름이다(ScriptSessionExtension::name).
    static constexpr StringView ExtensionName = "ScriptRendering";

    // assets는 같은 session에 먼저 install해야 한다(아니면 install이 DependencyFailed다).
    explicit ScriptRenderingBridge(ScriptAssetBridge& assets) noexcept;
    ScriptRenderingBridge(const ScriptRenderingBridge&) = delete;
    ScriptRenderingBridge& operator=(const ScriptRenderingBridge&) = delete;

    // ScriptSession::AddExtension에 넘길 확장이다(context = 이 bridge).
    ScriptSessionExtension Extension() noexcept;

    // install한 session이다(아직 없으면 null).
    ScriptSession* Session() const noexcept {
        return session_;
    }

    // 이미 있는 target을 스크립트에 줄 `RenderTarget` 값으로 만든다. 값이 사용자 하나가 되고, 값이
    // 끝나면 빠진다. host 함수가 자기 render target을 돌려줄 때 부른다. 스크립트는 만든 것과 똑같이
    // 쓴다. 오류: 묶인 World에 렌더 장면이 없음 NotReady, 상한을 넘거나 할당에 실패하면
    // CapacityExceeded·OutOfMemory, 그 밖은 RenderTargetScene::AddUser와 같다.
    //
    // 사용 예(host 함수의 구현):
    //   auto value = rendering.HoldTarget(brush.OutputTarget());
    //   call.Refs()[0] = value ? value.Value() : 0;
    Result<uint64> HoldTarget(const RenderTargetRef& target) noexcept;

    // 다른 bridge의 host 함수가 받은 `RenderTarget?` 인자다. 스크립트 값이 없거나 이미 놓은 값이면
    // IsNull인 성공이다. 오류: 다른 종류의 값 TypeMismatch(계약 위반이므로 부른 쪽이 fault로
    // 끝낸다). 돌려준 참조는 사용자를 더하지 않는다. 부름이 끝난 뒤에도 쓰려면
    // RenderTargetScene::AddUser로 쥔다.
    //
    // 사용 예(host 함수의 구현):
    //   auto target = rendering.TargetOf(call.Refs()[1]);
    //   if (!target) { return sparks::VmFaultKind::ContractViolation; }
    //   if (!target.Value().IsNull()) { canvas.DrawTexture(target.Value(), ...); }
    Result<RenderTargetRef> TargetOf(uint64 value) const noexcept;

    // `DynamicMaterial?` 인자다. 규칙은 TargetOf와 같다. 머티리얼은 그 스크립트 값이 사는 동안만
    // 있다.
    Result<RuntimeMaterialId> MaterialOf(uint64 value) const noexcept;

    // 스크립트가 쥔 render target과 머티리얼의 수다(시험·진단).
    usize RenderTargetCount() const noexcept {
        return targets_.Size();
    }

    usize MaterialCount() const noexcept {
        return materials_.Size();
    }

    // Warning을 남기고 하지 못한 부름의 수다(시험·진단).
    uint64 Failures() const noexcept {
        return failures_;
    }

    // 확장 install이다(ScriptSessionInstall): host 정의 함수와 유지 자원 종류 둘을 등록한다. 다른
    // session이면 InvalidArgument, 에셋 bridge가 이 session에 없으면 DependencyFailed, 등록 실패는
    // 그 오류이고 reason에 영어 한 줄 사유를 남긴다.
    static Result<void> Install(void* context, ScriptSession& session, ScriptRuntime& runtime,
                                StringBuilderBase& reason) noexcept;

private:
    // host 정의 함수의 종류다(bind 값).
    enum class Function : uint8 {
        CreateRenderTarget,
        OpenRenderTarget,
        CreateMaterial,
        SetCollectionScalar,
        SetCollectionVector,
        GetCollectionScalar,
        GetCollectionVector,
        ResetCollection,
        IsCollectionReady,
        Width,
        Height,
        IsReady,
        Resize,
        Clear,
        Draw,
        SetScalar,
        SetVector,
        SetTexture,
        SetRenderTarget,
        Count
    };

    // 함수를 가진 schema 타입이다. Collections는 System의 함수 가운데 컬렉션 값을 다루는 것이다.
    enum class Owner : uint8 {
        System,
        Collections,
        RenderTarget,
        Material
    };

    struct FunctionInfo {
        Owner owner = Owner::System;
        Guid id;
        // 로그 이름과 그 멤버 이름이다.
        StringView name;
        StringView member;
        // 피연산자 서술자(Docs/Design/SparksVm 6a절)와 사람이 읽는 모양이다.
        StringView descriptor;
        StringView signature;
    };

    // 스크립트 값 하나가 쥔 render target이다. 에셋이면 쓴 크기를 함께 둔다(렌더 연결이 없으면
    // 지금 크기를 물을 곳이 없다).
    struct TargetHold {
        RenderTargetRef target;
        uint32 authoredWidth = 0;
        uint32 authoredHeight = 0;
    };

    static const FunctionInfo& InfoOf(Function function) noexcept;
    static Result<uint64> Bind(void* context, StringView name, StringView descriptor,
                               TypeId typeArgument, StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind Call(void* context, uint64 function,
                                    sparks::VmHostCall& call) noexcept;
    // 유지 자원 종류 둘의 생존 질의와 해제다.
    static bool IsTargetAlive(void* context, uint64 index) noexcept;
    static void ReleaseTarget(void* context, uint64 index) noexcept;
    static bool IsMaterialAlive(void* context, uint64 index) noexcept;
    static void ReleaseMaterial(void* context, uint64 index) noexcept;

    sparks::VmFaultKind CallCreate(Function function, sparks::VmHostCall& call) noexcept;
    sparks::VmFaultKind CallCollection(Function function, sparks::VmHostCall& call) noexcept;
    sparks::VmFaultKind CallTarget(Function function, sparks::VmHostCall& call) noexcept;
    sparks::VmFaultKind CallMaterial(Function function, sparks::VmHostCall& call) noexcept;
    // 만들어 쥔 값이다(실패는 원인을 남기고 0).
    uint64 CreateTarget(Span<const uint64> scalars, StringBuilderBase& why) noexcept;
    uint64 OpenTarget(AssetId asset, StringBuilderBase& why) noexcept;
    uint64 CreateMaterial(AssetId parent, StringBuilderBase& why) noexcept;
    // 에셋 값의 id다. 에셋 bridge의 값이 아니면 거짓이고 계약 위반이다.
    bool AssetArgument(Function function, uint64 value, AssetId& out) noexcept;
    // 유지 자원 인자다. null이거나 이미 놓은 값이면 out이 null이다. 다른 종류의 값이면 거짓이고
    // 계약 위반이다.
    bool TargetArgument(Function function, uint64 value, const TargetHold*& out) noexcept;
    bool MaterialArgument(Function function, uint64 value, const RuntimeMaterialId*& out) noexcept;

    // 묶인 World의 렌더 장면이다(없으면 null).
    RenderSceneSubsystem* Scene() const noexcept;
    RenderMaterialScene* Materials() const noexcept;
    // 하지 못한 부름을 센다(원인 Warning 한 줄).
    void Fail(Function function, StringView why) noexcept;

    ScriptAssetBridge* assets_ = nullptr;
    ScriptSession* session_ = nullptr;
    SlotArray<TargetHold> targets_;
    SlotArray<RuntimeMaterialId> materials_;
    uint64 failures_ = 0;
};

} // namespace rocks
