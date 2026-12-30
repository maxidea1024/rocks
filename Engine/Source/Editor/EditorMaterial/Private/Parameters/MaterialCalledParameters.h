#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../MaterialCalledFunctions.h"

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>

namespace rocks::nodegraph {

class GraphReadView;

} // namespace rocks::nodegraph

namespace rocks::editor {

struct MaterialParameterEntry;

// 부르는 함수 안의 파라미터 하나다(Docs/Design/MaterialEditor 15.9절).
struct MaterialCalledParameter {
    explicit MaterialCalledParameter(Allocator& allocator) noexcept
        : name(allocator), value(allocator), functionName(allocator) {
    }

    // 파라미터 노드를 가진 함수와 그 노드다. 함수 인스턴스를 부르면 그 바탕 함수다.
    AssetId function{};
    Guid node{};
    // 비어 있으면 이름 없는 파라미터다.
    String name;
    // 함수의 노드에 적힌 기본값의 글이다. 에셋이면 그 이름이고, 에셋이 없으면 비었다.
    String value;
    String functionName;
    int32 sortPriority = 0;
};

// 머티리얼이나 함수의 그래프가 부르는 함수의 파라미터를 모은다. 여러 번 부르는 함수도 한 번이고,
// 한 함수 안에서 이름과 종류가 같은 노드들은 첫 노드 하나다. 레이어 노드의 레이어(Layer Parameters
// 탭이 보인다)와 custom primitive data를 쓰는 파라미터는 뺀다.
//
// 수명: 재료는 이 객체보다 오래 산다. 소유 스레드 전용이다.
//
// 사용 예:
//   Array<MaterialCalledParameter> parameters(allocator);
//   if (auto read = called.Collect(view, parameters); !read) { return read; }
//   ... 프레임마다 if (called.HasChanges()) { 다시 모은다 }
class MaterialCalledParameters final {
public:
    MaterialCalledParameters(Allocator& allocator, const MaterialGraphSources& sources) noexcept
        : allocator_(allocator), sources_(sources), called_(allocator, sources) {
    }

    MaterialCalledParameters(const MaterialCalledParameters&) = delete;
    MaterialCalledParameters& operator=(const MaterialCalledParameters&) = delete;

    // view의 그래프가 부르는 함수의 파라미터를 out에 담는다(먼저 비운다). 함수 이름, sortPriority,
    // 파라미터 이름의 순서다. 읽지 못하는 함수는 Warning을 한 번 남기고 건너뛴다. 오류: 할당 실패.
    Result<void> Collect(const nodegraph::GraphReadView& view,
                         Array<MaterialCalledParameter>& out) noexcept;

    // 마지막 Collect 뒤에 읽은 함수나 에셋 색인이 바뀌었는지다.
    bool HasChanges() const noexcept {
        return called_.HasChanges();
    }

    // 모으지 못했을 때 지금의 에셋 색인까지 본 것으로 한다.
    void NoteFailed() noexcept {
        called_.NoteFailed();
    }

private:
    // 레이어 노드를 뺀 노드가 부르는 함수를 calls 뒤에 붙인다.
    Result<void> AppendCalls(const nodegraph::GraphReadView& view,
                             Array<AssetId>& calls) const noexcept;
    // owner의 그래프 view에 있는 파라미터를 out 뒤에 붙인다.
    Result<void> AppendParameters(const nodegraph::GraphReadView& view, AssetId owner,
                                  Array<MaterialCalledParameter>& out) noexcept;
    Result<void> AppendValue(const nodegraph::GraphReadView& view,
                             const MaterialParameterEntry& entry, String& out) const noexcept;

    Allocator& allocator_;
    MaterialGraphSources sources_;
    MaterialCalledFunctions called_;
};

// 두 목록이 같은 줄을 같은 차례로 보이는지다.
bool SameMaterialCalledParameters(Span<const MaterialCalledParameter> left,
                                  Span<const MaterialCalledParameter> right) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
