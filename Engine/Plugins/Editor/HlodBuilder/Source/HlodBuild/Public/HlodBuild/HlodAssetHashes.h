#pragma once

#include <Base/Types.h>
#include <Core/Containers/HashMap.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetIndex;
namespace platform {
class FileSystem;
}

// 굽는 결과를 정하는 에셋의 내용 해시다(Docs/Design/Hlod 3.5절 "내용 해시"). 파일 하나의 해시로는
// 모자라, 그 에셋이 내용을 빌리는 에셋까지 센다. 한 번 구한 것은 간직하므로 굽기 한 번에 하나를
// 쓴다.
//
// 예:
//   HlodAssetHashes hashes(allocator, files, index);
//   auto shape = hashes.Mesh(source.mesh);
//   if (!shape) { ... 그 셀은 HlodSourceMissing이다 ... }
//
// 오류: 그 에셋이나 따라간 에셋이 색인에 없음 NotFound, 같은 id의 파일이 둘 AlreadyExists, 파일을
// 읽지 못함, 할당 실패. 색인을 쓰는 스레드에서만 부른다.
class ROCKS_HLODBUILD_API HlodAssetHashes final {
public:
    // files와 index는 이 객체보다 오래 산다.
    HlodAssetHashes(Allocator& allocator, platform::FileSystem& files, AssetIndex& index) noexcept;

    // 메시의 모양이다. Build 의존만 따라간다(높이 그림, 조립 메시의 부품). 슬롯의 머티리얼은 들지
    // 않는다.
    Result<ContentHash> Mesh(const AssetId& mesh) noexcept;

    // 머티리얼을 평가한 결과를 정하는 것이다. Hard와 Build 의존을 따라간다(부모, 텍스처, 함수).
    Result<ContentHash> Material(const AssetId& material) noexcept;

    // Mesh로 구한 뒤로 그 파일들이 그대로인지다. 다른 프로세스가 저장한 것도 안다. 바뀌지 않은
    // 파일은 다시 읽지 않는다. Mesh로 구한 적이 없으면 참이다. 오류: Mesh와 같다.
    Result<bool> IsMeshUnchanged(const AssetId& mesh) noexcept;

private:
    using Known = HashMap<AssetId, ContentHash, SeededHash<AssetId>>;

    Result<ContentHash> Closure(const AssetId& asset, uint32 kinds, Known& known) noexcept;

    Allocator& allocator_;
    platform::FileSystem& files_;
    AssetIndex& index_;
    Known meshes_;
    Known materials_;
};

} // namespace rocks
