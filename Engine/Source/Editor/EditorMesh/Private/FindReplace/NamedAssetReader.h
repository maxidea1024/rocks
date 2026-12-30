#pragma once

#include "NameTextTable.h"
#include "NamedAsset.h"

#include <AnimationTools/AnimationNameEditing.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class EditorPackageSet;
class NamePool;
struct AssetIndexEntry;
struct EditorPackageInfo;

} // namespace rocks

namespace rocks::editor {

// 에셋에 든 커브·이벤트·동기 마커의 이름을 읽는다(Docs/Design/MeshEditor 17.12절 MX9h2 4). 닫힌
// 패키지는 색인의 태그를 읽어 열지 않고, 열린 패키지는 지금 객체를 읽는다. 소유 스레드 전용이다.
//
// 사용 예:
//   NamedAssetReader reader(allocator, packages, texts);
//   NamedAsset asset(allocator);
//   if (auto read = reader.ReadIndexed(entry, AnimationNameKind::Curve, asset); !read) { ... }
//   if (asset.HoldsNames()) { ... }
class NamedAssetReader final {
public:
    // 읽은 이름의 글을 texts에 더한다. packages와 texts는 이 객체보다 오래 산다.
    NamedAssetReader(Allocator& allocator, EditorPackageSet& packages,
                     NameTextTable& texts) noexcept
        : allocator_(allocator), packages_(packages), texts_(texts) {
    }

    // 색인 항목을 읽는다. kind의 이름을 갖지 않는 형식이면 out.HoldsNames()가 거짓이다. 오류:
    // 할당의 오류.
    Result<void> ReadIndexed(const AssetIndexEntry& entry, AnimationNameKind kind,
                             NamedAsset& out) noexcept;
    // 열린 패키지를 읽는다. 대표 객체가 없거나 kind의 이름을 갖지 않는 형식이면
    // out.HoldsNames()가 거짓이다. 오류: 객체를 읽지 못함, 이름과 할당의 오류.
    Result<void> ReadOpen(const EditorPackageInfo& info, AnimationNameKind kind,
                          NamedAsset& out) noexcept;
    // material의 스칼라 파라미터 이름을 out 끝에 더한다. 인스턴스면 부모의 끝에 있는 머티리얼의
    // 것이다(FindBaseMaterial). 오류: 이름과 할당의 오류.
    Result<void> ReadParameters(AssetId material, Array<NameTextId>& out) noexcept;
    // 인스턴스의 부모를 끝까지 따라간 머티리얼이다. 부모가 없거나 서로 가리키거나 색인에 없으면
    // null이다. 오류: 객체를 읽지 못함.
    Result<AssetId> FindBaseMaterial(AssetId material) noexcept;

private:
    NamePool& Names() const noexcept;
    // entry의 key 태그의 값을 out 끝에 더한다.
    Result<void> ReadTags(const AssetIndexEntry& entry, StringView key,
                          Array<NameTextId>& out) noexcept;
    // names의 글을 out 끝에 더한다.
    Result<void> AddTexts(Span<const Name> names, Array<NameTextId>& out) noexcept;
    Result<void> ReadSkeleton(ObjectHandle object, NamedAsset& out) noexcept;
    Result<void> ReadMesh(ObjectHandle object, NamedAsset& out) noexcept;
    // 클립이나 컴포지션을 읽는다.
    Result<void> ReadAnimation(ObjectHandle object, TypeId type, AnimationNameKind kind,
                               NamedAsset& out) noexcept;
    // object를 가진 패키지의 id다. null 객체면 null이다.
    Result<AssetId> PackageOf(ObjectHandle object) noexcept;

    Allocator& allocator_;
    EditorPackageSet& packages_;
    NameTextTable& texts_;
};

} // namespace rocks::editor
