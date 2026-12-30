#pragma once

#include <Core/Containers/SparseArray.h>

namespace rocks {

// 사용 중인 번호를 오름차순으로 도는 범위다(DynamicMesh::Vertices, MeshOverlayBase::Elements).
template <typename Item>
class MeshIdRange {
public:
    class Iterator {
    public:
        explicit Iterator(typename SparseArray<Item>::ConstIterator item) noexcept : item_(item) {
        }

        uint32 operator*() const noexcept {
            return static_cast<uint32>(item_.Index());
        }

        Iterator& operator++() noexcept {
            ++item_;
            return *this;
        }

        friend bool operator==(const Iterator& left, const Iterator& right) noexcept {
            return left.item_ == right.item_;
        }

    private:
        typename SparseArray<Item>::ConstIterator item_;
    };

    explicit MeshIdRange(const SparseArray<Item>& items) noexcept : items_(&items) {
    }

    Iterator begin() const noexcept {
        return Iterator(items_->begin());
    }

    Iterator end() const noexcept {
        return Iterator(items_->end());
    }

private:
    const SparseArray<Item>* items_;
};

} // namespace rocks
