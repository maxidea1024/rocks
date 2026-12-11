#pragma once

#include <ModuleLoader/ModuleLoader.h>

#include "ModuleManifest.h"

#include <Core/Move.h>

// 시험이 로더의 현재 묶음을 바꾸는 모듈 내부 접근점이다. 현재 묶음은 단계 실행(StartPhase, ML1)이
// 정하는데 ML0에는 단계 실행이 없으므로, 묶음별 종료 시험은 이 접근점으로 묶음을 바꾼다. 공개 API에
// 두면 호출자가 단계와 어긋난 묶음을 만들 수 있으므로 Tests/ 소스만 include한다(정책 검사
// test-access-include).
namespace rocks::detail {

struct ModuleLoaderTestAccess {
    static void SetCurrentGroup(ModuleLoader& loader, ModuleGroup group) noexcept {
        loader.currentGroup_ = group;
    }

    // 정적 표 로더에 해석만 한(라이브러리를 열지 않은) 실행 파일 manifest를 준다. 붙이기의 해석·
    // 플러그인 대조 단계(Prepare 전)와 ManifestPluginName을 OS 적재 없이 시험한다. 표는 그대로다.
    static void SetManifest(ModuleLoader& loader, UniquePtr<ModuleManifestData> manifest) noexcept {
        loader.manifest_ = Move(manifest);
    }
};

} // namespace rocks::detail
