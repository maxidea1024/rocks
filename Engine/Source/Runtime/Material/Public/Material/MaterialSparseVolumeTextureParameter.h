#pragma once

#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

struct ObjectAccessContext;
class ObjectRegistry;

// 머티리얼의 첫 sparse volume texture 파라미터 값이다(Docs/Design/MaterialSystem 6.14절 3항, UE
// HeterogeneousVolumeComponent.cpp:428–458 — GetAllSparseVolumeTextureParameterInfo의 [0]). 이종
// 볼륨이 해상도·프레임·변환을 읽을 SVT 에셋을 고른다(Renderer 47.5g절 6). material은 Material 또는
// MaterialInstance다.
// - 주인 파라미터 표(ResolveMaterialInstanceParameters와 같은 주인)를 ParameterKey 순으로 보고 처음
//   SparseVolumeTexture 항목의 유효 값을 돌려준다: 잎에 가장 가까운 null 아닌 인스턴스 override,
//   없으면 주인 SVT 번호 공간(ResolveMaterialReferenceTables)의 기본 SVT다.
// - SVT 파라미터가 없거나 첫 항목의 유효 값이 null(기본값 null — NoMaterialReference)이면 null
//   handle이다. 파라미터가 아닌 SVT 노드는 보지 않는다(UE도 파라미터 정보만 본다).
// - 편차: UE의 "첫째"는 파라미터 삽입 순(MaterialCachedData.cpp:188)이고 Rocks는 ParameterKey
//   순이다(결정적). SVT 파라미터가 둘 이상일 때만 다를 수 있다.
// 표 사본을 만들지 않고 사슬만 걷는다(머티리얼이 바뀔 때 부른다). 에셋 Registry 접근 범위 안에서
// 부른다.
//
// 사용 예(이종 볼륨 컴포넌트 — 머티리얼이 바뀔 때):
//   auto svt = FindFirstSparseVolumeTextureParameter(registry, access, material);
//   if (svt && !svt.Value().IsNull()) {
//       // svt.Value()의 SparseVolumeTexture에서 volumeResolution·FrameCount를 읽는다.
//   }
//
// 오류: ResolveMaterialInstanceParameters와 같다 — material이 null이면 InvalidArgument,
// Material·MaterialInstance가 아니면 TypeMismatch, 부모가 없는 인스턴스는 NotFound, 사슬이
// MaxMaterialInstanceChain을 넘거나 주인 표가 정렬·유일이 아니거나 첫 항목의 SVT 번호가 주인 SVT
// 번호 공간 밖이면 CorruptData(Error Log), 객체를 열지 못함(Resolve의 오류).
ROCKS_MATERIAL_API Result<ObjectHandle>
FindFirstSparseVolumeTextureParameter(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ObjectHandle material) noexcept;

} // namespace rocks
