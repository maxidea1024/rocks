#pragma once

#include <Base/Types.h>

namespace rocks::material {

class MaterialNodeLibrary;

// 노드 묶음 등록 하나를 소유한다. 없어질 때 묶음을 뺀다. 이동만 된다.
//
// 사용 예(모듈):
//   Result<void> TerrainMaterialModule::Startup() {
//       auto nodes = material::RegisterMaterialNodes(desc);
//       ...
//       nodes_ = Move(nodes.Value());
//   }
//   void TerrainMaterialModule::Shutdown() { nodes_.Reset(); }
//
// 스레드: 등록한 스레드에서 없앤다. 수명: 라이브러리보다 먼저 없어진다.
class ROCKS_MATERIALSCHEMA_API MaterialNodeRegistration {
public:
    MaterialNodeRegistration() noexcept = default;
    MaterialNodeRegistration(MaterialNodeRegistration&& other) noexcept;
    MaterialNodeRegistration& operator=(MaterialNodeRegistration&& other) noexcept;
    MaterialNodeRegistration(const MaterialNodeRegistration&) = delete;
    MaterialNodeRegistration& operator=(const MaterialNodeRegistration&) = delete;
    ~MaterialNodeRegistration() noexcept;

    // 묶음을 지금 뺀다. 할당하지 않으며 실패하지 않는다. 이미 뺐으면 아무 일도 하지 않는다.
    void Reset() noexcept;

    explicit operator bool() const noexcept {
        return library_ != nullptr;
    }

private:
    friend class MaterialNodeLibrary;

    MaterialNodeRegistration(MaterialNodeLibrary& library, uint64 id) noexcept
        : library_(&library), id_(id) {
    }

    MaterialNodeLibrary* library_ = nullptr;
    uint64 id_ = 0;
};

} // namespace rocks::material
