#pragma once

#include <AssetDatabase/AssetIndex.h>
#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <ShaderCore/ShaderType.h>

// 머티리얼 사용 대상 유도다(Docs/Design/MaterialSystem 8.4절·12.8절 MS3g): 색인에서 머티리얼을
// Hard로 참조하는 항목(MaterialInstance면 그 인스턴스의 참조자로 계속)의 `VertexInputType` 태그
// 값을 모은다. 색인 태그 Material.StaticVariant가 있는 인스턴스(static 변형 — 12.11절 MS7c)
// 아래로는 내려가지 않는다(그 아래 사용 대상은 변형 자기 유도). 패키지를 열지 않는다(색인 태그만).
//
// 메시를 놓은 쪽만 아는 정점 입력도 더한다(8.4절 개정 179). 레벨의 `VertexInputAsset.SplineMesh`
// 태그가 이 머티리얼이나 이 머티리얼을 쓰는 메시를 가리키면 `SplineMesh`다.
// `MeshVertexInputType` 태그를 낸 prefab이 이 머티리얼이나 그런 메시를 참조하면 그 태그 값이다.
//
// 사용 예(처리기 — cookKey와 Record):
//   Array<String> inputs(allocator);
//   if (auto derived = DeriveMaterialVertexInputs(index, entry.id, inputs); !derived) { ... }
//
// 스레드: 색인 소유 스레드 전용이다.
namespace rocks {

class Material;
class NamePool;

// material 항목이 미리보기 사본이면(AssetIndexEntry::copyOf) 원본의 용도를 유도하고, 그 사본을
// 보이는 에셋(copyUse.shownOn)의 `VertexInputType` 태그 값을 더한다.
//
// out을 비우고 유도한 정점 입력 타입 이름을 byte 순·중복 없이 담는다(out의 allocator). 오류: 할당
// 실패, AssetId로 읽지 못하거나 null인 `VertexInputAsset.SplineMesh` 태그 값 InvalidArgument(영어
// Log Error — 패키지 id·값, out은 빈 목록).
ROCKS_MATERIALCOOK_API Result<void>
DeriveMaterialVertexInputs(const AssetIndex& index, AssetId material, Array<String>& out) noexcept;

// material의 셰이더를 만들 정점 입력 타입이다: 사용 대상 선언 다음에 index에서 유도한 것(같은 id는
// 한 번, index가 null이면 선언만). out을 비우고 담는다. derived가 있으면 유도한 id만 따로 담는다.
// 쓸 때는 끝에 AddImpliedVertexInputs를 부른다. 오류: Name 조회 실패, 유도 실패, 할당 실패.
ROCKS_MATERIALCOOK_API Result<void>
CollectMaterialVertexInputs(NamePool& names, const Material& material, const AssetIndex* index,
                            AssetId asset, Array<shader::VertexInputTypeId>& out,
                            Array<shader::VertexInputTypeId>* derived = nullptr) noexcept;

// id가 없으면 더한다.
ROCKS_MATERIALCOOK_API Result<void> AddVertexInputOnce(Array<shader::VertexInputTypeId>& inputs,
                                                       shader::VertexInputTypeId id) noexcept;

// 스킨, 입자나 스플라인 메시 입력이 있으면 기본 StaticMesh 입력을 더한다(8.4절 개정 126·167·179 —
// UE LocalVertexFactory skin cache passthrough, 렌더러가 그 pass를 열기 전에 기본 pass 완전성을
// 본다). polyte(대상 프로필이 Polyte를 켰는가)면 정적 메시에 쓰는 머티리얼마다 Polyte 입력도
// 더한다(Docs/Design/Polyte 6.2.3절). 어느 메시가 Polyte인지는 메시 설정이라, 머티리얼은 메시를
// 묻지 않고 늘 준비한다. polyte가 거짓이면 이름을 직접 선언한 머티리얼(지형의 Polyte 조합 — 지형
// 16.5절)에서도 뺀다. 남는 입력이 없으면 그 머티리얼은 셰이더가 없다.
ROCKS_MATERIALCOOK_API Result<void> AddImpliedVertexInputs(Array<shader::VertexInputTypeId>& inputs,
                                                           bool polyte) noexcept;

} // namespace rocks
