#pragma once

#include <AssetDatabase/EditorPackageSet.h>
#include <Object/ObjectRegistry.h>
#include <StaticLighting/LevelLightingData.generated.h>
#include <StaticLighting/LevelLightingData.h>

namespace rocks::bake_publish {

// 구운 조명 자료 id를 열어 fn(const LevelLightingData&, const EditorPackageInfo&)을 한 번 부른다.
// 열 수 없거나 다른 에셋이면 부르지 않는다. 연 패키지를 닫지 않으므로 부르는 쪽이
// EditorPackageSet::CloseTemporary로 닫는다. 실패: OutOfMemory.
template <class Fn>
Result<void> VisitLightingData(EditorPackageSet& packages, AssetId id, Fn&& fn) noexcept {
    auto package = packages.Open(id);
    if (!package) {
        return package.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Result<void>::Success();
    }

    auto object = packages.Registry().FindChild(packages.Access(), package.Value(), "");
    if (!object) {
        return object.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Result<void>::Success();
    }

    auto borrowed =
        packages.Registry().Resolve<LevelLightingData>(packages.Access(), object.Value());
    if (!borrowed) {
        return borrowed.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Result<void>::Success();
    }

    auto data = borrowed.Value().Get();
    if (data) {
        fn(static_cast<const LevelLightingData&>(*data.Value()), *packages.Find(id));
    }

    return Result<void>::Success();
}

} // namespace rocks::bake_publish
