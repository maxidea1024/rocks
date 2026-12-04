#pragma once

#include <Core/Result.h>
#include <Object/FunctionCall.h>

// 엔진 수학 미러(CoreTypeBindings Binds 미러) ↔ Sparks 수학 값의 대응 표다(Docs/Design/
// ScriptRuntime/README.ko.md 12절 EI2f4 — SparksBinding B4 수학 미러 행). VM 값은 f64 Scalar
// 묶음이고 엔진 값은 미러 struct다: 필드는 잎 멤버 경로로, 함수 frame 칸은 C++ 형식별 변환으로
// 옮긴다.
namespace rocks::script_math {

// 수학 값 하나의 최대 VM slot 수다(Transform — Location 3·Rotation 4·Scale 3).
inline constexpr usize MaxMathSlots = 10;

// 잎 멤버 경로의 최대 단계 수다(Transform의 `translation`·`x`).
inline constexpr usize MaxLeafDepth = 2;

// 잎 멤버 하나의 엔진 경로다(VM slot 순서). outer가 null이면 미러 struct의 멤버 member, 아니면
// 멤버 outer(struct) 안의 member다.
struct MathLeaf {
    const char* outer;
    const char* member;
};

// 미러 하나다. narrow는 엔진 성분이 float인지다(VM → 엔진은 가장 가까운 float로 반올림하고, float
// 범위를 넘으면 계약 위반이다).
struct MathMirror {
    TypeId type;
    const char* letter;
    uint8 slots;
    bool narrow;
    const MathLeaf* leaves;
    // FunctionCall 매개변수 index에 성분 values(slots개, VM 순서)로 만든 값을 넣는다
    // (SetArgumentValue — 형식이 다르면 TypeMismatch).
    Result<void> (*setArgument)(FunctionCall& call, usize index, const double* values) noexcept;
    // 반환 칸을 성분 values(slots개)로 읽는다. 반환 칸 형식이 다르면 거짓이다.
    bool (*readResult)(const FunctionCall& call, double* values) noexcept;
    // 상자(그 C++ 형식의 값)를 성분 values(slots개, VM 순서)로 읽고, values로 상자를
    // 채운다(스크립트 필드의 객체 밖 상자 — 12절 EI2f8a, 범위·유한성 검사는 호출자가 한다).
    void (*fromBox)(const void* value, double* values) noexcept;
    void (*toBox)(const double* values, void* value) noexcept;
};

// 표의 미러 수다.
inline constexpr usize MathMirrorCount = 14;

// type의 미러다(표 밖이면 null).
const MathMirror* FindMathMirror(TypeId type) noexcept;

// 표 안 순번이다(mirror는 FindMathMirror가 준 것).
usize MathMirrorIndex(const MathMirror& mirror) noexcept;

// VM slot(f64 비트 — mirror.slots개)을 엔진 정밀도의 성분 값으로 옮긴다(narrow면 가장 가까운
// float로 반올림한 값). float 범위를 넘는 성분이 있으면 원인 로그 뒤 거짓이다(VM 값은 늘 유한하다 —
// 조용히 무한을 넣지 않는다).
bool ValuesFromSlots(const MathMirror& mirror, const uint64* slots, double* values) noexcept;

// VM slot(mirror.slots개)을 엔진 정밀도로 담을 수 있는지다(로그 없는 판정 — narrow면 float 범위,
// 아니면 늘 참이다, 12절 EI2f8a Flush 미리 경고).
bool SlotsFitEngine(const MathMirror& mirror, const uint64* slots) noexcept;

// 엔진 성분 값(mirror.slots개)을 VM slot(f64 비트)으로 옮긴다. NaN·무한 성분이 있으면 원인 로그 뒤
// 거짓이다(host 경계의 VM 실수는 유한 — SparksVm V8).
bool SlotsFromValues(const MathMirror& mirror, const double* values, uint64* slots) noexcept;

} // namespace rocks::script_math
