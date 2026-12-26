#pragma once

#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <SmartObjects/SmartObjectDefinitionParameters.h>
#include <SmartObjects/SmartObjectTemplate.h>

namespace rocks {

struct ComponentAssetReady;

namespace tags {
class TagDictionary;
}

// 로드한 정의 에셋에 changes를 얹은 실행 사본이다(Docs/Design/SmartObject 7.3절). 값이 같은 사본이
// 이미 있으면 그것을 준다. ComponentAssetLoader의 통지 함수 안에서, World를 빌리지 않고 부른다.
// 오류: 사본 만들기의 오류(까닭은 이미 로그에 있다), 에셋 열기 오류, 할당 실패.
Result<SharedPtr<const SmartObjectTemplate>>
ReadSharedSmartObjectTemplate(const ComponentAssetReady& ready,
                              const SmartObjectDefinitionParameters& changes,
                              const tags::TagDictionary& dictionary) noexcept;

} // namespace rocks
