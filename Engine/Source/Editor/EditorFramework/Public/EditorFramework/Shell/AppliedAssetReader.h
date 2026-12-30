#pragma once

#include <AssetDatabase/EditorPackageStamp.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// 다른 창이 적용해야 보이는 에셋(머티리얼, 머티리얼 함수)을 적용한 판으로 읽는 길이다(Docs/Design/
// MaterialEditor 15.1절 MED118). ShellAppliedEdits가 구현한다. 편집기의 읽는 부분은 이 접면만 안다.
//
// 수명: 쓰는 쪽보다 오래 산다. 셸 UI 스레드 전용이다.
class AppliedAssetReader {
public:
    // asset의 적용한 판을 담은 임시 패키지다. null이면 열린 패키지가 적용한 판이다. 임시 패키지는
    // 읽기만 하고 그 에셋의 다음 적용·저장까지 산다. 그 대표 에셋의 Id()는 asset이다. 오류: 적용한
    // 상태를 알 수 없는 에셋 NotReady, 만들기 실패.
    //
    // 사용 예:
    //   auto applied = reader.OpenApplied(function);
    //   if (!applied) { ... 원인을 알린다 ... }
    //   const ObjectHandle package = applied.Value().IsNull() ? opened : applied.Value();
    virtual Result<ObjectHandle> OpenApplied(AssetId asset) noexcept = 0;

    // 적용한 판의 상태다. 적용하지 않은 편집이 바뀌어도 그대로이고, 적용하면 바뀐다. 적용이 없는
    // 에셋이면 StampEditorPackage와 같다.
    virtual EditorPackageStamp StampApplied(AssetId asset) const noexcept = 0;

protected:
    ~AppliedAssetReader() = default;
};

} // namespace rocks::editor
