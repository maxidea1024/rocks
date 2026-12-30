#pragma once

#include <Base/Types.h>
#include <Core/Guid.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <ScriptWorld/ScriptSession.h>
#include <SparksVm/VmHost.h>

namespace rocks {

class ScriptRenderingBridge;
class ScriptRuntime;

// `TerrainBrush.Input()`과 `TerrainBrush.Output()`의 FunctionId다(ScriptTerrain.sparkbind.json5).
inline constexpr Guid ScriptBrushInputFunctionId{0x53545242ull, 0x494e505401ull};
inline constexpr Guid ScriptBrushOutputFunctionId{0x53545242ull, 0x4f55545001ull};

// 스크립트 지형 brush의 Sparks bridge다(Docs/Design/Terrain 18.8절). ScriptSession 하나의 확장으로
// runtime에 두 함수를 넣는다. 둘 다 brush의 `ReceiveRenderLayer` 안에서만 값을 주고, 밖에서는
// Warning과 null이다. 게임은 brush를 부르지 않으므로 늘 null이다.
//
// - `Input()`: 지금 지형의 값이다(UE RenderLayer의 InCombinedResult). 그리면 그 부름이 실패한다.
// - `Output()`: 결과를 그릴 곳이다. 이미 Input과 같은 값이 들어 있으므로 바꿀 자리만 그린다.
//
// 받은 값은 필드에 담아 머티리얼에 넘긴다. 다음 부름에서는 다른 render target일 수 있으므로 부를
// 때마다 다시 받는다.
//
// 사용 예(Sparks):
//   override fn ReceiveRenderLayer(layer: TerrainBrushLayer): Result<void> {
//       InputTarget = Input();
//       OutputTarget = Output();
//       Material?.SetRenderTarget("Input", InputTarget);
//       OutputTarget?.Draw(Material);
//   }
//
// 사용 예:
//   ScriptTerrainBridge terrain(rendering);              // rendering은 ScriptRenderingBridge
//   (void)session.AddExtension(rendering.Extension());   // 렌더링 bridge 먼저
//   (void)session.AddExtension(terrain.Extension());     // session BindWorld 전에
//
// 수명: 렌더링 bridge와 이 bridge는 session보다 오래 산다. 한 bridge는 session 하나 전용이다(다른
// session의 install은 InvalidArgument). 스레드: session과 같은 게임 스레드 전용이다.
class ROCKS_SCRIPTTERRAIN_API ScriptTerrainBridge final {
public:
    // session 확장 이름이다(ScriptSessionExtension::name).
    static constexpr StringView ExtensionName = "ScriptTerrain";

    // rendering은 같은 session에 먼저 install해야 한다(아니면 install이 DependencyFailed다).
    explicit ScriptTerrainBridge(ScriptRenderingBridge& rendering) noexcept;
    ScriptTerrainBridge(const ScriptTerrainBridge&) = delete;
    ScriptTerrainBridge& operator=(const ScriptTerrainBridge&) = delete;

    // ScriptSession::AddExtension에 넘길 확장이다(context = 이 bridge).
    ScriptSessionExtension Extension() noexcept;

    // 확장 install이다(ScriptSessionInstall). 실패하면 reason에 영어 한 줄 사유를 남긴다.
    static Result<void> Install(void* context, ScriptSession& session, ScriptRuntime& runtime,
                                StringBuilderBase& reason) noexcept;

private:
    // host 정의 함수의 종류다(bind 값).
    enum class Function : uint8 {
        Input,
        Output,
        Count
    };

    static StringView NameOf(Function function) noexcept;
    static Result<uint64> Bind(void* context, StringView name, StringView descriptor,
                               TypeId typeArgument, StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind Call(void* context, uint64 function,
                                    sparks::VmHostCall& call) noexcept;

    ScriptRenderingBridge* rendering_ = nullptr;
    ScriptSession* session_ = nullptr;
};

} // namespace rocks
