#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <EditorBackend/Documents/FieldSuggestions.h>

namespace rocks::material {

class MaterialNodeCatalog;

} // namespace rocks::material

namespace rocks::editor {

class GraphSessionModel;

// 파라미터 노드의 group 칸에 그 머티리얼에 이미 있는 묶음 이름을
// 제안한다(Docs/Design/MaterialEditor 13.5절 MED73 — UE FMaterialExpressionParameterDetails). 이름
// 순이고 대소문자만 다른 이름은 하나다.
//
// 사용 예:
//   auto groups = UniquePtr<MaterialParameterGroups>::TryMake(allocator, allocator, model,
//   catalog); nodes.SetSuggestions(groups.Value().Get());
class MaterialParameterGroups final : public FieldSuggestions {
public:
    // catalog은 이 객체보다 오래 산다.
    MaterialParameterGroups(Allocator& allocator, SharedPtr<GraphSessionModel> model,
                            const material::MaterialNodeCatalog& catalog) noexcept;
    ~MaterialParameterGroups() noexcept;

    bool Offers(const Guid& field) const noexcept override;
    Result<void> List(const Guid& field, Array<String>& out) const noexcept override;

private:
    Allocator& allocator_;
    SharedPtr<GraphSessionModel> model_;
    const material::MaterialNodeCatalog& catalog_;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
