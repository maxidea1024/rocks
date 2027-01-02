#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <MeshOperations/MeshOperation.h>

namespace rocks::editor {

// 설정 하나를 받는 계산 함수를 MeshOperation으로 싼다.
//
// 사용 예:
//   return MeshSettingsOperation<&SmoothMesh, MeshSmoothSettings>::Make(allocator, {.steps = 5});
template <auto Function, class Settings>
class MeshSettingsOperation final : public MeshOperation {
public:
    explicit MeshSettingsOperation(const Settings& settings) noexcept : settings_(settings) {
    }

    Result<void> Run(DynamicMesh& mesh, const MeshOperationStop& stop) noexcept override {
        return Function(mesh, settings_, stop);
    }

    static Result<UniquePtr<MeshOperation>> Make(Allocator& allocator,
                                                 const Settings& settings) noexcept {
        auto made = UniquePtr<MeshSettingsOperation>::TryMake(allocator, settings);
        return made ? Result<UniquePtr<MeshOperation>>::Success(
                          UniquePtr<MeshOperation>(Move(made.Value())))
                    : Result<UniquePtr<MeshOperation>>::Failure(made.Error());
    }

private:
    Settings settings_;
};

} // namespace rocks::editor
