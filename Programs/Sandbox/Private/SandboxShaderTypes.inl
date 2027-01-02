// Sandbox 셰이더 타입 목록이다(SandboxShaders.h·SandboxShaders.cpp가 매크로를 정해 두 번 펼친다).
// SANDBOX_<단계>(변수, 원문 파일, 엔트리), SANDBOX_<단계>_IF(…, 거르기)는 그 형식에서 컴파일하지
// 않는 타입이다(형식 상한 — GLES31_PC의 VS·PS storage block 0, render target 4).
// SANDBOX_PIXEL_REQUIRES·SANDBOX_COMPUTE_REQUIRES는 요구 기능(런타임 확인 기능)을 적은 타입이다. _REQUIRES_IF는 둘 다다.
// SANDBOX_PIXEL_DEV_IF는 개발 전용 PS 타입이다(진단 버퍼 ROCKS_DEBUG_BUFFER, ShaderSystem 7.2절
// 12항).

SANDBOX_VERTEX(FullScreenVS, "FullScreen.rsf", "VSMain")

SANDBOX_VERTEX(SampleVS, "Sample.rsf", "VSMain")
SANDBOX_PIXEL(SamplePS, "Sample.rsf", "PSMain")

SANDBOX_VERTEX(CullingFacingVS, "Culling.rsf", "VSMain")
SANDBOX_PIXEL(CullingFacingPS, "Culling.rsf", "PSMain")

SANDBOX_VERTEX(MsaaCoverVS, "Msaa.rsf", "CoverVS")
SANDBOX_PIXEL(MsaaCoverPS, "Msaa.rsf", "CoverPS")
SANDBOX_PIXEL(MsaaLoadPS, "Msaa.rsf", "LoadPS")
SANDBOX_PIXEL_REQUIRES(MsaaPatternPS, "MsaaPattern.rsf", "PatternPS",
                       ::rocks::shader::ShaderFeatureSampleRateShading)
SANDBOX_PIXEL_REQUIRES(PixelStorageMarkPS, "PixelStorage.rsf", "MarkPS",
                       ::rocks::shader::ShaderFeaturePixelStorage)
SANDBOX_PIXEL_REQUIRES(PixelStorageMarkOnlyPS, "PixelStorage.rsf", "MarkOnlyPS",
                       ::rocks::shader::ShaderFeaturePixelStorage)
SANDBOX_COMPUTE_IF(ImageAtomic64ClearCS, "ImageAtomic64.rsf", "ClearCS", Image64Formats)
SANDBOX_PIXEL_REQUIRES_IF(ImageAtomic64MarkPS, "ImageAtomic64.rsf", "MarkPS",
                          ::rocks::shader::ShaderFeaturePixelStorage, Image64Formats)
SANDBOX_COMPUTE_IF(ImageAtomic64ReadCS, "ImageAtomic64.rsf", "ReadCS", Image64Formats)
SANDBOX_COMPUTE_IF(VirtualShadowPoolFillCS, "VirtualShadowPool.rsf", "FillCS", Image64Formats)
SANDBOX_COMPUTE_IF(VirtualShadowHzbMarkCS, "VirtualShadowHzbMark.rsf", "MarkCS", Image64Formats)
SANDBOX_COMPUTE_IF(VirtualShadowSampleCS, "VirtualShadowSampling.rsf", "SampleCS", Image64Formats)
SANDBOX_COMPUTE_REQUIRES(AccelerationStructureTraceCS, "AccelerationStructure.rsf", "TraceCS",
                         ::rocks::shader::ShaderFeatureRayQuery)
SANDBOX_COMPUTE_REQUIRES(RayNearLimitCS, "AccelerationStructure.rsf", "NearLimitCS",
                         ::rocks::shader::ShaderFeatureRayQuery)

SANDBOX_VERTEX(BufferBlackVS, "Buffer.rsf", "BlackVS")
SANDBOX_PIXEL(BufferColorPS, "Buffer.rsf", "ColorPS")
SANDBOX_PIXEL(BufferTypedPS, "Buffer.rsf", "TypedPS")
SANDBOX_VERTEX(BufferTypedVS, "Buffer.rsf", "TypedVS")
SANDBOX_PIXEL_IF(BufferStructuredPS, "Buffer.rsf", "StructuredPS", NoGraphicsStorageBlocks)
SANDBOX_VERTEX_IF(BufferRawVS, "Buffer.rsf", "RawVS", NoGraphicsStorageBlocks)
SANDBOX_PIXEL(BufferOutsidePS, "Buffer.rsf", "OutsidePS")

SANDBOX_VERTEX(CommandFillVS, "Command.rsf", "FillVS")
SANDBOX_PIXEL(CommandFillPS, "Command.rsf", "FillPS")
SANDBOX_COMPUTE(CommandWriterCS, "Command.rsf", "WriterCS")
SANDBOX_VERTEX(CommandReaderVS, "Command.rsf", "ReaderVS")
SANDBOX_PIXEL_IF(CommandReaderPS, "Command.rsf", "ReaderPS", NoGraphicsStorageBlocks)
SANDBOX_PIXEL_REQUIRES(CommandThreeTablePS, "Command.rsf", "ThreeTablePS",
                       ::rocks::shader::ShaderFeaturePixelStorage)
SANDBOX_COMPUTE(CommandArgumentsCS, "Command.rsf", "ArgumentsCS")
SANDBOX_COMPUTE(CommandMarkerCS, "Command.rsf", "MarkerCS")
SANDBOX_COMPUTE(CommandOutsideCS, "Command.rsf", "OutsideCS")

SANDBOX_COMPUTE(GraphSequenceCS, "GraphCompute.rsf", "SequenceCS")
SANDBOX_COMPUTE(GraphArgumentsCS, "GraphCompute.rsf", "ArgumentsCS")
SANDBOX_COMPUTE(GraphPatternCS, "GraphCompute.rsf", "PatternCS")
SANDBOX_PIXEL_IF(CommandMrtPS, "Command.rsf", "MrtPS", EightRenderTargets)
SANDBOX_PIXEL_IF(CommandDualSourcePS, "Command.rsf", "DualSourcePS", DualSourceBlending)

SANDBOX_PIXEL(TintPS, "Tint.rsf", "TintPS")

SANDBOX_VERTEX(ConstantVS, "Constant.rsf", "ConstantVS")
SANDBOX_PIXEL(ConstantPS, "Constant.rsf", "ConstantPS")
SANDBOX_PIXEL(ConstantAltPS, "Constant.rsf", "ConstantAltPS")
SANDBOX_COMPUTE(ConstantCS, "Constant.rsf", "ConstantCS")
SANDBOX_VERTEX(ConstantManyVS, "ConstantMany.rsf", "ConstantManyVS")
SANDBOX_PIXEL(ConstantManyPS, "ConstantMany.rsf", "ConstantManyPS")
SANDBOX_VERTEX_IF(ConstantWideVS, "ConstantWide.rsf", "ConstantWideVS", D3D12Only)
SANDBOX_PIXEL_IF(ConstantWidePS, "ConstantWide.rsf", "ConstantWidePS", D3D12Only)
SANDBOX_PIXEL_DEV_IF(ConstantWideDebugPS, "ConstantWide.rsf", "ConstantWideDebugPS", D3D12Only)

SANDBOX_PIXEL(FormatFloatColorPS, "Format.rsf", "FloatColorPS")
SANDBOX_PIXEL(FormatIntColorPS, "Format.rsf", "IntColorPS")
SANDBOX_PIXEL(FormatUintColorPS, "Format.rsf", "UintColorPS")
SANDBOX_PIXEL(FormatLoadFloatPS, "Format.rsf", "LoadFloatPS")
SANDBOX_PIXEL(FormatLoadStencilPS, "Format.rsf", "LoadStencilPS")

SANDBOX_PIXEL(SliceWhitePS, "SliceAttachment.rsf", "WhitePS")
SANDBOX_PIXEL(SliceHalfPS, "SliceAttachment.rsf", "HalfPS")
SANDBOX_PIXEL(SliceMsaaLayerPS, "SliceAttachment.rsf", "MsaaLayerPS")

SANDBOX_COMPUTE(StorageColumnsCS, "StorageTarget.rsf", "ColumnsCS")
SANDBOX_COMPUTE(StorageFillCubeCS, "StorageTarget.rsf", "FillCubeCS")
SANDBOX_COMPUTE(StorageFillCubeArrayCS, "StorageTarget.rsf", "FillCubeArrayCS")
SANDBOX_COMPUTE(StorageFillFaceLayerCS, "StorageTarget.rsf", "FillFaceLayerCS")
SANDBOX_COMPUTE(StorageFillFaceCS, "StorageTarget.rsf", "FillFaceCS")
SANDBOX_PIXEL(StorageDrawPS, "StorageTarget.rsf", "DrawPS")

SANDBOX_VERTEX(MultiTextureVS, "MultiTexture.rsf", "MultiVS")
SANDBOX_PIXEL(MultiTexturePS, "MultiTexture.rsf", "MultiPS")
SANDBOX_PIXEL(EmptyTexturePS, "MultiTexture.rsf", "EmptyPS")

SANDBOX_PIXEL(TextureArrayPS, "Texture.rsf", "ArrayPS")
SANDBOX_PIXEL(TextureVolumePS, "Texture.rsf", "VolumePS")
SANDBOX_PIXEL(TextureCubePS, "Texture.rsf", "CubePS")
SANDBOX_PIXEL(TextureCubeArrayPS, "Texture.rsf", "CubeArrayPS")
SANDBOX_PIXEL(TextureLoadPS, "Texture.rsf", "LoadPS")
SANDBOX_PIXEL(TextureLoadMipPS, "Texture.rsf", "LoadMipPS")
SANDBOX_PIXEL(TextureArrayMipPS, "Texture.rsf", "ArrayMipPS")
SANDBOX_PIXEL(TextureVolumeMipPS, "Texture.rsf", "VolumeMipPS")
SANDBOX_PIXEL(TextureAddressWPS, "Texture.rsf", "AddressWPS")
SANDBOX_PIXEL(TextureComparePS, "Texture.rsf", "ComparePS")
SANDBOX_PIXEL(TextureCompareLinearPS, "Texture.rsf", "CompareLinearPS")
SANDBOX_PIXEL(TextureGrazingPS, "Texture.rsf", "GrazingPS")

SANDBOX_COMPUTE(TextureViewFillCS, "TextureView.rsf", "FillCS")
SANDBOX_COMPUTE(TextureViewReduceCS, "TextureView.rsf", "ReduceCS")
SANDBOX_PIXEL(TextureViewLevelPS, "TextureView.rsf", "LevelPS")
SANDBOX_PIXEL(TextureViewLayerPS, "TextureView.rsf", "LayerPS")

SANDBOX_PIXEL(TextureCopyRegionLevelPS, "TextureCopyRegion.rsf", "LevelPS")

SANDBOX_PIXEL(VirtualTexturePatternPS, "VirtualTexturePattern.rsf", "PatternPS")
SANDBOX_PIXEL(VirtualTextureReadPS, "VirtualTextureRead.rsf", "ReadPS")
SANDBOX_PIXEL_REQUIRES(VirtualTextureFeedbackPS, "VirtualTextureRead.rsf", "FeedbackPS",
                       ::rocks::shader::ShaderFeaturePixelStorage)
SANDBOX_PIXEL(VirtualTextureAdaptiveReadPS, "VirtualTextureRead.rsf", "AdaptiveReadPS")
SANDBOX_PIXEL_REQUIRES(VirtualTextureAdaptiveFeedbackPS, "VirtualTextureRead.rsf",
                       "AdaptiveFeedbackPS", ::rocks::shader::ShaderFeaturePixelStorage)

SANDBOX_COMPUTE(BlockCompressionBc1CS, "BlockCompression.rsf", "Bc1CS")
SANDBOX_COMPUTE(BlockCompressionBc3CS, "BlockCompression.rsf", "Bc3CS")
SANDBOX_COMPUTE(BlockCompressionBc3YCoCgCS, "BlockCompression.rsf", "Bc3YCoCgCS")
SANDBOX_COMPUTE(BlockCompressionBc4CS, "BlockCompression.rsf", "Bc4CS")
SANDBOX_COMPUTE(BlockCompressionBc5CS, "BlockCompression.rsf", "Bc5CS")
SANDBOX_COMPUTE(BlockCompressionEtc2RgbCS, "BlockCompression.rsf", "Etc2RgbCS")
SANDBOX_COMPUTE(BlockCompressionEtc2RgbaCS, "BlockCompression.rsf", "Etc2RgbaCS")
SANDBOX_COMPUTE(BlockCompressionEtc2YCoCgCS, "BlockCompression.rsf", "Etc2YCoCgCS")
SANDBOX_COMPUTE(BlockCompressionEacR11CS, "BlockCompression.rsf", "EacR11CS")
SANDBOX_COMPUTE(BlockCompressionEacRg11CS, "BlockCompression.rsf", "EacRg11CS")

SANDBOX_VERTEX(VertexFloatVS, "Vertex.rsf", "FloatVS")
SANDBOX_VERTEX(VertexIntVS, "Vertex.rsf", "IntVS")
SANDBOX_VERTEX(VertexUintVS, "Vertex.rsf", "UintVS")
SANDBOX_VERTEX(VertexInstanceVS, "Vertex.rsf", "InstanceVS")
SANDBOX_VERTEX(VertexNoInputVS, "Vertex.rsf", "NoInputVS")
SANDBOX_PIXEL(VertexColorPS, "Vertex.rsf", "ColorPS")

SANDBOX_PIXEL(ViewRead2DPS, "ViewDimension.rsf", "Read2DPS")
SANDBOX_PIXEL(ViewReadLayer0PS, "ViewDimension.rsf", "ReadLayer0PS")
SANDBOX_PIXEL(ViewReadLayer4PS, "ViewDimension.rsf", "ReadLayer4PS")
SANDBOX_PIXEL(ViewReadCubeArrayPS, "ViewDimension.rsf", "ReadCubeArrayPS")
SANDBOX_COMPUTE(ViewFillFaceCS, "ViewDimension.rsf", "FillFaceCS")
SANDBOX_COMPUTE(ViewFillCubeCS, "ViewDimension.rsf", "FillCubeCS")
