#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/StringView.h>
#include <IgnisRunner/BakePreviewLink.h>
#include <Platform/Sync.h>

namespace rocks {
class CommandProgress;
} // namespace rocks

namespace rocks::ignis {

// 진행 보고의 확장 줄로 부모와 잇는 통로다(Docs/Design/Ignis 14.20.2절). CommandProgress보다 오래
// 살아야 한다. 수신 스레드가 HandleCommand를 부르기 때문이다.
class ROCKS_IGNISRUNNER_API WorkerPreviewLink final : public BakePreviewLink {
public:
    // allocator는 수신 스레드도 쓴다.
    explicit WorkerPreviewLink(Allocator& allocator) noexcept
        : allocator_(allocator), priority_(allocator) {
    }

    // 사건을 보낼 곳을 정한다. RunBake보다 먼저 부른다.
    void Connect(CommandProgress& progress) noexcept {
        progress_ = &progress;
    }

    // CommandProgressDesc::controlExtension이다. context는 이 객체다. 모르는 명령과 잘못된 목록은
    // 버린다.
    static void HandleCommand(void* context, StringView name, StringView data) noexcept;

    void Notify(const BakePreviewEvent& event) noexcept override;
    bool TakePriority(Array<uint32>& allocations) noexcept override;

private:
    Allocator& allocator_;
    CommandProgress* progress_ = nullptr;
    platform::Mutex gate_;
    Array<uint32> priority_ ROCKS_GUARDED_BY(gate_);
    bool hasPriority_ ROCKS_GUARDED_BY(gate_) = false;
};

} // namespace rocks::ignis
