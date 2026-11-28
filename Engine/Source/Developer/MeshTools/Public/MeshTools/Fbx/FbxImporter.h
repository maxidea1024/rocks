#pragma once

#include <AssetDatabase/AssetImporter.h>
#include <MeshTools/Fbx/FbxAssetKind.h>

namespace rocks {

// FBX 원본 하나를 고정된 출력 타입으로 변환한다. 등록 토큰이 살아 있는 동안 호스트가 이 객체를
// 소유한다. .fbx 기본은 정적 메시다. 스킨·애니메이션은 이름으로 고른다. Import는 문맥 소유
// 스레드에서만 호출하며 실패 시 AssetService가 출력을 정리한다.
class ROCKS_MESHTOOLS_API FbxImporter final : public AssetImporter {
public:
    explicit FbxImporter(FbxAssetKind kind) noexcept;

    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    Result<void> Import(AssetImportContext& context) noexcept override;

private:
    AssetImporterInfo info_;
    FbxAssetKind kind_;
};

} // namespace rocks
