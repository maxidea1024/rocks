#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <World/ComponentAssetBoundsSource.h>

namespace rocks {

class EditorPackageSet;

// 메시 에셋에서 소스 변환이 쓰는 값(슬롯의 머티리얼, 크기)을 읽어 둔다(Docs/Design/Hlod 4.1절).
// 같은 메시를 쓰는 Component가 많아도 에셋은 한 번만 연다. 읽으려고 연 패키지는 바로 닫는다.
//
// 사용 예:
//   HlodMeshReader meshes(allocator, packages);
//   if (auto read = meshes.Read(mesh); !read) { return read; }
//   Span<const AssetId> slots = meshes.SlotMaterials(mesh);
//   component.TryWorldBoundsFromAssets(meshes, bounds);
//
// 스레드: 패키지 집합의 게임 스레드 전용이다.
class ROCKS_HLODBUILD_API HlodMeshReader final : public ComponentAssetBoundsSource {
public:
    // packages는 이 객체보다 오래 산다.
    HlodMeshReader(Allocator& allocator, EditorPackageSet& packages) noexcept;

    // mesh를 읽는다. 읽은 메시면 아무것도 하지 않는다. World 객체를 빌리지 않은 자리에서 부른다.
    // 오류: 메시를 열 수 없음(여는 오류 그대로), StaticMesh가 아님 TypeMismatch, 크기를 모름
    // NotFound, 할당 실패.
    Result<void> Read(const AssetId& mesh) noexcept;

    // 슬롯마다의 머티리얼이다. 비면 엔진 기본 머티리얼이다. 읽지 않은 메시면 비어 있다. 다음
    // Read까지 유효하다.
    Span<const AssetId> SlotMaterials(const AssetId& mesh) const noexcept;

    // 읽은 메시가 Polyte를 켰는지다(StaticMesh::virtualGeometry). 읽지 않은 메시면 거짓이다.
    bool UsesPolyte(const AssetId& mesh) const noexcept;

    // 읽은 메시의 지역 상자다. 읽지 않은 에셋은 거짓이다.
    bool Find(const AssetId& asset, ComponentBounds& local) noexcept override;

private:
    struct MeshRow {
        explicit MeshRow(Allocator& allocator) noexcept : materials(allocator) {
        }

        AssetId mesh;
        ComponentBounds bounds;
        Array<AssetId> materials;
        bool usesPolyte = false;
    };

    // mesh가 있거나 들어갈 자리다.
    usize LowerBound(const AssetId& mesh) const noexcept;
    const MeshRow* FindRow(const AssetId& mesh) const noexcept;
    Result<void> ReadSlots(MeshRow& row) noexcept;
    Result<void> ReadBounds(MeshRow& row) noexcept;

    Allocator& allocator_;
    EditorPackageSet& packages_;
    // 에셋 id 순서다.
    Array<MeshRow> rows_;
};

} // namespace rocks
