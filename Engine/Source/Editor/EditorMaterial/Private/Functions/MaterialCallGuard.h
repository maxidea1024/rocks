#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../MaterialCalledFunctions.h"
#include "../MaterialNodeAssets.h"

#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks::nodegraph {

struct GraphFragment;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 함수 창이 자기를 다시 부르게 될 함수를 받지 않게 한다(Docs/Design/MaterialEditor 15.2절 MED111 —
// UE UMaterialFunctionInterface::IsDependent). 다른 창에서 아직 적용하지 않은 그래프도 본다. 두
// 창에서 서로를 부르게 만드는 일을 막기 위해서다.
//
// 사용 예:
//   MaterialCallGuard guard(allocator, sources);   // sources.edited가 이 창의 함수다
//   nodeAssets.SetCallGuard(&guard);
//   if (auto back = guard.CallsBack(candidate); back && back.Value()) { ... 거절한다 ... }
//
// 수명: 재료는 이 객체보다 오래 산다. 소유 스레드 전용이다.
class MaterialCallGuard final {
public:
    // sources.assets 대신 자기 것으로 읽는다. edited는 이 창이 고치는 함수다.
    MaterialCallGuard(Allocator& allocator, const MaterialNodeAssets::Sources& sources,
                      const nodegraph::NodeTypeRegistry& registry) noexcept;

    MaterialCallGuard(const MaterialCallGuard&) = delete;
    MaterialCallGuard& operator=(const MaterialCallGuard&) = delete;

    // candidate가 고치는 함수이거나, 부르는 함수를 따라가면 고치는 함수에 닿는지다. 고치는 함수의
    // 인스턴스도 닿는 것이다. 열지 못하는 함수는 더 따라가지 않는다(Warning). 오류: 할당 실패.
    Result<bool> CallsBack(AssetId candidate) noexcept;

    // CallsBack이 참이면 DependencyFailed로 거절하고 TakeRefusal이 한 번 참이 된다. 오류: 할당
    // 실패.
    Result<void> Check(AssetId candidate) noexcept;

    // 앞의 확인 뒤에 거절한 것이 있는지다. 읽으면 지운다(창이 까닭을 알린다).
    bool TakeRefusal() noexcept;

    // view의 노드가 부르는 것 가운데 고치는 함수에 닿는 첫 함수다(없으면 null). undo로도 생길 수
    // 있어 적용하기 전에 본다. 오류: 할당 실패.
    Result<AssetId> FindCycle(const nodegraph::GraphReadView& view) noexcept;

    // 붙일 조각에서 고치는 함수에 닿는 호출 노드와 그 연결을 뺀다(UE CanPasteHere). 뺀 수를
    // 주고, 뺀 것이 있으면 TakeRefusal이 한 번 참이 된다. 오류: 할당 실패(조각은 일부만 빠져 있을
    // 수 있다).
    Result<usize> RemoveCycles(nodegraph::GraphFragment& fragment) noexcept;

private:
    Allocator& allocator_;
    AssetId edited_{};
    // 적용하지 않은 판을 읽는다.
    MaterialNodeAssets assets_;
    MaterialCalledFunctions functions_;
    bool refused_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
