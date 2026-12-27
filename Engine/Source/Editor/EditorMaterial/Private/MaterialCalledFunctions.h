#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/EditorPackageStamp.h>
#include <Core/Containers/Array.h>
#include <Core/Delegate.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::nodegraph {

class GraphReadView;
struct GraphNode;
class NodeTypeRegistry;

} // namespace rocks::nodegraph

namespace rocks::editor {

class AppliedAssetReader;
class MaterialNodeAssets;

// 머티리얼 그래프를 함수까지 들여다볼 때 쓰는 재료다.
struct MaterialGraphSources {
    MaterialNodeAssets& assets;
    EditorPackageSet& packages;
    const AssetIndex& index;
    const material::MaterialNodeCatalog& catalog;
    const nodegraph::NodeTypeRegistry& registry;
    // 적용한 판의 상태를 본다(없으면 열린 판). assets도 같은 판을 읽는다.
    const AppliedAssetReader* applied = nullptr;
};

// 머티리얼 그래프가 부르는 함수를 찾아 그 그래프를 읽고, 읽은 함수가 바뀌었는지를 안다
// (Docs/Design/MaterialEditor 13.5절 MED75·13.6절 MED84). 저장하지 않은 편집도 읽는다. 레이어
// 노드의 레이어와 혼합 함수도 부르는 것이다.
//
// 수명: 재료는 이 객체보다 오래 산다. 소유 스레드 전용이다.
//
// 사용 예:
//   functions.Begin();
//   Array<AssetId> calls(allocator);
//   if (auto found = functions.AppendCalls(view, calls); !found) { return found; }
//   for (usize next = 0; next < calls.Size(); ++next) {
//       auto read = functions.Read(calls[next], [&](const GraphReadView& inner) { ... });
//   }
//   ... 프레임마다 if (functions.HasChanges()) { 다시 한다 }
class MaterialCalledFunctions final {
public:
    using Reader = Delegate<Result<void>(const nodegraph::GraphReadView&)>;

    MaterialCalledFunctions(Allocator& allocator, const MaterialGraphSources& sources) noexcept
        : allocator_(allocator), sources_(sources), seen_(allocator), logged_(allocator) {
    }

    MaterialCalledFunctions(const MaterialCalledFunctions&) = delete;
    MaterialCalledFunctions& operator=(const MaterialCalledFunctions&) = delete;

    // 새로 훑기 시작한다. 이 뒤에 읽는 함수와 지금의 에셋 색인이 HasChanges의 기준이다.
    void Begin() noexcept;

    // view의 노드가 부르는 함수를 노드마다 하나씩 out 뒤에 붙인다(겹칠 수 있다). 속성을 읽지 못하는
    // 노드는 건너뛴다. 오류: 할당 실패.
    Result<void> AppendCalls(const nodegraph::GraphReadView& view,
                             Array<AssetId>& out) const noexcept;

    // node가 부르는 함수를 out 뒤에 붙인다(레이어 노드면 여럿이다). 오류: 할당 실패, 속성 Record
    // 오류.
    Result<void> AppendNodeCalls(const nodegraph::GraphNode& node,
                                 Array<AssetId>& out) const noexcept;

    // function의 그래프를 reader에 준다(부르는 동안만 유효하다). 함수를 열 수 없으면 Warning을 한
    // 번 남기고 거짓이다. 오류: 할당 실패, reader의 오류.
    Result<bool> Read(AssetId function, const Reader& reader) noexcept;

    // Begin 뒤에 읽은 함수나 에셋 색인이 바뀌었는지다.
    bool HasChanges() const noexcept;

    // 훑지 못했을 때 지금의 에셋 색인까지 본 것으로 한다. 그 뒤에 바뀐 것만 HasChanges가 알린다.
    void NoteFailed() noexcept;

private:
    Result<void> ReadGraph(AssetId function, const Reader& reader, bool& opened) noexcept;
    Result<void> Track(AssetId asset) noexcept;
    EditorPackageStamp Stamp(AssetId asset) const noexcept;

    Allocator& allocator_;
    MaterialGraphSources sources_;
    // 읽은 함수의 그때 상태다.
    Array<EditorPackageStamp> seen_;
    uint64 seenIndex_ = 0;
    // 읽지 못한다고 이미 알린 함수다.
    Array<AssetId> logged_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
