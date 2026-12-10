#include <Core/Module/ModuleEntry.h>

// Inspector 모듈 진입이다(Docs/Design/RocksStrata 29장 STD107). 셸 패널 등록·값 칸 등록부는
// ST6b2부터 이 자리의 모듈 객체가 갖는다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, Inspector)
