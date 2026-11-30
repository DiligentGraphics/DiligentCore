/*
 *  Copyright 2023-2026 Diligent Graphics LLC
 *
 *  You may not use this file except in compliance with the License (see License.txt).
 *
 *  In no event and under no legal theory, whether in tort (including negligence),
 *  contract, or otherwise, unless required by applicable law (such as deliberate
 *  and grossly negligent acts) or agreed to in writing, shall any Contributor be
 *  liable for any damages, including any direct, indirect, special, incidental,
 *  or consequential damages of any character arising as a result of this License or
 *  out of the use or inability to use the software (including but not limited to damages
 *  for loss of goodwill, work stoppage, computer failure or malfunction, or any and
 *  all other commercial damages or losses), even if such Contributor has been advised
 *  of the possibility of such damages.
 */

/// \file
/// Routines that initialize WebGPU-based engine implementation

#include "pch.h"

#include "WebGPUObjectWrappers.hpp"

#include "EngineFactoryBase.hpp"
#include "EngineFactoryWebGPU.h"

#include "DeviceContextWebGPUImpl.hpp"
#include "RenderDeviceWebGPUImpl.hpp"
#include "SwapChainWebGPUImpl.hpp"
#include "RenderPassWebGPUImpl.hpp"
#include "TextureWebGPUImpl.hpp"
#include "PipelineStateWebGPUImpl.hpp"
#include "PipelineResourceSignatureWebGPUImpl.hpp"
#include "PipelineResourceAttribsWebGPU.hpp"
#include "ShaderResourceCacheWebGPU.hpp"
#include "FenceWebGPUImpl.hpp"
#include "DearchiverWebGPUImpl.hpp"
#include "WebGPUDefinitions.hpp"

#include "StringTools.hpp"
#include "GraphicsAccessories.hpp"

#if !PLATFORM_WEB
#    include "dawn/native/DawnNative.h"
#    include "dawn/dawn_proc.h"
#endif


namespace Diligent
{

/// Engine factory for WebGPU implementation
class EngineFactoryWebGPUImpl final : public EngineFactoryBase<IEngineFactoryWebGPU>
{
public:
    static EngineFactoryWebGPUImpl* GetInstance()
    {
        static EngineFactoryWebGPUImpl TheFactory;
        return &TheFactory;
    }

    using TBase = EngineFactoryBase;

    EngineFactoryWebGPUImpl() :
        TBase{IID_EngineFactoryWebGPU}
    {}

    void DILIGENT_CALL_TYPE EnumerateAdapters(Version              MinVersion,
                                              Uint32&              NumAdapters,
                                              GraphicsAdapterInfo* Adapters) const override final;

    void DILIGENT_CALL_TYPE CreateDearchiver(const DearchiverCreateInfo& CreateInfo,
                                             IDearchiver**               ppDearchiver) const override final;

    void DILIGENT_CALL_TYPE CreateDeviceAndContextsWebGPU(const EngineWebGPUCreateInfo& EngineCI,
                                                          IRenderDevice**               ppDevice,
                                                          IDeviceContext**              ppContexts) override final;

    void DILIGENT_CALL_TYPE CreateSwapChainWebGPU(IRenderDevice*       pDevice,
                                                  IDeviceContext*      pImmediateContext,
                                                  const SwapChainDesc& SCDesc,
                                                  const NativeWindow&  Window,
                                                  ISwapChain**         ppSwapChain) override final;

    void DILIGENT_CALL_TYPE AttachToWebGPUDevice(void*                         wgpuInstance,
                                                 void*                         wgpuAdapter,
                                                 void*                         wgpuDevice,
                                                 const EngineWebGPUCreateInfo& EngineCI,
                                                 IRenderDevice**               ppDevice,
                                                 IDeviceContext**              ppContexts) override final;

    const void* DILIGENT_CALL_TYPE GetProcessTable() const override final;
};

namespace
{

#if !PLATFORM_WEB

void InstancePoolEvents(WGPUInstance wgpuInstance)
{
    wgpuInstanceProcessEvents(wgpuInstance);
}

WebGPUInstanceWrapper InitializeWebGPUInstance(bool EnableUnsafe)
{
    struct SetDawnProcsHelper
    {
        SetDawnProcsHelper()
        {
            dawnProcSetProcs(&dawn::native::GetProcs());
        }
    };
    static SetDawnProcsHelper SetDawnProcs;

    const char* ToggleNames[] = {
        "allow_unsafe_apis"};

    WGPUDawnTogglesDescriptor wgpuDawnTogglesDesc = {};
    wgpuDawnTogglesDesc.chain.sType               = WGPUSType_DawnTogglesDescriptor;
    wgpuDawnTogglesDesc.enabledToggleCount        = _countof(ToggleNames);
    wgpuDawnTogglesDesc.enabledToggles            = ToggleNames;

    const WGPUInstanceFeatureName RequiredFeature = WGPUInstanceFeatureName_TimedWaitAny;
    WGPUInstanceDescriptor        wgpuInstanceDesc{};
    wgpuInstanceDesc.requiredFeatureCount = 1;
    wgpuInstanceDesc.requiredFeatures     = &RequiredFeature;
    if (EnableUnsafe)
    {
        wgpuInstanceDesc.nextInChain = reinterpret_cast<WGPUChainedStruct*>(&wgpuDawnTogglesDesc);
    }
    WebGPUInstanceWrapper wgpuInstance{wgpuCreateInstance(&wgpuInstanceDesc)};
    if (!wgpuInstance)
        LOG_ERROR_AND_THROW("Failed to create WebGPU instance");
    return wgpuInstance;
}

std::vector<WebGPUAdapterWrapper> FindCompatibleAdapters(WGPUInstance wgpuInstance, Version MinVersion)
{
    std::vector<WebGPUAdapterWrapper> wgpuAdapters;

    struct CallbackUserData
    {
        WGPUAdapter              Adapter       = nullptr;
        WGPURequestAdapterStatus RequestStatus = {};
        String                   Message       = {};
        bool                     IsReady       = {};
    };

    auto OnAdapterRequestEnded = [](WGPURequestAdapterStatus Status, WGPUAdapter Adapter, WGPUStringView Message, void* pCallbackUserData, void* pCallbackUserData2) {
        if (pCallbackUserData != nullptr)
        {
            CallbackUserData* pUserData = static_cast<CallbackUserData*>(pCallbackUserData);
            pUserData->Adapter          = Adapter;
            pUserData->RequestStatus    = Status;
            pUserData->IsReady          = true;
            if (WGPUStringViewValid(Message))
                pUserData->Message = WGPUStringViewToString(Message);
        }
    };

    WGPUPowerPreference PowerPreferences[] = {
        WGPUPowerPreference_HighPerformance,
        WGPUPowerPreference_LowPower};

    for (const WGPUPowerPreference& powerPreference : PowerPreferences)
    {
        CallbackUserData UserData{};

        WGPURequestAdapterOptions Options{};
        Options.powerPreference      = powerPreference;
        Options.backendType          = WGPUBackendType_Undefined;
        Options.forceFallbackAdapter = false;
        Options.featureLevel         = WGPUFeatureLevel_Core;
        WGPURequestAdapterCallbackInfo CallbackInfo{};
        CallbackInfo.mode      = WGPUCallbackMode_AllowProcessEvents;
        CallbackInfo.callback  = OnAdapterRequestEnded;
        CallbackInfo.userdata1 = &UserData;
        wgpuInstanceRequestAdapter(wgpuInstance, &Options, CallbackInfo);

        while (!UserData.IsReady)
            InstancePoolEvents(wgpuInstance);

        if (UserData.RequestStatus == WGPURequestAdapterStatus_Success)
        {
            auto adapter_it = std::find_if(wgpuAdapters.begin(), wgpuAdapters.end(),
                                           [&](const auto& wgpuAdapter) { return wgpuAdapter.Get() == UserData.Adapter; });

            if (adapter_it == wgpuAdapters.end())
                wgpuAdapters.emplace_back(UserData.Adapter);
        }
        else
        {
            LOG_WARNING_MESSAGE(UserData.Message);
        }
    }

    return wgpuAdapters;
}

static void DeviceLostCallback(WGPUDevice const*    device,
                               WGPUDeviceLostReason Reason,
                               WGPUStringView       Message,
                               void*                userdata1,
                               void*                userdata2)
{
    if (Reason != WGPUDeviceLostReason_Destroyed &&
        Reason != WGPUDeviceLostReason_CallbackCancelled &&
        WGPUStringViewValid(Message))
    {
        LOG_DEBUG_MESSAGE(DEBUG_MESSAGE_SEVERITY_ERROR, "WebGPU: ", WGPUStringViewToString(Message));
    }
}

static void UncapturedErrorCallback(WGPUDevice const* device,
                                    WGPUErrorType     MessageType,
                                    WGPUStringView    Message,
                                    void*             userdata1,
                                    void*             userdata2)
{
    if (WGPUStringViewValid(Message))
    {
        LOG_DEBUG_MESSAGE(DEBUG_MESSAGE_SEVERITY_ERROR, "WebGPU: ", WGPUStringViewToString(Message));
    }
}

WebGPUDeviceWrapper CreateDeviceForAdapter(const DeviceFeatures& Features, WGPUInstance wgpuInstance, WGPUAdapter wgpuAdapter)
{
    WGPULimits SupportedLimits{};
    wgpuAdapterGetLimits(wgpuAdapter, &SupportedLimits);

    std::vector<WGPUFeatureName> wgpuFeatures{};
    {
        auto AddWGPUFeature = [wgpuAdapter, &wgpuFeatures](bool Required, WGPUFeatureName wgpuFeature) {
            if (Required && wgpuAdapterHasFeature(wgpuAdapter, wgpuFeature))
                wgpuFeatures.push_back(wgpuFeature);
        };

        AddWGPUFeature(Features.DepthBiasClamp, WGPUFeatureName_DepthClipControl);
        AddWGPUFeature(Features.TimestampQueries || Features.DurationQueries, WGPUFeatureName_TimestampQuery);
        AddWGPUFeature(Features.DurationQueries, WGPUFeatureName_ChromiumExperimentalTimestampQueryInsidePasses);
        AddWGPUFeature(Features.TextureCompressionBC, WGPUFeatureName_TextureCompressionBC);
        AddWGPUFeature(Features.TextureCompressionETC2, WGPUFeatureName_TextureCompressionETC2);
        AddWGPUFeature(Features.ShaderFloat16, WGPUFeatureName_ShaderF16);
        AddWGPUFeature(Features.WaveOp, WGPUFeatureName_Subgroups);
        AddWGPUFeature(Features.TextureComponentSwizzle, WGPUFeatureName_TextureComponentSwizzle);

        if (wgpuAdapterHasFeature(wgpuAdapter, WGPUFeatureName_Depth32FloatStencil8))
            wgpuFeatures.push_back(WGPUFeatureName_Depth32FloatStencil8);

        if (wgpuAdapterHasFeature(wgpuAdapter, WGPUFeatureName_Float32Filterable))
            wgpuFeatures.push_back(WGPUFeatureName_Float32Filterable);

        if (wgpuAdapterHasFeature(wgpuAdapter, WGPUFeatureName_Float32Blendable))
            wgpuFeatures.push_back(WGPUFeatureName_Float32Blendable);

        if (wgpuAdapterHasFeature(wgpuAdapter, WGPUFeatureName_IndirectFirstInstance))
            wgpuFeatures.push_back(WGPUFeatureName_IndirectFirstInstance);

        if (wgpuAdapterHasFeature(wgpuAdapter, WGPUFeatureName_RG11B10UfloatRenderable))
            wgpuFeatures.push_back(WGPUFeatureName_RG11B10UfloatRenderable);

        if (wgpuAdapterHasFeature(wgpuAdapter, WGPUFeatureName_BGRA8UnormStorage))
            wgpuFeatures.push_back(WGPUFeatureName_BGRA8UnormStorage);

        if (wgpuAdapterHasFeature(wgpuAdapter, WGPUFeatureName_TextureFormatsTier2))
            wgpuFeatures.push_back(WGPUFeatureName_TextureFormatsTier2);
        else if (wgpuAdapterHasFeature(wgpuAdapter, WGPUFeatureName_TextureFormatsTier1))
            wgpuFeatures.push_back(WGPUFeatureName_TextureFormatsTier1);
    }

    struct CallbackUserData
    {
        WGPUDevice              Device        = nullptr;
        WGPURequestDeviceStatus RequestStatus = {};
        String                  Message       = {};
        bool                    IsReady       = {};
    } UserData;

    auto OnDeviceRequestEnded = [](WGPURequestDeviceStatus Status, WGPUDevice Device, WGPUStringView Message, void* pCallbackUserData, void* pCallbackUserData2) {
        if (pCallbackUserData != nullptr)
        {
            CallbackUserData* pUserData = static_cast<CallbackUserData*>(pCallbackUserData);
            pUserData->Device           = Device;
            pUserData->RequestStatus    = Status;
            pUserData->IsReady          = true;
            if (WGPUStringViewValid(Message))
                pUserData->Message = WGPUStringViewToString(Message);
        }
    };

    // Keep timestamp conversion enabled: QueryWebGPUImpl reports a nanosecond frequency.
    const char* EnabledToggles[] = {
        "use_dxc",
    };
    // Preserve native timestamp precision so short GPU workloads remain measurable.
    const char* DisabledToggles[] = {
        "timestamp_quantization",
    };

    WGPUDawnTogglesDescriptor wgpuDawnTogglesDesc = {};
    wgpuDawnTogglesDesc.chain.sType               = WGPUSType_DawnTogglesDescriptor;
    wgpuDawnTogglesDesc.enabledToggleCount        = _countof(EnabledToggles);
    wgpuDawnTogglesDesc.enabledToggles            = EnabledToggles;
    wgpuDawnTogglesDesc.disabledToggleCount       = _countof(DisabledToggles);
    wgpuDawnTogglesDesc.disabledToggles           = DisabledToggles;

    WGPUDeviceDescriptor DeviceDesc{};
    DeviceDesc.requiredLimits              = &SupportedLimits;
    DeviceDesc.requiredFeatureCount        = wgpuFeatures.size();
    DeviceDesc.requiredFeatures            = wgpuFeatures.data();
    DeviceDesc.deviceLostCallbackInfo      = {nullptr, WGPUCallbackMode_AllowSpontaneous, DeviceLostCallback};
    DeviceDesc.uncapturedErrorCallbackInfo = {nullptr, UncapturedErrorCallback};
    DeviceDesc.nextInChain                 = reinterpret_cast<WGPUChainedStruct*>(&wgpuDawnTogglesDesc);
    WGPURequestDeviceCallbackInfo CallbackInfo{};
    CallbackInfo.mode      = WGPUCallbackMode_AllowProcessEvents;
    CallbackInfo.callback  = OnDeviceRequestEnded;
    CallbackInfo.userdata1 = &UserData;
    wgpuAdapterRequestDevice(wgpuAdapter, &DeviceDesc, CallbackInfo);

    while (!UserData.IsReady)
        InstancePoolEvents(wgpuInstance);

    if (UserData.RequestStatus != WGPURequestDeviceStatus_Success)
        LOG_ERROR_AND_THROW(UserData.Message);

    return WebGPUDeviceWrapper{UserData.Device};
}

#endif // !PLATFORM_WEB

bool FeatureSupported(WGPUAdapter wgpuAdapter, WGPUDevice wgpuDevice, WGPUFeatureName Feature)
{
    if (wgpuAdapter != nullptr)
    {
        return wgpuAdapterHasFeature(wgpuAdapter, Feature);
    }
    else if (wgpuDevice != nullptr)
    {
        return wgpuDeviceHasFeature(wgpuDevice, Feature);
    }
    else
    {
        UNEXPECTED("Either adapter or device must not be null");
        return DEVICE_FEATURE_STATE_DISABLED;
    }
}

DeviceFeatures GetSupportedFeatures(WGPUAdapter wgpuAdapter, WGPUDevice wgpuDevice = nullptr)
{
    auto CheckFeature = [wgpuAdapter, wgpuDevice](WGPUFeatureName Feature) {
        return FeatureSupported(wgpuAdapter, wgpuDevice, Feature) ? DEVICE_FEATURE_STATE_ENABLED : DEVICE_FEATURE_STATE_DISABLED;
    };

    DeviceFeatures Features;
    Features.SeparablePrograms                 = DEVICE_FEATURE_STATE_ENABLED;
    Features.ShaderResourceQueries             = DEVICE_FEATURE_STATE_ENABLED;
    Features.WireframeFill                     = DEVICE_FEATURE_STATE_DISABLED;
    Features.MultithreadedResourceCreation     = DEVICE_FEATURE_STATE_DISABLED;
    Features.ComputeShaders                    = DEVICE_FEATURE_STATE_ENABLED;
    Features.GeometryShaders                   = DEVICE_FEATURE_STATE_DISABLED;
    Features.Tessellation                      = DEVICE_FEATURE_STATE_DISABLED;
    Features.MeshShaders                       = DEVICE_FEATURE_STATE_DISABLED;
    Features.RayTracing                        = DEVICE_FEATURE_STATE_DISABLED;
    Features.BindlessResources                 = DEVICE_FEATURE_STATE_DISABLED;
    Features.OcclusionQueries                  = DEVICE_FEATURE_STATE_ENABLED;
    Features.BinaryOcclusionQueries            = DEVICE_FEATURE_STATE_DISABLED;
    Features.PipelineStatisticsQueries         = DEVICE_FEATURE_STATE_DISABLED;
    Features.DepthBiasClamp                    = DEVICE_FEATURE_STATE_ENABLED;
    Features.DepthClamp                        = CheckFeature(WGPUFeatureName_DepthClipControl);
    Features.IndependentBlend                  = DEVICE_FEATURE_STATE_ENABLED;
    Features.DualSourceBlend                   = CheckFeature(WGPUFeatureName_DualSourceBlending);
    Features.MultiViewport                     = DEVICE_FEATURE_STATE_DISABLED;
    Features.TextureCompressionBC              = CheckFeature(WGPUFeatureName_TextureCompressionBC);
    Features.TextureCompressionETC2            = CheckFeature(WGPUFeatureName_TextureCompressionETC2);
    Features.VertexPipelineUAVWritesAndAtomics = DEVICE_FEATURE_STATE_ENABLED;
    Features.PixelUAVWritesAndAtomics          = DEVICE_FEATURE_STATE_ENABLED;
    Features.TextureUAVExtendedFormats         = DEVICE_FEATURE_STATE_ENABLED;
    Features.ShaderFloat16                     = CheckFeature(WGPUFeatureName_ShaderF16);
    Features.ResourceBuffer16BitAccess         = DEVICE_FEATURE_STATE_DISABLED;
    Features.UniformBuffer16BitAccess          = DEVICE_FEATURE_STATE_DISABLED;
    Features.ShaderInputOutput16               = DEVICE_FEATURE_STATE_DISABLED;
    Features.ShaderInt8                        = DEVICE_FEATURE_STATE_DISABLED;
    Features.ResourceBuffer8BitAccess          = DEVICE_FEATURE_STATE_DISABLED;
    Features.UniformBuffer8BitAccess           = DEVICE_FEATURE_STATE_DISABLED;
    Features.ShaderResourceStaticArrays        = DEVICE_FEATURE_STATE_DISABLED;
    Features.ShaderResourceRuntimeArrays       = DEVICE_FEATURE_STATE_DISABLED;
    Features.WaveOp                            = CheckFeature(WGPUFeatureName_Subgroups);
    Features.InstanceDataStepRate              = DEVICE_FEATURE_STATE_DISABLED;
    Features.NativeFence                       = DEVICE_FEATURE_STATE_DISABLED;
    Features.TileShaders                       = DEVICE_FEATURE_STATE_DISABLED;
    Features.TransferQueueTimestampQueries     = DEVICE_FEATURE_STATE_DISABLED;
    Features.VariableRateShading               = DEVICE_FEATURE_STATE_DISABLED;
    Features.SparseResources                   = DEVICE_FEATURE_STATE_DISABLED;
    Features.SubpassFramebufferFetch           = DEVICE_FEATURE_STATE_DISABLED;
    Features.TextureComponentSwizzle           = CheckFeature(WGPUFeatureName_TextureComponentSwizzle);
    Features.TextureSubresourceViews           = DEVICE_FEATURE_STATE_ENABLED;
    Features.NativeMultiDraw                   = DEVICE_FEATURE_STATE_DISABLED;
    Features.AsyncShaderCompilation            = DEVICE_FEATURE_STATE_ENABLED;
    Features.FormattedBuffers                  = DEVICE_FEATURE_STATE_DISABLED;
    Features.SpecializationConstants           = DEVICE_FEATURE_STATE_ENABLED;
    Features.ShaderFloat64                     = DEVICE_FEATURE_STATE_DISABLED;
    Features.ShaderBarycentrics                = DEVICE_FEATURE_STATE_DISABLED;

    Features.TimestampQueries = CheckFeature(WGPUFeatureName_TimestampQuery);
    Features.DurationQueries  = Features.TimestampQueries ?
        CheckFeature(WGPUFeatureName_ChromiumExperimentalTimestampQueryInsidePasses) :
        DEVICE_FEATURE_STATE_DISABLED;

    ASSERT_SIZEOF(DeviceFeatures, 50, "Did you add a new feature to DeviceFeatures? Please handle its status here.");

    return Features;
}


GraphicsAdapterInfo GetGraphicsAdapterInfo(WGPUAdapter wgpuAdapter, WGPUDevice wgpuDevice = nullptr)
{
    WGPUAdapterInfo wgpuAdapterInfo{};
    if (wgpuAdapter)
        wgpuAdapterGetInfo(wgpuAdapter, &wgpuAdapterInfo);
    else
        wgpuDeviceGetAdapterInfo(wgpuDevice, &wgpuAdapterInfo);

    GraphicsAdapterInfo AdapterInfo{};

    // Set graphics adapter properties
    {
        auto ConvertWPUAdapterType = [](WGPUAdapterType Type) -> ADAPTER_TYPE {
            switch (Type)
            {
                case WGPUAdapterType_CPU:
                    return ADAPTER_TYPE_SOFTWARE;
                case WGPUAdapterType_DiscreteGPU:
                    return ADAPTER_TYPE_DISCRETE;
                case WGPUAdapterType_IntegratedGPU:
                    return ADAPTER_TYPE_INTEGRATED;
                default:
                    return ADAPTER_TYPE_UNKNOWN;
            }
        };

        if (WGPUStringViewValid(wgpuAdapterInfo.vendor))
        {
            const std::string Description     = WGPUStringViewToString(wgpuAdapterInfo.vendor);
            const size_t      DescriptionSize = std::min(_countof(AdapterInfo.Description) - 1, Description.length());
            memcpy(AdapterInfo.Description, Description.c_str(), DescriptionSize);
        }
        AdapterInfo.Type       = ConvertWPUAdapterType(wgpuAdapterInfo.adapterType);
        AdapterInfo.Vendor     = VendorIdToAdapterVendor(wgpuAdapterInfo.vendorID);
        AdapterInfo.VendorId   = wgpuAdapterInfo.vendorID;
        AdapterInfo.DeviceId   = wgpuAdapterInfo.deviceID;
        AdapterInfo.NumOutputs = 0;
    }

    AdapterInfo.Features = GetSupportedFeatures(wgpuAdapter, wgpuDevice);

    WGPULimits wgpuSupportedLimits{};
    if (wgpuAdapter)
        wgpuAdapterGetLimits(wgpuAdapter, &wgpuSupportedLimits);
    else
        wgpuDeviceGetLimits(wgpuDevice, &wgpuSupportedLimits);

    // Set adapter memory info
    {
        AdapterMemoryInfo& DrawCommandInfo{AdapterInfo.Memory};
        DrawCommandInfo.UnifiedMemoryCPUAccess = CPU_ACCESS_NONE;
        DrawCommandInfo.UnifiedMemory          = 0;
    }

    // Draw command properties
    {
        DrawCommandProperties& DrawCommandInfo{AdapterInfo.DrawCommand};
        DrawCommandInfo.MaxDrawIndirectCount = ~0u;
        DrawCommandInfo.CapFlags             = DRAW_COMMAND_CAP_FLAG_DRAW_INDIRECT;

        if (FeatureSupported(wgpuAdapter, wgpuDevice, WGPUFeatureName_IndirectFirstInstance))
            DrawCommandInfo.CapFlags |= DRAW_COMMAND_CAP_FLAG_DRAW_INDIRECT_FIRST_INSTANCE;
    }

    // Set queue info
    {
        AdapterInfo.NumQueues                           = 1;
        AdapterInfo.Queues[0].QueueType                 = COMMAND_QUEUE_TYPE_GRAPHICS;
        AdapterInfo.Queues[0].MaxDeviceContexts         = 1;
        AdapterInfo.Queues[0].TextureCopyGranularity[0] = 1;
        AdapterInfo.Queues[0].TextureCopyGranularity[1] = 1;
        AdapterInfo.Queues[0].TextureCopyGranularity[2] = 1;
    }

    // Set compute shader info
    {
        ComputeShaderProperties& ComputeShaderInfo{AdapterInfo.ComputeShader};

        ComputeShaderInfo.MaxThreadGroupSizeX = wgpuSupportedLimits.maxComputeWorkgroupSizeX;
        ComputeShaderInfo.MaxThreadGroupSizeY = wgpuSupportedLimits.maxComputeWorkgroupSizeY;
        ComputeShaderInfo.MaxThreadGroupSizeZ = wgpuSupportedLimits.maxComputeWorkgroupSizeZ;

        ComputeShaderInfo.MaxThreadGroupCountX = wgpuSupportedLimits.maxComputeWorkgroupsPerDimension;
        ComputeShaderInfo.MaxThreadGroupCountY = wgpuSupportedLimits.maxComputeWorkgroupsPerDimension;
        ComputeShaderInfo.MaxThreadGroupCountZ = wgpuSupportedLimits.maxComputeWorkgroupsPerDimension;

        ComputeShaderInfo.SharedMemorySize          = wgpuSupportedLimits.maxComputeWorkgroupStorageSize;
        ComputeShaderInfo.MaxThreadGroupInvocations = wgpuSupportedLimits.maxComputeInvocationsPerWorkgroup;
    }

    // Set texture info
    {
        TextureProperties& TextureInfo{AdapterInfo.Texture};

        TextureInfo.MaxTexture1DArraySlices = 0; // Not supported in WebGPU
        TextureInfo.MaxTexture2DArraySlices = wgpuSupportedLimits.maxTextureArrayLayers;

        TextureInfo.MaxTexture1DDimension = wgpuSupportedLimits.maxTextureDimension1D;
        TextureInfo.MaxTexture2DDimension = wgpuSupportedLimits.maxTextureDimension2D;
        TextureInfo.MaxTexture3DDimension = wgpuSupportedLimits.maxTextureDimension3D;

        TextureInfo.Texture2DMSSupported       = True;
        TextureInfo.Texture2DMSArraySupported  = False;
        TextureInfo.TextureViewSupported       = True;
        TextureInfo.CubemapArraysSupported     = True;
        TextureInfo.TextureView2DOn3DSupported = True;
    }

    // Set buffer info
    {
        BufferProperties& BufferInfo{AdapterInfo.Buffer};
        BufferInfo.ConstantBufferOffsetAlignment   = wgpuSupportedLimits.minUniformBufferOffsetAlignment;
        BufferInfo.StructuredBufferOffsetAlignment = wgpuSupportedLimits.minStorageBufferOffsetAlignment;
        BufferInfo.TextureUpdateOffsetAlignment    = 256; // Where is this specified?
        BufferInfo.TextureUpdateStrideAlignment    = 256; // From spec
        ASSERT_SIZEOF(BufferInfo, 16, "Did you add a new member to BufferProperties? Please initialize it here.");
    }

    // Set sampler info
    {
        SamplerProperties& BufferInfo{AdapterInfo.Sampler};
        BufferInfo.MaxAnisotropy = 16;
    }

    // Set wave operation info
    if (AdapterInfo.Features.WaveOp)
    {
        WaveOpProperties& WaveOpProps{AdapterInfo.WaveOp};
        WaveOpProps.MinSize         = wgpuAdapterInfo.subgroupMinSize;
        WaveOpProps.MaxSize         = wgpuAdapterInfo.subgroupMaxSize;
        WaveOpProps.SupportedStages = SHADER_TYPE_PIXEL | SHADER_TYPE_COMPUTE;
        WaveOpProps.Features =
            WAVE_FEATURE_BASIC | WAVE_FEATURE_VOTE | WAVE_FEATURE_ARITHMETIC | WAVE_FEATURE_BALLOUT |
            WAVE_FEATURE_SHUFFLE | WAVE_FEATURE_SHUFFLE_RELATIVE | WAVE_FEATURE_QUAD;
    }

    wgpuAdapterInfoFreeMembers(wgpuAdapterInfo);
    return AdapterInfo;
}

} // namespace

void EngineFactoryWebGPUImpl::EnumerateAdapters(Version              MinVersion,
                                                Uint32&              NumAdapters,
                                                GraphicsAdapterInfo* Adapters) const
{
#if PLATFORM_WEB
    NumAdapters = 0;
    LOG_ERROR_MESSAGE("Synchronous adapter enumeration is not supported on the Web. Request an adapter asynchronously in JavaScript.");
#else
    WebGPUInstanceWrapper             wgpuInstance = InitializeWebGPUInstance(true);
    std::vector<WebGPUAdapterWrapper> wgpuAdapters = FindCompatibleAdapters(wgpuInstance.Get(), MinVersion);

    if (Adapters == nullptr)
        NumAdapters = static_cast<Uint32>(wgpuAdapters.size());
    else
    {
        NumAdapters = (std::min)(NumAdapters, static_cast<Uint32>(wgpuAdapters.size()));
        for (Uint32 AdapterId = 0; AdapterId < NumAdapters; ++AdapterId)
        {
            WebGPUAdapterWrapper& wgpuAdapter{wgpuAdapters[AdapterId]};
            Adapters[AdapterId] = GetGraphicsAdapterInfo(wgpuAdapter.Get());
        }
    }
#endif
}

void EngineFactoryWebGPUImpl::CreateDearchiver(const DearchiverCreateInfo& CreateInfo,
                                               IDearchiver**               ppDearchiver) const
{
    TBase::CreateDearchiver<DearchiverWebGPUImpl>(CreateInfo, ppDearchiver);
}

void EngineFactoryWebGPUImpl::CreateDeviceAndContextsWebGPU(const EngineWebGPUCreateInfo& EngineCI,
                                                            IRenderDevice**               ppDevice,
                                                            IDeviceContext**              ppImmediateContext)
{
    DEV_CHECK_ERR(ppDevice && ppImmediateContext, "Null pointer provided");
    if (!ppDevice || !ppImmediateContext)
        return;

    *ppDevice           = nullptr;
    *ppImmediateContext = nullptr;

#if PLATFORM_WEB
    LOG_ERROR_MESSAGE("Synchronous WebGPU device creation is not supported on the Web. Create the device asynchronously in JavaScript and use AttachToWebGPUDevice().");
#else
    try
    {
        WebGPUInstanceWrapper             wgpuInstance = InitializeWebGPUInstance(true);
        std::vector<WebGPUAdapterWrapper> wgpuAdapters = FindCompatibleAdapters(wgpuInstance.Get(), EngineCI.GraphicsAPIVersion);

        WebGPUAdapterWrapper SpecificAdapter{};
        if (EngineCI.AdapterId != DEFAULT_ADAPTER_ID)
        {
            if (EngineCI.AdapterId < wgpuAdapters.size())
                SpecificAdapter = std::move(wgpuAdapters[EngineCI.AdapterId]);
            else
                LOG_ERROR_AND_THROW(EngineCI.AdapterId, " is not a valid hardware adapter id. Total number of compatible adapters available on this system: ", wgpuAdapters.size());
        }
        else
        {
            SpecificAdapter = std::move(wgpuAdapters[0]);
        }

        WebGPUDeviceWrapper Device = CreateDeviceForAdapter(EngineCI.Features, wgpuInstance, SpecificAdapter);
        AttachToWebGPUDevice(wgpuInstance.Detach(), SpecificAdapter.Detach(), Device.Detach(), EngineCI, ppDevice, ppImmediateContext);
    }
    catch (const std::runtime_error&)
    {
    }
#endif
}

void EngineFactoryWebGPUImpl::CreateSwapChainWebGPU(IRenderDevice*       pDevice,
                                                    IDeviceContext*      pImmediateContext,
                                                    const SwapChainDesc& SCDesc,
                                                    const NativeWindow&  Window,
                                                    ISwapChain**         ppSwapChain)
{
    DEV_CHECK_ERR(ppSwapChain, "Null pointer provided");
    if (!ppSwapChain)
        return;

    *ppSwapChain = nullptr;

    try
    {
        RenderDeviceWebGPUImpl*  pDeviceWebGPU        = ClassPtrCast<RenderDeviceWebGPUImpl>(pDevice);
        DeviceContextWebGPUImpl* pDeviceContextWebGPU = ClassPtrCast<DeviceContextWebGPUImpl>(pImmediateContext);
        IMemoryAllocator&        RawMemAllocator      = GetRawAllocator();

        SwapChainWebGPUImpl* pSwapChainWebGPU = NEW_RC_OBJ(RawMemAllocator, "SwapChainWebGPUImpl instance", SwapChainWebGPUImpl)(SCDesc, pDeviceWebGPU, pDeviceContextWebGPU, Window);
        pSwapChainWebGPU->QueryInterface(IID_SwapChain, ppSwapChain);
    }
    catch (const std::runtime_error&)
    {
        if (*ppSwapChain)
        {
            (*ppSwapChain)->Release();
            *ppSwapChain = nullptr;
        }

        LOG_ERROR("Failed to create WebGPU-based swapchain");
    }
}

void EngineFactoryWebGPUImpl::AttachToWebGPUDevice(void*                         wgpuInstance,
                                                   void*                         wgpuAdapter,
                                                   void*                         wgpuDevice,
                                                   const EngineWebGPUCreateInfo& EngineCI,
                                                   IRenderDevice**               ppDevice,
                                                   IDeviceContext**              ppImmediateContext)
{
    if (EngineCI.EngineAPIVersion != DILIGENT_API_VERSION)
    {
        LOG_ERROR_MESSAGE("Diligent Engine runtime (", DILIGENT_API_VERSION, ") is not compatible with the client API version (", EngineCI.EngineAPIVersion, ")");
        return;
    }

    VERIFY(ppDevice && ppImmediateContext, "Null pointer provided");
    if (!ppDevice || !ppImmediateContext)
        return;

    if (EngineCI.NumImmediateContexts > 1)
    {
        LOG_ERROR_MESSAGE("WebGPU backend doesn't support multiple immediate contexts");
        return;
    }

    if (EngineCI.NumDeferredContexts > 0)
    {
        LOG_ERROR_MESSAGE("WebGPU backend doesn't support multiple deferred contexts");
        return;
    }

    *ppDevice           = nullptr;
    *ppImmediateContext = nullptr;

    try
    {
        const GraphicsAdapterInfo AdapterInfo = GetGraphicsAdapterInfo(static_cast<WGPUAdapter>(wgpuAdapter), static_cast<WGPUDevice>(wgpuDevice));
        VerifyEngineCreateInfo(EngineCI, AdapterInfo);

        const DeviceFeatures EnabledFeatures = GetSupportedFeatures(nullptr, static_cast<WGPUDevice>(wgpuDevice));

        IMemoryAllocator& RawMemAllocator = GetRawAllocator();

        RenderDeviceWebGPUImpl* pRenderDeviceWebGPU{
            NEW_RC_OBJ(RawMemAllocator, "RenderDeviceWebGPUImpl instance", RenderDeviceWebGPUImpl)(
                RenderDeviceWebGPUImpl::CreateInfo{
                    RawMemAllocator,
                    this,
                    EngineCI,
                    AdapterInfo,
                    EnabledFeatures,
                    static_cast<WGPUInstance>(wgpuInstance),
                    static_cast<WGPUAdapter>(wgpuAdapter),
                    static_cast<WGPUDevice>(wgpuDevice),
                })};
        pRenderDeviceWebGPU->QueryInterface(IID_RenderDevice, ppDevice);

        DeviceContextWebGPUImpl* pDeviceContextWebGPU{
            NEW_RC_OBJ(RawMemAllocator, "DeviceContextWebGPUImpl instance", DeviceContextWebGPUImpl)(
                pRenderDeviceWebGPU,
                DeviceContextDesc{
                    EngineCI.pImmediateContextInfo ? EngineCI.pImmediateContextInfo[0].Name : nullptr,
                    pRenderDeviceWebGPU->GetAdapterInfo().Queues[0].QueueType,
                    False, // IsDeferred
                    0,     // Context id
                    0      // Queue id
                })};
        pDeviceContextWebGPU->QueryInterface(IID_DeviceContext, ppImmediateContext);
        pRenderDeviceWebGPU->SetImmediateContext(0, pDeviceContextWebGPU);
    }
    catch (const std::runtime_error&)
    {
        if (*ppDevice)
        {
            (*ppDevice)->Release();
            *ppDevice = nullptr;
        }

        if (*ppImmediateContext != nullptr)
        {
            (*ppImmediateContext)->Release();
            *ppImmediateContext = nullptr;
        }

        LOG_ERROR("Failed to create WebGPU-based render device and context");
    }
}

const void* EngineFactoryWebGPUImpl::GetProcessTable() const
{
#if !PLATFORM_WEB
    return &dawn::native::GetProcs();
#else
    return nullptr;
#endif
}

API_QUALIFIER IEngineFactoryWebGPU* GetEngineFactoryWebGPU()
{
    return EngineFactoryWebGPUImpl::GetInstance();
}

} // namespace Diligent

extern "C"
{
    API_QUALIFIER Diligent::IEngineFactoryWebGPU* Diligent_GetEngineFactoryWebGPU()
    {
        return Diligent::GetEngineFactoryWebGPU();
    }
}
