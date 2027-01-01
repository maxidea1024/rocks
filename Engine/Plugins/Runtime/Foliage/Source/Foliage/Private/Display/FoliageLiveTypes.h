#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/StringView.h>
#include <Foliage/FoliageAllocator.h>
#include <Object/AssetId.h>

#include "FoliageTypeValues.h"

namespace rocks {

class FoliageTypeSource;

// 편집하는 타입의 값 사본들이다(Docs/Design/Foliage 11.10절). 보이는 타입마다 한 번 읽어 두고,
// 바뀌었다고 알려 온 것만 다시 읽는다. 소스가 없으면 늘 "열려 있지 않음"이다.
class FoliageLiveTypes {
public:
    // 이제부터 source에 묻는다. null이면 모두 닫힌 것으로 본다. source를 빌린다.
    void SetSource(FoliageTypeSource* source) noexcept;

    // types가 바뀌었거나 닫혔다. 비었으면 모두다. 다시 읽을 것이 있으면 참이다.
    bool Changed(Span<const AssetId> types) noexcept;

    // type의 편집하는 값이다. 열려 있지 않거나 한 번도 읽지 못했으면 null이다. 처음 묻는 타입이면
    // 읽는다.
    SharedPtr<const FoliageTypeValues> Find(const AssetId& type) noexcept;

    // 바뀐 타입을 다시 읽고, Find의 답이 달라진 것을 changed에 담는다. 할당에 실패하면 거짓이고
    // 다음에 다시 한다.
    bool Update(Array<AssetId>& changed) noexcept;

private:
    struct Entry {
        AssetId type;
        SharedPtr<const FoliageTypeValues> values;
        bool isStale = false;
        // 마지막에 남긴 Warning의 까닭이다.
        StringView problem;
    };

    // 열려 있으면 값을 바꾼다. 읽지 못하면 앞의 값을 둔다.
    void Read(Entry& entry) noexcept;

    FoliageTypeSource* source_ = nullptr;
    Array<Entry> entries_{FoliageAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
