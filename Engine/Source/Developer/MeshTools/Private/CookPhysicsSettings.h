#pragma once

#include <AssetNugget/NuggetKey.h>
#include <Core/Diagnostics/LogCategory.h>
#include <Core/Result.h>
#include <Physics/PhysicsSettings.h>

namespace rocks::config {
class ConfigContext;
} // namespace rocks::config

// 물리 쿠킹 형상을 굽는 처리기(정적 메시·physics asset)가 함께 쓰는 설정 도우미다
// (Docs/Design/PhysicsModule 7.1.30절 PH6e3c, 9.9.3절 PH9e4). 이름 있는 namespace라 유니티 빌드에서
// 파일마다 겹치지 않는다.
namespace rocks::cook_physics {

// 설정 문맥(호스트 HostSettings)에 등록된 PhysicsSettings다. what은 Error 로그의 대상 이름("static
// mesh"·"physics asset")이다. 오류(Error 로그): settings가 null(InvalidArgument), PhysicsSettings가
// 등록되지 않음(NotFound).
Result<const PhysicsSettings*> FindCookPhysicsSettings(const config::ConfigContext* settings,
                                                       const LogCategory& category,
                                                       const char* what) noexcept;

// 쿠킹 형상 형식의 모든 필드(판·commit·patch·schema·축·단위·margin)를 cookKey에 쓴다(PhysicsModule
// 9.9.3절 — Jolt 판·Rocks.patch·schema가 바뀌면 증분 쿠킹도 그 패키지를 다시 굽는다).
void WriteCookedShapeFormatKey(NuggetKeyWriter& writer, const PhysicsSettings& settings) noexcept;

} // namespace rocks::cook_physics
