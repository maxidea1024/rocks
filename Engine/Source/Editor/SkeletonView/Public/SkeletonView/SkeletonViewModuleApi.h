#pragma once

#include <Core/Module/ModuleImplementation.h>

namespace rocks::editor {

class RelatedAssetHistory;

// SkeletonView 모듈의 공개 이음이다(Docs/Design/MeshEditor 20.2절 MXD41). 메시 편집기와 애니메이션
// 편집기 모듈이 로더의 Find로 얻는다. UI 스레드 전용이다.
//
// 사용 예(에셋 편집기 모듈의 Startup):
//   auto* skeletons =
//       context.Loader().Find<SkeletonViewModuleApi>(SkeletonViewModuleApi::ModuleName);
class SkeletonViewModuleApi : public ModuleImplementation {
public:
    static constexpr const char* ModuleName = "SkeletonView";

    // 관련 에셋 줄이 함께 쓰는 기록이다. 모듈을 내릴 때까지 산다.
    virtual RelatedAssetHistory& RelatedAssets() noexcept = 0;
};

} // namespace rocks::editor
