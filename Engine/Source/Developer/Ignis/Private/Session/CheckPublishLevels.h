#pragma once

#include "../Extract/BakeLevels.h"

#include <Ignis/BakeDiagnostic.h>

namespace rocks {

class EditorPackageSet;

} // namespace rocks

namespace rocks::bake_session {

// 굽기를 거부한 까닭이다(IGN039의 detail — Docs/Design/Ignis 14.8.5절). 값을 바꾸지 않는다.
enum class BakeRefusal : uint8 {
    // 저장한 적이 없는 Level이다. 결과를 둘 경로를 정할 수 없다.
    LevelNotSaved = 1,
    // Level이나 그 조명 자료를 쓸 수 없다. values[0]은 ErrorCode다.
    NotWritable = 2,
    // 다른 프로세스나 세션이 그 Level을 굽고 있다.
    AlreadyBaking = 3,
    // 프로젝트가 정적 조명을 껐다(대상 프로필 shaderSettings.allowStaticLighting). 구워도 읽는
    // 셰이더가 없다. 특정 Level의 일이 아니라 level은 null이다.
    StaticLightingNotAllowed = 4,
    // 굽던 Level이 World에 하나도 남지 않았다. 다시 넣으면 이어 굽는다. level은 null이다.
    NoLevels = 5,
};

// IGN039 하나를 더한다. 실패: OutOfMemory.
Result<void> AddRefusal(BakeRefusal refusal, AssetId level, uint64 value,
                        Array<BakeDiagnostic>& diagnostics) noexcept;

// levels 가운데 굽는 Level의 결과를 저장할 수 있는지 굽기 전에 본다. 저장할 수 없는 Level마다
// IGN039를 더한다. packages가 null이면 저장하지 않으므로 저장한 적이 있는지만 본다. 실패:
// OutOfMemory.
Result<void> CheckPublishLevels(EditorPackageSet* packages,
                                Span<const bake_extract::BakeLevel> levels,
                                Array<BakeDiagnostic>& diagnostics) noexcept;

} // namespace rocks::bake_session
