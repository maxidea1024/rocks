#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>

// 머티리얼 사용 대상 유도다(Docs/Design/MaterialSystem 8.4절·12.8절 MS3g): 색인에서 머티리얼을
// Hard로 참조하는 항목(MaterialInstance면 그 인스턴스의 참조자로 계속)의 `VertexInputType` 태그
// 값을 모은다. 색인 태그 Material.StaticVariant가 있는 인스턴스(static 변형 — 12.11절 MS7c)
// 아래로는 내려가지 않는다(그 아래 사용 대상은 변형 자기 유도). 패키지를 열지 않는다(색인 태그만).
//
// 사용 예(처리기 — cookKey와 Record):
//   Array<String> inputs(allocator);
//   if (auto derived = DeriveMaterialVertexInputs(index, entry.id, inputs); !derived) { ... }
//
// 스레드: 색인 소유 스레드 전용이다.
namespace rocks {

// out을 비우고 유도한 정점 입력 타입 이름을 byte 순·중복 없이 담는다(out의 allocator). 오류: 할당
// 실패. 스킨 메시에는 렌더러의 기본 패스가 요구하는 StaticMesh 입력도 포함한다.
ROCKS_MATERIALCOOK_API Result<void>
DeriveMaterialVertexInputs(const AssetIndex& index, AssetId material, Array<String>& out) noexcept;

} // namespace rocks
