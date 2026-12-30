#pragma once

#include <ControlRigTools/ControlRigFunctionSource.h>
#include <Core/Containers/Array.h>
#include <Core/Move.h>
#include <Core/Text/String.h>
#include <NodeGraph/GraphClone.h>

namespace rocks::exchange_test {

// 함수를 빌려주는 다른 rig들이다. 먼저 임포트한 rig의 문서를 베껴 둔다.
class RigLibraries final : public ControlRigFunctionSource {
public:
    struct Item {
        explicit Item(Allocator& allocator) noexcept : path(allocator), document(allocator) {
        }

        String path;
        Guid id;
        nodegraph::GraphDocument document;
    };

    explicit RigLibraries(Allocator& allocator) noexcept
        : allocator_(allocator), items_(allocator) {
    }

    // 임포트한 문서를 에셋 path의 것으로 담는다.
    bool Add(StringView path, const nodegraph::GraphDocument& document) noexcept {
        Item item(allocator_);
        item.id = Guid{0x4c49, items_.Size() + 1};
        return item.path.TryAssign(path).IsOk() &&
               nodegraph::CloneGraphDocument(document, item.document).IsOk() &&
               items_.TryPushBack(Move(item)).IsOk();
    }

    const nodegraph::GraphDocument* Find(Guid rig) const noexcept override {
        for (const Item& item : items_) {
            if (item.id == rig) {
                return &item.document;
            }
        }

        return nullptr;
    }

    Span<const Item> Items() const noexcept {
        return items_.View();
    }

private:
    Allocator& allocator_;
    Array<Item> items_;
};

} // namespace rocks::exchange_test
