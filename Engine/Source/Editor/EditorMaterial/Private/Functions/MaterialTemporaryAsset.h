#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/Object.h>
#include <Object/ObjectHandle.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 메모리에만 있는 에셋 하나다. 에셋 Registry에 살지만 패키지 목록과 색인에는 없으므로 저장·쿠킹·
// 참조 찾기에 나오지 않는다. 임시 머티리얼과 임시 인스턴스를 만드는 데 쓴다.
//
// 사용 예:
//   MaterialTemporaryAsset material(packages);
//   if (auto made = material.Make(id, GeneratedType<Material>::Id()); !made) { return made; }
//   auto filled = BuildFunctionPreviewMaterial(gather, function, material.Object());
//
// 수명: packages보다 먼저 부순다. 이 에셋을 가리키는 임시 에셋을 먼저 부순다. 소유 스레드 전용이다.
class MaterialTemporaryAsset final {
public:
    explicit MaterialTemporaryAsset(EditorPackageSet& packages) noexcept : packages_(packages) {
    }

    // 객체를 버린다. 아직 빌리고 있어 버리지 못하면 Error 로그를 남긴다.
    ~MaterialTemporaryAsset() noexcept;

    MaterialTemporaryAsset(const MaterialTemporaryAsset&) = delete;
    MaterialTemporaryAsset& operator=(const MaterialTemporaryAsset&) = delete;

    // type의 에셋을 id로 만든다. 같은 id의 열린 에셋이 있어도 된다. 오류: 이미 만들었으면
    // AlreadyExists, 만들기 실패.
    Result<void> Make(AssetId id, TypeId type) noexcept;

    // 객체를 버린다. 없으면 무동작이다. 오류: 아직 빌리고 있음 Busy(그대로 남는다), 할당 실패.
    Result<void> Discard() noexcept;

    // 만들지 않았으면 null이다.
    ObjectHandle Object() const noexcept {
        return object_;
    }

    AssetId Id() const noexcept {
        return id_;
    }

private:
    EditorPackageSet& packages_;
    RootRef<rocks::Object> package_;
    ObjectHandle object_{};
    AssetId id_{};
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
