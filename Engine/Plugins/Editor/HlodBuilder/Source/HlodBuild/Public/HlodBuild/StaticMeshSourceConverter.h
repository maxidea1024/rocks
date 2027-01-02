#pragma once

#include <Core/Memory/UniquePtr.h>
#include <HlodBuild/HlodMeshReader.h>
#include <HlodBuildInterface/HlodSourceConverter.h>
#include <LevelMeshBatching/MeshBatchRecord.h>

namespace rocks {

// 정적 메시와 그 파생(인스턴스 묶음도 든다)을 HLOD 소스로 바꾼다(Docs/Design/Hlod 4.1절). 스플라인
// 메시는 휨 때문에 인스턴스로 그릴 수 없어 자기 클래스의 설정을 남긴다.
//
// 사용 예:
//   StaticMeshSourceConverter meshes(GeneratedType<StaticMeshComponent>::Id());
//   if (auto added = table.Add(meshes); !added) { return added; }
class ROCKS_HLODBUILD_API StaticMeshSourceConverter final : public HlodSourceConverter {
public:
    // type은 StaticMeshComponent나 SplineMeshComponent다.
    explicit StaticMeshSourceConverter(TypeId type) noexcept : type_(type) {
    }

    TypeId ComponentType() const noexcept override {
        return type_;
    }

    Result<void> Begin(const HlodSourceContext& context) noexcept override;
    void End() noexcept override;
    Result<bool> Convert(const HlodSourceContext& context, ObjectHandle component,
                         HlodSource& out) noexcept override;

private:
    // 굽기 한 번 동안의 자료다.
    struct Session {
        Session(Allocator& allocator, EditorPackageSet& packages) noexcept
            : recorder(allocator), meshes(allocator, packages) {
        }

        mesh_batch::ComponentRecorder recorder;
        HlodMeshReader meshes;
    };

    TypeId type_;
    UniquePtr<Session> session_;
};

} // namespace rocks
