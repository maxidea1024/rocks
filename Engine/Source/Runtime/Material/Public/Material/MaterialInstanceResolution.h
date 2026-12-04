#pragma once

#include <Object/ObjectHandle.h>

// 인스턴스 사슬 해석 결과다(Docs/Design/MaterialSystem 12.9절 MS6b 9항 —
// ResolveMaterialInstanceParameters가 돌려준다).
//
// 사용 예(렌더):
//   if (resolution.artifactOwner == resolution.root) { /* 루트 Material::artifacts */ }
//   else { /* 주인 MaterialInstance::staticPermutation.artifacts */ }
namespace rocks {

struct MaterialInstanceResolution {
    // 사슬 끝의 루트 Material이다(referencedTextures·parameterCollections 번호의 기준).
    ObjectHandle root{};
    // artifact·셰이더 묶음 주인이다: 잎 → 루트로 staticPermutation.artifacts가 빈 것이 아닌 처음
    // MaterialInstance, 없으면 root다.
    ObjectHandle artifactOwner{};
};

} // namespace rocks
