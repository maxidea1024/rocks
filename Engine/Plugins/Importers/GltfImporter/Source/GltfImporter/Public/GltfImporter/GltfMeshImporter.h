#pragma once

#include <AssetDatabase/AssetImporter.h>

namespace rocks {

// 소유 스레드에서 사용하며 등록 토큰보다 오래 살아야 한다. 변환 실패는 문맥에 보고한다.
class ROCKS_GLTFIMPORTER_API GltfMeshImporter final : public AssetImporter {
public:
    explicit GltfMeshImporter(bool skinned = false) noexcept;
    const AssetImporterInfo& Info() const noexcept override {
        return info_;
    }

    Result<void> Import(AssetImportContext& context) noexcept override;
    // 스킨이 있으면 스킨 메시 임포터를, 문서가 가리키는 외부 파일을 함께
    // 답한다(Docs/Design/MeshEditor 10.12절 4·5).
    Result<void> Inspect(const AssetImportSource& source,
                         AssetImportInspection& out) noexcept override;

private:
    AssetImporterInfo info_;
};

} // namespace rocks
