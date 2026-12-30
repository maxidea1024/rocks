#pragma once

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <LevelAssets/LevelAdopt.h>
#include <LevelAssets/LevelBody.h>
#include <LevelAssetsEditor/TryoutLevelCopy.h>
#include <Meta/TypeSchema.h>
#include <World/World.h>

// Tryout이 다시 쓴 Cooked 본문을 준비하는 공통 부분이다. 레벨 전체와 스트리밍 셀이 함께 쓴다.
namespace rocks::level_detail {

// EncodeLevelForTryout에서 native 편집 데이터를 뺀 것이다. 셀 번호만 필요한 쪽이 쓴다.
Result<void> EncodeTryoutLevelBody(Allocator& allocator, World& edit, ObjectHandle level,
                                   TryoutLevelBody& out) noexcept;

// 편집 본문을 Tryout 임시 Registry에서 다시 쓸 때의 문맥 값("LEVLTRYO")과 로그 용도 이름이다.
inline constexpr ContextId TryoutLevelRegistryContext{0x4c45564c5452594full, 1};
inline constexpr StringView TryoutLevelCopyUse = "tryout";

// 다시 쓴 Cooked 본문 하나다. 모두 빌린 값이다.
struct TryoutCookedBody {
    Span<const uint8> bytes;
    WorldBodyTables tables;
    // 이 본문에 든 TryoutLevelBody::nativeNodes 번호다.
    Span<const uint32> nativeNodes;
};

// cooked를 tryout에 편입 전까지 준비한다: 해석·검증 → 쿠킹 본문 검사 → native 편집 데이터 읽기.
// native 읽기 실패는 nativeError로만 알린다. diagnostic은 nullptr이어도 된다. 실패하면 요약 Error
// 로그를 남긴다.
Result<PreparedLevel> PrepareTryoutCookedBody(Allocator& allocator, World& tryout,
                                              const TryoutLevelBody& body,
                                              const TryoutCookedBody& cooked,
                                              LevelAdoptOptions&& adopt, ErrorCode& nativeError,
                                              AssetDiagnosticCode* diagnostic) noexcept;

// body의 레벨(나누면 주 본문)을 편입할 옵션이다.
LevelAdoptOptions TryoutLevelAdoptOptions(const TryoutLevelBody& body) noexcept;

} // namespace rocks::level_detail
