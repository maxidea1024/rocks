#include <Core/Module/ModuleEntry.h>

// 그래프 화면 모듈이다(Docs/Design/NodeGraph 11장). NG5a는 공개 헤더(모델·좌표 변환·캔버스)만
// 내놓고, 부품 갤러리 "Node Graph" 쪽 등록은 NG5b에서 모듈 객체로 더한다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, GraphView)
