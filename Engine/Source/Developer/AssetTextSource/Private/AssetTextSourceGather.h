#pragma once

#include <Base/Guid.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <LocalizationTools/AssetTextGather.h>
#include <Meta/TypeSchema.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectHandle.h>
#include <WorldBody/WorldBody.h>

// 본문·원형을 임시 Registry에 풀어 모으는 두 길(GatherWorldBodyTexts·GatherPrefabOverrideTexts)이
// 함께 쓰는 내부 부품이다(Docs/Design/Localization 7.3절 "LZ5c3d2b"·"LZ5c3d2c 구현 규칙").
namespace rocks {

class ObjectRegistry;

namespace detail {

// 본문·원형을 푸는 임시 Registry의 문맥이다(한 번에 하나만 연다).
inline constexpr ContextId AssetTextRegistryContext{0x4153544257425458ull, 1};

// 저장된 본문을 푸는 공통 옵션이다(편집 기본값, 풀리지 않은 이벤트 바인딩은 남긴다 — 복제 hook과
// 같다. 모르는 형은 건너뛰지 않는다). 한도·label은 부르는 쪽이 채운다.
WorldBodyLoadOptions MakeAssetTextLoadOptions() noexcept;

// Guid 표준형(36자)을 out 뒤에 붙인다.
Result<void> AppendGuidText(const Guid& id, String& out) noexcept;

// 노드 하나(Outer 없는 객체)를 GatherAssetTexts로 모아(자리 글자 앞에 nodeText) out 뒤에 붙인다.
// gathered는 재사용 scratch다(부를 때마다 GatherAssetTexts가 비운다).
Result<void> GatherNodeTexts(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle node, StringView nodeText, StringView asset,
                             StringView file, reflection_text::TextReferenceResolver* resolver,
                             AssetTextGatherResult& gathered, AssetTextGatherResult& out) noexcept;

} // namespace detail

} // namespace rocks
