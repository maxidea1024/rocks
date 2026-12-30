#pragma once

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Meta/TypeSchema.h>
#include <Object/AssetId.h>

namespace rocks {

// 편집 모드 Sparks 에셋 bridge의 에셋 조회다(Docs/Design/ScriptRuntime/51-EditAssets.ko.md ea-D2).
// 저작 색인처럼 AssetManager 없이 경로와 타입을 답하는 쪽이 구현한다(레벨 편집기 셸·asset-cook —
// ScriptLevelHooks의 ScriptAssetIndexLookup).
//
// 사용 예:
//   ScriptAssetIndexLookup lookup(allocator, index);
//   ScriptAssetBridge assets(nullptr, &lookup);   // 편집 모드
//
// 수명: 받는 bridge보다 오래 산다. 스레드: bridge와 같은 스레드에서만 부른다.
class ScriptAssetLookup {
public:
    // 경로(대소문자 무시)의 에셋이다. 오류: 없으면 NotFound, 경로 규칙 위반 InvalidArgument, 같은
    // 경로가 둘이면 AlreadyExists, 할당 실패.
    virtual Result<AssetId> FindByPath(StringView path) const noexcept = 0;
    // 에셋의 대표 타입이다. 오류: 없으면 NotFound, 같은 id가 둘이면 AlreadyExists.
    virtual Result<TypeId> AssetType(AssetId asset) const noexcept = 0;

protected:
    ScriptAssetLookup() noexcept = default;
    ScriptAssetLookup(const ScriptAssetLookup&) noexcept = default;
    ScriptAssetLookup& operator=(const ScriptAssetLookup&) noexcept = default;
    ~ScriptAssetLookup() = default;
};

} // namespace rocks
