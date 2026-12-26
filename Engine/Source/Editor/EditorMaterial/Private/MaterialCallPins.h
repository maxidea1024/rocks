#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/EditorPackageStamp.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks::editor {

class GraphViewModel;
class MaterialNodeAssets;

// 열린 그래프의 함수 호출 노드를 부르는 함수의 지금 입출력에 맞춘다(Docs/Design/MaterialEditor
// 15.1절 MED110 — UE UMaterialExpressionMaterialFunctionCall::UpdateFromFunctionResource). 그래프를
// 연 뒤 처음 한 번, 그리고 부르는 함수가 바뀔 때마다 본다. 달라진 노드가 있으면 undo 하나인 편집을
// 한다. 사용자가 그 편집을 되돌리면 함수가 다시 바뀔 때까지 그대로 둔다.
//
// 다른 창에서 고치고 적용하지 않은 함수는 적용할 때까지 기다린다(MED118).
//
// 수명: packages와 assets는 이 객체보다 오래 산다. 소유 스레드 전용이다.
//
// 사용 예:
//   if (callPins.HasWork(revision)) {
//       const Result<usize> fixed = callPins.Update(*model, revision);
//       if (fixed && fixed.Value() != 0) { ... 고친 노드의 수를 알린다 ... }
//   }
class MaterialCallPins final {
public:
    using UnappliedCheck = Delegate<bool(AssetId)>;

    struct Sources {
        EditorPackageSet& packages;
        MaterialNodeAssets& assets;
    };

    MaterialCallPins(Allocator& allocator, const Sources& sources) noexcept
        : allocator_(allocator), sources_(sources), watched_(allocator) {
    }

    MaterialCallPins(const MaterialCallPins&) = delete;
    MaterialCallPins& operator=(const MaterialCallPins&) = delete;

    // 에셋에 적용하지 않은 편집이 있는지 묻는다(묶지 않으면 늘 거짓으로 본다).
    void SetUnappliedCheck(UnappliedCheck&& check) noexcept {
        isUnapplied_ = Move(check);
    }

    // revision인 문서에 Update가 할 일이 있는가다.
    bool HasWork(uint64 revision) const noexcept;

    // 호출 노드를 맞추고 고친 노드의 수를 준다. 고칠 수 있는 모델이고 끄는 중이 아닐 때 부른다.
    // revision은 model이 보이는 문서의 지금 revision이다. 함수를 읽지 못하면 Warning을 남기고 그
    // 노드를 그대로 둔다(함수가 바뀌면 다시 본다). 오류: 모델을 읽거나 고치지 못함, 할당 실패 —
    // 같은 revision에서 되풀이하지 않는다.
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

    bool IsHeld(const WatchedFunction& watched) const noexcept;
    bool HasChanges(const WatchedFunction& watched) const noexcept;
    bool IsReady(const WatchedFunction& watched) const noexcept;
    // 모델이 부르는 함수만 남기고 새 함수를 더한다.
    Result<void> Collect(GraphViewModel& model) noexcept;
    Result<void> ReadChain(WatchedFunction& watched) noexcept;

    Allocator& allocator_;
    Sources sources_;
    UnappliedCheck isUnapplied_{};
    Array<WatchedFunction> watched_;
    // 부르는 함수를 모은 문서 revision이다(0은 아직 모으지 않았다).
    uint64 seenRevision_ = 0;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
