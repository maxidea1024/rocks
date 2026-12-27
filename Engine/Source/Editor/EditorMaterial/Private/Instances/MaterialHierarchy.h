#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks {

class AssetIndex;
struct AssetIndexEntry;
class EditorPackageSet;

} // namespace rocks

namespace rocks::editor {

struct MaterialHierarchyItem {
    explicit MaterialHierarchyItem(Allocator& allocator) noexcept : name(allocator) {
    }

    AssetId asset{};
    TypeId type{};
    // 에셋의 이름이다(폴더를 뺀다).
    String name;
};

// 머티리얼이나 인스턴스의 위와 아래다(Docs/Design/MaterialEditor 15.5a절 — UE
// RebuildInheritanceList). 함수와 함수 인스턴스도 같다(15.7절).
struct MaterialHierarchy {
    explicit MaterialHierarchy(Allocator& allocator) noexcept
        : parents(allocator), instances(allocator) {
    }

    // 맨 위 머티리얼이나 함수부터 바로 위의 부모까지다. 인스턴스가 아니면 비었다.
    Array<MaterialHierarchyItem> parents;
    // 부모가 이 에셋인 인스턴스다(이름 순). 손자는 들지 않는다.
    Array<MaterialHierarchyItem> instances;
};

// entry(머티리얼이나 함수의 인스턴스)의 지금 부모다. 닫힌 파일은 태그에서, 열려 있거나 태그가 없는
// 파일은 객체에서 읽는다. 부모가 없으면 null이다. 태그가 없으면 에셋을 연다. 오류: 에셋을 열지
// 못함.
Result<AssetId> ReadMaterialParentOf(EditorPackageSet& packages,
                                     const AssetIndexEntry& entry) noexcept;

// asset의 위와 아래를 out에 담는다(먼저 비운다). 열린 패키지는 저장하지 않은 부모를 본다. 색인에
// 없는 부모에서 사슬이 끝난다. 읽지 못한 인스턴스는 Warning을 남기고 뺀다. 오류: 할당 실패.
//
// 사용 예:
//   MaterialHierarchy found(allocator);
//   if (ReadMaterialHierarchy(packages, index, asset, found)) {
//       for (const MaterialHierarchyItem& item : found.instances) { ... }
//   }
Result<void> ReadMaterialHierarchy(EditorPackageSet& packages, const AssetIndex& index,
                                   AssetId asset, MaterialHierarchy& out) noexcept;

// asset의 바로 아래 인스턴스만 out에 담는다(먼저 비운다). 나머지는 위와 같다.
Result<void> ReadMaterialInstancesOf(EditorPackageSet& packages, const AssetIndex& index,
                                     AssetId asset, Array<MaterialHierarchyItem>& out) noexcept;

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
