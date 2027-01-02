#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>

// 효과 프리셋 갱신 테이블이다(Docs/Design/AudioSystem 3.47.6·3.72.3절). 값이 바뀐 것을 프리셋마다
// 하나씩 두어 그보다 오래된 스냅숏이 새 값을 쓰게 한다.
namespace rocks::engine_audio_detail {

// matches가 참인 칸, 없으면 새 칸을 돌려준다. limit개가 찼으면 가장 오래된(serial이 가장 작은) 칸을
// 덮고 replaced를 켠다. 용량은 부르는 쪽이 limit개만큼 미리 잡는다.
template <class Entry, class Matches>
Entry* FindUpdateEntry(Array<Entry>& table, uint32 limit, const Matches& matches,
                       bool& replaced) noexcept {
    for (Entry& entry : table) {
        if (matches(entry)) {
            return &entry;
        }
    }

    if (table.Size() < limit && table.TryPushBack(Entry{})) {
        return &table[table.Size() - 1];
    }

    Entry* oldest = nullptr;
    for (Entry& entry : table) {
        if (oldest == nullptr || entry.serial < oldest->serial) {
            oldest = &entry;
        }
    }

    replaced = oldest != nullptr;
    return oldest;
}

} // namespace rocks::engine_audio_detail
