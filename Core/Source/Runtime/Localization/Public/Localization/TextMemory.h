#pragma once

#include <Core/Memory/Allocator.h>

namespace rocks {

// 문구 allocator와 intern 표의 통계다(Docs/Design/Localization 4.4·4.8절). 한 시점의 snapshot이다.
struct TextMemoryStats {
    // 기본 문구 allocator(BinnedAllocator)의 할당 통계다. intern 노드·표와 보통 노드·catalog·해석
    // 결과 String을 모두 포함한다.
    AllocationStats allocator;
    // 기본 문구 allocator에 살아 있는 보통 객체(intern 아닌 Text 노드·catalog·해석 문맥) 수다. 누수
    // 확인의 대상이다(시험 override allocator의 객체는 세지 않는다).
    uint64 liveObjects = 0;
    // intern 노드 수다(서로 다른 코드 문구 리터럴 수 — 프로세스 끝까지 산다).
    uint64 internedNodes = 0;
    // intern 표의 리터럴 주소 항목 수다(같은 문구가 여러 모듈·주소에서 오면 주소마다 하나).
    uint64 literalAddresses = 0;
    // 지금 주소 표의 칸 수다(자랄 때마다 바뀐다 — 시험이 표가 자랐는지 본다).
    uint64 literalAddressCapacity = 0;
};

// 지금 통계다. 할당하지 않는다.
ROCKS_LOCALIZATION_API TextMemoryStats GetTextMemoryStats() noexcept;

// 문구 allocator다(Docs/Design/Localization 4.8절): 기본은 프로세스 수명의 thread-safe
// allocator이고, 이 스레드에 ScopedTextAllocatorOverride가 있으면 그 allocator다. Localization
// 위 모듈(TextCatalog)이 문구 데이터와 임시 버퍼를 둘 때 쓴다 — 그래서 공개 API에 allocator
// 인자가 없다(LD15). 기본 allocator는 할당 실패를 Fatal로 바꾸므로 실패가 돌아오는 것은 override
// 아래뿐이다. 반환 참조는 그 override 범위가 끝날 때까지(기본은 프로세스 끝까지) 유효하다.
//
// 사용 예:
//   Array<String> paths(TextAllocator());
ROCKS_LOCALIZATION_API Allocator& TextAllocator() noexcept;

// 보통 객체가 남았는지 보고한다. 남았으면 그 수와 함께 Error 로그를 남기고 false다. Text를 쥘 수
// 있는 것이 모두 사라진 지점에서 부른다(지금은 시험 실행기가 모든 시험 뒤에 부르고 남으면 실패로
// 친다 — Docs/Design/Localization 4.8절). intern 노드는 누수가 아니다.
//
// 사용 예:
//   if (!ReportTextLeaks()) { /* Error 로그가 이미 남았다 */ }
ROCKS_LOCALIZATION_API bool ReportTextLeaks() noexcept;

// [begin, end) 주소 범위(내리는 모듈 이미지)의 리터럴 주소 항목을 intern 표에서 지운다(4.4절).
// 노드는 남으므로 이미 만든 Text는 그대로 유효하고, 같은 주소에 다른 모듈이 올라와도 옛 노드를
// 돌려주지 않는다. 실행 중 모듈 해제(ModuleLoader ML6)가 이미지를 내리기 전에 부른다.
ROCKS_LOCALIZATION_API void ForgetTextLiteralAddresses(const void* begin, const void* end) noexcept;

} // namespace rocks
