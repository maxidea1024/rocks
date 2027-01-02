#pragma once

#include "../Private/Extensions/MeshEditorExtensions.h"

#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <EditorMesh/MeshEditorExtension.h>
#include <TestSupport/Test.h>

// 메시 편집기 확장의 시험이 함께 쓰는 자리다(Docs/Design/MeshModeling 4.1절).
namespace mesh_editor_extension_test {

using namespace rocks;

// 창의 명령이 메시를 고치기 전에 부르는 확장 하나다. error가 None이 아니면 명령을 막는다.
struct MeshEditGate {
    class Extension final : public editor::MeshEditorExtension {
    public:
        explicit Extension(MeshEditGate& gate) noexcept : gate_(gate) {
        }

        Result<void> BeforeMeshEdit() noexcept override {
            ++gate_.calls;
            return gate_.error == ErrorCode::None ? Result<void>::Success()
                                                  : Result<void>::Failure(gate_.error);
        }

    private:
        MeshEditGate& gate_;
    };

    explicit MeshEditGate(Allocator& allocator) noexcept : extensions(allocator) {
        auto made = UniquePtr<Extension>::TryMake(allocator, *this);
        CHECK(made &&
              extensions.Add(1, {}, {}, UniquePtr<editor::MeshEditorExtension>(Move(made.Value())),
                             nullptr));
    }

    ErrorCode error = ErrorCode::NotReady;
    uint32 calls = 0;
    editor::MeshEditorExtensions extensions;
};

} // namespace mesh_editor_extension_test
