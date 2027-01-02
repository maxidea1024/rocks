#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Result.h>
#include <Core/Text/StringBuilder.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <ScriptGame/ScriptBridgeCatalog.h>
#include <ScriptWorld/ScriptSession.h>
#include <SparksVm/VmHost.h>

namespace rocks {

class ScreenCanvasComponent;
class ScriptRenderingBridge;
class ScriptRuntime;
class World;

// ScreenCanvasComponent에 `RenderTarget`과 `DynamicMaterial`을 받는 함수를 더하는 Sparks bridge다
// (Docs/Design/ScreenCanvas 12.4절). 모듈이 시작할 때 ScriptBridgeCatalog에 올리므로, 플러그인을 켠
// 게임은 아무것도 하지 않아도 된다.
//
// 사용 예(Sparks):
//   override fn ReceiveDrawScreen(info: ScreenDrawInfo): Result<void> {
//       DrawRenderTarget(Mirror, vec2(20.0, 20.0), vec2(256.0, 128.0), ScreenImageStyle());
//       DrawDynamicMaterial(Gauge, vec2(20.0, 160.0), vec2(256.0, 24.0), ScreenImageStyle());
//   }
//
// 스레드: session과 같은 게임 스레드 전용이다. 수명: 렌더링 bridge보다 짧고 session보다 길다.
class ROCKS_SCREENCANVASSCRIPT_API ScreenCanvasScriptBridge final : public ScriptSessionBridge {
public:
    // session 확장 이름이다.
    static constexpr StringView ExtensionName = "ScreenCanvasScript";

    // rendering은 같은 session에 먼저 install해야 한다(아니면 install이 DependencyFailed다).
    ScreenCanvasScriptBridge(Allocator& allocator, ScriptRenderingBridge& rendering) noexcept
        : allocator_(allocator), rendering_(rendering) {
    }

    // ScriptBridgeCatalog에 올리는 함수다.
    static Result<UniquePtr<ScriptSessionBridge>>
    Create(Allocator& allocator, const ScriptEngineBridges& engine) noexcept;

    ScriptSessionExtension Extension() noexcept override;

private:
    enum class Function : uint8 {
        DrawRenderTarget,
        DrawDynamicMaterial,
        DrawRenderTargetTriangles,
        DrawDynamicMaterialTriangles,
        PaintRenderTarget,
        Count
    };

    static Result<void> Install(void* context, ScriptSession& session, ScriptRuntime& runtime,
                                StringBuilderBase& reason) noexcept;
    static Result<uint64> Bind(void* context, StringView name, StringView descriptor,
                               TypeId typeArgument, StringBuilderBase& reason) noexcept;
    static sparks::VmFaultKind Call(void* context, uint64 function,
                                    sparks::VmHostCall& call) noexcept;

    sparks::VmFaultKind DrawImage(Function function, World& world, ObjectHandle receiver,
                                  sparks::VmHostCall& call) noexcept;
    sparks::VmFaultKind DrawTriangles(Function function, World& world, ObjectHandle receiver,
                                      sparks::VmHostCall& call) noexcept;
    // 수신자에 body(component)를 부른다. 없어졌으면 Warning이다.
    template <class Body>
    void WithComponent(Function function, World& world, ObjectHandle receiver,
                       Body&& body) noexcept;

    Allocator& allocator_;
    ScriptRenderingBridge& rendering_;
    ScriptSession* session_ = nullptr;
};

} // namespace rocks
