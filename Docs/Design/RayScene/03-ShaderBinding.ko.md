# 3. 셰이더 바인딩

ShaderSystem 문서 개정 101·102가 이 장을 가리킨다. 구현함(RT2, 삼각형 법선 읽기는 테이블이 생기는 RT3).

- **종류와 모양.** `RaytracingAccelerationStructure`는 종류 `StorageBufferRead`, 새 모양 `ShaderResourceShape::AccelerationStructure`(값 13)다. 버퍼 읽기 view와 같은 register(t)와 같은 slot 이름 테이블(`bindings.bufferViews`)을 쓴다. 원소 타입과 구조화 원소 byte는 없다. 배치 버전(5)은 그대로다. 앞서 쿠킹한 셰이더의 byte가 바뀌지 않는다.
- **D3D12 리플렉션.** `D3D_SIT_RTACCELERATIONSTRUCTURE`를 위 종류와 모양으로 옮긴다.
- **Vulkan 리플렉션.** descriptor 종류 `ACCELERATION_STRUCTURE_KHR`를 옮긴다. 장치는 descriptor set 배치와 pool에 같은 종류를 쓰고, 묶을 때 `VkWriteDescriptorSetAccelerationStructureKHR`를 붙인다.
- **그 밖의 형식.** D3D11, OpenGL ES, Metal 형식의 셰이더가 이 자원을 선언하면 컴파일 오류다("acceleration structures need rayQuery in both the shader type's required features and the format's features").
- **기능 비트.** 셰이더 형식 정의 `features`에 `rayQuery`(`ShaderFeatureRayQuery`)를 더하고 D3D12_SM6과 VULKAN_SM5에만 둔다. 이것은 "형식이 컴파일할 수 있다"는 뜻이다. 장치 요구가 아니므로 광선 추적이 없는 장치도 같은 형식을 고른다. 셰이더 타입은 `ShaderTypeDesc::requiredFeatures`로 요구하고, 형식에 없으면 그 타입을 쿠킹하지 않는다. 실행 때는 `DeviceFeatures::rayQuery`가 거짓이면 그 파이프라인을 만들지 않는다.
- **서술자.** `shader::ShaderAccelerationStructure`. `GraphBufferSrvParameter`와 `DeviceBufferParameter`가 받고, 생성 HLSL은 `RaytracingAccelerationStructure <이름>;`이고, `#if ROCKS_FEATURE_RAY_QUERY`로 감싼다. 컴파일러가 이 값을 형식의 기능에서 정하므로(ShaderSystem 7장), 구조체 하나를 광선을 쏘는 CS와 쏘지 않는 CS가 함께 쓸 수 있다.
- **렌더 그래프.** 가속 구조 버퍼의 읽기 view 멤버는 pass 종류와 무관하게 `AccelerationStructureRead`로 선언된다. 빌드 pass는 결과 view를 `AccelerationStructureWrite`로 선언하고(읽기 view 하나로 읽기와 빌드를 모두 한다), 입력을 `SrvCompute`, scratch를 `UavCompute`로 선언하는 compute pass다. compute pass와 raster pass는 읽기를, compute pass만 쓰기를 받는다.
- **HLSL 규칙.** `RayQuery`를 쓰는 셰이더는 `Engine/Shaders/Private/RayTracing/RayQueryCommon.rsh`를 포함한다. 히트 구조체(`RayHit`), 후보 삼각형 판정, 삼각형 법선 읽기를 그곳 하나에 둔다. 광선은 HLSL의 `RayDesc`다. 못 맞은 query의 거리는 Vulkan에서 정해지지 않으므로 `CommittedHit`이 광선의 끝을 준다.
