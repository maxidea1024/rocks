#pragma once

#include <AssetRuntime/BulkData.h>
#include <AssetRuntime/Package.h>
#include <Collision/MaterialMaskAddress.h>
#include <Collision/MaterialMaskData.h>
#include <Core/Containers/Span.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <Meta/Annotations.h>

// 물리 재질 마스크 에셋이다(Docs/Design/PhysicsModule 14.4절, UE UPhysicalMaterialMask). 머티리얼
// 하나를 쓰는 표면을 그림의 색으로 나눠 색마다 다른 물리 재질을 준다. 색마다의 재질은 머티리얼의
// physicalMaterialMap에 있다. 질의의 hit 재질만 고르고 시뮬레이션 접촉에는 쓰지 않는다.
//
// 그림은 임포트할 때 색 번호로 바꿔 저장한다. 에디터 패키지와 쿠킹 패키지의 데이터가 같다.
//
// 사용 예:
//   if (mask.HasMask()) {
//       auto bytes = package.BulkBytes(mask.cells);
//       if (!bytes) { return Result<void>::Failure(bytes.Error()); }
//       auto made = mask.MakeMaskData(allocator, bytes.Value());
//   }
//
// 스레드: 에셋 객체 Registry의 소유 스레드(게임 스레드) 전용이다. 만든 MaterialMaskData는 불변이다.
namespace rocks {

ROCKS_CLASS()
class ROCKS_PHYSICSASSETS_API PhysicalMaterialMask final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit PhysicalMaterialMask(Allocator& allocator) noexcept {
        (void)allocator;
    }

    // 마스크를 읽을 메시 UV 채널이다.
    ROCKS_PROPERTY(Edit, Category = "Texture Source", DisplayName = "UV Channel Index", Max = 7,
                   Help = "Mesh UV channel used to look up this mask.")
    uint32 uvChannel = 0;
    // UV가 [0, 1] 밖일 때의 규칙이다.
    ROCKS_PROPERTY(Edit, Category = "Texture Source", DisplayName = "X-axis Tiling Method")
    MaterialMaskAddress addressX = MaterialMaskAddress::Wrap;
    ROCKS_PROPERTY(Edit, Category = "Texture Source", DisplayName = "Y-axis Tiling Method")
    MaterialMaskAddress addressY = MaterialMaskAddress::Wrap;

    // 임포트 결과다. 그림을 아직 임포트하지 않았으면 셋 다 비어 있다.
    ROCKS_PROPERTY(DisplayOnly, Category = "Info") uint32 width = 0;
    ROCKS_PROPERTY(DisplayOnly, Category = "Info") uint32 height = 0;
    // 텍셀마다의 색 번호다(MaterialMaskData의 배치).
    ROCKS_PROPERTY() BulkDataRef cells;

    // 그림을 임포트했는지다.
    bool HasMask() const noexcept {
        return !cells.IsEmpty();
    }

    // 필드가 규칙에 맞는지다. 오류: UV 채널이나 주소 방식이 범위 밖이면 InvalidArgument, 크기와
    // bulk의 길이가 맞지 않으면 CorruptData.
    Result<void> Validate() const noexcept;

    // 질의가 읽을 값을 만든다. bytes는 이 에셋 패키지의 cells byte다. 그림이 없으면 null이다. 오류:
    // Validate와 ValidateMaterialMaskCells의 오류, 할당 실패.
    Result<SharedPtr<const MaterialMaskData>> MakeMaskData(Allocator& allocator,
                                                           Span<const uint8> bytes) const noexcept;
};

} // namespace rocks
