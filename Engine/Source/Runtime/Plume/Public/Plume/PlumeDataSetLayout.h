#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Plume/PlumeHalfColumns.h>
#include <Plume/PlumeSimTarget.h>
#include <Plume/PlumeTypeId.h>

namespace rocks {

// 데이터셋 변수 하나의 열 배치다(UE FNiagaraVariableLayoutInfo). 열 번호는 종류마다 0부터다.
struct PlumeDataSetVariable {
    StringView name;
    PlumeTypeId type;
    uint32 floatStart = 0;
    uint32 int32Start = 0;
    uint32 halfStart = 0;
    uint32 floatCount = 0;
    uint32 int32Count = 0;
    uint32 halfCount = 0;
};

// 입자 데이터셋의 열 배치다(Docs/Design/Plume/05-ParametersAndData.ko.md 5.6·5.8.3절, UE
// FNiagaraDataSetCompiledData). 변수를 더한 순서로 종류마다 열을 이어 붙인다.
//
// 사용 예:
//   PlumeDataSetLayout layout;
//   layout.AddVariable("Particles.Position", PlumeTypes::Position); // float 열 0–2
//   layout.AddVariable("Particles.ID", PlumeTypes::Id);             // int32 열 0–1
//   layout.SetRequiresPersistentIds(true);
//
// 수명: ParticleSet이 가리키므로 셋보다 오래 살아야 하고, 셋을 Init한 뒤에는 바꾸지 않는다.
class ROCKS_PLUME_API PlumeDataSetLayout {
public:
    PlumeDataSetLayout() noexcept;

    PlumeDataSetLayout(const PlumeDataSetLayout&) = delete;
    PlumeDataSetLayout& operator=(const PlumeDataSetLayout&) = delete;
    PlumeDataSetLayout(PlumeDataSetLayout&&) noexcept = default;
    PlumeDataSetLayout& operator=(PlumeDataSetLayout&&) noexcept = default;

    // 변수를 더하고 index를 돌려준다. 이름 비교는 ASCII 대소문자 무시다. halves가 Float면 half
    // 성분을 float 열로 넓힌다(floatCount에 더하고 halfCount는 0 — 시스템 단계 매개변수 열).
    // 오류: InvalidArgument(빈 이름·데이터셋 열이 될 수 없는 타입), AlreadyExists(같은 이름),
    // CapacityExceeded(종류별 열이 65535개 초과), OutOfMemory.
    Result<int32> AddVariable(StringView name, PlumeTypeId type,
                              PlumeHalfColumns halves = PlumeHalfColumns::Half) noexcept;

    int32 VariableCount() const noexcept;

    // 전제: 0 ≤ index < VariableCount(). name은 layout이 사는 동안 유효하다.
    PlumeDataSetVariable Variable(int32 index) const noexcept;

    // 오류: NotFound.
    Result<int32> FindVariable(StringView name) const noexcept;

    uint32 FloatComponentCount() const noexcept;
    uint32 Int32ComponentCount() const noexcept;
    uint32 HalfComponentCount() const noexcept;

    // 영속 ID(8.6절)를 쓰는가. 쓰면 ParticleSet이 ID 표를 관리한다.
    void SetRequiresPersistentIds(bool value) noexcept;
    bool RequiresPersistentIds() const noexcept;

    void SetSimTarget(PlumeSimTarget value) noexcept;
    PlumeSimTarget SimTarget() const noexcept;

private:
    struct Entry {
        explicit Entry(Allocator& allocator) noexcept : name(allocator) {
        }

        String name;
        PlumeDataSetVariable placement;
    };

    Array<Entry> variables_;
    uint32 floatCount_ = 0;
    uint32 int32Count_ = 0;
    uint32 halfCount_ = 0;
    bool requiresPersistentIds_ = false;
    PlumeSimTarget simTarget_ = PlumeSimTarget::Cpu;
};

} // namespace rocks
