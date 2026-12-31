#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>

namespace rocks {

class Allocator;
class EditorPackageSet;

} // namespace rocks

namespace rocks::bake_texture {

struct BakeTextureSource;

} // namespace rocks::bake_texture

namespace rocks::bake_extract {

// 텍스처를 굽는 데 드는 입력 전부의 해시다(Docs/Design/Ignis 14.9.5절 "캐시"). 표면 너겟 키와 레벨
// 지문이 쓴다. 해시가 같으면 BuildBakeTexture의 결과가 같다. 설정은 정규화하지 않으므로, 결과가
// 같은 두 설정의 해시가 다를 수는 있다.
//
// source는 쓸 수 있는 검사 결과(failure가 없음)다. 오류: 할당 실패, 빌드 설정의 반영 정보를 읽지
// 못함. 스레드: 게임 스레드(설정을 반영 정보로 쓴다).
Result<ContentHash> TextureInputDigest(Allocator& allocator, EditorPackageSet& packages,
                                       const bake_texture::BakeTextureSource& source) noexcept;

} // namespace rocks::bake_extract
