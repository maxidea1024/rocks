#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Result.h>
#include <Object/AssetId.h>

namespace rocks {

struct TerrainGrassMaterial;

// 지형 머티리얼의 grass 이름과 해시를 주는 곳이다(Docs/Design/Terrain 6.8.2절). 에디터는
// TerrainEditorGrassMaterials가 저장한 에셋에서 읽는다.
//
// 사용 예:
//   const uint64 revision = materials.Refresh();
//   auto grass = materials.Find(material);
//   if (grass && grass.Value() == nullptr) { ... grass를 내지 않는 머티리얼 ... }
class TerrainGrassMaterialSource {
public:
    virtual ~TerrainGrassMaterialSource() = default;

    // 바뀐 머티리얼을 잊고, 답이 달라질 수 있을 때마다 커지는 번호를 준다. Find의 포인터는 다음
    // Refresh까지 유효하다.
    virtual uint64 Refresh() noexcept = 0;

    // material의 grass 정보다. 머티리얼이 아니거나 없는 에셋이면 null이다(엔진 기본 머티리얼로
    // 그리고 grass가 없다). 있어도 outputs가 비면 grass가 없다.
    //
    // 오류: 그 머티리얼이나 그것이 쓰는 함수에 저장하지 않은 편집이 있으면 NotReady(저장하면
    // Refresh의 번호가 커진다), 그 밖은 읽기 오류다(Error 로그는 이미 남겼다).
    virtual Result<const TerrainGrassMaterial*> Find(const AssetId& material) noexcept = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
