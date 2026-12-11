#pragma once

#include <Core/Text/StringView.h>
#include <Projects/DescriptorValueSet.h>
#include <Projects/DescriptorValues.h>

// 기술자(`.rocksproject`·`.rocksplugin`)의 `modules[]` 항목 하나다(C# ModuleDescriptor — Docs/Design/
// RocksStrata 30.4절 5). name은 그 기술자 객체가 소유한 문서를 가리키며 기술자를 다시 읽거나 없앨
// 때까지 유효하다.
namespace rocks {

struct ModuleDescriptor {
    // 모듈 이름(식별자, 기술자 안에서 대소문자 무시로 겹치지 않음)이다.
    StringView name;
    DescriptorModuleType type = DescriptorModuleType::Runtime;
    // 생략하면 Default다.
    DescriptorLoadingPhase loadingPhase = DescriptorLoadingPhase::Default;
    // 지원 플랫폼이다(적지 않으면 모두).
    DescriptorValueSet platforms;
    // 에디터 데이터가 있는 타깃에만 들어가는가다(생략하면 거짓).
    bool requiresEditorData = false;
};

} // namespace rocks
