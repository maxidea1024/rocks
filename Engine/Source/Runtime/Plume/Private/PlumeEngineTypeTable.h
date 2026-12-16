#pragma once

#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeTypeRegistry.h>

// 엔진 타입 등록 표의 모듈 안 공유 선언이다(Docs/Design/Plume/06-ScriptGraphAndCompile/
// 06.12.15-ParticleSpawnModules.ko.md 라이브러리 enum).
namespace rocks::detail {

// 엔진이 코드로 등록하는 enum 하나다.
struct PlumeEngineEnumEntry {
    StringView name;
    Span<const PlumeEnumValue> values;
};

// 라이브러리 enum 표다(PlumeLibraryEnums.h 차례).
Span<const PlumeEngineEnumEntry> PlumeLibraryEnumEntries() noexcept;

// 엔진 타입(엔진 상수 타입·컴파일 상수 enum·라이브러리 enum) 이름인지다(ASCII 대소문자 무시 —
// 등록표 조회와 같은 비교). 등록표가 처음 찾는 이름을 등록할지 정한다.
bool IsPlumeEngineTypeName(StringView name) noexcept;

} // namespace rocks::detail
