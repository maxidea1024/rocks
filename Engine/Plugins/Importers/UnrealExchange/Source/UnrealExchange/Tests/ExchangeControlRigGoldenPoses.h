#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks::exchange_control_rig_test {

// UE의 Control Rig가 낸 자세다(Docs/Design/UnrealExchange 28.14절 — URocksExportGoldenLibrary::
// WriteControlRigPoses). 프레임마다 넣은 것과, 그것으로 한 번 돈 뒤의 모든 본이 있다.
struct ExchangeControlRigGoldenPoses {
    enum class InputKind : uint8 {
        // 본의 local이다.
        Bone,
        // 컨트롤의 값이다.
        Float,
        Position,
        Transform
    };

    struct Input {
        explicit Input(Allocator& allocator) noexcept : name(allocator) {
        }

        InputKind kind = InputKind::Bone;
        String name;
        // Float은 number, Position은 value의 이동만 쓴다.
        double number = 0.0;
        Transform3d value;
    };

    // 본 하나의 rig 공간 변환이다.
    struct Bone {
        explicit Bone(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        Transform3d value;
    };

    struct Frame {
        explicit Frame(Allocator& allocator) noexcept : inputs(allocator), bones(allocator) {
        }

        // UE가 넣은 차례다.
        Array<Input> inputs;
        Array<Bone> bones;
    };

    struct Rig {
        explicit Rig(Allocator& allocator) noexcept : name(allocator), frames(allocator) {
        }

        String name;
        Array<Frame> frames;
    };

    explicit ExchangeControlRigGoldenPoses(Allocator& allocator) noexcept : rigs(allocator) {
    }

    // 저장소의 GoldenControlRigPoses.txt를 읽는다. 모르는 줄이나 이어지지 않는 프레임이 있으면
    // 거짓이다.
    bool Read(Allocator& allocator) noexcept;

    Array<Rig> rigs;
};

} // namespace rocks::exchange_control_rig_test
