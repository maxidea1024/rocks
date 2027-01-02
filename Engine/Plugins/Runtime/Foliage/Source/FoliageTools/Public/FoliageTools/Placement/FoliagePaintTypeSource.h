#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Foliage/FoliageType.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class FoliagePaintType;

// 식생 종류의 규칙을 그때그때 읽어 주는 곳이다. 어느 종류가 필요할지 미리 알 수 없는 일이 쓴다.
// 에셋을 여는 것은 느리므로 정말 필요할 때만 묻는다.
//
// 스레드: World의 게임 스레드 전용이다.
class FoliagePaintTypeSource {
public:
    virtual ~FoliagePaintTypeSource() = default;

    // type의 규칙이다. 없으면 null이다. 포인터는 이 객체가 사는 동안 유효하다. 컴포넌트를 빌리지
    // 않은 때 불린다.
    virtual const FoliagePaintType* Find(const SoftObjectRef<FoliageType>& type) noexcept = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
