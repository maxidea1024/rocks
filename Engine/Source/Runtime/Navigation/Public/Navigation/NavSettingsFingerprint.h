#pragma once

// 프로젝트 navigation 설정이 짓는 agent마다의 빌드 지문이다(Docs/Design/Navigation 5.6절 NV5b2 —
// 쿠킹이 레벨 데이터가 런타임에 버려질지 미리 본다).
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks {

class NamePool;
struct NavigationSettings;

// agent 하나의 이름 글자(기본 agent는 빈 글자)와 빌드 지문(NavBuildFingerprint)이다.
struct NavAgentFingerprint {
    explicit NavAgentFingerprint(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    ContentHash fingerprint{};
};

// settings가 짓는 agent마다 (이름 글자, 지문)을 out 끝에 더한다. settings가 null이거나 agent가 비면
// 기본 agent 하나다(NavigationWorldSubsystem::Initialize와 같다). area 표는 settings area로
// names에서 만들고 이름 글자도 names로 읽는다(지문은 글자로 세므로 런타임 World pool과 같은
// 값이다). 실패(out은 그대로일 수 있다): area 표 거부(InvalidArgument), 이름 pool의 오류,
// OutOfMemory.
//
// 사용 예(쿠킹 설정):
//   Array<NavAgentFingerprint> expected(allocator);
//   auto made = NavSettingsFingerprints(settings, *context->Names(), expected);
ROCKS_NAVIGATION_API Result<void> NavSettingsFingerprints(const NavigationSettings* settings,
                                                          NamePool& names,
                                                          Array<NavAgentFingerprint>& out) noexcept;

// 레벨 데이터에서 런타임 붙이기가 버릴 agent 하나다: reason NotFound(프로젝트에 없는 이름),
// Unsupported(지문 다름).
struct NavUnusableLevelAgent {
    explicit NavUnusableLevelAgent(Allocator& allocator) noexcept : name(allocator) {
    }

    String name;
    ErrorCode reason = ErrorCode::None;
};

// data(레벨 navigation 데이터 byte)를 열어 expected(NavSettingsFingerprints)에 비춰 런타임에 버려질
// agent를 out 끝에 더한다(데이터 순서). 실패: 열기 오류(CorruptData·Unsupported — 데이터 전체가
// 버려진다), OutOfMemory.
//
// 사용 예(쿠킹 Warning):
//   Array<NavUnusableLevelAgent> dropped(allocator);
//   auto checked = FindUnusableLevelAgents(bytes, expected.View(), dropped);
ROCKS_NAVIGATION_API Result<void>
FindUnusableLevelAgents(Span<const uint8> data, Span<const NavAgentFingerprint> expected,
                        Array<NavUnusableLevelAgent>& out) noexcept;

// data에 자리가 없는 agent의 이름 글자를 out 끝에 더한다(expected 순서 — 12.8절). 보는 agent는
// expected 가운데 mapAgents가 이름을 준 것이고, mapAgents가 비면 모두다. 걷는 영역이 없는
// 데이터(모든 agent의 상자 0)는 더할 것이 없다. 실패: 열기 오류, OutOfMemory.
//
// 사용 예(쿠킹 Warning):
//   Array<String> missing(allocator);
//   auto found = FindMissingLevelAgents(bytes, expected.View(), mapAgents.View(), missing);
ROCKS_NAVIGATION_API Result<void> FindMissingLevelAgents(Span<const uint8> data,
                                                         Span<const NavAgentFingerprint> expected,
                                                         Span<const String> mapAgents,
                                                         Array<String>& out) noexcept;

// data에서 tile은 있지만 표면을 담지 않은 agent의 이름 글자를 out 끝에 더한다(14.5절 — 실행 중
// modifier를 따르지 못한다). 보는 agent는 mapAgents가 이름을 준 것이고, 비면 모두다. 실패: 열기
// 오류, OutOfMemory.
//
// 사용 예(쿠킹 Warning):
//   Array<String> surfaceless(allocator);
//   auto found = FindSurfacelessLevelAgents(bytes, mapAgents.View(), surfaceless);
ROCKS_NAVIGATION_API Result<void> FindSurfacelessLevelAgents(Span<const uint8> data,
                                                             Span<const String> mapAgents,
                                                             Array<String>& out) noexcept;

} // namespace rocks
