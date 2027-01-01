#pragma once

#include "../../Material/BakeMaterialValues.h"
#include "MaterialNote.h"

#include <Core/Containers/Array.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Material/MaterialLightBakeSettings.h>
#include <MaterialSchema/MaterialTraitsDesc.h>
#include <Object/AssetId.h>

namespace rocks::bake_extract {

// 머티리얼 하나를 한 용도로 읽고 번역한 결과다. 장면과 관계없는 값만 있어 다음 추출이 그대로 쓴다
// (BakeExtractCache). 번역은 translationKey로 따로 찾는다(MaterialTranslationRecord).
struct MaterialBuild {
    explicit MaterialBuild(Allocator& allocator) noexcept
        : notes(allocator), dependencies(allocator) {
    }

    MaterialBuild(MaterialBuild&&) noexcept = default;
    MaterialBuild& operator=(MaterialBuild&&) noexcept = default;

    // 끝까지 읽었고 기댄 에셋을 모두 안다. 거짓이면 간직하지 않는다.
    bool isComplete = false;
    // 실제로 번역·평가하는 머티리얼이다. 보통 조합의 머티리얼이고, 메시에 그릴 수 없는 도메인
    // (decal·UI 등)이면 엔진 기본 머티리얼이다(렌더러 ChooseSectionMaterial과 같은 대체 — 14.9.9절
    // "도메인").
    AssetId evaluated;
    // evaluated의 유효 속성과 유효 굽기 설정이다(번역 준비 자료는 조합마다 다시 쓰여 사본을 둔다).
    material::MaterialTraitsDesc traits;
    MaterialLightBakeSettings lightBake;
    // Volume 도메인이다: 표면이 없어 번역·평가하지 않는다(transmission 1, emissive 0).
    bool volume = false;
    // 구름 컴포넌트의 머티리얼이 Volume 도메인이 아니다. 렌더러처럼 구름을 그리지 않는다.
    bool isWrongCloudDomain = false;
    ContentHash variantHash;
    // 번역의 키다(MaterialTranslationRecord::key). 열기·조립에 실패했거나 번역하지 않는 도메인이면
    // 빈 값이다.
    ContentHash translationKey{};
    // 이 조합의 파라미터·텍스처·컬렉션 값이다(IG4a3b — 번역과 달리 나눠 쓰지 않는다). null이면
    // 평가할 수 없다(번역을 못 쓰거나 값 만들기 실패 — notes에 까닭이 있다).
    UniquePtr<bake_material::BakeMaterialValues> values;
    // 조합의 문제다. 번역의 것은 MaterialTranslationRecord::notes에 있다.
    Array<MaterialNote> notes;
    // 내용을 읽은 에셋이다: 머티리얼과 인스턴스 사슬, 번역이 모은 참조다.
    Array<AssetId> dependencies;
};

} // namespace rocks::bake_extract
