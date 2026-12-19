#pragma once

#include "../Private/Material/BakeMaterialInputs.h"

#include <Base/NumericLimits.h>
#include <MaterialCompiler/MaterialIrModule.h>
#include <MaterialSchema/MaterialContextValue.h>
#include <MaterialSchema/MaterialDoubleSplit.h>
#include <Platform/Memory.h>

// 해석기 시험 공급이다(Docs/Design/Ignis 14.9.7절 "해석기" — CPU 단독). 문맥 값 번호마다 칸 값을
// 두고, 파라미터는 모듈 파라미터 테이블의 기본값(Double은 SplitMaterialDouble — 런타임 상수
// 프로그램과 같다), 컬렉션은 (index, vectors, 0, 1), profile 행은 profile id 하위 byte다.
namespace rocks::bake_material_test {

// 꼭짓점 없음(NoBakeMaterialCorner) 호출의 꼭짓점 칸 번호다.
inline constexpr uint32 NoCornerSlot = bake_material::BakeMaterialCorners;
inline constexpr uint32 CornerSlots = bake_material::BakeMaterialCorners + 1;
inline constexpr uint32 MaxTestInputs = 8;
// profile 행은 id 하위 byte다.
inline constexpr uint64 ProfileRowMask = 0xFFu;

inline uint32 Bits(float value) noexcept {
    uint32 bits = 0;
    platform::MemoryCopy(&bits, &value, sizeof(bits));
    return bits;
}

inline float FloatOf(uint32 bits) noexcept {
    float value = 0.0f;
    platform::MemoryCopy(&value, &bits, sizeof(value));
    return value;
}

// 같은 bit이거나 둘 다 NaN이다.
inline bool Same(float actual, float expected) noexcept {
    return Bits(actual) == Bits(expected) || (actual != actual && expected != expected);
}

inline uint32 ContextIndex(StringView name) noexcept {
    const Span<const material::MaterialContextValue> values = material::MaterialContextValues();
    for (usize index = 0; index < values.Size(); ++index) {
        if (values[index].name == name) {
            return static_cast<uint32>(index);
        }
    }

    return NumericLimits<uint32>::Max();
}

// 시험 공급이다. lanes가 1이면 모든 칸이 그 한 칸이다. corners가 참이면 words는 블록 넷(꼭짓점
// 0·1·2, 꼭짓점 없음 — 블록마다 lanes × width word)이고 묶음의 corner로 고른다.
class TestInputs final : public bake_material::BakeMaterialInputs {
public:
    void Set(StringView name, const uint32* words, uint32 width, uint32 lanes,
             bool corners = false) noexcept {
        entries_[count_++] = Entry{ContextIndex(name), words, width, lanes, corners, {}};
    }

    // name의 공급 호출 수다(꼭짓점 칸 corner만 — NoCornerSlot은 꼭짓점 없음, CornerSlots면 모두).
    uint32 Calls(StringView name, uint32 corner = CornerSlots) const noexcept {
        const uint32 context = ContextIndex(name);
        for (uint32 index = 0; index < count_; ++index) {
            const Entry& entry = entries_[index];
            if (entry.context != context) {
                continue;
            }

            if (corner < CornerSlots) {
                return entry.calls[corner];
            }

            uint32 total = 0;
            for (const uint32 calls : entry.calls) {
                total += calls;
            }

            return total;
        }

        return 0;
    }

    void ResetCalls() noexcept {
        for (uint32 index = 0; index < count_; ++index) {
            for (uint32& calls : entries_[index].calls) {
                calls = 0;
            }
        }

        parameterCalls = 0;
        collectionCalls = 0;
        profileCalls = 0;
    }

    // 파라미터 기본값을 읽을 모듈이다.
    const material::IrModule* module = nullptr;
    // 인자 있는 마지막 Extern 호출의 인자 수와 첫 인자 칸 0의 첫 word다.
    uint32 lastArgumentCount = 0;
    uint32 lastArgumentWord = 0;
    uint32 parameterCalls = 0;
    uint32 collectionCalls = 0;
    uint32 profileCalls = 0;
    // 참이면 profile 행을 id 하위 32 bit 그대로 준다(255 넘는 행 — 공급 계약 위반 시험).
    bool unmaskedProfileRow = false;

    Result<void> Extern(const material::IrValue& value,
                        Span<const bake_material::BakeMaterialSlot> arguments,
                        const bake_material::BakeMaterialBatch& batch,
                        bake_material::BakeMaterialSlot out) noexcept override {
        if (arguments.Size() > 0) {
            lastArgumentCount = static_cast<uint32>(arguments.Size());
            lastArgumentWord = arguments[0].Lane(0)[0];
        }

        const uint32 corner =
            batch.corner < bake_material::BakeMaterialCorners ? batch.corner : NoCornerSlot;
        for (uint32 index = 0; index < count_; ++index) {
            Entry& entry = entries_[index];
            if (entry.context != static_cast<uint32>(value.immediate[0])) {
                continue;
            }

            ++entry.calls[corner];
            const uint32* block =
                entry.corners ? entry.words + corner * entry.lanes * entry.width : entry.words;
            const uint32 lanes = out.wide ? batch.laneCount : 1;
            for (uint32 lane = 0; lane < lanes; ++lane) {
                const uint32 source = entry.lanes == 1 ? 0 : lane;
                for (uint32 word = 0; word < out.width; ++word) {
                    out.Lane(lane)[word] = block[source * entry.width + word];
                }
            }

            return Result<void>::Success();
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<void> Parameter(const material::IrValue& value,
                           bake_material::BakeMaterialSlot out) noexcept override {
        ++parameterCalls;
        if (module == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        for (const material::IrParameter& parameter : module->Parameters()) {
            if (parameter.id.high != value.immediate[0] || parameter.id.low != value.immediate[1]) {
                continue;
            }

            const bool split = parameter.type.scalar == material::IrScalar::Double;
            for (uint32 component = 0; component < parameter.type.components; ++component) {
                if (split) {
                    const material::MaterialDoubleParts parts =
                        material::SplitMaterialDouble(parameter.defaults[component]);
                    out.Lane(0)[component * 2] = Bits(parts.tile);
                    out.Lane(0)[component * 2 + 1] = Bits(parts.offset);
                } else {
                    out.Lane(0)[component] =
                        Bits(static_cast<float>(parameter.defaults[component]));
                }
            }

            return Result<void>::Success();
        }

        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Result<void> Collection(const material::IrValue& value,
                            bake_material::BakeMaterialSlot out) noexcept override {
        ++collectionCalls;
        const float values[] = {static_cast<float>(value.immediate[2]),
                                static_cast<float>(value.immediate[3]), 0.0f, 1.0f};
        for (uint32 component = 0; component < out.width; ++component) {
            out.Lane(0)[component] = Bits(values[component]);
        }

        return Result<void>::Success();
    }

    Result<void> SubsurfaceProfile(const material::IrValue& value, uint32& row) noexcept override {
        ++profileCalls;
        row = static_cast<uint32>(unmaskedProfileRow ? value.immediate[1]
                                                     : value.immediate[1] & ProfileRowMask);
        return Result<void>::Success();
    }

private:
    struct Entry {
        uint32 context = 0;
        const uint32* words = nullptr;
        uint32 width = 0;
        uint32 lanes = 0;
        bool corners = false;
        uint32 calls[CornerSlots] = {};
    };

    Entry entries_[MaxTestInputs];
    uint32 count_ = 0;
};

} // namespace rocks::bake_material_test
