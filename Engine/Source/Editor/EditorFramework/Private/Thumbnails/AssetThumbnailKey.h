#pragma once

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetIndex;
class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

// 키에 더 넣는 것이다(AssetThumbnailExtension이 정한다).
struct AssetThumbnailKeyOptions {
    // 대신 놓는 에셋이다. 이것과 이것에서 닿는 에셋도 넣는다(비면 없음).
    AssetId subject{};
    // 대상과 같은 타입인 에셋은 Soft 의존도 따른다.
    bool followsSoft = false;
    // 대상의 파일 이름도 넣는다. 지문은 경로를 보지 않는다.
    bool showsName = false;
    // 저장하지 않은 열린 패키지가 지금 가리키는 에셋도 따른다. 색인은 저장된 의존만 안다(null이면
    // 색인만 본다).
    EditorPackageSet* packages = nullptr;
    // 내용과 의존을 넣지 않는다. 에셋 id와 판 번호만의 키이고 closure는 빈다.
    bool isSnapshot = false;
};

// 에셋 썸네일의 키다(Docs/Design/RocksStrata 52장 STD341). 대상과 Hard·Build 의존으로 닿는 모든
// 에셋의 패키지 지문, 그리는 법의 판 번호를 합친 해시다. 쓰는 텍스처를 고치면 머티리얼과 메시의
// 키도 바뀐다. 의존을 적은 순서는 결과를 바꾸지 않는다. 색인에 없는(또는 같은 id가 둘인) 의존은
// "없음"으로 들어가, 그 에셋이 생기면 키가 바뀐다.
//
// closure에 대상과 닿은 에셋 id를 id 순으로 쓴다(덮어쓴다 — 저장하지 않은 변경을 섞을 때 쓴다).
// painterVersion은 그리는 함수가 바뀔 때 올리는 번호다. options는 등록이 더 정하는 것이다. 오류:
// 대상이 색인에 없음 NotFound, 같은 id가 둘 AlreadyExists, packages의 참조를 읽는 오류, 할당 실패.
//
// 사용 예:
//   Array<AssetId> closure(allocator);
//   auto key = MakeAssetThumbnailKey(index, asset, painterVersion, closure);
//   if (key) { store.BeginRead(key.Value()); }
Result<ContentHash> MakeAssetThumbnailKey(const AssetIndex& index, AssetId asset,
                                          uint32 painterVersion, Array<AssetId>& closure,
                                          const AssetThumbnailKeyOptions& options = {}) noexcept;

// key에 asset의 편집본 번호를 섞는다(STD345). 닿은 에셋마다 id 순으로 한 번씩 부른다. 이 키는
// 메모리에서만 쓴다. 번호는 에디터를 다시 띄우면 처음부터 센다.
ContentHash MixAssetThumbnailEdit(const ContentHash& key, AssetId asset, uint64 version) noexcept;

} // namespace rocks::editor
