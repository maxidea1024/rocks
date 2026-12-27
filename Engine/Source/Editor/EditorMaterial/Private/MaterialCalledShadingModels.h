#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MaterialCalledFunctions.h"

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <MaterialSchema/MaterialOutputPins.h>
#include <Object/AssetId.h>

namespace rocks::editor {

// 머티리얼 그래프가 부르는 함수 안의 Shading Model 노드가 고른 것을 모은다(Docs/Design/
// MaterialEditor 8.2절 MEP8 — UE UMaterial::RebuildShadingModelField). 레이어와 혼합 함수, 함수가
// 다시 부르는 함수도 본다. 부르는 함수와 그 내용이 그대로면 앞의 답을 쓴다.
//
// 수명: 재료는 이 객체보다 오래 산다. 소유 스레드 전용이다.
//
// 사용 예:
//   auto models = called.Collect(view);
//   if (!models) { return models; }
//   ... 프레임마다 if (called.HasChanges()) { 다시 모은다 }
class MaterialCalledShadingModels final {
public:
    // shadingModelType은 Shading Model 노드의 종류 이름이다.
    MaterialCalledShadingModels(Allocator& allocator, const MaterialGraphSources& sources,
                                Name shadingModelType) noexcept
        : allocator_(allocator), called_(allocator, sources), shadingModelType_(shadingModelType),
          calls_(allocator) {
    }

    MaterialCalledShadingModels(const MaterialCalledShadingModels&) = delete;
    MaterialCalledShadingModels& operator=(const MaterialCalledShadingModels&) = delete;

    // view의 그래프가 부르는 함수들의 shading model이다. view의 노드는 세지 않는다. 열 수 없는
    // 함수는 Warning을 한 번 남기고 건너뛴다. 오류: 함수 안의 Shading Model 노드 속성(CorruptData),
    // 할당 실패.
    Result<material::MaterialShadingModelSet>
    Collect(const nodegraph::GraphReadView& view) noexcept;

    // 마지막 Collect 뒤에 읽은 함수나 에셋 색인이 바뀌었는지다.
    bool HasChanges() const noexcept {
        return isCollected_ && called_.HasChanges();
    }

private:
    Result<void> Walk(Span<const AssetId> first,
                      material::MaterialShadingModelSet& models) noexcept;

    Allocator& allocator_;
    MaterialCalledFunctions called_;
    Name shadingModelType_;
    // 마지막 답과 그때 그래프가 바로 부르던 함수다.
    Array<AssetId> calls_;
    material::MaterialShadingModelSet models_;
    ErrorCode error_ = ErrorCode::None;
    bool isCollected_ = false;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
