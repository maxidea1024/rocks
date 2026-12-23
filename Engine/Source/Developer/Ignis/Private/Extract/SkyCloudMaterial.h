#pragma once

#include "../Material/BakeCloudMedium.h"
#include "../Material/BakeCloudProgram.h"
#include "../Material/BakeContextTable.h"
#include "ExtractParallel.h"
#include "ExtractState.h"
#include "ExtractSurfaceTextures.h"

#include <Core/Containers/Array.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <IgnisCore/Estimate/DeterministicBody.h>
#include <Renderer/VolumetricCloud.h>

namespace rocks::bake_extract {

// 하늘에 넣는 구름 머티리얼(ExtractState::cloudMaterial)의 평가
// 준비다(Docs/Design/Ignis 14.13.4절). 텍스처를 올리고 뿌리를 찾아 두면, 줄 작업마다 매질 하나를
// 만들어 돌린다.
//
// 예:
//   SkyCloudMaterial material(state);
//   if (auto prepared = material.Prepare(cameraCm, input); !prepared) { return prepared; }
//   if (HasError(state)) { return Result<void>::Success(); }   // 진단을 이미 냈다
//   return material.RunRows(rows, [&](uint32 row, render::VolumetricCloudMedium& medium) noexcept {
//       return TraceRow(row, medium);
//   });
//
// 스레드: 게임 스레드에서 부른다. run은 여러 스레드에서 불린다.
class SkyCloudMaterial {
public:
    explicit SkyCloudMaterial(ExtractState& state) noexcept;

    // 상수 블록은 이미 평가했어야 한다. cameraCm은 sky light의 위치(world)다. 머티리얼이 정하는
    // 추적 입력의 칸(LinkBakeCloudProgram)을 채운다. 쓸 수 없는 텍스처나 계약 위반은 Error 진단이고
    // 성공을 돌려준다. 오류: 할당 실패.
    Result<void> Prepare(const Vec3d& cameraCm, render::VolumetricCloudTraceInput& input) noexcept;

    // run(줄, 매질) → Result<void>를 줄마다 한 번 부른다. 머티리얼 평가가 실패하면 가장 앞 줄의
    // 실패를 IGN033으로 내고 성공을 돌려준다. 오류: 할당 실패, 취소.
    template <typename Run>
    Result<void> RunRows(uint32 rows, Run&& run) noexcept {
        Array<Optional<material::IrValueId>> failures(state_.allocator);
        if (auto sized = failures.TryResize(rows); !sized) {
            return sized;
        }

        auto done = RunExtractTasks(state_, rows, [&](usize row) noexcept {
            if (state_.cancel.IsCancellationRequested()) {
                return ErrorCode::Cancelled;
            }

            ErrorCode error = ErrorCode::None;
            ignis::RunDeterministicBody([&]() noexcept {
                bake_material::BakeCloudMedium medium(state_.allocator, program_);
                auto ran = medium.Prepare();
                if (ran) {
                    ran = run(static_cast<uint32>(row), medium);
                }

                if (!ran) {
                    error = ran.Error();
                    failures[row] = medium.FailedValue();
                }
            });
            return error;
        });
        if (done || done.Error() == ErrorCode::OutOfMemory ||
            done.Error() == ErrorCode::Cancelled) {
            return done;
        }

        // 앞의 줄은 모두 성공했으므로 처음 만나는 것이 돌려받은 오류의 줄이다.
        for (const Optional<material::IrValueId>& failure : failures) {
            if (failure.HasValue()) {
                return Fail(failure.Value());
            }
        }

        return done;
    }

private:
    // 계약 위반(IGN033)을 낸다. value가 있으면 그 노드를 가리킨다.
    Result<void> Fail(material::IrValueId value) noexcept;

    ExtractState& state_;
    bake_material::BakeContextTable table_;
    SurfaceTextures textures_;
    Array<const bake_texture::BakeTexture*> slots_;
    bake_material::BakeCloudProgram program_;
};

} // namespace rocks::bake_extract
