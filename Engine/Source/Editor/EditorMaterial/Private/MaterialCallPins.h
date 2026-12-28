#pragma once

#include "MaterialNodeAssets.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageStamp.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

class AppliedAssetReader;
class GraphViewModel;

// 열린 그래프의 함수 호출 노드를 부르는 함수의 지금 입출력에 맞춘다(Docs/Design/MaterialEditor
// 15.1절 MED110 — UE UMaterialExpressionMaterialFunctionCall::UpdateFromFunctionResource). Layer
// Stack의 입력도 쓸 수 있는 레이어와 혼합에 맞춘다(15.9절 — UE ResolveLayerInputs). 그래프를
// 연 뒤 처음 한 번, 새 호출 노드가 생길 때(붙여 넣기), 그리고 부르는 함수가 바뀔 때마다 본다.
// 달라진 노드가 있으면 undo 하나인 편집을 한다. 노드마다 마지막으로 맞춘 입출력을 기억하므로,
// 사용자가 그 편집을 되돌리면 함수의 입출력이 다시 바뀔 때까지 그대로 둔다(함수를 저장하는 것은
// 바뀐 것이 아니다).
//
// 다른 창에서 고치고 적용하지 않은 함수는 적용한 판에 맞춘다(MED118 — MaterialNodeAssets가 읽는다).
//
// 수명: Sources가 가리키는 것은 이 객체보다 오래 산다. 소유 스레드 전용이다.
//
// 사용 예:
//   if (callPins.HasWork(revision)) {
//       const Result<usize> fixed = callPins.Update(*model, revision);
//       if (fixed && fixed.Value() != 0) { ... 고친 노드의 수를 알린다 ... }
//   }
class MaterialCallPins final {
public:
    struct Sources {
        EditorPackageSet& packages;
        MaterialNodeAssets& assets;
        // 적용한 판의 상태를 본다(없으면 열린 판).
        const AppliedAssetReader* applied = nullptr;
    };

    MaterialCallPins(Allocator& allocator, const Sources& sources) noexcept
        : allocator_(allocator), sources_(sources), watched_(allocator), handled_(allocator),
          failedStamps_(allocator) {
    }

    MaterialCallPins(const MaterialCallPins&) = delete;
    MaterialCallPins& operator=(const MaterialCallPins&) = delete;

    // revision인 문서에 Update가 할 일이 있는가다.
    bool HasWork(uint64 revision) const noexcept;

    // 호출 노드를 맞추고 고친 노드의 수를 준다. 고칠 수 있는 모델이고 끄는 중이 아닐 때 부른다.
    // revision은 model이 보이는 문서의 지금 revision이다. 함수를 읽지 못하면 Warning을, 고칠 수
    // 없는 노드가 있으면 Error를 남기고 그 노드만 그대로 둔다(함수가 바뀌면 다시 본다). 다른
    // 편집이 열려 있으면 아무것도 하지 않고 다음에 다시 한다(HasWork가 참으로 남는다). 오류:
    // 모델을 읽지 못함, 할당 실패 — 문서와 부르는 함수가 그대로면 되풀이하지 않는다.
    Result<usize> Update(GraphViewModel& model, uint64 revision) noexcept;

private:
    // 부르는 함수 하나다. chain은 함수 인스턴스면 그 부모까지다.
    struct WatchedFunction {
        explicit WatchedFunction(Allocator& allocator) noexcept : chain(allocator) {
        }

        AssetId function{};
        Array<EditorPackageStamp> chain;
        // 아직 맞춰 보지 않았다.
        bool isDue = true;
    };

    // 맞춰 본 호출과 그때 쓰던 함수들, 그 함수들의 입출력이다. 둘 다 가리는 값으로만 견준다.
    struct HandledCall {
        Guid graph{};
        Guid node{};
        uint64 functions = 0;
        uint64 signature = 0;
    };

    EditorPackageStamp Stamp(AssetId asset) const noexcept;
    bool HasChanges(const WatchedFunction& watched) const noexcept;
    // 모델이 쓰는 함수만 남기고 새 함수를 더한다. 새 호출이 있는 함수도 다시 맞춰 본다.
    Result<void> Collect(GraphViewModel& model) noexcept;
    Result<void> ReadChain(WatchedFunction& watched) noexcept;
    HandledCall* FindHandled(const MaterialNodeAssets::FunctionCall& call) noexcept;
    Result<void> Remember(const MaterialNodeAssets::CallPins& pins) noexcept;
    Result<usize> UpdateDue(GraphViewModel& model) noexcept;
    // 부르는 함수의 지금 판과 함께 실패를 적는다.
    void RememberFailure(uint64 revision) noexcept;

    // Rewrite가 한 일이다.
    enum class RewriteOutcome : uint8 {
        Done,
        Refused,
        Busy
    };
    // fixes의 노드를 편집 하나로 고친다. 오류: 할당 실패.
    Result<RewriteOutcome> Rewrite(GraphViewModel& model,
                                   Span<const MaterialNodeAssets::CallPins> fixes) noexcept;

    Allocator& allocator_;
    Sources sources_;
    Array<WatchedFunction> watched_;
    // 지운 노드의 것도 남긴다(지우기를 되돌려도 같은 노드다).
    Array<HandledCall> handled_;
    // 아직 맞춰 보지 않은 호출이 있다. 함수를 고르지 않은 Layer Stack은 watched_에 없다.
    bool hasNewCalls_ = false;
    // 부르는 함수를 모은 문서 revision이다(0은 아직 모으지 않았다).
    uint64 seenRevision_ = 0;
    // 오류로 멈춘 문서 revision이다(0은 없다).
    uint64 failedRevision_ = 0;
    // 그때 부르던 함수의 판이다.
    Array<EditorPackageStamp> failedStamps_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
