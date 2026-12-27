#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Meta/GeneratedType.h>
#include <Meta/TypeSchema.h>
#include <Object/EditObjects.h>
#include <Object/PropertyPath.h>

namespace rocks {

// 패치를 EditObjects 한 번으로 고칠 때의 필드 목록이다(Docs/Design/Terrain 15.7절, 15.9절).
//
// 사용 예:
//   TerrainPatchEditItems items;
//   bool isKnown = items.Add<TerrainTexturePatch>("heightSource");
//   const EditRequest request{objects, items.View(), EditOrigin::Tool};
class TerrainPatchEditItems {
public:
    // 한 번에 고치는 필드의 최대 수다.
    static constexpr usize MaxCount = 8;

    TerrainPatchEditItems() = default;
    // items_가 steps_를 가리킨다.
    TerrainPatchEditItems(const TerrainPatchEditItems&) = delete;
    TerrainPatchEditItems& operator=(const TerrainPatchEditItems&) = delete;

    // T의 필드를 도구 이름 name으로 찾아 더한다. 생성 스키마에 없거나 자리가 없으면 거짓이다.
    template <class T>
    bool Add(StringView name) noexcept {
        for (const FieldSchema& field : GeneratedType<T>::Schema().fields) {
            const Span<const char> known = EffectiveToolName(field);
            if (count_ < MaxCount && StringView(known.Data(), known.Size()) == name) {
                steps_[count_] = PathStep{field.id};
                items_[count_] = EditItem{PropertyPath{Span<const PathStep>(&steps_[count_], 1)},
                                          EditChangeKind::Committed};
                ++count_;
                return true;
            }
        }

        return false;
    }

    Span<const EditItem> View() const noexcept {
        return Span<const EditItem>(items_, count_);
    }

private:
    PathStep steps_[MaxCount];
    EditItem items_[MaxCount];
    usize count_ = 0;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
