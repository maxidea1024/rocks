#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/StringBuilder.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <ScreenCanvasScript/ScreenCanvasScriptBridge.h>
#include <ScriptAssets/ScriptAssetBridge.h>
#include <ScriptRendering/ScriptRenderingBridge.h>
#include <ScriptRuntime/ScriptRuntime.h>
#include <ScriptWorld/ScriptSession.h>
#include <TestSupport/Test.h>

using namespace rocks;

// 렌더링 bridge가 같은 session에 먼저 없으면 까닭을 남기고 아무것도 더하지 않는다. 함수의 동작은
// ScreenCanvasComponentTests가 본다(Docs/Design/ScreenCanvas 12.5절).
TEST(ScreenCanvasScript_NeedsRenderingBridge) {
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ObjectRegistry objects(allocator, types, {0x53435342, 1});
    {
        ScriptRuntime runtime(allocator, objects, objects.OwnerAccess());
        ScriptAssetBridge assets(nullptr);
        ScriptRenderingBridge rendering(assets);
        ScreenCanvasScriptBridge bridge(allocator, rendering);
        ScriptSession session(allocator);
        const ScriptSessionExtension extension = bridge.Extension();
        StringBuilder<256> reason(allocator);
        CHECK(extension.install(extension.context, session, runtime, reason).Error() ==
              ErrorCode::DependencyFailed);
        CHECK(reason.View().Contains("needs the script rendering bridge installed first"));
        CHECK(runtime.Host().HostFunctionCount() == 0);
    }

    CHECK(objects.Shutdown(objects.OwnerAccess()));
}
