#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Result.h>
#include <Localization/Loc.h>
#include <Object/AssetId.h>
#include <PlantGraph/Parameters/PlantGraphParameter.h>
#include <PlantGraph/Parameters/PlantParameterOverride.h>

namespace rocks::plant {

// 식물 그래프가 밖으로 낸 값과, 그 가운데 쓰는 쪽이 적은 것이다.
struct PlantOverrideValues {
    Span<const PlantGraphParameter> parameters{};
    Span<const PlantParameterOverride> overrides{};
    // 쓰는 쪽이 그래프를 정했는지와, 그 그래프를 열었는지다.
    bool hasGraph = false;
    bool isOpened = false;
};

// 그래프가 밖으로 낸 값을 쓰는 쪽에서 바꾸는 일이다(Docs/Design/Foliage 21.9, 21.10절): 인스턴스
// 에셋과 Subgraph 노드다. 고치는 일마다 되돌리기 하나이고, 끌기도 하나다. 소유 스레드 전용이다.
//
// 사용 예:
//   (void)editing.SetNumber(id, PlantParameterType::Number, 250.0);
class PlantOverrideEditing {
public:
    // 바뀐 것이다. Rows는 그래프나 값의 목록처럼 보이는 줄이 달라지는 것이다.
    enum class Seen : uint8 {
        Nothing,
        Values,
        Rows
    };

    using ValuesReader = Delegate<Result<void>(const PlantOverrideValues& values)>;

    virtual ~PlantOverrideEditing() noexcept;

    PlantOverrideEditing(const PlantOverrideEditing&) = delete;
    PlantOverrideEditing& operator=(const PlantOverrideEditing&) = delete;

    virtual bool CanEdit() const noexcept = 0;

    // 부르는 동안만 유효하다. 안에서 에셋을 열지 않는다. 오류: 놓은 뒤 NotReady, 읽기의 오류,
    // reader의 오류.
    virtual Result<void> ReadValues(const ValuesReader& reader) const noexcept = 0;

    // id의 값을 적는다. 그래프의 기본값과 같아도 적는다. 끄는 동안에는 되돌리기를 늘리지 않는다.
    // 오류: 놓은 뒤 NotReady, 읽기 전용 PermissionDenied, 할당 실패. 거절은 Warning을 남긴다.
    virtual Result<void> SetNumber(const Guid& id, PlantParameterType type,
                                   double number) noexcept = 0;
    virtual Result<void> SetObject(const Guid& id, PlantParameterType type,
                                   AssetId asset) noexcept = 0;
    // id의 값을 지워 그래프의 기본값을 쓰게 한다. 없으면 아무 일도 없다. 오류는 SetNumber와 같다.
    virtual Result<void> Remove(const Guid& id, const TextLiteral& title) noexcept = 0;

    // 숫자 끌기다. 끄는 동안 SetNumber가 값을 바꾸고, EndDrag까지가 되돌리기 하나다. 이미 끄는
    // 중이면 앞의 것을 끝낸다. number는 지금 보이는 값이다.
    virtual void BeginDrag(const Guid& id, PlantParameterType type, double number) noexcept = 0;
    virtual void EndDrag(double number) noexcept = 0;
    // 끌기 전으로 되돌린다.
    virtual void CancelDrag() noexcept = 0;
    virtual bool IsDragging() const noexcept = 0;

protected:
    PlantOverrideEditing() noexcept = default;
};

// value를 적는다. 바뀐 것이 있으면 참이다. 오류: 할당 실패.
Result<bool> PutPlantOverride(Array<PlantParameterOverride>& overrides,
                              const PlantParameterOverride& value) noexcept;

// id의 값을 지운다. 있었으면 참이다.
Result<bool> RemovePlantOverride(Array<PlantParameterOverride>& overrides, const Guid& id) noexcept;

// 보이는 줄을 정하는 것의 지문이다. graph는 쓰는 쪽이 정한 그래프다.
ContentHash HashPlantOverrideRows(AssetId graph, const PlantOverrideValues& values) noexcept;

// 적은 값의 지문이다.
ContentHash HashPlantOverrideValues(Span<const PlantParameterOverride> overrides) noexcept;

} // namespace rocks::plant

#endif // ROCKS_WITH_EDITOR_DATA
